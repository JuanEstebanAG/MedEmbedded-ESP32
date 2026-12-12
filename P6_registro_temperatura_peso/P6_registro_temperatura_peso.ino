#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_NeoPixel.h>

// ============================================
// CONFIGURACIÓN DE PINES DEL MICROCONTROLADOR
// ============================================

// Pines de los botones (con resistencia pull-up interna)
#define BOTON1 42  // Opción 1 en menú / Siguiente registro en opción 3
#define BOTON2 41  // Opción 2 en menú / Registro anterior en opción 3  
#define BOTON3 40  // Opción 3 en menú / Guardar o borrar registro
#define BOTON4 39  // Siempre vuelve al menú principal

// Pines ADC para los potenciómetros (simulan sensores)
#define POT_TEMP 15  // GPIO15 - ADC2_CH4 - Simula sensor de temperatura
#define POT_PESO 16  // GPIO16 - ADC2_CH5 - Simula sensor de peso

// LEDs indicadores de polaridad del valor registrado
#define LED1 17       // Se enciende cuando el valor guardado es positivo
#define LED2 18       // Se enciende cuando el valor guardado es negativo

// Pin del buzzer para alarmas sonoras
#define BUZZER 8

// Switches de control (requieren resistencia pull-down externa)
#define SW1 19       // Selector tipo de registro: 0=temperatura, 1=peso
#define SW2 20       // Control del buzzer: 0=silenciado, 1=activado
#define SW3 21       // Selector de límites: 0=límites bajos, 1=límites altos

// LED RGB integrado en el ESP32-S3 (NeoPixel)
#define RGB_PIN 48   // Pin de datos del LED RGB
#define RGB_COUNT 1  // Cantidad de LEDs (solo uno integrado)

// Configuración de comunicación I2C para pantalla OLED
#define SDA_PIN 6        // Pin de datos I2C
#define SCL_PIN 7        // Pin de reloj I2C
#define SCREEN_WIDTH 128  // Ancho de pantalla OLED en píxeles
#define SCREEN_HEIGHT 32  // Alto de pantalla OLED en píxeles
#define OLED_RESET -1     // Pin de reset (-1 si no se usa)

// ============================================
// CONFIGURACIÓN DISPLAY 7 SEGMENTOS
// ============================================
// Pines para cada segmento (ánodo común)
uint8_t segPins[7] = {14, 13, 12, 11, 10, 9, 46}; // A, B, C, D, E, F, G
// Pines para controlar los 4 dígitos (multiplexado)
uint8_t digPins[4] = {5, 6, 7, 47}; // Cambiados porque el 4 ya está usado por LED2

// Patrones para mostrar números 0-9 y letra F (ánodo común: 0=encendido, 1=apagado)
byte numeros[11][7] = {
  {0,0,0,0,0,0,1}, // 0
  {1,0,0,1,1,1,1}, // 1
  {0,0,1,0,0,1,0}, // 2
  {0,0,0,0,1,1,0}, // 3
  {1,0,0,1,1,0,0}, // 4
  {0,1,0,0,1,0,0}, // 5
  {0,1,0,0,0,0,0}, // 6
  {0,0,0,1,1,1,1}, // 7
  {0,0,0,0,0,0,0}, // 8
  {0,0,0,0,1,0,0}, // 9
  {0,1,1,1,0,0,0}  // F (índice 10)
};

// Patrón para signo negativo
byte signoNegativo[7] = {1,1,1,1,1,1,0}; // Solo segmento G encendido

// Variables para multiplexado del display
uint32_t tiempoMultiplex = 0;
uint8_t digitoMultiplex = 0;
int8_t digitosDisplay[4] = {-1, -1, -1, -1}; // -1=apagado, 10=F, 11=negativo

// ============================================
// OBJETOS DE LIBRERÍAS
// ============================================
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
Adafruit_NeoPixel rgb(RGB_COUNT, RGB_PIN, NEO_GRB + NEO_KHZ800);

// ============================================
// VARIABLES GLOBALES DEL SISTEMA
// ============================================

