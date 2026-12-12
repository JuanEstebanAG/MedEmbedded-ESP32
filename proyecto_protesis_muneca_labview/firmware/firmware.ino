/*
 * Proyecto de Biomecánica - Sistema de Prótesis de Muñeca
 * ESP32-S3 + LabVIEW
 * Integra: Servo, ADC (dinamómetro), Estados, RTC, OLED
 */

#include <Arduino.h>
#include <ESP32Servo.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <time.h>
#include <EEPROM.h>

// ===================== CONFIGURACIÓN DE PINES =====================
// Servo
#define SERVO_PIN 13

// ADC - Dinamómetro simulado
#define PIN_DINAMOMETRO 4

// LED RGB (asumiendo ánodo común o pins separados)
#define LED_R 15
#define LED_G 16
#define LED_B 17

// Buzzer
#define BUZZER_PIN 18

// Botón para Input Capture (prueba de esfuerzo)
#define BOTON_PIN 19

// LED indicador de envío de datos
#define LED_ENVIO 21

// OLED
#define OLED_WIDTH 128
#define OLED_HEIGHT 64
#define OLED_RESET -1

// ===================== OBJETOS GLOBALES =====================
Servo servoMotor;
Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, OLED_RESET);

// ===================== VARIABLES GLOBALES =====================
// Estado del sistema
enum EstadoSistema {
  DESCONECTADO,
  CONECTADO,
  PRUEBA_MOVILIDAD,
  PRUEBA_ESFUERZO,
  VISUALIZAR_REGISTROS,
  SALIENDO
};

volatile EstadoSistema estadoActual = DESCONECTADO;

// Parámetros de prueba de movilidad (modificables por Bluetooth/Serial)
int anguloMaximo = 90;
int tiempoExtension = 5000; // ms

// Variables de fuerza
const int FUERZA_MAX = 500; // Newtons (ajustar según calibración)
const int UMBRAL_ALTO = FUERZA_MAX * 0.25; // 25%
const int UMBRAL_BAJO = FUERZA_MAX * 0.05; // 5%
int fuerzaActual = 0;

// Variables de tiempo para parpadeos
unsigned long ultimoParpadeoRGB = 0;
unsigned long ultimoBuzzer = 0;
bool estadoLED_RGB = false;
bool estadoBuzzer = false;

// Variables RTC
unsigned long ultimoActualizacionRTC = 0;

// Variables Input Capture
volatile unsigned long tiempoPresionInicio = 0;
volatile unsigned long tiempoPresionTotal = 0;
volatile bool botonPresionado = false;
volatile int contadorCiclos = 0;

// Buffer de comunicación
char buffer[128];

// EEPROM
#define EEPROM_SIZE 512
#define MAX_REGISTROS 10
struct Registro {
  char fecha[11];      // DD/MM/YYYY
  char hora[9];        // HH:MM:SS
  int fuerzaMaxima;
  int numerosCiclos;
  unsigned long duracion; // ms
};

int indiceRegistroActual = 0;

// ===================== PROTOTIPOS DE FUNCIONES =====================
void configurarPines();
void configurarOLED();
void configurarRTC();
void inicializarEEPROM();
void procesarComandoSerial();
void ejecutarPruebaMovilidad();
void ejecutarPruebaEsfuerzo();
void visualizarRegistros();
void guardarRegistro(int fuerza, int ciclos, unsigned long duracion);
void mostrarEnOLED(String linea1, String linea2 = "", String linea3 = "", String linea4 = "");
void actualizarLED_RGB(int fuerza);
void actualizarBuzzer(int fuerza);
void obtenerFechaHora(char* fecha, char* hora);
void IRAM_ATTR ISR_boton();

// ===================== SETUP =====================
void setup() {
  Serial.begin(115200);
  delay(100);
  
  configurarPines();
  configurarOLED();
  configurarRTC();
  inicializarEEPROM();
  
  // Configurar servo
  servoMotor.attach(SERVO_PIN);
  servoMotor.write(0); // Posición inicial
  
  // Configurar ADC
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_DINAMOMETRO, ADC_11db);
  
  // Configurar interrupción del botón
  attachInterrupt(digitalPinToInterrupt(BOTON_PIN), ISR_boton, CHANGE);
  
  mostrarEnOLED("Sistema Listo", "Esperando", "conexion...");
  Serial.println("Sistema de Protesis - Listo");
  Serial.println("Comandos: CONECTAR, MOVILIDAD, ESFUERZO, REGISTROS, SALIR");
}

