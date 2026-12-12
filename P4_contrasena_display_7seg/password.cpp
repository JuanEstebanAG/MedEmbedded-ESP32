#include "password.h"

// --- Estado interno privado ---
static int pinInc = -1;
static int pinConfirm = -1;
static int claveCorrecta[4] = {0,0,0,0};

static unsigned long DEBOUNCE_MS = 200;
static unsigned long BLINK_HALF_MS = 250; // interno = blinkPeriodMs/2

static unsigned long lastIncPress = 0;
static unsigned long lastConfirmPress = 0;
static unsigned long lastBlinkToggle = 0;
static bool blinkVisible = true;

static int valores[4] = {0,0,0,0};
static bool confirmado[4] = {false,false,false,false};
static int activeDigit = 0;
static int state = 0; // 0 = ingreso, 1 = validar (disparará callback)
                   // 2 y 3 se usan sólo internamente si se necesita

// callbacks
static void (*cbSuccess)() = NULL;
static void (*cbError)() = NULL;

void password_init(int incPin, int confirmPin, const int correct[4], unsigned long debounceMs, unsigned long blinkPeriodMs) {
  pinInc = incPin;
  pinConfirm = confirmPin;
  if (correct != NULL) {
    for (int i=0;i<4;i++) claveCorrecta[i] = correct[i];
  }
  DEBOUNCE_MS = debounceMs;
  BLINK_HALF_MS = (blinkPeriodMs/2 > 0) ? (blinkPeriodMs/2) : 250;

  pinMode(pinInc, INPUT_PULLUP);
  pinMode(pinConfirm, INPUT_PULLUP);

  // init
  for (int i=0;i<4;i++) { valores[i]=0; confirmado[i]=false; }
  activeDigit = 0;
  state = 0;
  blinkVisible = true;
  lastBlinkToggle = millis();
  lastIncPress = 0;
  lastConfirmPress = 0;
}

void password_setCallbacks(void (*onSuccess)(), void (*onError)()) {
  cbSuccess = onSuccess;
  cbError = onError;
}

void password_getDigits(int outDigits[4]) {
  for (int i=0;i<4;i++) outDigits[i] = valores[i];
}
int password_getActiveDigit() { return activeDigit; }
bool password_isDigitFixed(int idx) {
  if (idx < 0 || idx > 3) return false;
  return confirmado[idx];
}
bool password_isBlinkVisible() { return blinkVisible; }

void password_reset() {
  for (int i=0;i<4;i++) { valores[i]=0; confirmado[i]=false; }
  activeDigit = 0;
  state = 0;
  blinkVisible = true;
  lastBlinkToggle = millis();
}

// --- botones internos ---
static void incButtonAction() {
  if (state != 0) return;
  valores[activeDigit]++;
  if (valores[activeDigit] > 9) valores[activeDigit] = 0;
}

static void confirmButtonAction() {
  if (state != 0) return;
  confirmado[activeDigit] = true;
  if (activeDigit < 3) activeDigit++;
  else state = 1; // pedir validación en loop
}

void password_loop() {
  unsigned long now = millis();

  // blink toggle
  if (now - lastBlinkToggle >= BLINK_HALF_MS) {
    lastBlinkToggle = now;
    blinkVisible = !blinkVisible;
  }

  // leer botones (INPUT_PULLUP -> presionado == LOW)
  if (digitalRead(pinInc) == LOW) {
    if (now - lastIncPress >= DEBOUNCE_MS) {
      lastIncPress = now;
      incButtonAction();
    }
  }
  if (digitalRead(pinConfirm) == LOW) {
    if (now - lastConfirmPress >= DEBOUNCE_MS) {
      lastConfirmPress = now;
      confirmButtonAction();
    }
  }

  // validar si se pidió (state==1)
  if (state == 1) {
    bool ok = true;
    for (int i=0;i<4;i++) if (valores[i] != claveCorrecta[i]) { ok = false; break; }
    if (ok) {
      if (cbSuccess) cbSuccess(); // main maneja animación y hace password_reset() o setea auth
    } else {
      if (cbError) cbError();
    }
    // dejar que main decida cuándo resetear; el módulo queda en state==1 hasta que main llame password_reset()
  }
}
