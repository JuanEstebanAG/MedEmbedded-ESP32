/*
 * SISTEMA DE BOMBA DE INFUSIÓN MÉDICA
 * Laboratorio de Dispositivos Programables
 * Universidad de Antioquia - Facultad de Ingeniería
 * 
 * Este sistema controla una bomba de infusión con autenticación,
 * configuración de tiempos y control de dosis médicas.
 */

// ========== LIBRERÍAS NECESARIAS ==========
#include <Wire.h>                // Comunicación I2C para OLED
#include <Adafruit_GFX.h>        // Gráficos base para pantalla OLED
#include <Adafruit_SSD1306.h>    // Driver específico para OLED SSD1306
#include <Adafruit_NeoPixel.h>   // Control del LED RGB WS2812

// ========== CONFIGURACIÓN DE PINES ==========
// Display 7 segmentos - Pines para cada segmento (ánodo común)
uint8_t segPins[7] = {14, 13, 12, 11, 10, 9, 46}; // Segmentos A, B, C, D, E, F, G
uint8_t digPins[4] = {4, 5, 6, 7};                // Control de dígitos 1-4 (multiplexado)


// Botones de control (INPUT_PULLUP - activos en LOW)
uint8_t boton1 = 42;  // Incrementa valores
uint8_t boton2 = 41;  // Confirma/Navega, doble clic inicia
uint8_t boton3 = 40;  // Cambia intervalo de dosis
uint8_t boton4 = 39;  // Salir del sistema

// Switches de control (INPUT_PULLUP - LOW=0, HIGH=1)
uint8_t SW1 = 19;  // Control velocidad: 0=normal(x1), 1=rápido(x4)
uint8_t SW2 = 20;  // Display tiempo: 0=7seg, 1=OLED
uint8_t SW3 = 21;  // LED RGB: 0=apagado, 1=encendido

// Actuadores
uint8_t led1 = 3;     // LED indicador de dosis
uint8_t buzzer = 8;   // Buzzer para alertas sonoras


// Configuración LED RGB NeoPixel
#define RGB_PIN 48     // Pin de datos del LED RGB
#define RGB_COUNT 1    // Cantidad de LEDs RGB (solo 1)
Adafruit_NeoPixel rgb(RGB_COUNT, RGB_PIN, NEO_GRB + NEO_KHZ800); // Objeto RGB

// Configuración pantalla OLED
#define SCREEN_WIDTH 128   // Ancho en píxeles
#define SCREEN_HEIGHT 32   // Alto en píxeles  
#define OLED_RESET -1      // Sin pin de reset
#define SDA_PIN 37         // Pin I2C datos
#define SCL_PIN 38         // Pin I2C reloj
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET); // Objeto OLED



// ========== PATRONES DISPLAY 7 SEGMENTOS ==========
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

// ========== VARIABLES DE ESTADO DEL SISTEMA ==========
// Estado principal del sistema (como una máquina de estados)
// 0=INGRESO_PASS, 1=BIENVENIDA, 2=CONFIGURACION, 3=INFUSION, 4=COMPLETADO
uint8_t estadoActual = 0;

// Variables para manejo de contraseña
uint8_t password[4] = {0, 0, 0, 0};      // Almacena 4 dígitos de contraseña
uint8_t digitoActivo = 0;                // Índice del dígito siendo editado (0-3)
uint8_t confirmado[4] = {0, 0, 0, 0};    // Marca qué dígitos están confirmados
uint8_t sistemaDesbloqueado = 0;         // 0=bloqueado, 1=desbloqueado
uint8_t tipoUsuario = 0;                 // 0=ninguno, 1=doctor, 2=enfermera

// Variables para configuración de la bomba
uint8_t tiempoConfig[4] = {0, 0, 0, 0};  // Tiempo MM:SS [decenas min, unidades min, dec seg, uni seg]
uint8_t digitoConfig = 0;                // Dígito actual en configuración (0-3)
uint8_t intervaloDosis = 3;              // Intervalo entre dosis: 3, 6, 9 o 12 segundos

// Variables de control durante infusión
uint16_t tiempoTotalSegundos = 0;        // Tiempo total configurado (máx 479 seg = 7:59) > 255 
uint16_t tiempoRestante = 0;             // Segundos restantes de infusión
uint8_t avisado20seg = 0;                // Flag: ya se mostró aviso de 20 segundos
uint8_t activadoLED12seg = 0;            // Flag: LED1 continuo en últimos 12 seg
uint8_t contadorDosis = 0;               // Cuenta dosis para buzzer cada 3
uint8_t colorRGB = 0;                    // Color actual RGB (0=rojo, 1=verde, 2=azul)