// ===================== LOOP PRINCIPAL =====================
void loop() {
  // Procesar comandos seriales
  if (Serial.available() > 0) {
    procesarComandoSerial();
  }
  
  // Actualizar RTC en OLED cada segundo
  if (millis() - ultimoActualizacionRTC >= 1000) {
    ultimoActualizacionRTC = millis();
    
    if (estadoActual == CONECTADO) {
      char fecha[12], hora[10];
      obtenerFechaHora(fecha, hora);
      mostrarEnOLED("CONECTADO", fecha, hora, "Menu principal");
    }
  }
  
  // Si estamos en prueba de esfuerzo, actualizar continuamente
  if (estadoActual == PRUEBA_ESFUERZO) {
    ejecutarPruebaEsfuerzo();
  }
  
  delay(10);
}

// ===================== CONFIGURACIONES =====================
void configurarPines() {
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(BOTON_PIN, INPUT_PULLUP);
  pinMode(LED_ENVIO, OUTPUT);
  
  digitalWrite(LED_R, LOW);
  digitalWrite(LED_G, LOW);
  digitalWrite(LED_B, LOW);
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(LED_ENVIO, LOW);
}

void configurarOLED() {
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("Error: OLED no detectada");
    while (true);
  }
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.display();
}

void configurarRTC() {
  setenv("TZ", "UTC-5", 1); // Colombia UTC-5
  tzset();
  
  // Fecha y hora inicial por defecto: 01/01/2025 00:00:00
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
}

void inicializarEEPROM() {
  EEPROM.begin(EEPROM_SIZE);
  // Leer índice de registro actual (primer byte)
  indiceRegistroActual = EEPROM.read(0);
  if (indiceRegistroActual > MAX_REGISTROS) {
    indiceRegistroActual = 0;
    EEPROM.write(0, 0);
    EEPROM.commit();
  }
}

