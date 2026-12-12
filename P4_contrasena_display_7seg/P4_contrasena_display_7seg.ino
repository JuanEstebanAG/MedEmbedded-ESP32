
// ================================================================
// ===             CONFIGURACIÓN DE PINES Y HARDWARE            ===
// ================================================================

#include "password.h"

// --------- Proyecto: contraseña -> Tarea 0 (contador binario + patrón LEDs) ---------
// Usa tu mapeo de pines tal como lo compartiste
int segPins[7] = {14, 13, 12, 11, 10, 9, 46, 3};   // a,b,c,d,e,f,g (tu mapeo)
int digPins[4] = {4, 5, 6, 7};               // comunes de los 4 dígitos

// Botones para ingreso de contraseña (estos se pasan al módulo)
int boton1 = 12; // incrementar -> PARA password_init (incPin)
int boton2 = 13; // confirmar -> PARA password_init (confirmPin)

// Botón para invertir dirección del contador (Botón 3)
int botonDireccion = 14; // conectar entre GPIO14 y GND (INPUT_PULLUP)

// Switch para frecuencia del patrón de LEDs (SW2)
int SW2 = 11; // conectar entre GPIO11 y GND (INPUT_PULLUP)

// Pines para los 10 LEDs del patrón (ajusta si usas otros)
int ledPins[10] = {21, 40, 39, 38, 37, 36, 35, 48, 47, 45};

// ---------------- Variables Tarea 0 (contador y LEDs) ----------------
int contador = 0;            // 0..7
int direccion = 1;           // 1 = ascendente, -1 = descendente
unsigned long ultimoCambioContador = 0;
const unsigned long intervaloContador = 1000; // 1 segundo

// Patrón de 10 pasos (representado como mask 10 bits; bit i -> ledPins[i])
const int N_PASOS = 10;
uint16_t patronMask[N_PASOS] = {
  0b0000000000,
  0b0000110000,
  0b0001111000,
  0b0011111100,
  0b0111111110,
  0b1111111111,
  0b0111111110,
  0b0011111100,
  0b0001111000,
  0b0000110000
};

int pasoPatron = 0;
unsigned long ultimoCambioLED = 0;
float ledFrecuencia = 2.0; // Hz por defecto
unsigned long periodoLED = 500; // ms (inicial 2Hz -> 500 ms)

// ---------------- Estado de la aplicación ----------------
bool authOk = false; // si true, se activa la Tarea 0 (solo después de contraseña)

// ---------------- Variables auxiliares ----------------
int estadoPrevioDir = HIGH;
unsigned long lastDirPress = 0;
const unsigned long debounceDelay = 200;

// ---------------- Tabla segmentos (7) ----------------
// tu tabla original (0 = encendido, 1 = apagado) — la mantengo
byte numeros[10][7] = {
  {0,0,0,0,0,0,1}, //0
  {1,0,0,1,1,1,1}, //1
  {0,0,1,0,0,1,0}, //2
  {0,0,0,0,1,1,0}, //3
  {1,0,0,1,1,0,0}, //4
  {0,1,0,0,1,0,0}, //5
  {0,1,0,0,0,0,0}, //6
  {0,0,0,1,1,1,1}, //7
  {0,0,0,0,0,0,0}, //8
  {0,0,0,0,1,0,0}  //9
};

// ---------------- Funciones utilitarias (display/leds) ----------------
void apagarSegmentos() {
  for (int i=0; i<7; i++) digitalWrite(segPins[i], HIGH); // HIGH -> apagar (ánodo común)
}

void mostrarNumeroRaw(int n) {
  if (n < 0 || n > 9) { apagarSegmentos(); return; }
  for (int i=0; i<7; i++) digitalWrite(segPins[i], numeros[n][i]);
}

void mostrarPatronPaso(int paso) {
  uint16_t m = patronMask[paso];
  for (int i=0; i<10; i++) {
    if (m & (1 << i)) digitalWrite(ledPins[i], HIGH);
    else digitalWrite(ledPins[i], LOW);
  }
}

