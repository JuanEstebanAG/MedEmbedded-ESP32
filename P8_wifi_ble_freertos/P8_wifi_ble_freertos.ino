#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Keypad.h>
#include <Adafruit_NeoPixel.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <WiFi.h>
#include <WebServer.h>
#include <EEPROM.h> 
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
// *** REMOVIDA: #include <ESP32Servo.h> - Usamos PWM manual ***
#include "driver/ledc.h"

// ============================================
// CONFIGURACIÓN PWM SERVO (SIN LIBRERÍA SERVO)
// ============================================
#define PIN_SERVO 18
#define SERVO_TIMER LEDC_TIMER_0
#define SERVO_MODE LEDC_LOW_SPEED_MODE
#define SERVO_CHANNEL LEDC_CHANNEL_0

void configurarPWMServo() {
  ledc_timer_config_t timer_conf = {
    .speed_mode = SERVO_MODE,
    .duty_resolution = LEDC_TIMER_14_BIT,
    .timer_num = SERVO_TIMER,
    .freq_hz = 50,
    .clk_cfg = LEDC_AUTO_CLK
  };
  ledc_timer_config(&timer_conf);
  
  ledc_channel_config_t channel_conf = {
    .gpio_num = PIN_SERVO,
    .speed_mode = SERVO_MODE,
    .channel = SERVO_CHANNEL,
    .timer_sel = SERVO_TIMER,
    .duty = 0,
    .hpoint = 0
  };
  ledc_channel_config(&channel_conf);
  
  escribirAnguloServo(0);
}

void escribirAnguloServo(uint8_t angulo) {
  if (angulo > 180) angulo = 180;
  
  // Cálculo manual de duty cycle para servo (0.5ms - 2.5ms)
  uint32_t dutyMin = 200;   // ~0.5ms
  uint32_t dutyMax = 2675;  // ~2.5ms
  uint32_t duty = dutyMin + ((dutyMax - dutyMin) * (uint32_t)angulo) / 180;
  
  ledc_set_duty(SERVO_MODE, SERVO_CHANNEL, duty);
  ledc_update_duty(SERVO_MODE, SERVO_CHANNEL);
}

// Configuración OLED
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 32
#define OLED_RESET -1
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// WiFi configuración
const char* ssid = "TU_SSID";
const char* password = "TU_PASSWORD";
WebServer server(80);

// EEPROM configuración
#define EEPROM_SIZE 256
#define EEPROM_ADDR_USER_BASE 0

// Switch para mostrar/ocultar contraseñas
#define PIN_SWITCH_VISIBLE 4 
bool mostrarVisible = false;

// Pin del potenciómetro para presión arterial
#define PIN_POTENCIOMETRO 19
int voltajePotenciometro = 0;
int presionSistolica = 0;
int presionDiastolica = 0;
String categoriaPresion = "";

// LED RGB
#define PIN_LED_RGB 48
Adafruit_NeoPixel ledRGB = Adafruit_NeoPixel(1, PIN_LED_RGB, NEO_GRB + NEO_KHZ800);

// Control BLE de servo y LED
bool servoHabilitado = true;
bool ledRGBHabilitado = true;
int intensidadLED = 255;

// Variables BLE
BLEServer* pServer = NULL;
BLECharacteristic* pCharacteristicTX = NULL;
bool deviceConnected = false;
bool oldDeviceConnected = false;

#define SERVICE_UUID           "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_RX "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_TX "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

// Variables para fecha/hora LabVIEW
uint32_t ultimoTiempoActualizacion = 0;

// Eventos clínicos
struct EventoClinico {
  int presionSistolica;
  int presionDiastolica;
  char fecha[20];
  char categoria[16];
  bool registrado;
};

#define MAX_EVENTOS 3
#define EEPROM_ADDR_EVENTOS 100
EventoClinico eventos[MAX_EVENTOS];
int contadorEventos = 0;
int eventoSeleccionado = -1;
bool estadoAnteriorNormal = true;
bool enEventoClinico = false;
int maxPresionSistolicaEvento = 0;
int maxPresionDiastolicaEvento = 0;

// Boton salida
#define PIN_BOTON_SALIDA 6
volatile bool botonPresionado = false;
volatile uint32_t tiempoInicio = 0;
volatile uint32_t tiempoFin = 0;

// Botón para enviar registro a LabVIEW
#define PIN_BOTON_ENVIO 5  
volatile bool enviarRegistro = false;
volatile bool botonEnvioPresionado = false;
uint32_t tiempoInicioEnvio = 0;
uint32_t tiempoFinEnvio = 0;

// Configuracion teclado
const byte ROWS = 4;
const byte COLS = 4;
char keys[ROWS][COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};
byte rowPins[ROWS] = {1, 2, 42, 41};
byte colPins[COLS] = {40, 39, 36, 35};
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

// Estructura usuarios y contraseñas
struct Usuario {
  String nombre;
  String clave;
};

const int NUM_USUARIOS = 3;
Usuario usuarios[NUM_USUARIOS] = {
  {"Esteban A.", "1234"},
  {"Pablo F.", "2468"},
  {"Fabio V.", "1369"}
};

// Variables cambio contraseña por WiFi
String nuevaClaveWiFi = "";
bool nuevaClaveRecibida = false;
String mensajeConfirmacion = "";
TickType_t tiempoMensaje = 0;
bool mostrarMensaje = false;
int indiceUsuarioActual = -1;