// ===================== PROCESAMIENTO DE COMANDOS =====================
void procesarComandoSerial() {
  String comando = Serial.readStringUntil('\n');
  comando.trim();
  
  // ===== COMANDO DE CONEXIÓN =====
  if (comando == "CONECTAR") {
    estadoActual = CONECTADO;
    mostrarEnOLED("CONECTADO", "Sistema activo");
    Serial.println("OK:CONECTADO");
    return;
  }
  
  // ===== ACTUALIZAR FECHA =====
  if (comando.startsWith("F")) {
    // Formato: FDD/MM/YYYY
    int dd, mm, yyyy;
    if (sscanf(comando.c_str(), "F%2d/%2d/%4d", &dd, &mm, &yyyy) == 3) {
      struct tm timeinfo;
      time_t now = time(NULL);
      localtime_r(&now, &timeinfo);
      
      timeinfo.tm_mday = dd;
      timeinfo.tm_mon  = mm - 1;
      timeinfo.tm_year = yyyy - 1900;
      
      time_t newTime = mktime(&timeinfo);
      struct timeval tv = { newTime, 0 };
      settimeofday(&tv, NULL);
      
      Serial.println("OK:Fecha actualizada");
      return;
    }
  }
  
  // ===== ACTUALIZAR HORA =====
  if (comando.startsWith("H")) {
    // Formato: HHH:MM:SS
    int hh, mm, ss;
    if (sscanf(comando.c_str(), "H%2d:%2d:%2d", &hh, &mm, &ss) == 3) {
      struct tm timeinfo;
      time_t now = time(NULL);
      localtime_r(&now, &timeinfo);
      
      timeinfo.tm_hour = hh;
      timeinfo.tm_min  = mm;
      timeinfo.tm_sec  = ss;
      
      time_t newTime = mktime(&timeinfo);
      struct timeval tv = { newTime, 0 };
      settimeofday(&tv, NULL);
      
      Serial.println("OK:Hora actualizada");
      return;
    }
  }
  
  // Solo procesar otros comandos si está conectado
  if (estadoActual == DESCONECTADO) {
    Serial.println("ERROR:No conectado");
    return;
  }
  
  // ===== PRUEBA DE MOVILIDAD =====
  if (comando == "MOVILIDAD") {
    estadoActual = PRUEBA_MOVILIDAD;
    ejecutarPruebaMovilidad();
    estadoActual = CONECTADO;
    return;
  }
  
  // ===== CONFIGURAR PARÁMETROS DE MOVILIDAD =====
  if (comando.startsWith("PARAM:")) {
    // Formato: PARAM:ANGULO,TIEMPO
    // Ejemplo: PARAM:90,5000
    int angulo, tiempo;
    if (sscanf(comando.c_str(), "PARAM:%d,%d", &angulo, &tiempo) == 2) {
      if (angulo >= 0 && angulo <= 180 && tiempo > 0) {
        anguloMaximo = angulo;
        tiempoExtension = tiempo;
        Serial.println("OK:Parametros actualizados");
        mostrarEnOLED("Config OK", "Angulo: " + String(angulo), "Tiempo: " + String(tiempo) + "ms");
        delay(2000);
      } else {
        Serial.println("ERROR:Valores fuera de rango");
      }
    }
    return;
  }
  
  // ===== PRUEBA DE ESFUERZO =====
  if (comando == "ESFUERZO") {
    estadoActual = PRUEBA_ESFUERZO;
    mostrarEnOLED("PRUEBA", "ESFUERZO", "Iniciando...");
    delay(1000);
    contadorCiclos = 0;
    tiempoPresionTotal = 0;
    Serial.println("OK:ESFUERZO_INICIADO");
    return;
  }
  
  // ===== DETENER PRUEBA DE ESFUERZO =====
  if (comando == "STOP_ESFUERZO") {
    if (estadoActual == PRUEBA_ESFUERZO) {
      // Guardar registro
      guardarRegistro(fuerzaActual, contadorCiclos, tiempoPresionTotal);
      Serial.println("OK:ESFUERZO_DETENIDO");
      estadoActual = CONECTADO;
      
      // Apagar LEDs y buzzer
      digitalWrite(LED_R, LOW);
      digitalWrite(LED_G, LOW);
      digitalWrite(BUZZER_PIN, LOW);
      servoMotor.write(0);
    }
    return;
  }
  
  // ===== VISUALIZAR REGISTROS =====
  if (comando == "REGISTROS") {
    visualizarRegistros();
    return;
  }
  
  // ===== ENVIAR REGISTROS A LABVIEW =====
  if (comando == "ENVIAR_REGISTROS") {
    // Encender LED indicador
    digitalWrite(LED_ENVIO, HIGH);
    
    int numRegistros = min(indiceRegistroActual, MAX_REGISTROS);
    Serial.print("NUM_REGISTROS:");
    Serial.println(numRegistros);
    
    for (int i = 0; i < numRegistros; i++) {
      Registro reg;
      int addr = 1 + (i * sizeof(Registro));
      EEPROM.get(addr, reg);
      
      // Formato: REG:fecha,hora,fuerza,ciclos,duracion
      snprintf(buffer, sizeof(buffer), "REG:%s,%s,%d,%d,%lu",
               reg.fecha, reg.hora, reg.fuerzaMaxima, reg.numerosCiclos, reg.duracion);
      Serial.println(buffer);
      delay(50); // Dar tiempo a LabVIEW para procesar
    }
    
    Serial.println("FIN_REGISTROS");
    delay(3000);
    digitalWrite(LED_ENVIO, LOW);
    return;
  }
  
  // ===== SALIR =====
  if (comando == "SALIR") {
    estadoActual = SALIENDO;
    mostrarEnOLED("SALIENDO", "Hasta pronto", "Usuario");
    Serial.println("OK:SALIENDO");
    delay(5000);
    estadoActual = DESCONECTADO;
    mostrarEnOLED("Desconectado", "Sistema en", "espera");
    return;
  }
  
  // ===== CONTROL DIRECTO DEL SERVO (para pruebas) =====
  if (comando.startsWith("SERVO:")) {
    int angulo = comando.substring(6).toInt();
    if (angulo >= 0 && angulo <= 180) {
      servoMotor.write(angulo);
      Serial.print("OK:SERVO:");
      Serial.println(angulo);
    }
    return;
  }
  
  // Comando no reconocido
  Serial.print("ERROR:Comando no reconocido: ");
  Serial.println(comando);
}