// Control del estado del sistema
uint8_t estadoSistema = 0;      // 0=Menú, 1=Opción1(C/Kg), 2=Opción2(F/Lb), 3=Ver registros
uint8_t opcionSeleccionada = 0; // Guarda la última opción seleccionada

// Variables de medición (evitamos float usando enteros escalados)
int16_t temperatura_decimas = 0;  // Temperatura en décimas de grado (-230 = -23.0°C)
int32_t peso_centesimas = 0;      // Peso en centésimas (1050 = 10.50 Kg)

// Control de estados de alarma para los límites de seguridad
uint8_t estadoAlarma = 0;      // 0=seguro(verde), 1=advertencia(amarillo), 2=crítico(rojo)
uint32_t tiempoParpadeo = 0;   // Control de tiempo para parpadeo del LED
uint8_t estadoParpadeo = 0;    // Estado actual del parpadeo (0=apagado, 1=encendido)

// Variables para muestreo ADC (promediado de lecturas)
const uint8_t NUM_MUESTRAS = 20;      // Cantidad de muestras para promediar
uint16_t muestrasTemp[NUM_MUESTRAS];  // Buffer circular para temperatura
uint16_t muestrasPeso[NUM_MUESTRAS];  // Buffer circular para peso
uint8_t indiceMuestra = 0;            // Índice actual en el buffer circular

// Control del buzzer sin usar delay
uint32_t tiempoBuzzer = 0;        // Momento en que se activó el buzzer
uint8_t buzzerActivo = 0;         // Estado del buzzer (0=inactivo, 1=sonando)
int16_t ultimoMultiplo11 = -1;    // Último múltiplo de 11 detectado (evita repetición)

// Control de LED indicador al guardar registro (sin delay)
uint32_t tiempoLEDGuardado = 0;       // Momento en que se guardó el registro
uint8_t mostrandoLEDGuardado = 0;     // Estado del LED (0=no mostrar, 1=mostrando)
int8_t indiceUltimoGuardado = -1;     // Índice del último registro guardado

// Almacenamiento de registros (máximo 3 registros)
int32_t registros[3] = {0, 0, 0};         // Valores guardados
uint8_t tipoRegistro[3] = {0, 0, 0};      // 0=vacío, 1=temperatura, 2=peso
uint8_t unidadRegistro[3] = {0, 0, 0};    // 0=Celsius/Kg, 1=Fahrenheit/Lb
uint8_t registroActual = 0;               // Registro seleccionado actualmente (0-2)

// Control de tiempos para actualización
uint32_t tiempoAnterior = 0;                   // Último tiempo de actualización de pantalla
uint32_t tiempoMuestreo = 0;                   // Último tiempo de muestreo ADC
const uint32_t INTERVALO_PANTALLA = 1000;      // Actualizar pantalla cada 1 segundo
const uint32_t INTERVALO_MUESTREO = 50;        // Tomar muestra cada 50ms (20 muestras/seg)

// Variables para debouncing de botones (evitar rebotes)
uint32_t ultimoDebounce[4] = {0, 0, 0, 0};              // Tiempo del último cambio
uint8_t estadoBoton[4] = {HIGH, HIGH, HIGH, HIGH};      // Estado actual del botón
uint8_t ultimoEstadoBoton[4] = {HIGH, HIGH, HIGH, HIGH}; // Estado anterior del botón

// ============================================
// FUNCIONES DISPLAY 7 SEGMENTOS
// ============================================

/**
 * Muestra un dígito específico en el display
 * @param digito: posición del dígito (0-3)
 * @param numero: número a mostrar (0-9), 10=F, 11=negativo
 */