// Estados del sistema
enum Estado {
  ESTADO_INGRESO,
  ESTADO_BIENVENIDA_USUARIO,
  ESTADO_ERROR,
  ESTADO_MENU_PRINCIPAL,
  ESTADO_CAMBIO_CONTRASENA,
  ESTADO_MONITOREO_PRESION,
  ESTADO_CONSULTA_EVENTOS,
  ESTADO_VER_EVENTO,
  ESTADO_SALIENDO
};

// Variables del sistema
Estado estadoActual = ESTADO_INGRESO;
String claveIngresada = "";
int posicionActual = 0;
String nombreUsuarioActual = "";
TickType_t tiempoEstado = 0;

// Handles de tareas
TaskHandle_t taskTecladoHandle = NULL;
TaskHandle_t taskDisplayHandle = NULL;
TaskHandle_t taskControlHandle = NULL;
TaskHandle_t taskWiFiHandle = NULL;
TaskHandle_t taskPresionHandle = NULL;
TaskHandle_t taskFechaHoraHandle = NULL;
TaskHandle_t taskBLEHandle = NULL;

// Semaforo
SemaphoreHandle_t mutex;

// Declaraciones adelantadas
void actualizarPantalla(Estado estado);

// ============================================
// PÁGINA WEB HTML PROFESIONAL CON LOGO UDEA
// ============================================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang='es'>
<head>
  <meta charset='UTF-8'>
  <meta name='viewport' content='width=device-width,initial-scale=1'>
  <title>Sistema de Monitoreo - UdeA</title>
  <style>
    * { margin: 0; padding: 0; box-sizing: border-box; }
    body {
      font-family: 'Segoe UI', Tahoma, Geneva, Verdana, sans-serif;
      background: linear-gradient(135deg, #1e5128 0%, #4e9f3d 100%);
      min-height: 100vh;
      display: flex;
      justify-content: center;
      align-items: center;
      padding: 20px;
    }
    .container {
      background: white;
      border-radius: 20px;
      box-shadow: 0 20px 60px rgba(0,0,0,0.3);
      max-width: 500px;
      width: 100%;
      overflow: hidden;
    }
    .header {
      background: linear-gradient(135deg, #1e5128 0%, #2d6a3f 100%);
      color: white;
      padding: 30px 20px;
      text-align: center;
    }
    .logo {
      width: 200px;
      height: auto;
      margin: 0 auto 15px;
      display: block;
      filter: brightness(0) invert(1);
    }
    .header h1 { font-size: 24px; margin-bottom: 5px; font-weight: 600; }
    .header p { font-size: 14px; opacity: 0.9; }
    .content { padding: 30px; }
    .info-card {
      background: linear-gradient(135deg, #e8f5e9 0%, #c8e6c9 100%);
      border-left: 4px solid #4e9f3d;
      padding: 15px;
      border-radius: 10px;
      margin-bottom: 20px;
    }
    .info-card strong {
      color: #1e5128;
      font-size: 14px;
      display: block;
      margin-bottom: 5px;
    }
    .info-card span {
      color: #2d6a3f;
      font-size: 18px;
      font-weight: 600;
      font-family: 'Courier New', monospace;
    }
    .form-group { margin-bottom: 20px; }
    label {
      display: block;
      color: #1e5128;
      font-weight: 600;
      margin-bottom: 8px;
      font-size: 14px;
    }
    input {
      width: 100%;
      padding: 15px;
      border: 2px solid #c8e6c9;
      border-radius: 10px;
      font-size: 16px;
      transition: all 0.3s ease;
      font-family: 'Courier New', monospace;
      letter-spacing: 4px;
      text-align: center;
    }
    input:focus {
      outline: none;
      border-color: #4e9f3d;
      box-shadow: 0 0 0 3px rgba(78, 159, 61, 0.1);
    }
    button {
      width: 100%;
      padding: 16px;
      background: linear-gradient(135deg, #4e9f3d 0%, #1e5128 100%);
      color: white;
      border: none;
      border-radius: 10px;
      font-size: 16px;
      font-weight: 600;
      cursor: pointer;
      transition: all 0.3s ease;
      text-transform: uppercase;
      letter-spacing: 1px;
    }
    button:hover {
      transform: translateY(-2px);
      box-shadow: 0 8px 20px rgba(78, 159, 61, 0.4);
    }
    button:active { transform: translateY(0); }
    .success {
      background: linear-gradient(135deg, #81c784 0%, #66bb6a 100%);
      color: white;
      padding: 15px;
      border-radius: 10px;
      text-align: center;
      margin-bottom: 20px;
      font-weight: 600;
      animation: slideIn 0.5s ease;
    }
    @keyframes slideIn {
      from { opacity: 0; transform: translateY(-10px); }
      to { opacity: 1; transform: translateY(0); }
    }
    .footer {
      background: #f5f5f5;
      padding: 15px;
      text-align: center;
      font-size: 12px;
      color: #666;
      border-top: 1px solid #e0e0e0;
    }
    .status-indicator {
      width: 12px;
      height: 12px;
      background: #4e9f3d;
      border-radius: 50%;
      display: inline-block;
      margin-right: 8px;
      animation: pulse 2s infinite;
    }
    @keyframes pulse {
      0%, 100% { opacity: 1; }
      50% { opacity: 0.5; }
    }
  </style>
  <script>
    setInterval(function(){
      fetch('/estado').then(r=>r.json()).then(d=>{
        if(d.cambiada){location.reload();}
      });
    },2000);
  </script>
</head>
<body>
  <div class='container'>
    <div class='header'>
      <svg class='logo' viewBox='0 0 300 100' xmlns='http://www.w3.org/2000/svg'>
        <text x='10' y='60' style='fill:white;font-size:48px;font-weight:bold;font-family:serif'>UdeA</text>
        <text x='10' y='85' style='fill:white;font-size:14px;font-family:sans-serif'>Universidad de Antioquia</text>
      </svg>
      <h1>Sistema de Monitoreo</h1>
      <p>Cambio de Contraseña</p>
    </div>
    <div class='content'>
      %MENSAJE%
      %USUARIO_INFO%
      <form action='/cambiar' method='POST'>
        <div class='form-group'>
          <label for='nueva'>
            <span class='status-indicator'></span>
            Nueva Contraseña
          </label>
          <input 
            type='text' 
            id='nueva'
            name='nueva' 
            placeholder='••••' 
            pattern='[0-9]{4}' 
            maxlength='4' 
            required
            autocomplete='off'>
        </div>
        <button type='submit'>Cambiar Contraseña</button>
      </form>
    </div>
    <div class='footer'>
      <strong>Universidad de Antioquia</strong><br>
      Facultad de Ingeniería - Bioingeniería
    </div>
  </div>
</body>
</html>
)rawliteral";

// Función para servir la página principal
void handleRoot() {
  String html = INDEX_HTML;
  
  String usuarioHTML = "";
  if (indiceUsuarioActual >= 0) {
    usuarioHTML += "<div class='info-card'>";
    usuarioHTML += "<strong>Usuario Activo</strong>";
    usuarioHTML += "<span>" + usuarios[indiceUsuarioActual].nombre + "</span>";
    usuarioHTML += "</div>";
    usuarioHTML += "<div class='info-card'>";
    usuarioHTML += "<strong>Contraseña Actual</strong>";
    usuarioHTML += "<span>" + usuarios[indiceUsuarioActual].clave + "</span>";
    usuarioHTML += "</div>";
  }
  html.replace("%USUARIO_INFO%", usuarioHTML);
  
  String mensajeHTML = "";
  if (mensajeConfirmacion != "") {
    mensajeHTML = "<div class='success'>" + mensajeConfirmacion + "</div>";
  }
  html.replace("%MENSAJE%", mensajeHTML);
  
  server.send(200, "text/html", html);
}

void handleCambiar() {
  if (server.hasArg("nueva")) {
    String nueva = server.arg("nueva");
    
    if (nueva.length() == 4 && esNumerico(nueva)) {
      xSemaphoreTake(mutex, portMAX_DELAY);
      nuevaClaveWiFi = nueva;
      nuevaClaveRecibida = true;
      xSemaphoreGive(mutex);
      
      mensajeConfirmacion = "Contraseña recibida. Presione 'A' en el teclado para confirmar.";
    } else {
      mensajeConfirmacion = "Error: La contraseña debe tener 4 dígitos.";
    }
  }
  server.sendHeader("Location", "/");
  server.send(302, "text/plain", "");
}

void handleEstado() {
  String json = "{\"cambiada\":";
  json += mostrarMensaje ? "true" : "false";
  json += "}";
  server.send(200, "application/json", json);
}

bool esNumerico(String str) {
  for (int i = 0; i < str.length(); i++) { 
    if (!isDigit(str[i])) return false;
  }
  return true;
}

// EEPROM guardar
void guardarUsuariosEEPROM() {
  int addr = EEPROM_ADDR_USER_BASE;
  for (int i = 0; i < NUM_USUARIOS; i++) {
    for (int j = 0; j < 4; j++) {
      EEPROM.write(addr++, usuarios[i].clave[j]);
    }
    EEPROM.write(addr++, '\0');
  }
  EEPROM.commit();
}

// EEPROM cargar
void cargarUsuariosEEPROM() {
  int addr = EEPROM_ADDR_USER_BASE;
  for (int i = 0; i < NUM_USUARIOS; i++) {
    char claveTemp[5];
    for (int j = 0; j < 4; j++) {
      claveTemp[j] = EEPROM.read(addr++);
    }
    claveTemp[4] = '\0';
    addr++;
    
    if (claveTemp[0] >= '0' && claveTemp[0] <= '9') {
      usuarios[i].clave = String(claveTemp);
    }
  }
}

// Callbacks BLE
class MyServerCallbacks: public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) {
    deviceConnected = true;
  }

  void onDisconnect(BLEServer* pServer) {
    deviceConnected = false;
  }
};

// Callback para cuando se recibe un dato por BLE
class MyCallbacks: public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pCharacteristic) override {
    String rxValue = String(pCharacteristic->getValue().c_str());
    
    if (rxValue.length() > 0) {
      xSemaphoreTake(mutex, portMAX_DELAY);
      if (rxValue == "SON") {
        servoHabilitado = true;
      }
      else if (rxValue == "SOFF") {
        servoHabilitado = false;
        escribirAnguloServo(0);  // PWM manual
      }
      else if (rxValue == "LON") {
        ledRGBHabilitado = true;
      }
      else if (rxValue == "LOFF") {
        ledRGBHabilitado = false;
        ledRGB.setPixelColor(0, 0, 0, 0);
        ledRGB.show();
      }
      else if (rxValue.startsWith("I.")) {
        int valor = rxValue.substring(2).toInt();
        if (valor >= 0 && valor <= 255) {
          intensidadLED = valor;
        }
      }
      xSemaphoreGive(mutex);
    }
  }
};

