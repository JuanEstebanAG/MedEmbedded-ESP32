#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_NeoPixel.h>

// --- Configuración de la pantalla OLED ---
#define ANCHO_PANTALLA    128
#define ALTO_PANTALLA     32
#define PIN_RESET_OLED    -1
#define PIN_I2C_SDA       8
#define PIN_I2C_SCL       3
Adafruit_SSD1306 pantalla(ANCHO_PANTALLA, ALTO_PANTALLA, &Wire, PIN_RESET_OLED);


// --- NeoPixel RGB ---
#define PIN_RGB           48
Adafruit_NeoPixel strip(1, PIN_RGB, NEO_GRB + NEO_KHZ800);
bool cycling = false;
uint16_t hue = 0;
String colorActual;


// --- Pines y constantes del sistema ---
const int     PIN_ADC_SENSOR1    = 1;   // Sensor 1
const int     PIN_ADC_SENSOR2    = 2;   // Sensor 2
const uint8_t PIN_BTN_INCREMENTA = 7;   // Pulsador +
const uint8_t PIN_BTN_DECRECE    = 0;   // Pulsador –
const uint8_t PIN_LED_BUILTIN    = 16;  // LED que parpadea cada 500 ms
const uint8_t PIN_PWM1           = 17;  // PWM que controla


// Antirrebote
const unsigned long DEBOUNCE_MS = 100;
volatile unsigned long ultimoInc = 0;
volatile unsigned long ultimoDec = 0;



void setup() {
  Serial.begin(115200);

  // OLED
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  pantalla.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  pantalla.clearDisplay();
  pantalla.setTextColor(SSD1306_WHITE);

  // NeoPixel
  strip.begin();
  strip.show();

  // Botones con pull‑up e ISR
  //pinMode(PIN_BTN_INCREMENTA, INPUT_PULLUP);
  //pinMode(PIN_BTN_DECRECE,    INPUT_PULLUP);
  //attachInterrupt(digitalPinToInterrupt(PIN_BTN_INCREMENTA),
  //                manejarIncremento, FALLING);
  //attachInterrupt(digitalPinToInterrupt(PIN_BTN_DECRECE),
  //                manejarDecremento, FALLING);


void loop() {
  // 1) Parpadeo LED cada 500 ms
  //if (millis() - ultimoParpadeo >= 500) {
  //  estadoLED = !estadoLED;
  //  digitalWrite(PIN_LED_BUILTIN, estadoLED);
  //  ultimoParpadeo = millis();

   // Lectura ADC y refresco OLED cada 500 ms
  static unsigned long ultimoRefresh = 0;
  if (millis() - ultimoRefresh >= 500) {
    pantalla.clearDisplay();
    pantalla.setTextSize(1);

    // Mostrar “Incrementando” / “Decreciendo” solo si no han pasado
    // más de 10 000 ms desde la última pulsación
    if (millis() - lastBtnTime < 10000) {
      pantalla.setCursor(0, 0);
      if (lastBtn == 1) pantalla.print("Incrementando");
      else if (lastBtn == 2) pantalla.print("Decreciendo");
    }

    // Mostrar voltajes debajo
    float volt1 = analogRead(PIN_ADC_SENSOR1) * (3.3 / 4095.0);
    // float volt2 = analogRead(PIN_ADC_SENSOR2) * (3.3 / 4095.0);
    
    pantalla.setCursor(0, 12);
    pantalla.printf("Voltaje actual: %.2f V", volt1);
    // pantalla.setCursor(0, 24);
    // pantalla.printf("Potenciometro2: %.2f V", volt2);

    //pantalla.display();
    //Serial.printf("Nivel PWM: %u   Duty: %u\n",
    //              nivelPWM, dutyCiclos[nivelPWM]);
    //ultimoRefresh = millis();
}