void mostrarDigito(uint8_t digito, int8_t numero) {
    // Apagar todos los dígitos primero (evitar ghosting)
    for (uint8_t i = 0; i < 4; i++) {
        digitalWrite(digPins[i], LOW);
    }
    
    if (numero >= 0 && numero <= 10) {
        // Mostrar número 0-9 o F
        for (uint8_t i = 0; i < 7; i++) {
            digitalWrite(segPins[i], numeros[numero][i]);
        }
        digitalWrite(digPins[digito], HIGH);
    } else if (numero == 11) {
        // Mostrar signo negativo
        for (uint8_t i = 0; i < 7; i++) {
            digitalWrite(segPins[i], signoNegativo[i]);
        }
        digitalWrite(digPins[digito], HIGH);
    }
    // Si numero = -1, no mostrar nada (dígito apagado)
}

/**
 * Apaga completamente el display de 7 segmentos
 */
void apagarDisplay() {
    // Desactivar todos los dígitos
    for (uint8_t i = 0; i < 4; i++) {
        digitalWrite(digPins[i], LOW);
    }
    // Apagar todos los segmentos (HIGH = apagado en ánodo común)
    for (uint8_t i = 0; i < 7; i++) {
        digitalWrite(segPins[i], HIGH);
    }
}

/**
 * Actualiza los dígitos a mostrar según el valor del registro actual
 */
void actualizarDigitosRegistro() {
    if (tipoRegistro[registroActual] == 0) {
        // Registro vacío: mostrar "F" en todos los dígitos
        for (uint8_t i = 0; i < 4; i++) {
            digitosDisplay[i] = 10; // F
        }
    } else {
        // Hay un registro guardado
        int32_t valor;
        
        if (tipoRegistro[registroActual] == 1) {
            // Es temperatura (en décimas)
            valor = registros[registroActual];
            // Convertir de décimas a valor para mostrar (sin decimal)
            valor = valor / 10; // Solo parte entera
        } else {
            // Es peso (en centésimas)
            valor = registros[registroActual];
            // Convertir de centésimas a valor para mostrar (con 2 decimales)
            valor = valor / 100; // Solo parte entera para simplificar
        }
        
        // Manejar valores negativos
        uint8_t esNegativo = 0;
        if (valor < 0) {
            esNegativo = 1;
            valor = -valor; // Convertir a positivo para procesarlo
        }
        
        // Extraer dígitos
        if (valor > 999) {
            // Valor de 4 dígitos
            digitosDisplay[0] = (valor / 1000) % 10;
            digitosDisplay[1] = (valor / 100) % 10;
            digitosDisplay[2] = (valor / 10) % 10;
            digitosDisplay[3] = valor % 10;
        } else if (valor > 99) {
            // Valor de 3 dígitos
            digitosDisplay[0] = esNegativo ? 11 : -1; // Signo o apagado
            digitosDisplay[1] = (valor / 100) % 10;
            digitosDisplay[2] = (valor / 10) % 10;
            digitosDisplay[3] = valor % 10;
        } else if (valor > 9) {
            // Valor de 2 dígitos
            digitosDisplay[0] = esNegativo ? 11 : -1; // Signo o apagado
            digitosDisplay[1] = -1; // Apagado
            digitosDisplay[2] = (valor / 10) % 10;
            digitosDisplay[3] = valor % 10;
        } else {
            // Valor de 1 dígito
            digitosDisplay[0] = esNegativo ? 11 : -1; // Signo o apagado
            digitosDisplay[1] = -1; // Apagado
            digitosDisplay[2] = -1; // Apagado
            digitosDisplay[3] = valor % 10;
        }
    }
}

/**
 * Multiplexa el display para mostrar los 4 dígitos
 * Se debe llamar continuamente en el loop
 */
void multiplexarDisplay() {
    if (millis() - tiempoMultiplex >= 4) { // Refrescar cada 4ms
        tiempoMultiplex = millis();
        
        // Mostrar el dígito actual
        mostrarDigito(digitoMultiplex, digitosDisplay[digitoMultiplex]);
        
        // Avanzar al siguiente dígito
        digitoMultiplex = (digitoMultiplex + 1) % 4;
    }
}

// ============================================
// FUNCIONES DE CONVERSIÓN ADC - OPCIÓN 1
// ============================================

