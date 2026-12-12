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
#include <ESP32Servo.h>

// Configuración OLED
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 32
#define OLED_RESET -1
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// WiFi configuración
const char* ssid = "TU_SSID";
const char* password = "TU_PASSWORD";
WebServer server(80); // Servidor en puerto 80 (HTTP estandar)

// EEPROM configuración
#define EEPROM_SIZE 256 // Tamaño memoria
#define EEPROM_ADDR_USER_BASE 0 // Dirección inicial donde guardamos

// Switch para mostrar/ocultar contraseñas
#define PIN_SWITCH_VISIBLE 4 
bool mostrarVisible = false;

// Pin del potenciómetro para presión arterial
#define PIN_POTENCIOMETRO 19
// Variables de presión arterial
int voltajePotenciometro = 0;
int presionSistolica = 0;
int presionDiastolica = 0;
String categoriaPresion = "";
// Pin servomotor y LED RGB
#define PIN_SERVO 18
Servo servoPresion;
#define PIN_LED_RGB 48
Adafruit_NeoPixel ledRGB = Adafruit_NeoPixel(1, PIN_LED_RGB, NEO_GRB + NEO_KHZ800);

// Control BLE de servo y LED
bool servoHabilitado = true;
bool ledRGBHabilitado = true;
int intensidadLED = 255;  // 0-255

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
  char fecha[20];  // "DD/MM/YYYY HH:MM"
  char categoria[16]; // Categoria
  bool registrado;
};

#define MAX_EVENTOS 3
#define EEPROM_ADDR_EVENTOS 100  // Dirección después de usuarios
EventoClinico eventos[MAX_EVENTOS];
int contadorEventos = 0;
int eventoSeleccionado = -1;  // Evento que se está visualizando
bool estadoAnteriorNormal = true;  // Para detectar transiciones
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
String nuevaClaveWiFi = ""; // Contraseña recibida desde la web
bool nuevaClaveRecibida = false;
String mensajeConfirmacion = "";
TickType_t tiempoMensaje = 0;
bool mostrarMensaje = false;
int indiceUsuarioActual = -1; // Indice del usuario al iniciar sesión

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

