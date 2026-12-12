#ifndef PASSWORD_H
#define PASSWORD_H

#include <Arduino.h>

// Inicializa el módulo de password
// incPin, confirmPin: pines de botones (se asume INPUT_PULLUP)
// correct[4]: contraseña correcta
// debounceMs: debounce para botones
// blinkPeriodMs: periodo completo de blink en ms (ej: 500 -> titilea 500ms on/off)
void password_init(int incPin, int confirmPin, const int correct[4], unsigned long debounceMs, unsigned long blinkPeriodMs);

// Llamar frecuentemente desde loop()
void password_loop();

// Callbacks (registrar desde main)
void password_setCallbacks(void (*onSuccess)(), void (*onError)());

// Getters para mostrar en display (main usa esto)
// outDigits debe ser int[4]
void password_getDigits(int outDigits[4]);
int password_getActiveDigit();       // 0..3
bool password_isDigitFixed(int idx); // true si confirmado
bool password_isBlinkVisible();      // true cuando el dígito activo debe verse

// Reiniciar ingreso (por ejemplo después de animación o error)
void password_reset();

#endif