/**
 * DESARROLLO DE ECUACIONES ADC - MÉTODO DE LA RECTA
 * 
 * SENSOR TEMPERATURA CELSIUS:
 * Datos: -23°C a 98°C, con cambio de sensibilidad en -8°C
 * 
 * Región 1 (-23°C a -8°C): Sensibilidad 60 mV/°C
 * - Punto 1: -23°C → 0V → ADC = 0
 * - Punto 2: -8°C → 900mV → ADC = 1117
 * - Pendiente m = ΔT/ΔADC = 15°C/1117 = 0.0134°C/ADC
 * - Ecuación: T = -23 + (ADC * 0.0134)
 * - En décimas: T_dec = -230 + (voltaje_mV * 10/60)
 */
int16_t calcularTemperaturaCelsius_Decimas(uint16_t valorADC) {
    // Conversión ADC a voltaje: V = (ADC * Vref) / 4095
    // Vref = 3300mV, ADC de 12 bits (0-4095)
    uint32_t voltaje_mV = (valorADC * 3300UL) / 4095;
    
    int16_t tempC_decimas;
    
    // Punto de transición: -8°C ocurre a 900mV
    if (voltaje_mV <= 900) {  
        // REGIÓN 1: -23°C a -8°C (Sensibilidad: 60 mV/°C)
        tempC_decimas = -230 + (int16_t)((voltaje_mV * 10) / 60);
    } else {  
        // REGIÓN 2: -8°C a 98°C (Sensibilidad: 18.25 mV/°C)
        int32_t diferencia_mV = voltaje_mV - 900;
        tempC_decimas = -80 + (int16_t)((diferencia_mV * 200) / 365);
    }
    
    // Limitar al máximo del sensor
    if (tempC_decimas > 980) tempC_decimas = 980;
    
    return tempC_decimas;
}

/**
 * SENSOR PESO KILOGRAMOS:
 * Rango: 0 a 100 Kg, Sensibilidad: 28.3 mV/Kg
 * - Ecuación: Peso = voltaje / 28.3
 * - En centésimas: Peso_cent = voltaje * 1000 / 283
 */
int32_t calcularPesoKg_Centesimas(uint16_t valorADC) {
    uint32_t voltaje_mV = (valorADC * 3300UL) / 4095;
    int32_t pesoKg_centesimas = (voltaje_mV * 1000L) / 283;
    
    if (pesoKg_centesimas > 10000) pesoKg_centesimas = 10000;
    
    return pesoKg_centesimas;
}

// ============================================
// FUNCIONES DE CONVERSIÓN ADC - OPCIÓN 2
// ============================================

int16_t calcularTemperaturaFahrenheit_Decimas(uint16_t valorADC) {
    uint32_t voltaje_mV = (valorADC * 3300UL) / 4095;
    
    int16_t tempF_decimas;
    
    if (voltaje_mV <= 900) {
        // REGIÓN 1: -9.4°F a 17.6°F (Sensibilidad: 33.35 mV/°F)
        tempF_decimas = -94 + (int16_t)((voltaje_mV * 200) / 667);
    } else {
        // REGIÓN 2: 17.6°F a 208.4°F (Sensibilidad: 10.14 mV/°F)
        int32_t diferencia_mV = voltaje_mV - 900;
        tempF_decimas = 176 + (int16_t)((diferencia_mV * 500) / 507);
    }
    
    if (tempF_decimas > 2084) tempF_decimas = 2084;
    
    return tempF_decimas;
}

int32_t calcularPesoLibras_Centesimas(uint16_t valorADC) {
    uint32_t voltaje_mV = (valorADC * 3300UL) / 4095;
    int32_t pesoLb_centesimas = (voltaje_mV * 10000L) / 1284;
    
    if (pesoLb_centesimas > 22046) pesoLb_centesimas = 22046;
    
    return pesoLb_centesimas;
}

// ============================================
// FUNCIONES DE CONTROL DE ALARMAS
// ============================================

