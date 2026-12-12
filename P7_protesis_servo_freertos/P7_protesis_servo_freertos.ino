/*
================================================================================
  PRÁCTICA 7 - CONTROL DE PRÓTESIS DE BRAZO CON SERVOMOTOR
  Universidad de Antioquia - Facultad de Ingeniería - Programa de Bioingeniería
  Laboratorio de Dispositivos Programables
  
  Descripción:
  Sistema embebido que simula el control de una prótesis mediante un servo motor,
  con dos modos de operación: manual (mediante potenciómetro) y programado 
  (mediante teclado matricial). Incluye gestión de usuarios, visualización en 
  pantalla OLED, indicadores LED RGB, y control mediante FreeRTOS.
  
  Características principales:
  - Sistema de autenticación con contraseña
  - Control manual con potenciómetro
  - Control programado con teclado matricial
  - Clasificación de postura biomecánica (Extensión, Flexión parcial, 
    Flexión completa, Hiperflexión)
  - Indicadores visuales mediante LED RGB y LED externo
  - Timeout de inactividad (25 segundos)
  - Botón de salida del sistema (3.5 segundos presionado)
================================================================================
*/

// ============================================================================
// INCLUSIÓN DE LIBRERÍAS
// ============================================================================
#include <Wire.h>                   // Comunicación I2C para OLED
#include <Adafruit_GFX.h>           // Librería gráfica base de Adafruit
#include <Adafruit_SSD1306.h>       // Librería para pantalla OLED SSD1306
#include <Keypad.h>                 // Librería para teclado matricial
#include <Adafruit_NeoPixel.h>      // Librería para LED RGB NeoPixel
#include <ESP32Servo.h>             // Librería para control de servomotor
#include <freertos/FreeRTOS.h>      // Sistema operativo en tiempo real
#include <freertos/task.h>          // Gestión de tareas de FreeRTOS
#include <freertos/semphr.h>        // Semáforos para sincronización

// ============================================================================
// CONFIGURACIÓN DE PINES Y CONSTANTES DE HARDWARE
// ============================================================================

// --- Configuración Pantalla OLED ---
#define SDA_PIN 37                  // Pin de datos I2C
#define SCK_PIN 38                  // Pin de reloj I2C
#define SCREEN_WIDTH 128            // Ancho de pantalla en píxeles
#define SCREEN_HEIGHT 32            // Alto de pantalla en píxeles
#define OLED_RESET -1               // Pin de reset (no usado)
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// --- Configuración LED RGB Integrado ---
#define LED_RGB_PIN 48              // Pin del LED RGB WS2812
#define NUM_PIXELS 1                // Cantidad de LEDs RGB
Adafruit_NeoPixel pixel(NUM_PIXELS, LED_RGB_PIN, NEO_GRB + NEO_KHZ800);

// --- Configuración Servomotor y Sensores ---
#define SERVO_PIN 10                // Pin PWM del servomotor
#define POT_PIN 16                  // Pin ADC del potenciómetro
#define SWITCH_PIN 19               // Pin del interruptor SW1

// --- Pines para Modo Programado ---
#define BOTON_CONFIRMAR_PIN 7       // Botón para confirmar ángulo ingresado
#define BOTON_SALIR_PIN 15          // Botón para salir del sistema
#define LED_ERROR_PIN 6             // LED indicador de error

// --- Valores Calibrados del Servomotor ---
// Estos valores se obtienen de la caracterización del servo SG90
#define SERVO_MIN 200               // Valor PWM para 0° (en microsegundos)
#define SERVO_MAX 2675              // Valor PWM para 180° (en microsegundos)
#define SERVO_RANGE (SERVO_MAX - SERVO_MIN)  // Rango total = 2475

Servo servoMotor;                   // Objeto para controlar el servomotor

// ============================================================================
// CONFIGURACIÓN DEL TECLADO MATRICIAL 4x4
// ============================================================================
const byte ROWS = 4;                // 4 filas
const byte COLS = 4;                // 4 columnas

// Mapa de teclas del teclado matricial
char keys[ROWS][COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};

// Pines conectados a las filas del teclado
byte rowPins[ROWS] = {1, 2, 42, 41};

// Pines conectados a las columnas del teclado
byte colPins[COLS] = {40, 39, 36, 35};

// Objeto del teclado matricial
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

// ============================================================================
// ESTRUCTURA Y CONFIGURACIÓN DE USUARIOS
// ============================================================================

// Estructura que define cada usuario del sistema
struct Usuario {
  String nombre;                    // Nombre del usuario
  String clave;                     // Contraseña de 4 dígitos
};

// Número total de usuarios registrados
const int NUM_USUARIOS = 3;

// Base de datos de usuarios (cada integrante tiene su propia contraseña)
Usuario usuarios[NUM_USUARIOS] = {
  {"Esteban A.", "1234"},
  {"Pablo F.", "2468"},
  {"Fabio V.", "1369"}
};

// ============================================================================
// ENUMERACIÓN DE ESTADOS DEL SISTEMA
// ============================================================================
// La máquina de estados controla el flujo del programa
enum Estado {
  ESTADO_BIENVENIDA,                // Pantalla inicial de bienvenida
  ESTADO_INGRESO,                   // Ingreso de contraseña
  ESTADO_VALIDANDO,                 // Validando contraseña ingresada
  ESTADO_BIENVENIDA_USUARIO,        // Saludo personalizado después de login
  ESTADO_ERROR,                     // Contraseña incorrecta
  ESTADO_BLOQUEADO,                 // Sistema bloqueado (3 intentos fallidos)
  ESTADO_MENU_PRINCIPAL,            // Menú de opciones A/B
  ESTADO_MODO_MANUAL,               // Control manual con potenciómetro
  ESTADO_MODO_PROGRAMADO,           // Control programado (no usado actualmente)
  ESTADO_PROGRAMADO_INGRESO,        // Ingresando ángulo por teclado
  ESTADO_PROGRAMADO_ERROR,          // Error en ángulo ingresado (>180°)
  ESTADO_PROGRAMADO_EJECUTANDO      // Ejecutando movimiento programado
};

// ============================================================================
// VARIABLES GLOBALES DEL SISTEMA (Protegidas por Mutex)
// ============================================================================

// --- Variables de Control de Estado ---
Estado estadoActual = ESTADO_BIENVENIDA;    // Estado actual del sistema
String claveIngresada = "";                 // Contraseña que se está ingresando
int posicionActual = 0;                     // Posición actual en ingreso de clave
int intentosFallidos = 0;                   // Contador de intentos fallidos
bool sistemaBloqueado = false;              // Flag de sistema bloqueado
String nombreUsuarioActual = "";            // Nombre del usuario autenticado
TickType_t tiempoEstado = 0;                // Tiempo de inicio del estado actual
TickType_t tiempoBloqueado = 0;             // Tiempo de inicio del bloqueo

// --- Variables para Modo Manual ---
int valorADC = 0;                           // Valor leído del ADC (0-4095)
int anguloActual = 0;                       // Ángulo actual del servo (0-180°)
uint32_t durezaActual = 0;                  // Dureza en centésimas de % (0-10000)
String posicionBiomecanica = "";            // Posición biomecánica actual
bool mostrarDureza = true;                  // Flag: mostrar dureza o ADC

// --- Variables para Modo Programado ---
String anguloIngresadoStr = "000";          // Ángulo ingresado como string
int posicionAnguloActual = 0;               // Posición actual al ingresar ángulo
int anguloProgramado = 0;                   // Ángulo ingresado convertido a int
int anguloConOffset = 0;                    // Ángulo con offset aplicado (si SW1=0)
bool offsetActivo = false;                  // Flag: offset del 15% activo
uint32_t durezaProgramada = 0;              // Dureza calculada para ángulo programado
String posicionBiomecanicaProgramada = "";  // Posición biomecánica programada
bool errorAnguloProgramado = false;         // Flag: error en ángulo (>180°)
bool ejecutandoProgramado = false;          // Flag: ejecutando movimiento programado

