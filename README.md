# 🔧 MedEmbedded-ESP32 — Dispositivos médicos embebidos

![ESP32-S3](https://img.shields.io/badge/ESP32--S3-E7352C?style=flat&logo=espressif&logoColor=white) ![Arduino C++](https://img.shields.io/badge/Arduino%20C++-00979D?style=flat&logo=arduino&logoColor=white) ![FreeRTOS](https://img.shields.io/badge/FreeRTOS-1E8C3E?style=flat&logo=freertos&logoColor=white) ![LabVIEW](https://img.shields.io/badge/LabVIEW-FFDB00?style=flat&logo=labview&logoColor=white)

Prácticas del **Laboratorio de Dispositivos Programables** (Bioingeniería UdeA). Son sistemas embebidos con aplicación biomédica que fueron sumando complejidad: de displays y contraseñas a multitarea con **FreeRTOS**, comunicación **WiFi/BLE** e integración con **LabVIEW**.

| Carpeta | Proyecto | Conceptos |
|---|---|---|
| `P4_contrasena_display_7seg` | Acceso por contraseña con display de 7 segmentos multiplexado | GPIO, multiplexación, módulos `.h/.cpp` |
| `P5_bomba_de_infusion` | **Bomba de infusión médica** con autenticación, configuración de tiempos y control de dosis | OLED, NeoPixel, máquina de estados |
| `P6_registro_temperatura_peso` | Registro de temperatura y peso con menú y almacenamiento de registros | ADC, menús, persistencia |
| `P7_protesis_servo_freertos` | **Control de prótesis de brazo** con servo: modo manual (potenciómetro) y programado (teclado) | **FreeRTOS**, keypad, usuarios |
| `P8_wifi_ble_freertos` | Versión conectada: servidor web, **BLE** y EEPROM | WiFi, BLE, semáforos |
| `parcial_final` | Examen práctico final | OLED, NeoPixel |
| `proyecto_protesis_muneca_labview` | **Prótesis de muñeca** con servo, dinamómetro, RTC e interfaz en **LabVIEW** | Serial ↔ LabVIEW, EEPROM |

## 🚀 Uso
Cada carpeta es un sketch de Arduino independiente para **ESP32-S3**. Las librerías más usadas son `Adafruit SSD1306`, `Adafruit GFX`, `Adafruit NeoPixel`, `Keypad` y `ESP32Servo`. En los proyectos con WiFi, cambia `TU_SSID` y `TU_PASSWORD`.

---

Hecho por [Juan Esteban Artunduaga](https://github.com/JuanEstebanAG) · Bioingeniería, Universidad de Antioquia.