uint8_t verificarLimites() {
    uint8_t sw3Estado = digitalRead(SW3);
    
    int16_t tempMin, tempMax;
    int32_t pesoMin, pesoMax;
    
    if (estadoSistema == 1) {
        // OPCIÓN 1: Límites en Celsius y Kilogramos
        if (sw3Estado == 1) {
            tempMin = -50;   // -5°C en décimas
            tempMax = 740;   // 74°C en décimas
            pesoMin = 1500;  // 15 Kg en centésimas
            pesoMax = 8300;  // 83 Kg en centésimas
        } else {
            tempMin = 20;    // 2°C en décimas
            tempMax = 650;   // 65°C en décimas
            pesoMin = 800;   // 8 Kg en centésimas
            pesoMax = 7000;  // 70 Kg en centésimas
        }
        
        // Verificar estado crítico
        if (temperatura_decimas <= -230 || temperatura_decimas >= 980 ||
            peso_centesimas <= 0 || peso_centesimas >= 10000) {
            return 2;  // CRÍTICO
        }
        
        // Verificar advertencia
        if (temperatura_decimas < tempMin || temperatura_decimas > tempMax ||
            peso_centesimas < pesoMin || peso_centesimas > pesoMax) {
            return 1;  // ADVERTENCIA
        }
        
    } else if (estadoSistema == 2) {
        // OPCIÓN 2: Límites en Fahrenheit y Libras
        if (sw3Estado == 1) {
            tempMin = 230;    // 23°F en décimas
            tempMax = 1652;   // 165.2°F en décimas
            pesoMin = 3307;   // 33.07 Lb en centésimas
            pesoMax = 18300;  // 183 Lb en centésimas
        } else {
            tempMin = 356;    // 35.6°F en décimas
            tempMax = 1490;   // 149°F en décimas
            pesoMin = 1764;   // 17.64 Lb en centésimas
            pesoMax = 15432;  // 154.32 Lb en centésimas
        }
        
        // Verificar estado crítico
        if (temperatura_decimas <= -94 || temperatura_decimas >= 2084 ||
            peso_centesimas <= 0 || peso_centesimas >= 22046) {
            return 2;  // CRÍTICO
        }
        
        // Verificar advertencia
        if (temperatura_decimas < tempMin || temperatura_decimas > tempMax ||
            peso_centesimas < pesoMin || peso_centesimas > pesoMax) {
            return 1;  // ADVERTENCIA
        }
    }
    
    return 0;  // SEGURO
}

// ============================================
// FUNCIONES DE MANEJO DE BOTONES
// ============================================

uint8_t leerBoton(uint8_t pin, uint8_t indice) {
    uint8_t lectura = digitalRead(pin);
    
    if (lectura != ultimoEstadoBoton[indice]) {
        ultimoDebounce[indice] = millis();
    }
    
    if ((millis() - ultimoDebounce[indice]) > 50) {
        if (lectura != estadoBoton[indice]) {
            estadoBoton[indice] = lectura;
            if (estadoBoton[indice] == LOW) {
                ultimoEstadoBoton[indice] = lectura;
                return 1;  // Botón presionado
            }
        }
    }
    
    ultimoEstadoBoton[indice] = lectura;
    return 0;
}

// ============================================
// FUNCIONES DE PANTALLA OLED
// ============================================

void mostrarMenu() {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    
    display.setCursor(25, 0);
    display.println("MENU PRINCIPAL");
    
    display.setCursor(0, 8);
    display.println("1.Med. Celsius y Kg");
    display.setCursor(0, 16);
    display.println("2.Med. Fahren. y Lb");
    display.setCursor(0, 24);
    display.println("3.Ver registros");
    
    display.display();
}