// ============================================================================
// HANDLES DE TAREAS DE FreeRTOS
// ============================================================================
// Los handles permiten controlar y sincronizar las tareas
TaskHandle_t taskTecladoHandle = NULL;      // Tarea de lectura de teclado
TaskHandle_t taskDisplayHandle = NULL;      // Tarea de actualización de pantalla
TaskHandle_t taskControlHandle = NULL;      // Tarea de control de estados
TaskHandle_t taskLedHandle = NULL;          // Tarea de control de LED RGB
TaskHandle_t taskInactividadHandle = NULL;  // Tarea de timeout de inactividad
TaskHandle_t taskModoManualHandle = NULL;   // Tarea de modo manual
TaskHandle_t taskModoProgramadoHandle = NULL; // Tarea de modo programado

// ============================================================================
// SEMÁFORO PARA PROTECCIÓN DE VARIABLES COMPARTIDAS
// ============================================================================
// El mutex evita condiciones de carrera entre tareas
SemaphoreHandle_t mutex;

// ============================================================================
// TIMERS DE HARDWARE
// ============================================================================

// --- Timer para Inactividad (25 segundos) ---
hw_timer_t *timerInactividad = NULL;        // Puntero al timer de hardware
volatile bool timeoutInactividad = false;   // Flag: timeout ocurrido
const uint32_t TIMEOUT_INACTIVIDAD_US = 25000000;  // 25 segundos en microsegundos

// --- Timer para Botón de Salida (incrementa cada 1ms) ---
hw_timer_t *timerBotonSalir = NULL;                 // Puntero al timer de hardware
volatile unsigned long contadorMilisegundos = 0;    // Contador de ms
volatile bool botonManteniendoPresionado = false;   // Flag: botón presionado
const unsigned long TIEMPO_SALIDA_MS = 3500;        // Tiempo requerido: 3.5 segundos

// ============================================================================
// RUTINAS DE INTERRUPCIÓN (ISR) DE LOS TIMERS
// ============================================================================

/*
  ISR: Interrupción del Timer de Inactividad
  Se ejecuta cada 25 segundos si el timer está activo
  Simplemente activa un flag para que la tarea principal lo procese
*/
void IRAM_ATTR onTimerInactividad() {
  timeoutInactividad = true;
}

/*
  ISR: Interrupción del Timer de Botón de Salida
  Se ejecuta cada 1 milisegundo mientras el botón está presionado
  Incrementa un contador que se usa para medir el tiempo total
*/
void IRAM_ATTR onTimerBotonSalir() {
  if (botonManteniendoPresionado) {
    contadorMilisegundos++;
  }
}

// ============================================================================
// FUNCIONES DE CONVERSIÓN Y CÁLCULO
// ============================================================================

/*
  Función: Convertir valor ADC a ángulo
  
  El ADC del ESP32 tiene 12 bits de resolución (0-4095)
  El servomotor tiene un rango de 0° a 180°
  
  Fórmula: angulo = (ADC * 180) / 4095
  
  Parámetros:
    adc: Valor del ADC (0-4095)
  
  Retorna:
    Ángulo correspondiente (0-180)
*/
int adcToAngulo(int adc) {
  return (adc * 180) / 4095;
}

/*
  Función: Convertir ángulo a valor PWM del servomotor
  
  El servo SG90 requiere pulsos PWM entre SERVO_MIN y SERVO_MAX microsegundos
  0° corresponde a SERVO_MIN (200 µs)
  180° corresponde a SERVO_MAX (2675 µs)
  
  Fórmula: PWM = SERVO_MIN + ((angulo * SERVO_RANGE) / 180)
  
  Parámetros:
    angulo: Ángulo deseado (0-180)
  
  Retorna:
    Valor PWM en microsegundos
*/
int anguloToPWM(int angulo) {
  return SERVO_MIN + ((angulo * SERVO_RANGE) / 180);
}

/*
  Función: Calcular dureza como porcentaje con dos decimales
  
  La dureza representa qué tan "duro" está el movimiento (0% a 100%)
  Se calcula en base al valor PWM del servo
  Se multiplica por 10000 para obtener centésimas de porcentaje
  Ejemplo: 5025 representa 50.25%
  
  Fórmula: dureza = ((PWM - SERVO_MIN) * 10000) / SERVO_RANGE
  
  Parámetros:
    pwm: Valor PWM actual del servo
  
  Retorna:
    Dureza en centésimas de porcentaje (0-10000)
*/
uint32_t calcularDureza(int pwm) {
  return ((uint32_t)(pwm - SERVO_MIN) * 10000UL) / SERVO_RANGE;
}

// ============================================================================
// FUNCIÓN SETUP - INICIALIZACIÓN DEL SISTEMA
// ============================================================================
void setup() {
  // Iniciar comunicación serial para debug
  Serial.begin(115200);
  
  // Iniciar comunicación I2C para la pantalla OLED
  Wire.begin(37, 38);
  
  // Inicializar pantalla OLED
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println(F("Error al inicializar OLED"));
    for(;;);  // Detener el programa si falla la pantalla
  }
  
  // Inicializar LED RGB
  pixel.begin();
  pixel.setBrightness(50);  // Brillo al 50% para no deslumbrar
  pixel.show();             // Apagar el LED inicialmente
  
  // Configurar servomotor con valores calibrados
  servoMotor.attach(SERVO_PIN, SERVO_MIN, SERVO_MAX);
  servoMotor.writeMicroseconds(SERVO_MIN);  // Posición inicial 0°
  
  // Configurar pines de entrada y salida
  pinMode(SWITCH_PIN, INPUT_PULLUP);          // SW1 con pull-up interno
  pinMode(BOTON_CONFIRMAR_PIN, INPUT_PULLUP); // Botón confirmar con pull-up
  pinMode(BOTON_SALIR_PIN, INPUT_PULLUP);     // Botón salir con pull-up
  pinMode(LED_ERROR_PIN, OUTPUT);             // LED de error como salida
  digitalWrite(LED_ERROR_PIN, LOW);           // LED apagado inicialmente
  
  // Configurar resolución del ADC a 12 bits (0-4095)
  analogReadResolution(12);
  
  // --- Configurar Timer de Inactividad ---
  timerInactividad = timerBegin(1000000);  // Frecuencia: 1 MHz (1 tick = 1µs)
  timerAttachInterrupt(timerInactividad, &onTimerInactividad);  // Adjuntar ISR
  timerAlarm(timerInactividad, TIMEOUT_INACTIVIDAD_US, false, 0);  // 25 segundos, no repetir, sin prioridad
  timerStop(timerInactividad);  // Iniciar detenido
  
  // --- Configurar Timer de Botón de Salida ---
  timerBotonSalir = timerBegin(1000000);  // Frecuencia: 1 kHz (1 tick = 1us)
  timerAttachInterrupt(timerBotonSalir, &onTimerBotonSalir);  // Adjuntar ISR
  timerAlarm(timerBotonSalir, 1000, true, 0);  // Alarma cada 1ms, repetir
  timerStop(timerBotonSalir);  // Iniciar detenido
  
  // Crear semáforo mutex para proteger variables compartidas
  mutex = xSemaphoreCreateMutex();
  
  // --- Crear Tareas de FreeRTOS ---
  // Sintaxis: xTaskCreate(función, nombre, tamaño_stack, parámetro, prioridad, handle)
  
  xTaskCreate(taskTeclado, "Teclado", 4096, NULL, 2, &taskTecladoHandle);
  // Tarea de prioridad (2) para lectura del teclado
  
  xTaskCreate(taskDisplay, "Display", 4096, NULL, 1, &taskDisplayHandle);
  // Tarea de prioridad  (1) para actualizar pantalla
  
  xTaskCreate(taskControl, "Control", 4096, NULL, 1, &taskControlHandle);
  // Tarea de prioridad  (1) para control de estados
  
  xTaskCreate(taskLed, "LED_RGB", 2048, NULL, 1, &taskLedHandle);
  // Tarea de prioridad  (1) para control de LED RGB
  
  xTaskCreate(taskInactividad, "Inactividad", 2048, NULL, 1, &taskInactividadHandle);
  // Tarea de prioridad  (1) para detectar timeout
  
  xTaskCreate(taskModoManual, "ModoManual", 4096, NULL, 2, &taskModoManualHandle);
  // Tarea de prioridad (2) para lectura de ADC y control del servo
  
  xTaskCreate(taskModoProgramado, "ModoProgramado", 4096, NULL, 2, &taskModoProgramadoHandle);
  // Tarea de prioridad (2) para detectar botón de confirmación
  
  xTaskCreate(taskParpadeoManual, "ParpadeoManual", 2048, NULL, 1, NULL);
  // Tarea de prioridad (1) para parpadeo de LEDs en modo manual
  
  xTaskCreate(taskBotonSalir, "BotonSalir", 2048, NULL, 2, NULL);
  // Tarea de prioridad (2) para detectar botón de salida
  
  Serial.println("Sistema iniciado");
}