// Temporización
uint32_t tiempoMensaje = 0;              // Control tiempo mensajes en pantalla
uint32_t tiempoMensaje20seg = 0;         // Control para mensaje de 20 segundos 
uint32_t tiempoBoton2 = 0;               // Detección doble clic botón 2
uint32_t tiempoInicioInfusion = 0;       // Marca inicio de infusión
uint32_t ultimaDosis = 0;                // Última vez que se aplicó dosis
uint32_t tiempoMultiplex = 0;            // Control multiplexado display 7seg
uint32_t tiempoBuzzer = 0;               // Control duración buzzer dosis (100ms)
uint32_t tiempoUpdateOLED = 0;           // Control actualización OLED
uint32_t tiempoFinalizacion = 0;         // Control secuencia finalización
uint32_t tiempoBuzzer3Dosis = 0;         // Buzzer 1 seg cada 3 dosis

// Usamos 32 bits en las variables de tiempo para evitar el overflow

uint8_t digitoMultiplex = 0;             // Dígito actual en multiplexado (0-3)
uint8_t clicksBoton2 = 0;                // Contador clicks para doble clic
uint8_t contadorFinalizacion = 0;        // Etapas de secuencia final
uint8_t buzzerActivo = 0;                // Flag buzzer dosis activo
uint8_t errorConfiguracion = 0;          // Flag para indicar que hay error de configuración de la bomba de infusión

// Titileo o efecto de parpadeo
uint8_t banderaparpadeo = 1;             // Estado actual parpadeo (0=apagado, 1=encendido)
uint32_t estadoparpadeo = 0;             // Último cambio de parpadeo

// Debouncing (evitar rebotes en los botones)
uint32_t ultimoDebounce[4] = {0, 0, 0, 0};                // Último cambio detectado
uint8_t estadoBoton[4] = {HIGH, HIGH, HIGH, HIGH};        // Estado actual
uint8_t ultimoEstadoBoton[4] = {HIGH, HIGH, HIGH, HIGH};  // Lectura anterior


 
// ========== FUNCIONES DISPLAY 7 SEGMENTOS ==========
/**
 * Muestra un número en un dígito específico del display
 * @param1 digito: posición del dígito (0-3)
 * @param2 numero: número a mostrar (0-9)
 */
void mostrarDigito(uint8_t digito, uint8_t numero) {
  // Apagar todos los dígitos para evitar el ghosting (sombras)
  for (uint8_t i = 0; i < 4; i++) {
    digitalWrite(digPins[i], LOW);
  }
  
  // Mostrar número en el dígito especificado y si es válido
  if (numero <= 9) {
    // Se configura el 7 segmentos según el patrón del número
    for (uint8_t i = 0; i < 7; i++) {
      digitalWrite(segPins[i], numeros[numero][i]);
    }
    // Se activa el dígito correspondiente
    digitalWrite(digPins[digito], HIGH);
  }
}

// Apagar el display (todavía falta pulirla)
void apagarDisplay() 
// Aquí apagamos los dígitos y en la de abajo apagamos los segmentos, está en High porque tenemos ánodo común
{
  for (uint8_t i = 0; i < 4; i++) {
    digitalWrite(digPins[i], LOW);
  }
  for (uint8_t i = 0; i < 7; i++) {
    digitalWrite(segPins[i], HIGH);
  }
}

// ========== MULTIPLEXADO ==========
/**
 * Multiplexado para mostrar contraseña con parpadeo en dígito activo
 * Se ejecuta cada 4ms para evitar ese flicker (parpedeo perceptible) que ocurre en todas las pantallas
 */