void mostrarMedicion(uint8_t opcion) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    
    display.setCursor(22, 0);
    if (estadoAlarma == 0) {
        display.println("MEDICION SEGURA");
    } else if (estadoAlarma == 1) {
        display.println("PREC. ADVERTENCIA!");
    } else {
        display.println("ALERTA MAXIMA!");
    }
    
    // MOSTRAR TEMPERATURA
    display.setCursor(0, 12);
    display.print("Temp: ");
    
    int16_t entero = temperatura_decimas / 10;
    int16_t decimal = abs(temperatura_decimas % 10);
    
    if (temperatura_decimas < 0 && entero == 0) {
        display.print("-");
    }
    display.print(entero);
    display.print(".");
    display.print(decimal);
    
    if (opcion == 1) {
        display.println(" C");
    } else {
        display.println(" F");
    }
    
    // MOSTRAR PESO
    display.setCursor(0, 22);
    display.print("Peso: ");
    
    int32_t enteroP = peso_centesimas / 100;
    int32_t decimales = abs(peso_centesimas % 100);
    
    display.print(enteroP);
    display.print(".");
    if (decimales < 10) display.print("0");
    display.print(decimales);
    
    if (opcion == 1) {
        display.println(" Kg");
    } else {
        display.println(" Lb");
    }
    
    display.display();
}

void mostrarRegistros() {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    
    // Mostrar los 3 registros con indicador
    for (uint8_t i = 0; i < 3; i++) {
        display.setCursor(0, i * 8);
        
        if (registroActual == i) {
            display.print("-> ");
        } else {
            display.print("   ");
        }
        
        display.print("Regis. ");
        display.print(i + 1);
        display.print(" ");
        
        if (tipoRegistro[i] == 0) {
            display.println("(vacio)");
        } else if (tipoRegistro[i] == 1) {
            display.print("(");
            display.print(unidadRegistro[i] == 0 ? "C" : "F");
            display.println(")");
        } else {
            display.print("(");
            display.print(unidadRegistro[i] == 0 ? "Kg" : "Lb");
            display.println(")");
        }
    }
    
    // Mostrar valor en la última línea
    display.setCursor(0, 24);
    if (tipoRegistro[registroActual] != 0) {
        if (tipoRegistro[registroActual] == 1) {
            int16_t valor = registros[registroActual];
            display.print("Val: ");
            display.print(valor / 10);
            display.print(".");
            display.print(abs(valor % 10));
            display.print(unidadRegistro[registroActual] == 0 ? " C" : " F");
        } else {
            int32_t valor = registros[registroActual];
            display.print("Val: ");
            display.print(valor / 100);
            display.print(".");
            if ((abs(valor % 100)) < 10) display.print("0");
            display.print(abs(valor % 100));
            display.print(unidadRegistro[registroActual] == 0 ? " Kg" : " Lb");
        }
    } else {
        display.print("Sin datos");
    }
    
    display.display();
    
    // ACTUALIZAR DISPLAY 7 SEGMENTOS
    actualizarDigitosRegistro();
}

// ============================================
// FUNCIONES ADC
// ============================================

void leerSensores() {
    if (millis() - tiempoMuestreo >= INTERVALO_MUESTREO) {
        tiempoMuestreo = millis();
        
        muestrasTemp[indiceMuestra] = analogRead(POT_TEMP);
        muestrasPeso[indiceMuestra] = analogRead(POT_PESO);
        
        indiceMuestra = (indiceMuestra + 1) % NUM_MUESTRAS;
    }
}

void calcularPromedios() {
    uint32_t sumaTemp = 0;
    uint32_t sumaPeso = 0;
    
    for (uint8_t i = 0; i < NUM_MUESTRAS; i++) {
        sumaTemp += muestrasTemp[i];
        sumaPeso += muestrasPeso[i];
    }
    
    uint16_t promedioTemp = sumaTemp / NUM_MUESTRAS;
    uint16_t promedioPeso = sumaPeso / NUM_MUESTRAS;
    
    if (estadoSistema == 1) {
        temperatura_decimas = calcularTemperaturaCelsius_Decimas(promedioTemp);
        peso_centesimas = calcularPesoKg_Centesimas(promedioPeso);
    } else if (estadoSistema == 2) {
        temperatura_decimas = calcularTemperaturaFahrenheit_Decimas(promedioTemp);
        peso_centesimas = calcularPesoLibras_Centesimas(promedioPeso);
    }
}