// ============================================================================
// FUNCIÓN LOOP - NO SE USA (FreeRTOS maneja el control)
// ============================================================================
void loop() {
  // El loop está vacío porque FreeRTOS maneja todas las tareas
  vTaskDelay(pdMS_TO_TICKS(1000));
}

// ============================================================================
// TAREA: MODO MANUAL - Lectura de sensores y control del servomotor
// ============================================================================
/*
  Esta tarea se encarga de:
  1. Leer el potenciómetro (promediando 10 muestras cada 700ms)
  2. Convertir el valor ADC a ángulo
  3. Mover el servomotor a la posición correspondiente
  4. Calcular la dureza
  5. Determinar la posición biomecánica
  6. Leer el estado del switch para mostrar dureza o ADC
*/
void taskModoManual(void *pvParameters) {
  const int NUM_MUESTRAS = 10;              // Número de muestras a promediar
  const TickType_t INTERVALO_MUESTRAS = pdMS_TO_TICKS(700);  // Intervalo de 700ms
  
  while(1) {
    // Obtener el estado actual de forma segura
    xSemaphoreTake(mutex, portMAX_DELAY);
    Estado estadoLocal = estadoActual;
    xSemaphoreGive(mutex);
    
    // Solo ejecutar si estamos en modo manual
    if (estadoLocal == ESTADO_MODO_MANUAL) {
      
      // --- Paso 1: Adquirir y promediar 10 muestras del ADC ---
      long sumaADC = 0;
      for (int i = 0; i < NUM_MUESTRAS; i++) {
        sumaADC += analogRead(POT_PIN);
        vTaskDelay(pdMS_TO_TICKS(70));  // 70ms entre muestras
      }
      
      // Bloquear mutex para actualizar variables compartidas
      xSemaphoreTake(mutex, portMAX_DELAY);
      
      // --- Paso 2: Calcular promedio y convertir a ángulo ---
      valorADC = sumaADC / NUM_MUESTRAS;
      anguloActual = adcToAngulo(valorADC);
      
      // --- Paso 3: Mover el servomotor ---
      int pwmValue = anguloToPWM(anguloActual);
      servoMotor.writeMicroseconds(pwmValue);
      
      // --- Paso 4: Calcular dureza ---
      durezaActual = calcularDureza(pwmValue);
      
      // --- Paso 5: Determinar posición biomecánica según ángulo ---
      if (anguloActual >= 0 && anguloActual <= 40) {
        posicionBiomecanica = "Extension";
      } else if (anguloActual >= 41 && anguloActual <= 94) {
        posicionBiomecanica = "F.Parcial";
      } else if (anguloActual >= 95 && anguloActual <= 160) {
        posicionBiomecanica = "F.Completa";
      } else if (anguloActual >= 161 && anguloActual <= 180) {
        posicionBiomecanica = "Hiperflexion";
      }
      
      // --- Paso 6: Leer switch para modo de visualización ---
      // SW1=1 (HIGH) → Mostrar dureza
      // SW1=0 (LOW)  → Mostrar valor ADC
      mostrarDureza = digitalRead(SWITCH_PIN);
      
      xSemaphoreGive(mutex);
      
    } else {
      // Si no estamos en modo manual, esperar un poco antes de verificar de nuevo
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
}

// ============================================================================
// TAREA: PARPADEO DE LEDs EN MODO MANUAL
// ============================================================================
/*
  Esta tarea controla el parpadeo del LED externo y el LED RGB según la
  posición biomecánica actual. Cada posición tiene:
  - Una frecuencia específica para el LED externo
  - Una frecuencia específica para el LED RGB
  - Un color específico para el LED RGB
  
  Frecuencias por posición:
  - Extensión:       LED=0.5Hz (2s), RGB=0.33Hz (3.03s), Color=Magenta
  - Flexión Parcial: LED=3Hz (333ms), RGB=6Hz (167ms),   Color=Cyan
  - Flexión Completa:LED=4Hz (250ms), RGB=8Hz (125ms),   Color=Naranja
  - Hiperflexión:    LED=1Hz (1s),    RGB=4Hz (250ms),   Color=Blanco
*/
void taskParpadeoManual(void *pvParameters) {
  unsigned long tiempoLedExterno = 0;  // Última vez que cambió el LED externo
  unsigned long tiempoLedRGB = 0;      // Última vez que cambió el LED RGB
  bool estadoLedExterno = false;       // Estado actual del LED externo
  bool estadoLedRGB = false;           // Estado actual del LED RGB
  
  // --- Definición de periodos (en milisegundos) ---
  // Extensión
  const uint32_t PERIODO_LED_EXTENSION = 2000;     // 0.5 Hz
  const uint32_t PERIODO_RGB_EXTENSION = 3030;     // 0.33 Hz
  
  // Flexión Parcial
  const uint32_t PERIODO_LED_FLEX_PARCIAL = 333;   // 3 Hz
  const uint32_t PERIODO_RGB_FLEX_PARCIAL = 167;   // 6 Hz
  
  // Flexión Completa
  const uint32_t PERIODO_LED_FLEX_COMPLETA = 250;  // 4 Hz
  const uint32_t PERIODO_RGB_FLEX_COMPLETA = 125;  // 8 Hz
  
  // Hiperflexión
  const uint32_t PERIODO_LED_HIPERFLEXION = 1000;  // 1 Hz
  const uint32_t PERIODO_RGB_HIPERFLEXION = 250;   // 4 Hz
  
  // --- Definición de colores RGB (R, G, B) ---
  const uint8_t COLOR_EXTENSION[3] = {255, 0, 255};      // Magenta
  const uint8_t COLOR_FLEX_PARCIAL[3] = {0, 255, 255};   // Cyan
  const uint8_t COLOR_FLEX_COMPLETA[3] = {255, 128, 0};  // Naranja
  const uint8_t COLOR_HIPERFLEXION[3] = {255, 255, 255}; // Blanco
  
  while(1) {
    // Obtener estado y posición actual de forma segura
    xSemaphoreTake(mutex, portMAX_DELAY);
    Estado estadoLocal = estadoActual;
    String posicionLocal = posicionBiomecanica;
    xSemaphoreGive(mutex);
    
    // Solo ejecutar si estamos en modo manual
    if (estadoLocal == ESTADO_MODO_MANUAL) {
      unsigned long tiempoActual = millis();
      uint32_t periodoLed = 0;   // Periodo del LED externo
      uint32_t periodoRgb = 0;   // Periodo del LED RGB
      uint8_t colorR = 0, colorG = 0, colorB = 0;  // Color RGB
      
      // --- Seleccionar periodos y color según posición biomecánica ---
      if (posicionLocal == "Extension") {
        periodoLed = PERIODO_LED_EXTENSION;
        periodoRgb = PERIODO_RGB_EXTENSION;
        colorR = COLOR_EXTENSION[0];
        colorG = COLOR_EXTENSION[1];
        colorB = COLOR_EXTENSION[2];
      } 
      else if (posicionLocal == "F.Parcial") {
        periodoLed = PERIODO_LED_FLEX_PARCIAL;
        periodoRgb = PERIODO_RGB_FLEX_PARCIAL;
        colorR = COLOR_FLEX_PARCIAL[0];
        colorG = COLOR_FLEX_PARCIAL[1];
        colorB = COLOR_FLEX_PARCIAL[2];
      } 
      else if (posicionLocal == "F.Completa") {
        periodoLed = PERIODO_LED_FLEX_COMPLETA;
        periodoRgb = PERIODO_RGB_FLEX_COMPLETA;
        colorR = COLOR_FLEX_COMPLETA[0];
        colorG = COLOR_FLEX_COMPLETA[1];
        colorB = COLOR_FLEX_COMPLETA[2];
      } 
      else if (posicionLocal == "Hiperflexion") {
        periodoLed = PERIODO_LED_HIPERFLEXION;
        periodoRgb = PERIODO_RGB_HIPERFLEXION;
        colorR = COLOR_HIPERFLEXION[0];
        colorG = COLOR_HIPERFLEXION[1];
        colorB = COLOR_HIPERFLEXION[2];
      }
      
      // --- Control de parpadeo del LED externo ---
      // Cambiar estado cada medio periodo (para crear el parpadeo)
      if (tiempoActual - tiempoLedExterno >= (periodoLed / 2)) {
        tiempoLedExterno = tiempoActual;
        estadoLedExterno = !estadoLedExterno;
        digitalWrite(LED_ERROR_PIN, estadoLedExterno ? HIGH : LOW);
      }
      
      // --- Control de parpadeo del LED RGB ---
      // Cambiar estado cada medio periodo (para crear el parpadeo)
      if (tiempoActual - tiempoLedRGB >= (periodoRgb / 2)) {
        tiempoLedRGB = tiempoActual;
        estadoLedRGB = !estadoLedRGB;
        if (estadoLedRGB) {
          setColorRGB(colorR, colorG, colorB);  // Encender con color
        } else {
          setColorRGB(0, 0, 0);  // Apagar
        }
      }
      
    } else {
      // Si no estamos en modo manual, resetear tiempos y apagar LEDs
      tiempoLedExterno = millis();
      tiempoLedRGB = millis();
      estadoLedExterno = false;
      estadoLedRGB = false;
      digitalWrite(LED_ERROR_PIN, LOW);
    }
    
    vTaskDelay(pdMS_TO_TICKS(10));  // Pequeña espera para no saturar la CPU
  }
}

// ============================================================================
// TAREA: MODO PROGRAMADO - Control de confirmación con botón
// ============================================================================
/*
  Esta tarea se encarga de:
  1. Detectar cuando el usuario presiona el botón confirmar (PIN 7)
  2. Procesar el ángulo ingresado por teclado
  3. Aplicar el offset del 15% si el switch SW1 está en 0
  4. Validar que el ángulo no supere 180°
  5. Calcular dureza y posición biomecánica
  6. Mover el servomotor inmediatamente
  
  Funcionamiento:
  - Usuario ingresa ángulo por teclado (3 dígitos)
  - Usuario presiona botón físico (PIN 7)
  - Sistema valida y ejecuta movimiento
*/
void taskModoProgramado(void *pvParameters) {
  bool botonAnterior = HIGH;        // Estado anterior del botón
  bool primeraLectura = true;       // Flag para ignorar primera lectura
  const TickType_t DEBOUNCE_DELAY = pdMS_TO_TICKS(50);  // Anti-rebote de 50ms
  TickType_t ultimaLectura = 0;     // Última vez que se leyó el botón
  
  while(1) {
    TickType_t tiempoActual = xTaskGetTickCount();
    
    // Obtener estado actual de forma segura
    xSemaphoreTake(mutex, portMAX_DELAY);
    Estado estadoLocal = estadoActual;
    xSemaphoreGive(mutex);
    
    // Solo procesar botón si estamos en estado de ingreso de ángulo
    if (estadoLocal == ESTADO_PROGRAMADO_INGRESO) {
      
      // Verificar que haya pasado el tiempo de debounce
      if ((tiempoActual - ultimaLectura) >= DEBOUNCE_DELAY) {
        
        // Leer estado actual del botón
        bool botonActual = digitalRead(BOTON_CONFIRMAR_PIN);
        
        // Ignorar primera lectura para sincronizar
        if (primeraLectura) {
          botonAnterior = botonActual;
          primeraLectura = false;
        } else {
          
          // --- Detectar flanco de bajada (botón presionado) ---
          // HIGH → LOW significa que el botón fue presionado
          if (botonAnterior == HIGH && botonActual == LOW) {
            
            // Bloquear mutex para procesar el ángulo
            xSemaphoreTake(mutex, portMAX_DELAY);
            
            // --- Paso 1: Convertir string a número ---
            anguloProgramado = anguloIngresadoStr.toInt();
            
            // --- Paso 2: Verificar estado del switch para offset ---
            bool estadoSW1 = digitalRead(SWITCH_PIN);
            
            if (estadoSW1 == LOW) {
              // SW1=0: Aplicar offset del 15%
              offsetActivo = true;
              anguloConOffset = anguloProgramado + ((anguloProgramado * 15) / 100);
            } else {
              // SW1=1: Sin offset
              offsetActivo = false;
              anguloConOffset = anguloProgramado;
            }
            
            // --- Paso 3: Validar que el ángulo esté en rango ---
            if (anguloConOffset > 180) {
              // ERROR: Ángulo fuera de rango
              errorAnguloProgramado = true;
              estadoActual = ESTADO_PROGRAMADO_ERROR;
            } else {
              // Ángulo válido: calcular y ejecutar
              
              // Calcular PWM y dureza
              int pwmValue = anguloToPWM(anguloConOffset);
              durezaProgramada = calcularDureza(pwmValue);
              
              // Determinar posición biomecánica
              if (anguloConOffset >= 0 && anguloConOffset <= 40) {
                posicionBiomecanicaProgramada = "Extension";
              } else if (anguloConOffset >= 41 && anguloConOffset <= 94) {
                posicionBiomecanicaProgramada = "F.Parcial";
              } else if (anguloConOffset >= 95 && anguloConOffset <= 160) {
                posicionBiomecanicaProgramada = "F.Completa";
              } else if (anguloConOffset >= 161 && anguloConOffset <= 180) {
                posicionBiomecanicaProgramada = "Hiperflexion";
              }
              
              // Actualizar flags
              errorAnguloProgramado = false;
              ejecutandoProgramado = true;
              estadoActual = ESTADO_PROGRAMADO_EJECUTANDO;
              
              // --- MOVER EL SERVO INMEDIATAMENTE ---
              servoMotor.writeMicroseconds(pwmValue);
            }
            
            xSemaphoreGive(mutex);
          }
          
          // Guardar estado actual del botón
          botonAnterior = botonActual;
        }
        
        ultimaLectura = tiempoActual;
      }
      
    } else {
      // Si no estamos en modo de ingreso, resetear variables
      botonAnterior = HIGH;
      primeraLectura = true;
      ultimaLectura = tiempoActual;
    }
    
    vTaskDelay(pdMS_TO_TICKS(20));  // Pequeña espera para no saturar la CPU
  }
}

// ============================================================================
// TAREA: BOTÓN DE SALIDA DEL SISTEMA
// ============================================================================
/*
  Esta tarea detecta cuando el usuario mantiene presionado el botón de salida
  (PIN 15) durante 3.5 segundos o más. Al detectarlo, cierra la sesión y
  regresa a la pantalla de ingreso de contraseña.
  
  Funcionamiento:
  1. Detecta flanco de bajada (botón presionado)
  2. Inicia timer de hardware que cuenta milisegundos
  3. Detecta flanco de subida (botón soltado)
  4. Verifica si pasaron 3.5 segundos
  5. Si sí, cierra sesión; si no, ignora la pulsación
*/
void taskBotonSalir(void *pvParameters) {
  bool botonAnterior = HIGH;        // Estado anterior del botón
  const TickType_t DEBOUNCE_DELAY = pdMS_TO_TICKS(50);  // Anti-rebote de 50ms
  TickType_t ultimaLectura = 0;     // Última vez que se leyó el botón
  
  while(1) {
    TickType_t tiempoActual = xTaskGetTickCount();
    
    // Obtener estado actual de forma segura
    xSemaphoreTake(mutex, portMAX_DELAY);
    Estado estadoLocal = estadoActual;
    xSemaphoreGive(mutex);
    
    // El botón solo funciona cuando el usuario está dentro del sistema
    // No funciona en: Bienvenida, Ingreso, Validando, Error, Bloqueado
    if (estadoLocal != ESTADO_BIENVENIDA && 
        estadoLocal != ESTADO_INGRESO && 
        estadoLocal != ESTADO_VALIDANDO && 
        estadoLocal != ESTADO_ERROR && 
        estadoLocal != ESTADO_BLOQUEADO) {
      
      // Verificar que haya pasado el tiempo de debounce
      if ((tiempoActual - ultimaLectura) >= DEBOUNCE_DELAY) {
        
        // Leer estado actual del botón
        bool botonActual = digitalRead(BOTON_SALIR_PIN);
        
        // --- Detectar flanco de bajada (botón presionado) ---
        if (botonAnterior == HIGH && botonActual == LOW) {
          // Iniciar conteo de tiempo
          contadorMilisegundos = 0;
          botonManteniendoPresionado = true;
          timerStart(timerBotonSalir);  // Iniciar timer de hardware
        }
        // --- Detectar flanco de subida (botón soltado) ---
        else if (botonAnterior == LOW && botonActual == HIGH) {
          // Detener conteo
          timerStop(timerBotonSalir);
          botonManteniendoPresionado = false;
          
          // Verificar si se cumplió el tiempo mínimo (3.5 segundos)
          if (contadorMilisegundos >= TIEMPO_SALIDA_MS) {
            // SALIR DEL SISTEMA
            xSemaphoreTake(mutex, portMAX_DELAY);
            detenerTimerInactividad();     // Detener timeout
            resetearIngreso();             // Limpiar contraseña
            resetearModoProgramado();      // Limpiar modo programado
            estadoActual = ESTADO_INGRESO; // Volver a ingreso
            tiempoEstado = xTaskGetTickCount();
            xSemaphoreGive(mutex);
          }
          
          // Resetear contador
          contadorMilisegundos = 0;
        }
        
        // Guardar estado actual del botón
        botonAnterior = botonActual;
        ultimaLectura = tiempoActual;
      }
      
    } else {
      // Si estamos en estados de ingreso/bloqueo, asegurar que el timer esté detenido
      if (botonManteniendoPresionado) {
        timerStop(timerBotonSalir);
        botonManteniendoPresionado = false;
        contadorMilisegundos = 0;
      }
    }
    
    vTaskDelay(pdMS_TO_TICKS(20));  // Pequeña espera para no saturar la CPU
  }
}

// ============================================================================
// TAREA: LECTURA DEL TECLADO MATRICIAL
// ============================================================================
/*
  Esta tarea lee constantemente el teclado matricial y procesa las teclas
  presionadas según el estado actual del sistema.
  
  Distribución de funciones:
  - ESTADO_INGRESO: procesarTecla() - ingreso de contraseña
  - ESTADO_MENU_PRINCIPAL: procesarTeclaMenu() - selección de opciones A/B
  - ESTADO_MODO_MANUAL: procesarTeclaMenu() - regresar al menú
  - ESTADO_PROGRAMADO_*: procesarTeclaProgramado() - ingreso de ángulo
*/
void taskTeclado(void *pvParameters) {
  char tecla;
  
  while(1) {
    // Obtener tecla presionada (retorna 0 si no hay ninguna)
    tecla = keypad.getKey();
    
    if (tecla) {  // Si se presionó una tecla
      
      // Bloquear mutex para acceder a variables compartidas
      xSemaphoreTake(mutex, portMAX_DELAY);
      
      // Procesar tecla según el estado actual
      if (estadoActual == ESTADO_INGRESO) {
        // Estado de ingreso de contraseña
        procesarTecla(tecla);
      } 
      else if (estadoActual == ESTADO_MENU_PRINCIPAL) {
        // Menú principal (opciones A/B/#)
        procesarTeclaMenu(tecla);
        reiniciarTimerInactividad();  // Reiniciar timeout porque hubo actividad
      }
      else if (estadoActual == ESTADO_MODO_MANUAL) {
        // Modo manual (solo # para salir)
        procesarTeclaMenu(tecla);
      }
      else if (estadoActual == ESTADO_PROGRAMADO_INGRESO || 
               estadoActual == ESTADO_PROGRAMADO_ERROR ||
               estadoActual == ESTADO_PROGRAMADO_EJECUTANDO) {
        // Modo programado (ingreso de ángulo)
        procesarTeclaProgramado(tecla);
      }
      
      xSemaphoreGive(mutex);
    }
    
    vTaskDelay(pdMS_TO_TICKS(50));  // Espera de 50ms entre lecturas
  }
}

// ============================================================================
// TAREA: ACTUALIZACIÓN DE LA PANTALLA OLED
// ============================================================================
/*
  Esta tarea actualiza el contenido de la pantalla OLED según el estado actual.
  Se actualiza constantemente para mantener la información al día.
  
  Estados que requieren actualización continua:
  - ESTADO_INGRESO: Mostrar asteriscos y números ingresados
  - ESTADO_BLOQUEADO: Mostrar contador regresivo
  - ESTADO_MODO_MANUAL: Mostrar ángulo, dureza/ADC, posición
  - ESTADO_PROGRAMADO_*: Mostrar información del modo programado
*/
void taskDisplay(void *pvParameters) {
  Estado estadoAnterior = ESTADO_BIENVENIDA;  // Para detectar cambios de estado
  
  while(1) {
    // Obtener estado actual
    xSemaphoreTake(mutex, portMAX_DELAY);
    Estado estadoLocal = estadoActual;
    xSemaphoreGive(mutex);
    
    // Actualizar pantalla si cambió el estado o si es un estado dinámico
    if (estadoLocal != estadoAnterior) {
      // El estado cambió: actualizar pantalla
      estadoAnterior = estadoLocal;
      actualizarPantalla(estadoLocal);
    } else if (estadoLocal == ESTADO_INGRESO || 
               estadoLocal == ESTADO_BLOQUEADO ||
               estadoLocal == ESTADO_MODO_MANUAL ||
               estadoLocal == ESTADO_PROGRAMADO_INGRESO ||
               estadoLocal == ESTADO_PROGRAMADO_ERROR ||
               estadoLocal == ESTADO_PROGRAMADO_EJECUTANDO) {
      // Estados con información dinámica: actualizar continuamente
      actualizarPantalla(estadoLocal);
    }
    
    vTaskDelay(pdMS_TO_TICKS(100));  // Actualizar cada 100ms
  }
}

// ============================================================================
// TAREA: CONTROL DE ESTADOS Y TRANSICIONES TEMPORALES
// ============================================================================
/*
  Esta tarea controla las transiciones de estado basadas en tiempo:
  - ESTADO_BIENVENIDA → ESTADO_INGRESO (2 segundos)
  - ESTADO_BIENVENIDA_USUARIO → ESTADO_MENU_PRINCIPAL (3 segundos)
  - ESTADO_ERROR → ESTADO_INGRESO (4 segundos)
  - ESTADO_BLOQUEADO → ESTADO_INGRESO (15 segundos)
*/
void taskControl(void *pvParameters) {
  // Definir tiempos de cada estado (en ticks de FreeRTOS)
  const TickType_t TIEMPO_BIENVENIDA = pdMS_TO_TICKS(2000);          // 2 segundos
  const TickType_t TIEMPO_BIENVENIDA_USUARIO = pdMS_TO_TICKS(3000);  // 3 segundos
  const TickType_t TIEMPO_ERROR = pdMS_TO_TICKS(4000);               // 4 segundos
  const TickType_t TIEMPO_BLOQUEO = pdMS_TO_TICKS(15000);            // 15 segundos
  
  // Inicializar tiempo del estado actual
  tiempoEstado = xTaskGetTickCount();
  
  while(1) {
    TickType_t tiempoActual = xTaskGetTickCount();
    
    // Bloquear mutex para acceder a variables compartidas
    xSemaphoreTake(mutex, portMAX_DELAY);
    
    // Máquina de estados con transiciones temporales
    switch(estadoActual) {
      
      case ESTADO_BIENVENIDA:
        // Mostrar mensaje de bienvenida durante 2 segundos
        if ((tiempoActual - tiempoEstado) >= TIEMPO_BIENVENIDA) {
          estadoActual = ESTADO_INGRESO;
          tiempoEstado = tiempoActual;
        }
        break;
        
      case ESTADO_BIENVENIDA_USUARIO:
        // Mostrar saludo personalizado durante 3 segundos
        if ((tiempoActual - tiempoEstado) >= TIEMPO_BIENVENIDA_USUARIO) {
          estadoActual = ESTADO_MENU_PRINCIPAL;
          tiempoEstado = tiempoActual;
          reiniciarTimerInactividad();  // Iniciar timer de inactividad
        }
        break;
        
      case ESTADO_ERROR:
        // Mostrar mensaje de error durante 4 segundos
        if ((tiempoActual - tiempoEstado) >= TIEMPO_ERROR) {
          resetearIngreso();  // Limpiar contraseña ingresada
          estadoActual = ESTADO_INGRESO;
          tiempoEstado = tiempoActual;
        }
        break;
        
      case ESTADO_BLOQUEADO:
        // Bloquear sistema durante 15 segundos
        if ((tiempoActual - tiempoBloqueado) >= TIEMPO_BLOQUEO) {
          sistemaBloqueado = false;
          intentosFallidos = 0;
          resetearIngreso();
          estadoActual = ESTADO_INGRESO;
          tiempoEstado = tiempoActual;
        }
        break;
        
      default:
        // Otros estados no tienen transiciones temporales automáticas
        break;
    }
    
    xSemaphoreGive(mutex);
    
    vTaskDelay(pdMS_TO_TICKS(100));  // Verificar cada 100ms
  }
}

// ============================================================================
// TAREA: CONTROL DEL LED RGB SEGÚN ESTADO
// ============================================================================
/*
  Esta tarea controla el color del LED RGB integrado según el estado del sistema:
  - ESTADO_BIENVENIDA: Apagado (negro)
  - ESTADO_INGRESO: Azul
  - ESTADO_BIENVENIDA_USUARIO: Verde
  - ESTADO_ERROR: Rojo
  - ESTADO_BLOQUEADO: Amarillo
  - ESTADO_MENU_PRINCIPAL: Apagado
  - ESTADO_PROGRAMADO_ERROR: LED externo encendido
  
  Nota: En ESTADO_MODO_MANUAL, el LED es controlado por taskParpadeoManual
*/
void taskLed(void *pvParameters) {
  Estado estadoAnterior = ESTADO_BIENVENIDA;  // Para detectar cambios de estado
  
  while(1) {
    // Obtener estado actual
    xSemaphoreTake(mutex, portMAX_DELAY);
    Estado estadoLocal = estadoActual;
    bool errorLocal = errorAnguloProgramado;
    xSemaphoreGive(mutex);
    
    // Control del LED de error en modo programado
    if (estadoLocal == ESTADO_PROGRAMADO_ERROR && errorLocal) {
      digitalWrite(LED_ERROR_PIN, HIGH);  // Encender LED de error
    } else if (estadoLocal != ESTADO_MODO_MANUAL) {
      digitalWrite(LED_ERROR_PIN, LOW);   // Apagar LED de error
    }
    
    // Actualizar LED RGB solo si cambió el estado (y no estamos en modo manual)
    if (estadoLocal != estadoAnterior && estadoLocal != ESTADO_MODO_MANUAL) {
      estadoAnterior = estadoLocal;
      
      // Seleccionar color según estado
      switch(estadoLocal) {
        case ESTADO_BIENVENIDA:
          setColorRGB(0, 0, 0);       // Apagado
          break;
        case ESTADO_INGRESO:
          setColorRGB(0, 0, 255);     // Azul
          break;
        case ESTADO_BIENVENIDA_USUARIO:
          setColorRGB(0, 255, 0);     // Verde
          break;
        case ESTADO_ERROR:
          setColorRGB(255, 0, 0);     // Rojo
          break;
        case ESTADO_BLOQUEADO:
          setColorRGB(255, 255, 0);   // Amarillo
          break;
        case ESTADO_MENU_PRINCIPAL:
          setColorRGB(0, 0, 0);       // Apagado
          break;
        default:
          break;
      }
    }
    
    vTaskDelay(pdMS_TO_TICKS(100));  // Verificar cada 100ms
  }
}

// ============================================================================
// TAREA: DETECCIÓN DE TIMEOUT DE INACTIVIDAD
// ============================================================================
/*
  Esta tarea detecta cuando el timer de inactividad se cumple (25 segundos
  sin actividad en el menú principal) y cierra la sesión automáticamente.
*/
void taskInactividad(void *pvParameters) {
  while(1) {
    // Verificar si se cumplió el timeout
    if (timeoutInactividad) {
      
      xSemaphoreTake(mutex, portMAX_DELAY);
      
      // Solo cerrar sesión si estamos en el menú principal
      if (estadoActual == ESTADO_MENU_PRINCIPAL) { 
        detenerTimerInactividad();     // Detener el timer
        resetearIngreso();             // Limpiar contraseña
        estadoActual = ESTADO_INGRESO; // Volver a ingreso
        tiempoEstado = xTaskGetTickCount();
      }
      
      // Limpiar flag del timeout
      timeoutInactividad = false;
      
      xSemaphoreGive(mutex);
    }
    
    vTaskDelay(pdMS_TO_TICKS(100));  // Verificar cada 100ms
  }
}

// ============================================================================
// FUNCIONES DE CONTROL DE TIMER DE INACTIVIDAD
// ============================================================================

/*
  Función: Reiniciar timer de inactividad
  Detiene el timer, lo reinicia a 0 y lo vuelve a iniciar
  Se llama cada vez que el usuario interactúa con el sistema
*/
void reiniciarTimerInactividad() {
  timerStop(timerInactividad);
  timerRestart(timerInactividad);
  timerStart(timerInactividad);
  timeoutInactividad = false;
}

/*
  Función: Detener timer de inactividad
  Se llama al salir del menú principal o al cerrar sesión
*/
void detenerTimerInactividad() {
  timerStop(timerInactividad);
}

// ============================================================================
// FUNCIÓN: ESTABLECER COLOR DEL LED RGB
// ============================================================================
/*
  Función auxiliar para cambiar el color del LED RGB integrado
  
  Parámetros:
    r: Componente rojo (0-255)
    g: Componente verde (0-255)
    b: Componente azul (0-255)
*/
void setColorRGB(uint8_t r, uint8_t g, uint8_t b) {
  pixel.setPixelColor(0, pixel.Color(r, g, b));
  pixel.show();
}

// ============================================================================
// FUNCIÓN: ACTUALIZAR PANTALLA OLED SEGÚN ESTADO
// ============================================================================
/*
  Esta función dibuja el contenido apropiado en la pantalla OLED
  según el estado actual del sistema.
*/
void actualizarPantalla(Estado estado) {
  // Limpiar pantalla
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  
  // Dibujar contenido según estado
  switch(estado) {
    
    // ========== ESTADO: BIENVENIDA ==========
    case ESTADO_BIENVENIDA:
      display.setTextSize(2);
      display.setCursor(10, 10);
      display.println(F("BIENVENIDO"));
      break;
      
    // ========== ESTADO: INGRESO DE CONTRASEÑA ==========
    case ESTADO_INGRESO:
      // Título
      display.setTextSize(2);
      display.setCursor(4, 0);
      display.println(F("BIENVENIDO"));
      
      // Mostrar contraseña ingresada (números) y asteriscos (posiciones vacías)
      display.setTextSize(2);
      display.setCursor(22, 16);
      for (int i = 0; i < 4; i++) {
        if (i < claveIngresada.length()) {
          display.print(claveIngresada[i]);  // Mostrar dígito ingresado
        } else {
          display.print('*');                // Mostrar asterisco
        }
        display.print(' ');  // Espacio entre caracteres
      }
      break;
      
    // ========== ESTADO: BIENVENIDA PERSONALIZADA ==========
    case ESTADO_BIENVENIDA_USUARIO:
      display.setTextSize(2);
      display.setCursor(0, 10);
      display.println(nombreUsuarioActual);  // Mostrar nombre del usuario
      break;
      
    // ========== ESTADO: ERROR DE CONTRASEÑA ==========
    case ESTADO_ERROR:
      display.setTextSize(2);
      display.setCursor(34, 0);
      display.println(F("CLAVE"));
      display.setCursor(22, 16);
      display.println(F("ERRONEA"));
      break;
      
    // ========== ESTADO: SISTEMA BLOQUEADO ==========
    case ESTADO_BLOQUEADO:
      {
        // Calcular segundos restantes del bloqueo
        TickType_t tiempoActual = xTaskGetTickCount();
        int segundosRestantes = ((pdMS_TO_TICKS(15000) - (tiempoActual - tiempoBloqueado)) / pdMS_TO_TICKS(1000)) + 1;
        if (segundosRestantes < 0) segundosRestantes = 0;
        
        // Mostrar mensaje de bloqueo
        display.setTextSize(1);
        display.setCursor(43, 0);
        display.println(F("SISTEMA"));
        display.setCursor(37, 10);
        display.println(F("BLOQUEADO"));
        
        // Mostrar contador regresivo
        display.setTextSize(1);
        display.setCursor(55, 24);
        display.print(segundosRestantes);
        display.print(F("s"));
      }
      break;
      
    // ========== ESTADO: MENÚ PRINCIPAL ==========
    case ESTADO_MENU_PRINCIPAL:
      display.setTextSize(1);
      display.setCursor(22, 0);
      display.println(F("MENU PRINCIPAL"));
      
      // Opción A
      display.setCursor(0, 16);
      display.println(F("A - Control Manual"));
    
      // Opción B
      display.setCursor(0, 24);
      display.println(F("B - Control por Teclado"));
      break;
      
    // ========== ESTADO: MODO MANUAL ==========
    case ESTADO_MODO_MANUAL:
      display.setTextSize(1);
      display.setCursor(19, 0);
      display.print(F("CONTROL MANUAL"));
      
      // Mostrar ángulo actual
      display.setCursor(0, 8);
      display.print(F("ANGULO: "));
      display.print(anguloActual);
      display.print((char)248);  // Símbolo de grado
      
      // Mostrar dureza o ADC según switch
      display.setCursor(0, 16);
      if (mostrarDureza) {
        // SW1=1: Mostrar dureza con 2 decimales
        display.print(F("DUREZA: "));
        display.print(durezaActual / 100);       // Parte entera
        display.print(".");
        if ((durezaActual % 100) < 10) {
          display.print("0");                    // Cero adicional si es necesario
        }
        display.print(durezaActual % 100);       // Parte decimal
        display.println("%");
      } else {
        // SW1=0: Mostrar valor ADC
        display.print(F("ADC: "));
        display.print(valorADC);
      }
      
      // Mostrar posición biomecánica
      display.setCursor(0, 24);
      display.print(F("POSICION:"));
      display.print(posicionBiomecanica);
      break;
      
    // ========== ESTADO: MODO PROGRAMADO - INGRESO DE ÁNGULO ==========
    case ESTADO_PROGRAMADO_INGRESO:
      display.setTextSize(1);
      display.setCursor(7, 0);
      display.println(F("Control por Teclado"));
      
      // Mostrar ángulo siendo ingresado
      display.setCursor(0, 12);
      display.print(F("Angulo: "));
      display.setTextSize(2);
      display.print(anguloIngresadoStr);
      display.print((char)248);  // Símbolo de grado
      break;
      
    // ========== ESTADO: MODO PROGRAMADO - ERROR ==========
    case ESTADO_PROGRAMADO_ERROR:
      display.setTextSize(1);
      display.setCursor(7, 0);
      display.println(F("Control por Teclado"));
      
      // Mensaje de error
      display.setCursor(0, 8);
      display.print(F("Angulo: Error"));
      
      display.setCursor(0, 16);
      display.print(F("Dureza: 0"));
      
      display.setCursor(0, 24);
      display.print(F("Posicion: --"));
      break;
      
    // ========== ESTADO: MODO PROGRAMADO - EJECUTANDO ==========
    case ESTADO_PROGRAMADO_EJECUTANDO:
      display.setTextSize(1);
      display.setCursor(0, 0);
      display.println(F("Programado por T."));
      
      // Mostrar ángulo (con indicador de offset si aplica)
      display.setCursor(0, 10);
      display.print(F("Ang: "));
      display.print(anguloConOffset);
      display.print((char)248);  // Símbolo de grado
      if (offsetActivo) {
        display.print("F");      // Indicador de offset activo
      }
      
      // Mostrar dureza con 2 decimales
      display.setCursor(0, 18);
      display.print(F("Dur: "));
      display.print(durezaProgramada / 100);       // Parte entera
      display.print(".");
      if ((durezaProgramada % 100) < 10) {
        display.print("0");                        // Cero adicional si es necesario
      }
      display.print(durezaProgramada % 100);       // Parte decimal
      display.print("%");
      
      // Mostrar posición biomecánica
      display.setCursor(0, 26);
      display.print(F("Pos:"));
      display.print(posicionBiomecanicaProgramada);
      break;
  }
  
  // Enviar buffer a la pantalla
  display.display();
}

// ============================================================================
// FUNCIÓN: PROCESAR TECLA EN ESTADO DE INGRESO DE CONTRASEÑA
// ============================================================================
/*
  Maneja las teclas presionadas durante el ingreso de contraseña:
  - Teclas 0-9: Ingresar dígitos
  - Tecla *: Avanzar a la siguiente posición
  - Tecla #: Validar contraseña (solo si se ingresaron 4 dígitos)
  - Tecla C: Borrar todo y reiniciar
*/
void procesarTecla(char tecla) {
  
  // TECLA 'C': Borrar todo
  if (tecla == 'C') {
    resetearIngreso();
    return;
  }
  
  // TECLA '#': Validar contraseña
  if (tecla == '#') {
    if (claveIngresada.length() == 4) {
      validarContrasena();  // Solo validar si hay 4 dígitos
    }
    return;
  }
  
  // TECLA '*': Avanzar a la siguiente posición
  if (tecla == '*') {
    if (posicionActual < 3 && posicionActual < claveIngresada.length()) {
      posicionActual++;
    }
    return;
  }
  
  // TECLAS 0-9: Ingresar dígitos
  if (tecla >= '0' && tecla <= '9') {
    if (posicionActual < 4) {
      if (posicionActual < claveIngresada.length()) {
        // Reemplazar dígito en posición actual
        claveIngresada[posicionActual] = tecla;
      } 
      else if (claveIngresada.length() < 4) {
        // Agregar nuevo dígito al final
        claveIngresada += tecla;
      }
    }
  }
}

// ============================================================================
// FUNCIÓN: PROCESAR TECLA EN MENÚ PRINCIPAL Y MODO MANUAL
// ============================================================================
/*
  Maneja las teclas presionadas en el menú principal:
  - Tecla A: Entrar a modo manual
  - Tecla B: Entrar a modo programado
  - Tecla #: Salir del sistema (desde menú) o regresar al menú (desde modo)
*/
void procesarTeclaMenu(char tecla) {
  
  if (estadoActual == ESTADO_MENU_PRINCIPAL) {
    
    // TECLA 'A': Modo Manual
    if (tecla == 'A') {
      detenerTimerInactividad();
      estadoActual = ESTADO_MODO_MANUAL;
    } 
    // TECLA 'B': Modo Programado
    else if (tecla == 'B') {
      detenerTimerInactividad();
      resetearModoProgramado();
      estadoActual = ESTADO_PROGRAMADO_INGRESO;
    } 
    // TECLA '#': Salir del sistema
    else if (tecla == '#') {
      detenerTimerInactividad();
      resetearIngreso();
      estadoActual = ESTADO_INGRESO;
      tiempoEstado = xTaskGetTickCount();
    }
  } 
  else if (estadoActual == ESTADO_MODO_MANUAL) {
    
    // TECLA '#': Regresar al menú principal
    if (tecla == '#') {
      estadoActual = ESTADO_MENU_PRINCIPAL;
      reiniciarTimerInactividad();
    }
  }
}

// ============================================================================
// FUNCIÓN: PROCESAR TECLA EN MODO PROGRAMADO
// ============================================================================
/*
  Maneja las teclas presionadas en modo programado:
  - Teclas 0-9: Ingresar dígitos del ángulo
  - Tecla *: Avanzar a la siguiente posición (3 dígitos en total)
  - Tecla #: Regresar al menú principal
  - Tecla D: Borrar ángulo ingresado y reiniciar
*/
void procesarTeclaProgramado(char tecla) {
  
  // TECLA '#': Regresar al menú principal
  if (tecla == '#') {
    resetearModoProgramado();
    estadoActual = ESTADO_MENU_PRINCIPAL;
    reiniciarTimerInactividad();
    return;
  }
  
  // TECLA 'D': Borrar y reiniciar ingreso de ángulo
  if (tecla == 'D') {
    resetearModoProgramado();
    estadoActual = ESTADO_PROGRAMADO_INGRESO;
    return;
  }
  
  // Solo procesar dígitos y * en estado de ingreso
  if (estadoActual == ESTADO_PROGRAMADO_INGRESO) {
    
    // TECLAS 0-9: Ingresar dígitos del ángulo
    if (tecla >= '0' && tecla <= '9') {
      anguloIngresadoStr[posicionAnguloActual] = tecla;
    }
    // TECLA '*': Avanzar a la siguiente posición
    else if (tecla == '*') {
      posicionAnguloActual++;
      if (posicionAnguloActual >= 3) {
        posicionAnguloActual = 0;  // Volver al inicio
      }
    }
  }
}

// ============================================================================
// FUNCIÓN: RESETEAR VARIABLES DEL MODO PROGRAMADO
// ============================================================================
/*
  Limpia todas las variables relacionadas con el modo programado
  Se llama al entrar al modo programado o al borrar el ángulo ingresado
*/
void resetearModoProgramado() {
  anguloIngresadoStr = "000";
  posicionAnguloActual = 0;
  anguloProgramado = 0;
  anguloConOffset = 0;
  offsetActivo = false;
  durezaProgramada = 0;
  posicionBiomecanicaProgramada = "";
  errorAnguloProgramado = false;
  ejecutandoProgramado = false;
  digitalWrite(LED_ERROR_PIN, LOW);  // Apagar LED de error
}

// ============================================================================
// FUNCIÓN: VALIDAR CONTRASEÑA INGRESADA
// ============================================================================
/*
  Verifica si la contraseña ingresada coincide con alguna de las contraseñas
  registradas en el sistema. Maneja los intentos fallidos y el bloqueo.
*/
void validarContrasena() {
  bool claveCorrecta = false;
  
  // Buscar contraseña en la base de datos de usuarios
  for (int i = 0; i < NUM_USUARIOS; i++) {
    if (claveIngresada == usuarios[i].clave) {
      claveCorrecta = true;
      nombreUsuarioActual = usuarios[i].nombre;
      break;
    }
  }
  
  TickType_t tiempoActual = xTaskGetTickCount();
  
  if (claveCorrecta) {
    // ========== CONTRASEÑA CORRECTA ==========
    intentosFallidos = 0;
    estadoActual = ESTADO_BIENVENIDA_USUARIO;
    tiempoEstado = tiempoActual;
  } else {
    // ========== CONTRASEÑA INCORRECTA ==========
    intentosFallidos++;
    
    if (intentosFallidos >= 3) {
      // Bloquear sistema después de 3 intentos fallidos
      sistemaBloqueado = true;
      estadoActual = ESTADO_BLOQUEADO;
      tiempoBloqueado = tiempoActual;
    } else {
      // Mostrar error y permitir reintentar
      estadoActual = ESTADO_ERROR;
      tiempoEstado = tiempoActual;
    }
  }
}

// ============================================================================
// FUNCIÓN: RESETEAR VARIABLES DE INGRESO DE CONTRASEÑA
// ============================================================================
/*
  Limpia las variables relacionadas con el ingreso de contraseña
  Se llama al cerrar sesión o al borrar la contraseña con 'C'
*/
void resetearIngreso() {
  claveIngresada = "";
  posicionActual = 0;
}