// ---------- Mostrar HOLA (bloqueante corto) ----------
// (esta función se llama desde el callback onPasswordSuccess)
void mostrarHolaBlocking() {
  byte letraH[7] = {1,0,0,1,0,0,0}; // H
  byte letraO[7] = {0,0,0,0,0,0,1}; // O
  byte letraL[7] = {1,1,1,0,0,0,1}; // L
  byte letraA[7] = {0,0,0,1,0,0,0}; // A

  byte* hola[4] = {letraH, letraO, letraL, letraA};

  for (int offset=0; offset<=4; offset++) {
    unsigned long tstart = millis();
    while (millis() - tstart < 500) {
      for (int d=0; d<4; d++) {
        int idx = d - offset;
        if (idx >= 0 && idx < 4) {
          digitalWrite(digPins[d], HIGH);
          for (int s=0; s<7; s++) digitalWrite(segPins[s], hola[idx][s]);
          delay(3);
          digitalWrite(digPins[d], LOW);
          apagarSegmentos();
        } else {
          digitalWrite(digPins[d], LOW);
        }
      }
    }
  }

  for (int d=0; d<4; d++) digitalWrite(digPins[d], LOW);
  apagarSegmentos();
}

// ---------- Mostrar X (bloqueante corto) ----------
// (esta función se llama desde el callback onPasswordError)
void mostrarXBlocking() {
  byte letraX[7] = {1,0,0,1,0,0,0}; // X (usar tu forma)
  for (int pos=0; pos<4; pos++) {
    unsigned long tstart = millis();
    while (millis() - tstart < 1000) {
      for (int d=0; d<4; d++) {
        if (d == pos) {
          digitalWrite(digPins[d], HIGH);
          for (int s=0; s<7; s++) digitalWrite(segPins[s], letraX[s]);
          delay(3);
          digitalWrite(digPins[d], LOW);
          apagarSegmentos();
        } else {
          digitalWrite(digPins[d], LOW);
        }
      }
    }
  }
  for (int d=0; d<4; d++) digitalWrite(digPins[d], LOW);
  apagarSegmentos();
}

// ---------------- Mostrar en modo contraseña ----------------
// Ahora usamos las funciones del módulo password (archivo: password.h/.cpp)
// password_getDigits(...), password_getActiveDigit(), password_isDigitFixed(), password_isBlinkVisible()
void mostrarDisplayPasswordMode() {
  int digits[4];
  password_getDigits(digits); // archivo: password.h/.cpp
  int active = password_getActiveDigit(); // archivo: password.h/.cpp
  bool blink = password_isBlinkVisible(); // archivo: password.h/.cpp

  // Multiplex simple (mismo comportamiento que antes)
  for (int d=0; d<4; d++) {
    if (password_isDigitFixed(d)) { // archivo: password.h/.cpp
      digitalWrite(digPins[d], HIGH);
      mostrarNumeroRaw(digits[d]);
      delay(3);
      digitalWrite(digPins[d], LOW);
      apagarSegmentos();
    } else if (d == active) {
      if (blink) {
        digitalWrite(digPins[d], HIGH);
        mostrarNumeroRaw(digits[d]);
        delay(3);
        digitalWrite(digPins[d], LOW);
        apagarSegmentos();
      } else {
        digitalWrite(digPins[d], LOW);
      }
    } else {
      digitalWrite(digPins[d], LOW);
    }
  }
}

// ---------------- Mostrar en modo tarea 0 ----------------
void mostrarDisplayTareaMode() {
  for (int d=0; d<4; d++) {
    if (d == 0) {
      digitalWrite(digPins[d], HIGH);
      mostrarNumeroRaw(contador);
      delay(3);
      digitalWrite(digPins[d], LOW);
      apagarSegmentos();
    } else {
      digitalWrite(digPins[d], LOW);
    }
  }
}