// Boton salida de input capture
void IRAM_ATTR botonISR() {
  if (estadoActual == ESTADO_MENU_PRINCIPAL ||
      estadoActual == ESTADO_CAMBIO_CONTRASENA ||
      estadoActual == ESTADO_MONITOREO_PRESION ||
      estadoActual == ESTADO_CONSULTA_EVENTOS) {
      if (digitalRead(PIN_BOTON_SALIDA) == LOW) {
          tiempoInicio = micros();
          botonPresionado = true;
      } else {
          tiempoFin = micros();
          botonPresionado = false;
          uint32_t duracion = (tiempoFin - tiempoInicio) / 1000000UL;
          if (duracion >= 5) {
            limpiarIndicadores();
            estadoActual = ESTADO_INGRESO;
            resetearIngreso();
            tiempoEstado = xTaskGetTickCount();
          }
      }
  }
}

// ISR del botón de envío
void IRAM_ATTR botonEnvioISR() {
  if (digitalRead(PIN_BOTON_ENVIO) == LOW) {
      tiempoInicioEnvio = micros();
      botonEnvioPresionado = true;
  } else {
      tiempoFinEnvio = micros();
      botonEnvioPresionado = false;
      uint32_t duracion = (tiempoFinEnvio - tiempoInicioEnvio) / 1000UL;
      if (duracion >= 200) {
          enviarRegistro = true;
      }
    }
}