// ============================================
// SETUP
// ============================================
void setup() {
    // CONFIGURAR BOTONES
    pinMode(BOTON1, INPUT_PULLUP);
    pinMode(BOTON2, INPUT_PULLUP);
    pinMode(BOTON3, INPUT_PULLUP);
    pinMode(BOTON4, INPUT_PULLUP);
    
    // CONFIGURAR SWITCHES
    pinMode(SW1, INPUT);
    pinMode(SW2, INPUT);
    pinMode(SW3, INPUT);
    
    // CONFIGURAR LEDs Y BUZZER
    pinMode(LED1, OUTPUT);
    pinMode(LED2, OUTPUT);
    pinMode(BUZZER, OUTPUT);
    
    digitalWrite(LED1, LOW);
    digitalWrite(LED2, LOW);
    digitalWrite(BUZZER, LOW);
    
    // CONFIGURAR DISPLAY 7 SEGMENTOS
    for (uint8_t i = 0; i < 7; i++) {
        pinMode(segPins[i], OUTPUT);
        digitalWrite(segPins[i], HIGH); // Apagado inicial (ánodo común)
    }
    for (uint8_t i = 0; i < 4; i++) {
        pinMode(digPins[i], OUTPUT);
        digitalWrite(digPins[i], LOW); // Dígitos desactivados
    }
    
    // INICIALIZAR OLED
    Wire.begin(SDA_PIN, SCL_PIN);
    display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
    display.clearDisplay();
    display.display();
    
    // INICIALIZAR RGB
    rgb.begin();
    rgb.setPixelColor(0, rgb.Color(0, 255, 0));
    rgb.show();
    
    // INICIALIZAR ADC
    for (uint8_t i = 0; i < NUM_MUESTRAS; i++) {
        muestrasTemp[i] = 2048;
        muestrasPeso[i] = 0;
    }
    
    // Mostrar menú inicial
    mostrarMenu();
}