void multiplexarPassword() {
  //Control de tiempo: solo actualiza cada 4ms
  if (millis() - tiempoMultiplex >= 4) {
    tiempoMultiplex = millis();
    
    // Lógica de visualización según estado del dígito
    if (confirmado[digitoMultiplex]) {
      // Si se confirma, mostrarlo siempre
      mostrarDigito(digitoMultiplex, password[digitoMultiplex]);
    } else if (digitoMultiplex == digitoActivo && banderaparpadeo) {

      // Si es el dígito activo, es decir lo estamos configurando y está visible, mostrar
      mostrarDigito(digitoMultiplex, password[digitoMultiplex]);
    } else {
      // Otros casos, apagar el dígito
      digitalWrite(digPins[digitoMultiplex], LOW);
    }
     // Avanzar al siguiente dígito (circular 0->1->2->3->0, es decir, vuelve al incio después del último
    /* Valor actual → Siguiente valor
    0       →      1
    1       →      2  
    2       →      3
    3       →      0  (¡Vuelve al inicio!)
    0       →      1
    */ // El operador % hace eso
    digitoMultiplex = (digitoMultiplex + 1) % 4;
  }
}

// Multiplexado para configuración con parpadeo en dígito siendo editado
void multiplexarConfig() {
  if (millis() - tiempoMultiplex >= 4) {
    tiempoMultiplex = millis();

    // Parpadea solo el dígito que estamos configurando
    if (digitoMultiplex == digitoConfig && banderaparpadeo) {
      mostrarDigito(digitoMultiplex, tiempoConfig[digitoMultiplex]);
    } else {
      mostrarDigito(digitoMultiplex, tiempoConfig[digitoMultiplex]);
    }
    
    digitoMultiplex = (digitoMultiplex + 1) % 4;
  }
}


/**
 * Multiplexado para mostrar tiempo restante durante infusión
 * Convierte segundos a formato MM:SS (Pedido en la práctica)
 */
void multiplexarTiempo() {
  if (millis() - tiempoMultiplex >= 4) {
    tiempoMultiplex = millis();
    // Convertir segundos totales a minutos y segundos
    uint8_t minutos = tiempoRestante / 60;
    uint8_t segundos = tiempoRestante % 60;
    uint8_t displayTime[4] = {
      minutos / 10,    // Decenas de minutos
      minutos % 10,    // Unidades de minutos
      segundos / 10,   // Decenas de segundos
      segundos % 10    // Unidades de segundos
    };
    // Mostrar el dígito actual 
    mostrarDigito(digitoMultiplex, displayTime[digitoMultiplex]);
    digitoMultiplex = (digitoMultiplex + 1) % 4;
  }
}

// ========== FUNCIONES DE BOTONES ==========
uint8_t leerBoton(uint8_t pin, uint8_t indice) {
  uint8_t lectura = digitalRead(pin);
  uint8_t cambioEstado = 0;
  
  if (lectura != ultimoEstadoBoton[indice]) {
    ultimoDebounce[indice] = millis();
  }
  
  if ((millis() - ultimoDebounce[indice]) > 50) {
    if (lectura != estadoBoton[indice]) {
      estadoBoton[indice] = lectura;
      if (estadoBoton[indice] == LOW) {
        cambioEstado = 1;
      }
    }
  }
  
  ultimoEstadoBoton[indice] = lectura;
  return cambioEstado;
}

// ========== FUNCIONES OLED ==========
void mostrarMensajeCentrado(const char* linea1, const char* linea2) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  
  int16_t x1, y1;
  uint16_t w1, h1;
  
  display.getTextBounds(linea1, 0, 0, &x1, &y1, &w1, &h1);
  display.setCursor((SCREEN_WIDTH - w1) / 2, 8);
  display.println(linea1);
  
  if (linea2[0] != '\0') {
    display.getTextBounds(linea2, 0, 0, &x1, &y1, &w1, &h1);
    display.setCursor((SCREEN_WIDTH - w1) / 2, 20);
    display.println(linea2);
  }
  
  display.display();
}

void mostrarConfiguracion() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("Configurando bomba");
  display.setCursor(0, 12);
  display.print("Tiempo: ");
  display.print(tiempoConfig[0]);
  display.print(tiempoConfig[1]);
  display.print(":");
  display.print(tiempoConfig[2]);
  display.print(tiempoConfig[3]);
  display.setCursor(0, 24);
  display.print("Intervalo: ");
  display.print(intervaloDosis);
  display.println(" seg");
  display.display();
}

void mostrarInfusion() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("Bomba Infundiendo");
  display.setCursor(0, 12);
  display.print("Restante: ");
  uint8_t minutos = tiempoRestante / 60;
  uint8_t segundos = tiempoRestante % 60;
  if (minutos < 10) display.print("0");
  display.print(minutos);
  display.print(":");
  if (segundos < 10) display.print("0");
  display.print(segundos);
  display.setCursor(0, 24);
  display.print("Intervalo: ");
  display.print(intervaloDosis);
  display.println(" seg");
  display.display();
}