// Calcular presión
void calcularPresion(int voltajeMV) {
  presionSistolica = map(voltajeMV, 0, 2600, 80, 200);
  presionDiastolica = map(voltajeMV, 0, 2600, 60, 120);
  
  if (presionDiastolica >= presionSistolica) {
    presionDiastolica = presionSistolica - 20;
    if (presionDiastolica < 60) presionDiastolica = 60;
  }
  
  if (voltajeMV <= 1020) {
    categoriaPresion = "Normal";
    presionSistolica = min(presionSistolica, 120);
    presionDiastolica = min(presionDiastolica, 80);
  } 
  else if (voltajeMV > 1020 && voltajeMV <= 1500) {
    categoriaPresion = "Prehipertension";
    presionSistolica = map(voltajeMV, 1020, 1500, 121, 139);
    presionDiastolica = map(voltajeMV, 1020, 1500, 81, 89);
  }
  else if (voltajeMV > 1500 && voltajeMV <= 1900) {
    categoriaPresion = "Hipertension";
    presionSistolica = map(voltajeMV, 1500, 1900, 140, 159);
    presionDiastolica = map(voltajeMV, 1500, 1900, 90, 99);
  }
  else {
    categoriaPresion = "Critica";
    presionSistolica = map(voltajeMV, 1900, 2600, 160, 200);
    presionDiastolica = map(voltajeMV, 1900, 2600, 100, 120);
  }
}

String obtenerFechaHora() {
  time_t now = time(NULL);
  struct tm timeinfo;
  localtime_r(&now, &timeinfo);
  char buffer[20];
  strftime(buffer, sizeof(buffer), "%d/%m/%Y %H:%M:%S", &timeinfo);
  return String(buffer);
}

void actualizarHora(int hh, int mm, int ss) {
  struct tm timeinfo;
  time_t now = time(NULL);
  localtime_r(&now, &timeinfo);

  timeinfo.tm_hour = hh;
  timeinfo.tm_min  = mm;
  timeinfo.tm_sec  = ss;

  time_t newTime = mktime(&timeinfo);
  struct timeval tv = { newTime, 0 };
  settimeofday(&tv, NULL);
}

void actualizarFecha(int dd, int MM, int yyyy) {
  struct tm timeinfo;
  time_t now = time(NULL);
  localtime_r(&now, &timeinfo);

  timeinfo.tm_mday = dd;
  timeinfo.tm_mon  = MM - 1;
  timeinfo.tm_year = yyyy - 1900;

  time_t newTime = mktime(&timeinfo);
  struct timeval tv = { newTime, 0 };
  settimeofday(&tv, NULL);
}

void guardarEventosEEPROM() {
  int addr = EEPROM_ADDR_EVENTOS;
  EEPROM.write(addr++, contadorEventos);
  
  for (int i = 0; i < MAX_EVENTOS; i++) {
    EEPROM.write(addr++, eventos[i].presionSistolica >> 8);
    EEPROM.write(addr++, eventos[i].presionSistolica & 0xFF);
    EEPROM.write(addr++, eventos[i].presionDiastolica >> 8);
    EEPROM.write(addr++, eventos[i].presionDiastolica & 0xFF);
    
    for (int j = 0; j < 20; j++) {
      EEPROM.write(addr++, eventos[i].fecha[j]);
    }
    for (int j = 0; j < 16; j++) {
      EEPROM.write(addr++, eventos[i].categoria[j]);
    }
    EEPROM.write(addr++, eventos[i].registrado ? 1 : 0);
  }
  EEPROM.commit();
}

void cargarEventosEEPROM() {
  int addr = EEPROM_ADDR_EVENTOS;
  contadorEventos = EEPROM.read(addr++);
  if (contadorEventos > MAX_EVENTOS) contadorEventos = 0;
  
  for (int i = 0; i < MAX_EVENTOS; i++) {
    eventos[i].presionSistolica = (EEPROM.read(addr++) << 8) | EEPROM.read(addr++);
    eventos[i].presionDiastolica = (EEPROM.read(addr++) << 8) | EEPROM.read(addr++);
    
    for (int j = 0; j < 20; j++) {
      eventos[i].fecha[j] = EEPROM.read(addr++);
    }
    for (int j = 0; j < 16; j++) {
      eventos[i].categoria[j] = EEPROM.read(addr++);
    }
    eventos[i].registrado = EEPROM.read(addr++) == 1;
  }
}