// ===================== PRUEBA DE MOVILIDAD =====================
void ejecutarPruebaMovilidad() {
  mostrarEnOLED("MOVILIDAD", "Iniciando...", "Ang: " + String(anguloMaximo), "T: " + String(tiempoExtension/1000) + "s");
  Serial.println("OK:MOVILIDAD_INICIANDO");
  
  delay(1000);
  
  // Mover suavemente de 0 a anguloMaximo
  int pasos = 50; // Número de pasos para movimiento suave
  int delayPaso = tiempoExtension / pasos;
  
  for (int i = 0; i <= pasos; i++) {
    int anguloActual = map(i, 0, pasos, 0, anguloMaximo);
    servoMotor.write(anguloActual);
    
    // Actualizar OLED
    mostrarEnOLED("MOVILIDAD", "Moviendo...", "Angulo: " + String(anguloActual) + "°");
    
    // Enviar progreso a LabVIEW
    Serial.print("ANGULO:");
    Serial.println(anguloActual);
    
    delay(delayPaso);
  }
  
  // Mantener posición máxima
  mostrarEnOLED("MOVILIDAD", "Completado", "Pos: " + String(anguloMaximo) + "°", "Manteniendo...");
  Serial.println("OK:MOVILIDAD_COMPLETA");
  
  delay(2000);
  
  // Regresar a 0
  servoMotor.write(0);
  mostrarEnOLED("MOVILIDAD", "Finalizada", "Posicion inicial");
  delay(1000);
}

// ===================== PRUEBA DE ESFUERZO =====================
void ejecutarPruebaEsfuerzo() {
  // Leer ADC del dinamómetro
  int adcValor = analogRead(PIN_DINAMOMETRO);
  
  // Convertir a fuerza (0-500 N)
  fuerzaActual = map(adcValor, 0, 4095, 0, FUERZA_MAX);
  
  // Enviar a LabVIEW
  snprintf(buffer, sizeof(buffer), "FUERZA:%d", fuerzaActual);
  Serial.println(buffer);
  
  // Actualizar LED RGB según umbral
  actualizarLED_RGB(fuerzaActual);
  
  // Actualizar buzzer si está por debajo del 5%
  actualizarBuzzer(fuerzaActual);
  
  // Mostrar en OLED
  char fecha[12], hora[10];
  obtenerFechaHora(fecha, hora);
  
  mostrarEnOLED("ESFUERZO", 
                "Fuerza: " + String(fuerzaActual) + "N",
                "Ciclos: " + String(contadorCiclos),
                "T: " + String(tiempoPresionTotal/1000) + "s");
  
  // Control del servo según botón (Input Capture)
  if (botonPresionado) {
    // Oscilar entre 0 y 45 grados
    // Velocidad dependiente de la fuerza
    int velocidad = map(fuerzaActual, 0, FUERZA_MAX, 50, 5); // Más fuerza = más rápido
    
    static int anguloObjetivo = 45;
    static int anguloActualServo = 0;
    static unsigned long ultimoMovimiento = 0;
    
    if (millis() - ultimoMovimiento >= velocidad) {
      ultimoMovimiento = millis();
      
      if (anguloActualServo < anguloObjetivo) {
        anguloActualServo++;
      } else if (anguloActualServo > anguloObjetivo) {
        anguloActualServo--;
      } else {
        // Cambiar objetivo
        if (anguloObjetivo == 45) {
          anguloObjetivo = 0;
          contadorCiclos++; // Contar cada vez que llega a 45 y regresa a 0
        } else {
          anguloObjetivo = 45;
        }
      }
      
      servoMotor.write(anguloActualServo);
    }
  } else {
    servoMotor.write(0);
  }
}

// ===================== LED RGB =====================
void actualizarLED_RGB(int fuerza) {
  if (fuerza > UMBRAL_ALTO) {
    // Parpadeo rojo a 3 Hz (333 ms periodo = 166 ms por ciclo)
    if (millis() - ultimoParpadeoRGB >= 166) {
      ultimoParpadeoRGB = millis();
      estadoLED_RGB = !estadoLED_RGB;
      
      if (estadoLED_RGB) {
        digitalWrite(LED_R, HIGH);
        digitalWrite(LED_G, LOW);
      } else {
        digitalWrite(LED_R, LOW);
        digitalWrite(LED_G, LOW);
      }
    }
  } else {
    // Verde constante o parpadeo a 2 Hz (500 ms periodo = 250 ms por ciclo)
    if (millis() - ultimoParpadeoRGB >= 250) {
      ultimoParpadeoRGB = millis();
      estadoLED_RGB = !estadoLED_RGB;
      
      if (estadoLED_RGB) {
        digitalWrite(LED_G, HIGH);
        digitalWrite(LED_R, LOW);
      } else {
        digitalWrite(LED_G, LOW);
        digitalWrite(LED_R, LOW);
      }
    }
  }
}