// ========== FUNCIONES DE LÓGICA ==========
void validarPassword() {
  uint8_t esDoctor = (password[0] == 1 && password[1] == 2 && 
                      password[2] == 3 && password[3] == 4) ? 1 : 0;
  uint8_t esEnfermera = (password[0] == 2 && password[1] == 0 && 
                         password[2] == 2 && password[3] == 5) ? 1 : 0;
  
  if (esDoctor || esEnfermera) {
    tipoUsuario = esDoctor ? 1 : 2;
    sistemaDesbloqueado = 1;
    estadoActual = 1;
    tiempoMensaje = millis();
    apagarDisplay();
    
    if (esDoctor) {
      mostrarMensajeCentrado("BIENVENIDO", "DOCTOR");
    } else {
      mostrarMensajeCentrado("BIENVENIDA", "ENFERMERA");
    }
  } else {
    mostrarMensajeCentrado("CLAVE", "ERRONEA");
    tiempoMensaje = millis();
    
    for (uint8_t i = 0; i < 4; i++) {
      password[i] = 0;
      confirmado[i] = 0;
    }
    digitoActivo = 0;
  }
}


// Da el error del inicio, observar y arreglar
void iniciarConfiguracion() {
  estadoActual = 2;
  digitoConfig = 1; //parece que cambiando esto se arregla 
  tiempoConfig[0] = 0;
  tiempoConfig[1] = 1;
  tiempoConfig[2] = 0;
  tiempoConfig[3] = 5;
  intervaloDosis = 3;
  mostrarConfiguracion();
}

uint8_t validarConfiguracion() {
  uint8_t minutos = tiempoConfig[0] * 10 + tiempoConfig[1];
  uint8_t segundos = tiempoConfig[2] * 10 + tiempoConfig[3];
  uint16_t tiempoTotal = minutos * 60 + segundos;

  
  if (tiempoTotal < 65) {
    mostrarMensajeCentrado("ERROR DE", "CONFIGURACION");
    tiempoMensaje = millis();
    errorConfiguracion = 1;
    return 0;
  }
  return 1;
}

void salirDelSistema() {
  if (sistemaDesbloqueado) {
    estadoActual = 0;
    sistemaDesbloqueado = 0;
    digitoActivo = 0;
    digitoConfig = 0;
    tipoUsuario = 0;
    
    for (uint8_t i = 0; i < 4; i++) {
      password[i] = 0;
      confirmado[i] = 0;
      tiempoConfig[i] = 0;
    }
    
    intervaloDosis = 3;
    clicksBoton2 = 0;
    tiempoTotalSegundos = 0;
    tiempoRestante = 0;
    avisado20seg = 0;
    buzzerActivo = 0;
    contadorFinalizacion = 0;
    
    digitalWrite(led1, LOW);
    digitalWrite(buzzer, LOW);
    rgb.setPixelColor(0, rgb.Color(0, 0, 0));
    rgb.show();
    
    apagarDisplay();
    display.clearDisplay();
    display.display();
  }
}

void aplicarDosis() {
  digitalWrite(led1, HIGH);
  digitalWrite(buzzer, HIGH);
  buzzerActivo = 1;
  tiempoBuzzer = millis();
}

// ========== SETUP ==========
void setup() {
  // Configurar pines
  pinMode(boton1, INPUT_PULLUP);
  pinMode(boton2, INPUT_PULLUP);
  pinMode(boton3, INPUT_PULLUP);
  pinMode(boton4, INPUT_PULLUP);
  pinMode(SW1, INPUT_PULLDOWN);
  pinMode(SW2, INPUT_PULLDOWN);
  pinMode(SW3, INPUT_PULLDOWN);
  pinMode(led1, OUTPUT);
  pinMode(buzzer, OUTPUT);
  
  digitalWrite(led1, LOW);
  digitalWrite(buzzer, LOW);
  
  // Display 7 segmentos
  for (uint8_t i = 0; i < 7; i++) {
    pinMode(segPins[i], OUTPUT);
    digitalWrite(segPins[i], HIGH);
  }
  for (uint8_t i = 0; i < 4; i++) {
    pinMode(digPins[i], OUTPUT);
    digitalWrite(digPins[i], LOW);
  }
  
  // OLED
  Wire.begin(SDA_PIN, SCL_PIN);
  display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  display.clearDisplay();
  display.display();
  
  // RGB
  rgb.begin();
  rgb.show();
}