void reiniciarEventos() {
  contadorEventos = 0;
  enEventoClinico = false;
  estadoAnteriorNormal = true;
  maxPresionSistolicaEvento = 0;
  maxPresionDiastolicaEvento = 0;
  
  for (int i = 0; i < MAX_EVENTOS; i++) {
    eventos[i].presionSistolica = 0;
    eventos[i].presionDiastolica = 0;
    eventos[i].fecha[0] = '\0';
    eventos[i].categoria[0] = '\0';
    eventos[i].registrado = false;
  }
  guardarEventosEEPROM();
}

void registrarEvento() {
  if (contadorEventos >= MAX_EVENTOS) {
    return;
  }
  
  eventos[contadorEventos].presionSistolica = maxPresionSistolicaEvento;
  eventos[contadorEventos].presionDiastolica = maxPresionDiastolicaEvento;
  
  String fechaHora = obtenerFechaHora();
  fechaHora.toCharArray(eventos[contadorEventos].fecha, 20);
  
  String categoriaEvento = "";
  if (maxPresionSistolicaEvento <= 120 && maxPresionDiastolicaEvento <= 80) {
    categoriaEvento = "Normal";
  } 
  else if (maxPresionSistolicaEvento <= 139 || maxPresionDiastolicaEvento <= 89) {
    categoriaEvento = "Prehipertension";
  }
  else if (maxPresionSistolicaEvento <= 159 || maxPresionDiastolicaEvento <= 99) {
    categoriaEvento = "Hipertension";
  }
  else {
    categoriaEvento = "Critica";
  }
  
  categoriaEvento.toCharArray(eventos[contadorEventos].categoria, 16);
  eventos[contadorEventos].registrado = true;
  contadorEventos++;
  
  guardarEventosEEPROM();
}

void evaluarEventoClinico() {
  bool esNormal = (categoriaPresion == "Normal");
  
  if (!esNormal) {
    if (!enEventoClinico) {
      enEventoClinico = true;
      maxPresionSistolicaEvento = presionSistolica;
      maxPresionDiastolicaEvento = presionDiastolica;
    } else {
      if (presionSistolica > maxPresionSistolicaEvento) {
        maxPresionSistolicaEvento = presionSistolica;
      }
      if (presionDiastolica > maxPresionDiastolicaEvento) {
        maxPresionDiastolicaEvento = presionDiastolica;
      }
    }
  } else {
    if (enEventoClinico) {
      registrarEvento();
      enEventoClinico = false;
      maxPresionSistolicaEvento = 0;
      maxPresionDiastolicaEvento = 0;
    }
  }
  
  estadoAnteriorNormal = esNormal;
}

void actualizarServo() {
  if (!servoHabilitado) return;
  
  int angulo = 0;
  if (categoriaPresion == "Normal") {
    angulo = 0;
  } else if (categoriaPresion == "Prehipertension") {
    angulo = 60;
  } else if (categoriaPresion == "Hipertension") {
    angulo = 120;
  } else if (categoriaPresion == "Critica") {
    angulo = 180;
  }
  
  escribirAnguloServo(angulo);  // *** PWM MANUAL ***
}

void actualizarLEDRGB() {
  if (!ledRGBHabilitado) {
    ledRGB.setPixelColor(0, 0, 0, 0);
    ledRGB.show();
    return;
  }
  
  uint8_t r = 0, g = 0, b = 0;
  if (categoriaPresion == "Normal") {
    g = intensidadLED;
  } else if (categoriaPresion == "Prehipertension") {
    r = intensidadLED;
    g = intensidadLED / 2;
  } else if (categoriaPresion == "Hipertension") {
    r = intensidadLED;
    g = intensidadLED / 4;
  } else if (categoriaPresion == "Critica") {
    r = intensidadLED;
  }
  
  ledRGB.setPixelColor(0, r, g, b);
  ledRGB.show();
}

void limpiarIndicadores() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  ledRGB.setPixelColor(0, 0, 0, 0);
  ledRGB.show();
  escribirAnguloServo(0);  // *** PWM MANUAL ***
  
  ledRGBHabilitado = true;
  servoHabilitado = true;
  intensidadLED = 255;
  
  xSemaphoreGive(mutex);
}

void enviarEventoALabVIEW(int indiceEvento) {
  if (indiceEvento < 0 || indiceEvento >= MAX_EVENTOS) return;
  if (!eventos[indiceEvento].registrado) {
    Serial.println("E:SIN_REGISTRO");
    return;
  }
  
  Serial.print("E:");
  Serial.print(eventos[indiceEvento].fecha);
  Serial.print(",");
  Serial.print(eventos[indiceEvento].presionSistolica);
  Serial.print(",");
  Serial.print(eventos[indiceEvento].presionDiastolica);
  Serial.print(",");
  Serial.println(eventos[indiceEvento].categoria);
}