// ------------------ CALLBACKS (llamados por password module) ------------------
// Aquí se llaman las animaciones que ya tienes y se controla authOk
void onPasswordSuccess() {
  Serial.println("PASSWORD: correcta -> mostrar HOLA y activar Tarea 0");
  mostrarHolaBlocking(); // bloqueante corto: muestra H-O-L-A desplazando
  authOk = true;
  // NOTA: el módulo password queda en state==1 hasta que llamemos password_reset()
  // si quieres limpiar el módulo aquí, usa password_reset();
  password_reset(); // opcional: reiniciamos para dejar listo (evita revalidaciones)
}

void onPasswordError() {
  Serial.println("PASSWORD: incorrecta -> mostrar X y reiniciar ingreso");
  mostrarXBlocking(); // bloqueante: X desplazada
  authOk = false;
  // resetear modulo para nuevo intento
  password_reset();
}

// ---------------- setup ----------------
void setup() {
  // segmentos y dígitos
  for (int i=0;i<7;i++) pinMode(segPins[i], OUTPUT);
  for (int i=0;i<4;i++) pinMode(digPins[i], OUTPUT);

  // botones
  pinMode(boton1, INPUT_PULLUP);
  pinMode(boton2, INPUT_PULLUP);
  pinMode(botonDireccion, INPUT_PULLUP);
  pinMode(SW2, INPUT_PULLUP);

  // LEDs patrón
  for (int i=0;i<10;i++) pinMode(ledPins[i], OUTPUT);

  // apagar displays y leds al inicio
  apagarSegmentos();
  for (int d=0; d<4; d++) digitalWrite(digPins[d], LOW);
  for (int i=0;i<10;i++) digitalWrite(ledPins[i], LOW);

  // Inicializar módulo password (archivo: password.h/.cpp)
  // boton1 = incPin, boton2 = confirmPin
  password_init(boton1, boton2, password /*contraseña esperada en main*/, debounceDelay, 500 /*blink period ms*/);
  password_setCallbacks(onPasswordSuccess, onPasswordError);

  Serial.begin(115200);
  Serial.println("Sistema listo. Ingrese contraseña.");
}

// ---------------- loop ----------------
void loop() {
  unsigned long now = millis();

  // Llamar al módulo password para leer botones y blinks (archivo: password.h/.cpp)
  password_loop();

  if (!authOk) {
    // MODO INGRESO DE CONTRASEÑA
    mostrarDisplayPasswordMode();

    // En modo contraseña los LEDs de la tarea quedan apagados
    for (int i=0;i<10;i++) digitalWrite(ledPins[i], LOW);

  } else {
    // MODO TAREA 0 (solo después de autenticar)
    mostrarDisplayTareaMode();

    // ---- Botón dirección ----
    int estadoDir = digitalRead(botonDireccion);
    if (estadoDir == LOW && estadoPrevioDir == HIGH && (now - lastDirPress > debounceDelay)) {
      direccion = -direccion;
      lastDirPress = now;
    }
    estadoPrevioDir = estadoDir;

    // ---- Actualizar contador cada 1 s ----
    if (now - ultimoCambioContador >= intervaloContador) {
      ultimoCambioContador = now;
      contador += direccion;
      if (contador > 7) contador = 0;
      if (contador < 0) contador = 7;
    }

    // ---- Control frecuencia por SW2 ----
    int sw = digitalRead(SW2);
    if (sw == HIGH) ledFrecuencia = 2.0;
    else ledFrecuencia = 4.0;
    periodoLED = (unsigned long)(1000.0 / ledFrecuencia);

    // ---- Actualizar patrón de LEDs según periodoLED ----
    if (now - ultimoCambioLED >= periodoLED) {
      ultimoCambioLED = now;
      mostrarPatronPaso(pasoPatron);
      pasoPatron++;
      if (pasoPatron >= N_PASOS) pasoPatron = 0;
    }
  }
}