// ============================================
// LOOP
// ============================================
void loop() {
    uint32_t tiempoActual = millis();
    
    // Leer botones
    uint8_t btn1 = leerBoton(BOTON1, 0);
    uint8_t btn2 = leerBoton(BOTON2, 1);
    uint8_t btn3 = leerBoton(BOTON3, 2);
    uint8_t btn4 = leerBoton(BOTON4, 3);
    
    // BOTÓN 4: Volver al menú
    if (btn4) {
        estadoSistema = 0;
        mostrarMenu();
        apagarDisplay(); // Apagar display 7 segmentos
        digitalWrite(LED1, LOW);
        digitalWrite(LED2, LOW);
        digitalWrite(BUZZER, LOW);
        buzzerActivo = 0;
        ultimoMultiplo11 = -1;
        mostrandoLEDGuardado = 0;
        return;
    }
    
    // MÁQUINA DE ESTADOS
    switch (estadoSistema) {
        
        case 0:  // MENÚ
            apagarDisplay(); // Display apagado en menú
            
            if (btn1) {
                estadoSistema = 1;
                opcionSeleccionada = 1;
            } else if (btn2) {
                estadoSistema = 2;
                opcionSeleccionada = 2;
            } else if (btn3) {
                estadoSistema = 3;
                opcionSeleccionada = 3;
                registroActual = 0;
                mostrarRegistros();
            }
            break;
            
        case 1:  // Celsius/Kg
        case 2:  // Fahrenheit/Lb
            
            apagarDisplay(); // Display apagado en medición
            leerSensores();
            
            // Actualizar cada segundo
            if (tiempoActual - tiempoAnterior >= INTERVALO_PANTALLA) {
                tiempoAnterior = tiempoActual;
                calcularPromedios();
                estadoAlarma = verificarLimites();
                mostrarMedicion(estadoSistema);
            }
            
            // Control buzzer
            if (digitalRead(SW2) == 1) {
                int16_t valorEntero = abs(temperatura_decimas / 10);
                
                if (valorEntero % 11 == 0 && valorEntero != 0 && valorEntero != ultimoMultiplo11) {
                    digitalWrite(BUZZER, HIGH);
                    buzzerActivo = 1;
                    tiempoBuzzer = tiempoActual;
                    ultimoMultiplo11 = valorEntero;
                }
                
                if (valorEntero % 11 != 0 || valorEntero == 0) {
                    ultimoMultiplo11 = -1;
                }
            } else {
                digitalWrite(BUZZER, LOW);
                buzzerActivo = 0;
                ultimoMultiplo11 = -1;
            }
            
            // Apagar buzzer después de 100ms
            if (buzzerActivo && (tiempoActual - tiempoBuzzer >= 100)) {
                digitalWrite(BUZZER, LOW);
                buzzerActivo = 0;
            }
            
            // Control LED RGB
            if (estadoAlarma == 0) {
                rgb.setPixelColor(0, rgb.Color(0, 255, 0));
                rgb.show();
            } else if (estadoAlarma == 1) {
                if (tiempoActual - tiempoParpadeo >= 250) {
                    tiempoParpadeo = tiempoActual;
                    estadoParpadeo = !estadoParpadeo;
                    if (estadoParpadeo) {
                        rgb.setPixelColor(0, rgb.Color(255, 255, 0));
                    } else {
                        rgb.setPixelColor(0, rgb.Color(0, 0, 0));
                    }
                    rgb.show();
                }
            } else {
                rgb.setPixelColor(0, rgb.Color(255, 0, 0));
                rgb.show();
            }
            
            // Guardar registro
            if (btn3) {
                for (uint8_t i = 0; i < 3; i++) {
                    if (tipoRegistro[i] == 0) {
                        if (digitalRead(SW1) == 0) {
                            registros[i] = temperatura_decimas;
                            tipoRegistro[i] = 1;
                        } else {
                            registros[i] = peso_centesimas;
                            tipoRegistro[i] = 2;
                        }
                        unidadRegistro[i] = (estadoSistema == 1) ? 0 : 1;
                        
                        mostrandoLEDGuardado = 1;
                        tiempoLEDGuardado = tiempoActual;
                        indiceUltimoGuardado = i;
                        
                        break;
                    }
                }
            }
            
            // LED indicador de guardado
            if (mostrandoLEDGuardado && indiceUltimoGuardado >= 0) {
                if (registros[indiceUltimoGuardado] >= 0) {
                    digitalWrite(LED1, HIGH);
                    digitalWrite(LED2, LOW);
                } else {
                    digitalWrite(LED1, LOW);
                    digitalWrite(LED2, HIGH);
                }
                
                if (tiempoActual - tiempoLEDGuardado >= 500) {
                    digitalWrite(LED1, LOW);
                    digitalWrite(LED2, LOW);
                    mostrandoLEDGuardado = 0;
                    indiceUltimoGuardado = -1;
                }
            }
            break;
            
        case 3:  // VER REGISTROS
            
            // MULTIPLEXAR DISPLAY 7 SEGMENTOS
            multiplexarDisplay();
            
            // Navegación
            if (btn1) {
                registroActual = (registroActual + 1) % 3;
                mostrarRegistros();
            } else if (btn2) {
                if (registroActual == 0) {
                    registroActual = 2;
                } else {
                    registroActual--;
                }
                mostrarRegistros();
            } else if (btn3) {
                // Borrar registro
                tipoRegistro[registroActual] = 0;
                registros[registroActual] = 0;
                unidadRegistro[registroActual] = 0;
                mostrarRegistros();
            }
            
            // LEDs de polaridad
            if (tipoRegistro[registroActual] != 0) {
                if (registros[registroActual] >= 0) {
                    digitalWrite(LED1, HIGH);
                    digitalWrite(LED2, LOW);
                } else {
                    digitalWrite(LED1, LOW);
                    digitalWrite(LED2, HIGH);
                }
            } else {
                digitalWrite(LED1, LOW);
                digitalWrite(LED2, LOW);
            }
            break;
    }
}