void setup() {
  Serial.begin(115200);
  esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
  
  // Configurar zona horaria UTC
  setenv("TZ", "UTC", 1);
  tzset();
  
  struct tm t;
  t.tm_year = 2025 - 1900;
  t.tm_mon  = 0;
  t.tm_mday = 1;
  t.tm_hour = 0;
  t.tm_min  = 0;
  t.tm_sec  = 0;
  time_t epochTime = mktime(&t);
  struct timeval now = { epochTime, 0 };
  settimeofday(&now, NULL);

  // *** Configurar servomotor con PWM MANUAL ***
  configurarPWMServo();
  escribirAnguloServo(0);
  
  // Configurar LED RGB
  ledRGB.begin();
  ledRGB.setBrightness(255);
  ledRGB.setPixelColor(0, 0, 0, 0);
  ledRGB.show();
  
  // Configuracion ADC
  analogReadResolution(12);
  pinMode(PIN_POTENCIOMETRO, INPUT);
  
  // Inicializar EEPROM
  EEPROM.begin(EEPROM_SIZE);
  cargarUsuariosEEPROM();
  cargarEventosEEPROM();

  Wire.begin(37, 38);
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("ERROR: OLED no inicia");
    for(;;);
  }
  
  for (int i = 0; i < NUM_USUARIOS; i++) {
    Serial.print(usuarios[i].nombre);
    Serial.print(" -> ");
    Serial.println(usuarios[i].clave);
  }
  
  pinMode(PIN_BOTON_SALIDA, INPUT_PULLUP);
  pinMode(PIN_SWITCH_VISIBLE, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_BOTON_SALIDA), botonISR, CHANGE);
  
  pinMode(PIN_BOTON_ENVIO, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_BOTON_ENVIO), botonEnvioISR, CHANGE);
  
  // Conexion WIFI
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  int intentos = 0;
  while (WiFi.status() != WL_CONNECTED && intentos < 20) {
    delay(500);
    intentos++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("IP asignada: ");
    Serial.println(WiFi.localIP());
    server.on("/", handleRoot);
    server.on("/cambiar", HTTP_POST, handleCambiar);
    server.on("/estado", handleEstado);
    server.begin();
  }
  
  // Conexion Bluetooth
  BLEDevice::init("J.E.F");
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  
  BLEService *pService = pServer->createService(SERVICE_UUID);
  pCharacteristicTX = pService->createCharacteristic(
                       CHARACTERISTIC_UUID_TX,
                       BLECharacteristic::PROPERTY_NOTIFY
                     );
  pCharacteristicTX->addDescriptor(new BLE2902());
  
  BLECharacteristic *pCharacteristicRX = pService->createCharacteristic(
                                          CHARACTERISTIC_UUID_RX,
                                          BLECharacteristic::PROPERTY_WRITE
                                        );
  pCharacteristicRX->setCallbacks(new MyCallbacks());
  pService->start();
  pServer->getAdvertising()->start();
  
  // Tareas
  mutex = xSemaphoreCreateMutex();
  xTaskCreate(taskTeclado, "Teclado", 8192, NULL, 2, &taskTecladoHandle);
  xTaskCreate(taskDisplay, "Display", 8192, NULL, 1, &taskDisplayHandle);
  xTaskCreate(taskControl, "Control", 8192, NULL, 1, &taskControlHandle);
  xTaskCreate(taskWiFi, "WiFi", 8192, NULL, 1, &taskWiFiHandle);
  xTaskCreate(taskPresion, "Presion", 8192, NULL, 1, &taskPresionHandle);
  xTaskCreate(taskFechaHora, "FechaHora", 8192, NULL, 1, &taskFechaHoraHandle);
  xTaskCreate(taskBLE, "BLE", 8192, NULL, 1, &taskBLEHandle);
  
  Serial.println("SISTEMA CONFIGURADO");
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}

void taskPresion(void *pvParameters) {
  while(1) {
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (estadoActual == ESTADO_MONITOREO_PRESION) {
      int valorADC = analogRead(PIN_POTENCIOMETRO);
      voltajePotenciometro = (valorADC * 2600L) / 4095;
      calcularPresion(voltajePotenciometro);
      evaluarEventoClinico();
      actualizarServo();
      actualizarLEDRGB();
    }
    xSemaphoreGive(mutex);
    vTaskDelay(pdMS_TO_TICKS(250));
  }
}