// Pagina Web HTML en memoria flash (PROGMEM)
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset='UTF-8'>
  <meta name='viewport' content='width=device-width,initial-scale=1'>
  <style>
    body{font-family:Arial;max-width:500px;margin:20px auto;padding:20px;background:#f5f5f5}
    h2{text-align:center;color:#333}
    .info{background:#e3f2fd;padding:12px;margin:10px 0;border-left:4px solid #2196F3}
    input{width:100%;padding:12px;margin:10px 0;border:2px solid #ddd;border-radius:5px;font-size:16px;box-sizing:border-box}
    button{width:100%;padding:14px;background:#4CAF50;color:white;border:none;border-radius:5px;font-size:16px;cursor:pointer}
    button:hover{background:#45a049}
    .success{color:green;margin:10px 0;text-align:center}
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
  <h2>Cambio de Contraseña</h2>
  %USUARIO_INFO%
  <form action='/cambiar' method='POST'>
    <input type='text' name='nueva' placeholder='Nueva contraseña (4 dígitos)' pattern='[0-9]{4}' maxlength='4' required>
    <button type='submit'>Cambiar Contraseña</button>
  </form>
  %MENSAJE%
</body>
</html>
)rawliteral";

// Función para servir la página principal
void handleRoot() {
  String html = INDEX_HTML;
  String usuarioHTML = "";
  if (indiceUsuarioActual >= 0) {
    usuarioHTML += "<div class='info'><strong>Usuario:</strong> " + usuarios[indiceUsuarioActual].nombre + "</div>";
    usuarioHTML += "<div class='info'><strong>Contraseña actual:</strong> " + usuarios[indiceUsuarioActual].clave + "</div>";
  }
  html.replace("%USUARIO_INFO%", usuarioHTML);
  String mensajeHTML = "";
  if (mensajeConfirmacion != "") {
    mensajeHTML = "<div class='success'>" + mensajeConfirmacion + "</div>";
  }
  html.replace("%MENSAJE%", mensajeHTML);
  server.send(200, "text/html", html);  // Quitar el _P
}

void handleCambiar() {
  if (server.hasArg("nueva")) { //id si llego nueva
    String nueva = server.arg("nueva"); // obtiene la contraseña nueva
    
    if (nueva.length() == 4 && esNumerico(nueva)) { //4 digitos y funcion de que sea numero
      xSemaphoreTake(mutex, portMAX_DELAY);
      nuevaClaveWiFi = nueva; // Guardamos temporalmente
      nuevaClaveRecibida = true;
      xSemaphoreGive(mutex);
      
      mensajeConfirmacion = "Contraseña recibida. Presione 'A' en el teclado para confirmar.";
    } else {
      mensajeConfirmacion = "Error: La contraseña debe tener 4 dígitos.";
    }
  }
  // Redirigir a la página principal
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
    if (!isDigit(str[i])) return false; //si no es un digito
  }
  return true;
}

// EEPROM guardar
void guardarUsuariosEEPROM() {
  int addr = EEPROM_ADDR_USER_BASE; //Direccion inicial
  for (int i = 0; i < NUM_USUARIOS; i++) { // Para los usuarios
    // Guardar clave (4 + \n)
    for (int j = 0; j < 4; j++) {
      EEPROM.write(addr++, usuarios[i].clave[j]);
    }
    EEPROM.write(addr++, '\0');
  }
  EEPROM.commit(); // Confirma
}

// EEPROM cargar
void cargarUsuariosEEPROM() {
  int addr = EEPROM_ADDR_USER_BASE;
  for (int i = 0; i < NUM_USUARIOS; i++) {
    char claveTemp[5]; // buffer de 5, 4 digitos y el de termiancion
    for (int j = 0; j < 4; j++) {
      claveTemp[j] = EEPROM.read(addr++);
    }
    claveTemp[4] = '\0';
    addr++; // Saltar null terminacion
    
    // Solo cargar si tiene datos válidos
    if (claveTemp[0] >= '0' && claveTemp[0] <= '9') { //Validar
      usuarios[i].clave = String(claveTemp); // Cargar contraseña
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
        //ledcWrite(SERVO_CHANNEL, 200);  // Volver a 0°
        servoPresion.write(0);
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
      uint32_t duracion = (tiempoFinEnvio - tiempoInicioEnvio) / 1000UL; // duración en ms
      // Si estuvo presionado al menos 200 ms
      if (duracion >= 200) {
          enviarRegistro = true;   // ¡Evento válido!
      }
    }
}

// Calcular presión
void calcularPresion(int voltajeMV) {
  // Mapear voltaje (0-2600mV) a presión sistólica (80-200 mmHg)
  presionSistolica = map(voltajeMV, 0, 2600, 80, 200);
  // Mapear voltaje (0-2600mV) a presión diastólica (60-120 mmHg)
  presionDiastolica = map(voltajeMV, 0, 2600, 60, 120);
  // Asegurar que PS > PD
  if (presionDiastolica >= presionSistolica) {
    presionDiastolica = presionSistolica - 20;
    if (presionDiastolica < 60) presionDiastolica = 60;
  }
  // Determinar categoría según voltaje en mV
  if (voltajeMV <= 1020) {
    // Normal: PS ≤ 120 y PD ≤ 80
    categoriaPresion = "Normal";
    presionSistolica = min(presionSistolica, 120);
    presionDiastolica = min(presionDiastolica, 80);
  } 
  else if (voltajeMV > 1020 && voltajeMV <= 1500) {
    // Prehipertensión: PS 121-139 o PD 81-89
    categoriaPresion = "Prehipertension";
    presionSistolica = map(voltajeMV, 1020, 1500, 121, 139);
    presionDiastolica = map(voltajeMV, 1020, 1500, 81, 89);
  }
  else if (voltajeMV > 1500 && voltajeMV <= 1900) {
    // Hipertensión: PS 140-159 o PD 90-99
    categoriaPresion = "Hipertension";
    presionSistolica = map(voltajeMV, 1500, 1900, 140, 159);
    presionDiastolica = map(voltajeMV, 1500, 1900, 90, 99);
  }
  else {
    // Crítica: PS ≥ 160 o PD ≥ 100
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
  // Guardar contador de eventos
  EEPROM.write(addr++, contadorEventos);
  // Guardar cada evento
  for (int i = 0; i < MAX_EVENTOS; i++) {
    EEPROM.write(addr++, eventos[i].presionSistolica >> 8);    // Byte alto
    EEPROM.write(addr++, eventos[i].presionSistolica & 0xFF);  // Byte bajo
    EEPROM.write(addr++, eventos[i].presionDiastolica >> 8);
    EEPROM.write(addr++, eventos[i].presionDiastolica & 0xFF);
    // Guardar fecha (20 caracteres)
    for (int j = 0; j < 20; j++) {
      EEPROM.write(addr++, eventos[i].fecha[j]);
    }
    // Guardar categoría (16 caracteres)
    for (int j = 0; j < 16; j++) {
      EEPROM.write(addr++, eventos[i].categoria[j]);
    }
    EEPROM.write(addr++, eventos[i].registrado ? 1 : 0);
  }
  EEPROM.commit();
}

void cargarEventosEEPROM() {
  int addr = EEPROM_ADDR_EVENTOS;
  // Cargar contador
  contadorEventos = EEPROM.read(addr++);
  if (contadorEventos > MAX_EVENTOS) contadorEventos = 0;
  // Cargar cada evento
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
  // Guardar presiones máximas
  eventos[contadorEventos].presionSistolica = maxPresionSistolicaEvento;
  eventos[contadorEventos].presionDiastolica = maxPresionDiastolicaEvento;
  // Obtener fecha y hora actual
  String fechaHora = obtenerFechaHora();
  fechaHora.toCharArray(eventos[contadorEventos].fecha, 20);
  // Categoría segun en los valores máximos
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
    // Evento clínico
    if (!enEventoClinico) {
      // Inicio de un nuevo evento
      enEventoClinico = true;
      maxPresionSistolicaEvento = presionSistolica;
      maxPresionDiastolicaEvento = presionDiastolica;
    } else {
      // Maximos
      if (presionSistolica > maxPresionSistolicaEvento) {
        maxPresionSistolicaEvento = presionSistolica;
      }
      if (presionDiastolica > maxPresionDiastolicaEvento) {
        maxPresionDiastolicaEvento = presionDiastolica;
      }
    }
  } else {
    // Estado normal
    if (enEventoClinico) {
      // Fin del evento clínico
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
  
  servoPresion.write(angulo);
}

void actualizarLEDRGB() {
  if (!ledRGBHabilitado) {
    ledRGB.setPixelColor(0, 0, 0, 0);
    ledRGB.show();
    return;
  }
  uint8_t r = 0, g = 0, b = 0;
  if (categoriaPresion == "Normal") {
    g = intensidadLED;  // Verde
  } else if (categoriaPresion == "Prehipertension") {
    r = intensidadLED;
    g = intensidadLED / 2;  // Amarillo
  } else if (categoriaPresion == "Hipertension") {
    r = intensidadLED;
    g = intensidadLED / 4;  // Naranja
  } else if (categoriaPresion == "Critica") {
    r = intensidadLED;  // Rojo
  }
  ledRGB.setPixelColor(0, r, g, b);
  ledRGB.show();
}

void limpiarIndicadores() {
  xSemaphoreTake(mutex, portMAX_DELAY);
  // Apagar LED RGB
  ledRGB.setPixelColor(0, 0, 0, 0);
  ledRGB.show();
  // Resetear servo a 0°
  servoPresion.write(0);
  
  // Resetear banderas BLE (para próxima entrada)
  ledRGBHabilitado = true;
  servoHabilitado = true;
  intensidadLED = 255;  // Resetear intensidad también
  
  xSemaphoreGive(mutex);
}



void setup() {
  Serial.begin(115200);
  esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
  // Configurar zona horaria UTC
  setenv("TZ", "UTC", 1);
  tzset();
  // Fecha y hora inicial: 01/01/2025 00:00:00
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

  // Configurar servomotor
  servoPresion.attach(PIN_SERVO, 500, 2500);
  servoPresion.write(0);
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

  Wire.begin(37, 38); // Pines OLED SDA/SDK
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("ERROR: OLED no inicia");
    for(;;);
  }
  //Contraseñas cambiadas
  for (int i = 0; i < NUM_USUARIOS; i++) {
    Serial.print(usuarios[i].nombre);
    Serial.print(" -> ");
    Serial.println(usuarios[i].clave);
  }
  // Configuracion boton y switch
  pinMode(PIN_BOTON_SALIDA, INPUT_PULLUP);
  pinMode(PIN_SWITCH_VISIBLE, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_BOTON_SALIDA), botonISR, CHANGE);
  // Configuración del PIN_BOTON_SALIDA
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
    Serial.println(WiFi.localIP()); //IP
    server.on("/", handleRoot); // Servidor WEB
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
  vTaskDelay(pdMS_TO_TICKS(1000)); // cada tick 1ms
}

// Nueva tarea para monitoreo de presión
void taskPresion(void *pvParameters) {
  while(1) {
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (estadoActual == ESTADO_MONITOREO_PRESION) {
      // Leer potenciómetro (0-4095)
      int valorADC = analogRead(PIN_POTENCIOMETRO);
      // Convertir a voltaje (0-2.6V)
      // ADC de 12 bits: 0-4095 -> 0-3.3V
      // Escalamos a 2.6V máximo
      voltajePotenciometro = (valorADC * 2600L) / 4095;
      // Calcular presiones y categoría
      calcularPresion(voltajePotenciometro);
      // Evaluar si hay evento clínico
      evaluarEventoClinico();
      // Actualizar servo y LED
      actualizarServo();
      actualizarLEDRGB();
    }
    xSemaphoreGive(mutex);
    vTaskDelay(pdMS_TO_TICKS(500)); // Actualizar cada 500ms
  }
}

void taskFechaHora(void *pvParameters) {
  while(1) {
    // Procesar comandos desde LabVIEW (Serial)
    if (Serial.available()) {
      String entrada = Serial.readStringUntil('\n');
      entrada.trim();

      if (entrada.startsWith("H")) {           // Hora: HH:MM:SS
        int hh, mm, ss;
        if (sscanf(entrada.c_str(), "H%2d:%2d:%2d", &hh, &mm, &ss) == 3) {
          actualizarHora(hh, mm, ss);
        }
      } 
      else if (entrada.startsWith("F")) {      // Fecha: FDD/MM/YYYY
        int dd, MM, yyyy;
        if (sscanf(entrada.c_str(), "F%2d/%2d/%4d", &dd, &MM, &yyyy) == 3) {
          actualizarFecha(dd, MM, yyyy);
        }
      }
    }
    
    vTaskDelay(pdMS_TO_TICKS(10)); // Revisar cada 10ms
  }
}

void taskBLE(void *pvParameters) {
  while(1) {
    // Manejar desconexiones
    if (!deviceConnected && oldDeviceConnected) {
      delay(500);
      pServer->startAdvertising();
      oldDeviceConnected = deviceConnected;
    }
    // Manejar nuevas conexiones
    if (deviceConnected && !oldDeviceConnected) {
      oldDeviceConnected = deviceConnected;
    }
    
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void taskWiFi(void *pvParameters) {
  while(1) {
    server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(1));// 1ms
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
    
    // Estado del switch
    mostrarVisible = (digitalRead(PIN_SWITCH_VISIBLE) == HIGH);
    
    vTaskDelay(pdMS_TO_TICKS(50)); // cada tick 20ms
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
    vTaskDelay(pdMS_TO_TICKS(100)); //cada tick 10ms
  }
}

void taskControl(void *pvParameters) {
  const TickType_t TIEMPO_BIENVENIDA_USUARIO = pdMS_TO_TICKS(6000);
  const TickType_t TIEMPO_ERROR = pdMS_TO_TICKS(3000);
  const TickType_t TIEMPO_MENSAJE = pdMS_TO_TICKS(3000);
  const TickType_t TIEMPO_SALIENDO = pdMS_TO_TICKS(4000);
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
        // Línea 1: Fecha y hora
        display.setTextSize(1);
        display.setCursor(0, 0);
        String fechaHora = obtenerFechaHora();
        display.println(fechaHora);
        
        // Línea 2: Presión sistólica
        display.setCursor(0, 8);
        display.print(F("P.S.: "));
        display.print(presionSistolica);
        display.println(F(" mmHg"));
        
        // Línea 3: Presión diastólica
        display.setCursor(0, 16);
        display.print(F("P.D.: "));
        display.print(presionDiastolica);
        display.println(F(" mmHg"));
        
        // Línea 4: Categoría
        display.setCursor(0, 24);
        display.println(categoriaPresion);
      }
      break;

    case ESTADO_CONSULTA_EVENTOS:
      display.setTextSize(1);
      display.setCursor(0, 0);
      
      // Mostrar las 3 opciones de registro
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
          // Línea 1: Fecha y hora
          display.setCursor(0, 0);
          display.println(eventos[eventoSeleccionado].fecha);
          
          // Línea 2: Presión sistólica
          display.setCursor(0, 8);
          display.print(F("P.S.: "));
          display.print(eventos[eventoSeleccionado].presionSistolica);
          display.println(F(" mmHg"));
          
          // Línea 3: Presión diastólica
          display.setCursor(0, 16);
          display.print(F("P.D.: "));
          display.print(eventos[eventoSeleccionado].presionDiastolica);
          display.println(F(" mmHg"));
          
          // Línea 4: Categoría
          display.setCursor(0, 24);
          display.println(eventos[eventoSeleccionado].categoria);
        } else {
          // Sin registro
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
      limpiarIndicadores();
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
      enviarRegistro = false;  // Resetear bandera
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
    guardarUsuariosEEPROM(); // Guardar permanente en EEPROM
    mostrarMensaje = true;
    tiempoMensaje = xTaskGetTickCount();
    mensajeConfirmacion = "Contraseña cambiada exitosamente!";
    // Limpiar para nuevo cambio
    nuevaClaveRecibida = false;
    nuevaClaveWiFi = "";
    
  } else if (tecla == '#') {
    // Volver al menú principal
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