// ===================== BUZZER =====================
void actualizarBuzzer(int fuerza) {
  if (fuerza < UMBRAL_BAJO) {
    // Alarma a 1 Hz (1000 ms periodo = 500 ms por ciclo)
    if (millis() - ultimoBuzzer >= 500) {
      ultimoBuzzer = millis();
      estadoBuzzer = !estadoBuzzer;
      digitalWrite(BUZZER_PIN, estadoBuzzer ? HIGH : LOW);
    }
  } else {
    digitalWrite(BUZZER_PIN, LOW);
  }
}

// ===================== VISUALIZACIÓN DE REGISTROS =====================
void visualizarRegistros() {
  int numRegistros = min(indiceRegistroActual, MAX_REGISTROS);
  
  Serial.print("Total registros: ");
  Serial.println(numRegistros);
  
  if (numRegistros == 0) {
    mostrarEnOLED("REGISTROS", "Sin registros");
    Serial.println("Sin registros guardados");
    delay(2000);
    return;
  }
  
  for (int i = 0; i < numRegistros; i++) {
    Registro reg;
    int addr = 1 + (i * sizeof(Registro));
    EEPROM.get(addr, reg);
    
    mostrarEnOLED("Registro " + String(i+1), 
                  reg.fecha,
                  "F:" + String(reg.fuerzaMaxima) + "N C:" + String(reg.numerosCiclos),
                  "Dur:" + String(reg.duracion/1000) + "s");
    
    // Enviar por serial también
    snprintf(buffer, sizeof(buffer), "REG %d: %s %s F:%dN C:%d D:%lus",
             i+1, reg.fecha, reg.hora, reg.fuerzaMaxima, reg.numerosCiclos, reg.duracion/1000);
    Serial.println(buffer);
    
    delay(3000); // Mostrar cada registro por 3 segundos
  }
}

// ===================== GUARDAR REGISTRO EN EEPROM =====================
void guardarRegistro(int fuerza, int ciclos, unsigned long duracion) {
  Registro nuevoReg;
  
  // Obtener fecha y hora actual
  obtenerFechaHora(nuevoReg.fecha, nuevoReg.hora);
  
  nuevoReg.fuerzaMaxima = fuerza;
  nuevoReg.numerosCiclos = ciclos;
  nuevoReg.duracion = duracion;
  
  // Calcular dirección en EEPROM
  int indice = indiceRegistroActual % MAX_REGISTROS; // Circular
  int addr = 1 + (indice * sizeof(Registro));
  
  // Guardar registro
  EEPROM.put(addr, nuevoReg);
  
  // Actualizar índice
  indiceRegistroActual++;
  EEPROM.write(0, indiceRegistroActual);
  EEPROM.commit();
  
  Serial.println("Registro guardado en EEPROM");
}

// ===================== FUNCIONES DE UTILIDAD =====================
void mostrarEnOLED(String linea1, String linea2, String linea3, String linea4) {
  display.clearDisplay();
  display.setCursor(0, 0);
  
  display.println(linea1);
  if (linea2.length() > 0) display.println(linea2);
  if (linea3.length() > 0) display.println(linea3);
  if (linea4.length() > 0) display.println(linea4);
  
  display.display();
}

void obtenerFechaHora(char* fecha, char* hora) {
  time_t now = time(NULL);
  struct tm timeinfo;
  localtime_r(&now, &timeinfo);
  
  strftime(fecha, 11, "%d/%m/%Y", &timeinfo);
  strftime(hora, 9, "%H:%M:%S", &timeinfo);
}

// ===================== ISR DEL BOTÓN =====================
void IRAM_ATTR ISR_boton() {
  if (digitalRead(BOTON_PIN) == LOW) { // Botón presionado (pull-up)
    tiempoPresionInicio = millis();
    botonPresionado = true;
  } else { // Botón liberado
    if (botonPresionado) {
      tiempoPresionTotal += millis() - tiempoPresionInicio;
      botonPresionado = false;
    }
  }
}