void taskFechaHora(void *pvParameters) {
  while(1) {
    if (Serial.available()) {
      String entrada = Serial.readStringUntil('\n');
      entrada.trim();

      if (entrada.startsWith("H")) {
        int hh, mm, ss;
        if (sscanf(entrada.c_str(), "H%2d:%2d:%2d", &hh, &mm, &ss) == 3) {
          actualizarHora(hh, mm, ss);
        }
      } 
      else if (entrada.startsWith("F")) {
        int dd, MM, yyyy;
        if (sscanf(entrada.c_str(), "F%2d/%2d/%4d", &dd, &MM, &yyyy) == 3) {
          actualizarFecha(dd, MM, yyyy);
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void taskBLE(void *pvParameters) {
  while(1) {
    if (!deviceConnected && oldDeviceConnected) {
      delay(500);
      pServer->startAdvertising();
      oldDeviceConnected = deviceConnected;
    }
    
    if (deviceConnected && !oldDeviceConnected) {
      oldDeviceConnected = deviceConnected;
    }
    
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void taskWiFi(void *pvParameters) {
  while(1) {
    server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

void taskTeclado(void *pvParameters) {
  char tecla;
  
  while(1) {
    tecla = keypad.getKey();
    if (tecla) {
      xSemaphoreTake(mutex, portMAX_DELAY);
      if (estadoActual == ESTADO_INGRESO) {
        procesarTecla(tecla);
      } 
      else if (estadoActual == ESTADO_MENU_PRINCIPAL) {
        procesarTeclaMenu(tecla);
      }
      else if (estadoActual == ESTADO_CAMBIO_CONTRASENA) {
        procesarTeclaCambioPassword(tecla);
      }
      else if (estadoActual == ESTADO_MONITOREO_PRESION) {
        procesarTeclaMenu(tecla);
      }
      else if (estadoActual == ESTADO_CONSULTA_EVENTOS) {
        procesarTeclaMenu(tecla);
      }
      else if (estadoActual == ESTADO_VER_EVENTO) {
        procesarTeclaMenu(tecla);
      }
      xSemaphoreGive(mutex);
    }
    
    mostrarVisible = (digitalRead(PIN_SWITCH_VISIBLE) == HIGH);
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void taskDisplay(void *pvParameters) {
  Estado estadoAnterior = ESTADO_INGRESO;
  bool mostrarMensajeAnterior = false;
  
  while(1) {
    xSemaphoreTake(mutex, portMAX_DELAY);
    Estado estadoLocal = estadoActual;
    bool mensajeLocal = mostrarMensaje;
    xSemaphoreGive(mutex);
    
    if (estadoLocal != estadoAnterior || mensajeLocal != mostrarMensajeAnterior) {
      estadoAnterior = estadoLocal;
      actualizarPantalla(estadoLocal);
    } else if (estadoLocal == ESTADO_INGRESO || estadoLocal == ESTADO_CAMBIO_CONTRASENA || estadoLocal == ESTADO_MONITOREO_PRESION || estadoLocal == ESTADO_VER_EVENTO) {
      actualizarPantalla(estadoLocal);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void taskControl(void *pvParameters) {
  const TickType_t TIEMPO_BIENVENIDA_USUARIO = pdMS_TO_TICKS(6000);
  const TickType_t TIEMPO_ERROR = pdMS_TO_TICKS(3000);
  const TickType_t TIEMPO_MENSAJE = pdMS_TO_TICKS(3000);
  tiempoEstado = xTaskGetTickCount();
  
  while(1) {
    TickType_t tiempoActual = xTaskGetTickCount();
    xSemaphoreTake(mutex, portMAX_DELAY);
    
    switch(estadoActual) { 
      case ESTADO_BIENVENIDA_USUARIO:
        if ((tiempoActual - tiempoEstado) >= TIEMPO_BIENVENIDA_USUARIO) {
          estadoActual = ESTADO_MENU_PRINCIPAL;
          tiempoEstado = tiempoActual;
        }
        break;
        
      case ESTADO_ERROR:
        if ((tiempoActual - tiempoEstado) >= TIEMPO_ERROR) {
          resetearIngreso();
          estadoActual = ESTADO_INGRESO;
          tiempoEstado = tiempoActual;
        }
        break;
        
      case ESTADO_CAMBIO_CONTRASENA:
        if (mostrarMensaje && (tiempoActual - tiempoMensaje) >= TIEMPO_MENSAJE) {
          mostrarMensaje = false;
          mensajeConfirmacion = "";
        }
        break;
        
      default:
        break;
    }
    
    xSemaphoreGive(mutex);
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void actualizarPantalla(Estado estado) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  
  switch(estado) {
    case ESTADO_INGRESO:
      display.setTextSize(2);
      display.setCursor(4, 0);
      display.println(F("BIENVENIDO"));
      
      display.setTextSize(2);
      display.setCursor(22, 16);
      for (int i = 0; i < 4; i++) {
        if (i < claveIngresada.length()) {
          display.print(claveIngresada[i]);
        } else {
          display.print('*');
        }
        display.print(' ');
      }
      break;
      
    case ESTADO_BIENVENIDA_USUARIO:
      display.setTextSize(2);
      display.setCursor(0, 10);
      display.println(nombreUsuarioActual);
      break;
      
    case ESTADO_ERROR:
      display.setTextSize(2);
      display.setCursor(34, 0);
      display.println(F("CLAVE"));
      display.setCursor(22, 16);
      display.println(F("ERRONEA"));
      break;
      
    case ESTADO_MENU_PRINCIPAL:
      display.setTextSize(1);
      display.setCursor(0, 0);
      display.println(F("A. Cambio contrasena"));
      display.setCursor(0, 8);
      display.println(F("B. Monitoreo presion"));
      display.setCursor(0, 16);
      display.println(F("C. Consulta eventos"));
      display.setCursor(0, 24);
      display.println(F("D. Salir sistema"));
      break;
      
    case ESTADO_CAMBIO_CONTRASENA:
      if (mostrarMensaje) {
        display.setTextSize(1);
        display.setCursor(7, 0);
        display.println(F("CONTRASENA CAMBIADA"));
      } else {
        display.setTextSize(1);
        display.setCursor(0, 8);
        display.print(F("Actual: "));
        if (indiceUsuarioActual >= 0) {
          if (mostrarVisible) {
            display.println(usuarios[indiceUsuarioActual].clave);
          } else {
            display.println(F("****"));
          }
        }
        
        display.setCursor(0, 24);
        display.print(F("Nueva:  "));
        if (nuevaClaveRecibida) {
          if (mostrarVisible) {
            display.println(nuevaClaveWiFi);
          } else {
            display.println(F("****"));
          }
        } else {
          display.println(F("----"));
        }
      }
      break;
      
    case ESTADO_MONITOREO_PRESION:
      {
        display.setTextSize(1);
        display.setCursor(0, 0);
        String fechaHora = obtenerFechaHora();
        display.println(fechaHora);
        
        display.setCursor(0, 8);
        display.print(F("P.S.: "));
        display.print(presionSistolica);
        display.println(F(" mmHg"));
        
        display.setCursor(0, 16);
        display.print(F("P.D.: "));
        display.print(presionDiastolica);
        display.println(F(" mmHg"));
        
        display.setCursor(0, 24);
        display.println(categoriaPresion);
      }
      break;

    case ESTADO_CONSULTA_EVENTOS:
      display.setTextSize(1);
      display.setCursor(0, 0);
      
      for (int i = 0; i < 3; i++) {
        display.setCursor(0, i * 8);
        display.print(i + 1);
        display.print(F(") Registro "));
        display.println(i + 1);
      }
      break;
      
    case ESTADO_VER_EVENTO:
      display.setTextSize(1);
      
      if (eventoSeleccionado >= 0 && eventoSeleccionado < MAX_EVENTOS) {
        if (eventos[eventoSeleccionado].registrado) {
          display.setCursor(0, 0);
          display.println(eventos[eventoSeleccionado].fecha);
          
          display.setCursor(0, 8);
          display.print(F("P.S.: "));
          display.print(eventos[eventoSeleccionado].presionSistolica);
          display.println(F(" mmHg"));
          
          display.setCursor(0, 16);
          display.print(F("P.D.: "));
          display.print(eventos[eventoSeleccionado].presionDiastolica);
          display.println(F(" mmHg"));
          
          display.setCursor(0, 24);
          display.println(eventos[eventoSeleccionado].categoria);
        } else {
          display.setCursor(28, 12);
          display.println(F("Sin registro"));
        }
      }
      break;

    case ESTADO_SALIENDO:
      display.setTextSize(1);
      display.setCursor(40, 0);
      display.println(F("SALIENDO"));
      display.setCursor(55, 8);
      display.println(F("DEL"));
      display.setCursor(43, 16);
      display.println(F("SISTEMA"));
      break;
  }
  
  display.display();
}

void procesarTecla(char tecla) {
  if (tecla == '*') {
    posicionActual++;
    if (posicionActual >= 4) {
      posicionActual = 0;
    }
    return;
  }

  if (tecla == '#') {
    if (claveIngresada.length() == 4) {
      validarContrasena();
    }
    return;
  }

  if (tecla >= '0' && tecla <= '9') {
    if (claveIngresada.length() < 4) {
      if (posicionActual < claveIngresada.length()) {
        claveIngresada[posicionActual] = tecla;
      } else {
        claveIngresada += tecla;
      }
    } else {
      claveIngresada[posicionActual] = tecla;
    }
  }
}

void procesarTeclaMenu(char tecla) {
  if (estadoActual == ESTADO_MENU_PRINCIPAL) {
    if (tecla == 'A') {
      estadoActual = ESTADO_CAMBIO_CONTRASENA;
      nuevaClaveRecibida = false;
      nuevaClaveWiFi = "";
    } else if (tecla == 'B') {
      estadoActual = ESTADO_MONITOREO_PRESION;
      reiniciarEventos();
    } else if (tecla == 'C') {
      estadoActual = ESTADO_CONSULTA_EVENTOS;
    } else if (tecla == 'D') {
      limpiarIndicadores();
      estadoActual = ESTADO_SALIENDO;
      tiempoEstado = xTaskGetTickCount();
    }
  } 
  else if (estadoActual == ESTADO_MONITOREO_PRESION) {
    if (tecla == '#') {
      //limpiarIndicadores();
      estadoActual = ESTADO_MENU_PRINCIPAL;
    }
  }
  else if (estadoActual == ESTADO_CONSULTA_EVENTOS) {
    if (tecla == '1') {
      eventoSeleccionado = 0;
      estadoActual = ESTADO_VER_EVENTO;
    } else if (tecla == '2') {
      eventoSeleccionado = 1;
      estadoActual = ESTADO_VER_EVENTO;
    } else if (tecla == '3') {
      eventoSeleccionado = 2;
      estadoActual = ESTADO_VER_EVENTO;
    } else if (tecla == '#') {
      estadoActual = ESTADO_MENU_PRINCIPAL;
    }
  }
  else if (estadoActual == ESTADO_VER_EVENTO) {
    if (enviarRegistro) {
      enviarEventoALabVIEW(eventoSeleccionado);
      enviarRegistro = false;
    }
    if (tecla == '#') {
      estadoActual = ESTADO_CONSULTA_EVENTOS;
      eventoSeleccionado = -1;
    }
  }
}

void procesarTeclaCambioPassword(char tecla) {
  if (tecla == 'A' && nuevaClaveRecibida && indiceUsuarioActual >= 0) {
    usuarios[indiceUsuarioActual].clave = nuevaClaveWiFi;
    guardarUsuariosEEPROM();
    mostrarMensaje = true;
    tiempoMensaje = xTaskGetTickCount();
    mensajeConfirmacion = "Contraseña cambiada exitosamente!";
    nuevaClaveRecibida = false;
    nuevaClaveWiFi = "";
    
  } else if (tecla == '#') {
    estadoActual = ESTADO_MENU_PRINCIPAL;
    nuevaClaveRecibida = false;
    nuevaClaveWiFi = "";
    mensajeConfirmacion = "";
  }
}

void validarContrasena() {
  bool claveCorrecta = false;
  for (int i = 0; i < NUM_USUARIOS; i++) {
    if (claveIngresada == usuarios[i].clave) {
      claveCorrecta = true;
      nombreUsuarioActual = usuarios[i].nombre;
      indiceUsuarioActual = i;
      break;
    }
  }
  
  TickType_t tiempoActual = xTaskGetTickCount();
  if (claveCorrecta) {
    estadoActual = ESTADO_BIENVENIDA_USUARIO;
    tiempoEstado = tiempoActual;
  } else {
    estadoActual = ESTADO_ERROR;
    tiempoEstado = tiempoActual;
  }
}

void resetearIngreso() {
  claveIngresada = "";
  posicionActual = 0;
}