// ========== LOOP ==========
void loop() {
  uint32_t now = millis();
  
  // Leer botones
  uint8_t btn1 = leerBoton(boton1, 0);
  uint8_t btn2 = leerBoton(boton2, 1);
  uint8_t btn3 = leerBoton(boton3, 2);
  uint8_t btn4 = leerBoton(boton4, 3);
  
  // Gestionar buzzer 
  if (buzzerActivo && (now - tiempoBuzzer >= 100)) {
    digitalWrite(led1, LOW);
    digitalWrite(buzzer, LOW);
    buzzerActivo = 0;
  }
  
  // Botón 4: Salir
  if (btn4) {
    salirDelSistema();
  }
  
  // ========== ESTADO: INGRESO PASSWORD ==========
  if (estadoActual == 0) {
    // Parpadeo 3.5 Hz (143ms)
    if (now - estadoparpadeo >= 143) {
      banderaparpadeo = 1 - banderaparpadeo;
      estadoparpadeo = now;
    }
    
    if (btn1) {
      password[digitoActivo] = (password[digitoActivo] + 1) % 10;
    }
    
    if (btn2) {
      confirmado[digitoActivo] = 1;
      digitoActivo++;
      
      if (digitoActivo >= 4) {
        validarPassword();
        digitoActivo = 0;
      }
    }
    
    multiplexarPassword();
  }
  
  // ========== ESTADO: BIENVENIDA ==========
  else if (estadoActual == 1) {
    apagarDisplay(); //PARA EVITAR QUE APAREZCAN NÚMEROS
    uint32_t tiempoEspera = sistemaDesbloqueado ? 5000 : 3000;
    
    if (now - tiempoMensaje >= tiempoEspera) {
      if (sistemaDesbloqueado) {
        iniciarConfiguracion();
      } else {
        display.clearDisplay();
        estadoActual = 0;
      }
    }
  }
  
  // ========== ESTADO: CONFIGURACIÓN ==========
  else if (estadoActual == 2) {
    // Parpadeo 3 Hz (167ms)
    if (now - estadoparpadeo >= 167) {
      banderaparpadeo = 1 - banderaparpadeo;
      estadoparpadeo = now;
    }
    // Espera 2 segundos y luego vuelve a mostrar la configuración de la bomba
    if (errorConfiguracion == 1) {
      apagarDisplay(); // PARA QUE NO APAREZCAN DIGITOS FANTASMA EN EL 7SEG
      if (now - tiempoMensaje >= 2000){
        errorConfiguracion = 0;     
        mostrarConfiguracion();
        display.clearDisplay();
      return; // Para que no se puedan usar los demás botones mientras se muestra el error
    }
  }
    
    // BOTÓN 1:
    if (btn1) {
      if (digitoConfig == 1) {
        // Posición 1: Minutos (máximo 7)
        tiempoConfig[1] = (tiempoConfig[1] + 1) % 8;
      } else if (digitoConfig == 2) {
        // Posición 2: Decenas de segundos (máximo 5)
        tiempoConfig[2] = (tiempoConfig[2] + 1) % 6;
      } else if (digitoConfig == 3) {
        // Posición 3: Unidades de segundos (0-9)
        tiempoConfig[3] = (tiempoConfig[3] + 1) % 10;
      }
      mostrarConfiguracion();
    }
    
    if (btn2) {
      if (now - tiempoBoton2 < 500 && clicksBoton2 == 1) {
        clicksBoton2 = 2;
        
        if (validarConfiguracion()) {
          uint8_t minutos = tiempoConfig[0] * 10 + tiempoConfig[1];
          uint8_t segundos = tiempoConfig[2] * 10 + tiempoConfig[3];
          tiempoTotalSegundos = minutos * 60 + segundos;
          tiempoRestante = tiempoTotalSegundos;
          tiempoInicioInfusion = now;
          ultimaDosis = now;
          avisado20seg = 0;
          
          estadoActual = 3;
          rgb.setPixelColor(0, rgb.Color(0, 255, 0));
          rgb.show();
          aplicarDosis();
        }
        clicksBoton2 = 0;
      } else {
        clicksBoton2 = 1;
        tiempoBoton2 = now;
        if (digitoConfig == 3){
          digitoConfig = 1; //VOLVER A LA POSICIÓN 1 
        }
        else {
          digitoConfig++; //CONTINUA
        }
      }
    }
    
    if (clicksBoton2 == 1 && (now - tiempoBoton2 > 500)) {
      clicksBoton2 = 0;
    }
    
    if (btn3) {
      if (intervaloDosis == 3) intervaloDosis = 6;
      else if (intervaloDosis == 6) intervaloDosis = 9;
      else if (intervaloDosis == 9) intervaloDosis = 12;
      else intervaloDosis = 3;
      mostrarConfiguracion();
    }
    
    multiplexarConfig();
  }
  
  // ========== ESTADO: INFUSIÓN ==========
  else if (estadoActual == 3) {
    // Calcular tiempo restante
    uint32_t tiempoTranscurrido = (now - tiempoInicioInfusion) / 1000;
    if (tiempoTranscurrido <= tiempoTotalSegundos) {
      tiempoRestante = tiempoTotalSegundos - tiempoTranscurrido;
    } else {
      tiempoRestante = 0;
    }
    
    // Verificar últimos 20 segundos (mostrar mensaje solo una vez por 3 segundos)
    if (tiempoRestante == 20 && avisado20seg == 0) {
      avisado20seg = 1;
      tiempoMensaje20seg = now;  // Guardar cuándo mostramos el mensaje
      mostrarMensajeCentrado("Faltan 20", "segundos");
      rgb.setPixelColor(0, rgb.Color(255, 255, 0));  // Amarillo
      rgb.show();
    }
    
    // Después de 3 segundos, volver a mostrar "Bomba Infundiendo"
    if (avisado20seg == 1 && (now - tiempoMensaje20seg >= 3000)) {
      mostrarInfusion();  // Volver al mensaje normal
      avisado20seg = 2;    // Marcar que ya pasó el mensaje
    }
    
    // Actualizar OLED normalmente (solo si no estamos en el mensaje de 20 seg)
    if (avisado20seg != 1 && (now - tiempoUpdateOLED >= 500)) {
      mostrarInfusion();
      tiempoUpdateOLED = now;
    }
    
    // LED1 continuo en los últimos 12 segundos
    if (tiempoRestante <= 12 && tiempoRestante > 0) {
      digitalWrite(led1, HIGH);  // Mantener encendido
      activadoLED12seg = 1;
    } else if (activadoLED12seg && tiempoRestante > 12) {
      digitalWrite(led1, LOW);  // Apagar si ya no estamos en los últimos 12 seg
      activadoLED12seg = 0;
    }
    
    // Aplicar dosis según intervalo (pero NO aplicar dosis si LED1 está fijo por los 12 seg)
    if (now - ultimaDosis >= (intervaloDosis * 1000UL) && tiempoRestante > 0 && !activadoLED12seg) {
      ultimaDosis = now;
      aplicarDosis();
    }
    
    multiplexarTiempo();
    
    // Fin de infusión
    if (tiempoRestante == 0) {
      estadoActual = 4;
      mostrarMensajeCentrado("INFUSION", "COMPLETADA");
      rgb.setPixelColor(0, rgb.Color(0, 0, 255));
      rgb.show();
      contadorFinalizacion = 0;
      tiempoFinalizacion = now;
    }
  }
  
  // ========== ESTADO: COMPLETADO ==========
  else if (estadoActual == 4) {
    apagarDisplay(); //PARA EVITAR QUE APAREZCAN NÚMEROS
    // Señal de finalización sin delays
    if (contadorFinalizacion < 6) {
      if ((now - tiempoFinalizacion) >= 200) {
        if (contadorFinalizacion % 2 == 0) {
          digitalWrite(led1, HIGH);
          digitalWrite(buzzer, HIGH);
        } else {
          digitalWrite(led1, LOW);
          digitalWrite(buzzer, LOW);
        }
        contadorFinalizacion++;
        tiempoFinalizacion = now;
      }
    } else if ((now - tiempoFinalizacion) >= 2000) {
      // Reiniciar para nueva configuración
      rgb.setPixelColor(0, rgb.Color(0, 0, 0));
      rgb.show();
      tiempoTotalSegundos = 0;
      tiempoRestante = 0;
      avisado20seg = 0;
      iniciarConfiguracion();
    }
  }
}
