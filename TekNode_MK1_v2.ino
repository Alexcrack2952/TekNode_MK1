#include <Wire.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Adafruit_PWMServoDriver.h>
#include <math.h>
#include <WiFi.h>

// ============================================================
// TekNode MK1 - interfaz simple 320x240 horizontal
// ESP32 + ST7789
// ============================================================

#define TFT_CS   5
#define TFT_DC   17
#define TFT_RST  16

Adafruit_ST7789 tft(TFT_CS, TFT_DC, TFT_RST);
Adafruit_PWMServoDriver pwm(0x40);

// -------- BOTONES (mismos pines que el proyecto del brazo) --------
#define BTN_PREV   33
#define BTN_SELECT 25
#define BTN_NEXT   26
#define BTN_BACK   4

// -------- PINES DE CONTRASEÑA (conectar BT / WIFI) --------
// Cada pin representa un dígito (0 o 1) del código de 4 dígitos.
// Se conectan exactamente igual que los otros botones:
// pin -> botón -> GND, con INPUT_PULLUP (presionado = LOW).
#define BTN_PIN0   13
#define BTN_PIN1   14
#define BTN_PIN2   12
#define BTN_PIN3   27

// -------- BOTON BORRAR WIFI --------
// Se conecta igual que los demas botones (pin -> boton -> GND, INPUT_PULLUP).
#define BTN_BORRAR 32

// Colores
#define NEGRO   0x0000
#define AZUL    0x04B1
#define AZUL2   0x05FA
#define BLANCO  0xFFFF

// ------------------------------------------------------------
// Texto
// ------------------------------------------------------------
void texto(const char *txt, int x, int y,
           uint16_t color = AZUL, int tam = 1) {
  tft.setTextColor(color);
  tft.setTextSize(tam);
  tft.setCursor(x, y);
  tft.print(txt);
}

// ------------------------------------------------------------
// Bloque vacío
// ------------------------------------------------------------
void bloque(int x, int y, int w, int h) {
  tft.drawRoundRect(x, y, w, h, 4, AZUL);
}

// Línea "gruesa" (2px) para que se vea más sólida/recta en la pantalla
void lineaGruesa(int x0, int y0, int x1, int y1, uint16_t color) {
  tft.drawLine(x0, y0, x1, y1, color);
  tft.drawLine(x0 + 1, y0, x1 + 1, y1, color);
  tft.drawLine(x0, y0 + 1, x1, y1 + 1, color);
}

// ------------------------------------------------------------
// Botones (mismo patrón anti-rebote de siempre)
// ------------------------------------------------------------
bool buttonPressed(int pin) {
  static bool estadoEstable[40]    = {false}; // estado ya confirmado (true = presionado)
  static bool estadoCandidato[40]  = {false}; // ultima lectura cruda del pin
  static unsigned long tCambio[40] = {0};     // cuando cambio por ultima vez la lectura cruda
  const unsigned long DEBOUNCE_MS = 30;

  if (pin < 0 || pin >= 40) return false;

  bool lectura = (digitalRead(pin) == LOW);
  unsigned long ahora = millis();

  if (lectura != estadoCandidato[pin]) {
    estadoCandidato[pin] = lectura;
    tCambio[pin] = ahora;
  }

  if ((ahora - tCambio[pin]) > DEBOUNCE_MS && estadoCandidato[pin] != estadoEstable[pin]) {
    estadoEstable[pin] = estadoCandidato[pin];
    if (estadoEstable[pin]) {
      return true; // flanco de bajada confirmado = presionado de verdad
    }
  }

  return false;
}

// ============================================================
// ESTADOS DE TEKNODE
// ============================================================
enum TekState { TEK_MENU, TEK_DETALLE, TEK_BRAZO, TEK_PASSWORD, TEK_WIFI };
TekState tekState = TEK_MENU;

// ============================================================
// MENÚ CIRCULAR GIRATORIO (5 opciones)
// ============================================================
#define MENU_CX            220
#define MENU_CY            120
#define MENU_RADIO         65
#define MENU_PUNTOS        5
#define MENU_PASO          (2.0 * PI / MENU_PUNTOS)
#define MENU_ANCLA         (PI / 2.0)   // posición fija abajo = "enmedio"
#define MENU_ANIM_INTERVAL 12
#define MENU_ANIM_VEL      0.10

const char* menuLabels[MENU_PUNTOS] = {"BRAZO", "WIFI", "DATOS", "CONFIG", "EXTRA"};
const char* menuDesc[MENU_PUNTOS] = {
  "Controla los servos del brazo robotico.",
  "Configuracion de conexion WiFi.",
  "Muestra datos y lecturas del sistema.",
  "Ajustes generales de TekNode.",
  "Funcion reservada para el futuro."
};
int menuSeleccion = 0;

float wheelOffset = MENU_ANCLA;
float wheelTarget  = MENU_ANCLA;
unsigned long lastMenuAnim = 0;

float difAngular(float a, float b) {
  float d = fmod(a - b + PI, 2.0 * PI);
  if (d < 0) d += 2.0 * PI;
  return d - PI;
}

void dibujarMenuCircular() {
  tft.fillRect(93, 26, 320 - 93, 240 - 26, NEGRO);

  for (int i = 0; i < MENU_PUNTOS; i++) {
    float ang = i * MENU_PASO + wheelOffset;
    int px = round(MENU_CX + cos(ang) * MENU_RADIO);
    int py = round(MENU_CY + sin(ang) * MENU_RADIO);

    float dist = fabs(difAngular(ang, MENU_ANCLA));
    bool enElCentro = dist < 0.15;

    lineaGruesa(MENU_CX, MENU_CY, px, py, AZUL);

    if (enElCentro) {
      tft.fillCircle(px, py, 7, AZUL2);
    } else {
      tft.drawCircle(px, py, 5, AZUL);
    }

    int anchoTexto = strlen(menuLabels[i]) * 6;
    int labelX = px - (anchoTexto / 2);
    int labelY = (py > MENU_CY) ? py + 12 : py - 16;

    if (labelX < 95) labelX = 95;
    if (labelX + anchoTexto > 316) labelX = 316 - anchoTexto;

    texto(menuLabels[i], labelX, labelY, enElCentro ? AZUL2 : AZUL, 1);
  }

  tft.fillCircle(MENU_CX, MENU_CY, 3, AZUL2);
}

void actualizarMenuCircular() {
  if (fabs(difAngular(wheelOffset, wheelTarget)) < 0.01) {
    wheelOffset = wheelTarget;
    return;
  }

  unsigned long now = millis();
  if (now - lastMenuAnim < MENU_ANIM_INTERVAL) return;
  lastMenuAnim = now;

  float dif = difAngular(wheelTarget, wheelOffset);
  float paso = (dif > 0) ? MENU_ANIM_VEL : -MENU_ANIM_VEL;

  if (fabs(dif) < MENU_ANIM_VEL) {
    wheelOffset = wheelTarget;
  } else {
    wheelOffset += paso;
  }

  dibujarMenuCircular();
}

void moverMenu(int direccion) {
  menuSeleccion = (menuSeleccion - direccion + MENU_PUNTOS) % MENU_PUNTOS;
  wheelTarget += direccion * MENU_PASO;
}

bool ruedaQuieta() {
  return fabs(difAngular(wheelOffset, wheelTarget)) < 0.01;
}

// ------------------------------------------------------------
// Pantalla de detalle genérica (WIFI, DATOS, EXTRA)
// ------------------------------------------------------------
void dibujarDetalle(int idx) {
  tft.fillScreen(NEGRO);

  tft.drawLine(0, 25, 319, 25, AZUL);
  texto("MENU", 5, 8);
  texto("TekNode MK1", 125, 7, AZUL2);

  texto(menuLabels[idx], 20, 55, AZUL2, 3);

  tft.setTextWrap(true);
  texto(menuDesc[idx], 20, 100, AZUL, 2);
  tft.setTextWrap(false);

  texto("BACK = VOLVER", 20, 210, AZUL, 2);
}

void volverAlMenu() {
  tekState = TEK_MENU;
  dibujarTekNode();
}

/* ============================================================================
   CONTRASEÑA PARA CONECTAR BLUETOOTH / WIFI
   Código de 4 dígitos binarios (0 o 1), un pin por dígito:
   BTN_PIN0 (13), BTN_PIN1 (14), BTN_PIN2 (12), BTN_PIN3 (27)
   Cada pulsación del botón correspondiente invierte ese dígito (0<->1).
   SELECT valida el código contra codigoCorrecto[].
   ============================================================================ */

int pinDigito[4]      = {BTN_PIN0, BTN_PIN1, BTN_PIN2, BTN_PIN3};
int digitoActual[4]   = {0, 0, 0, 0};
int codigoCorrecto[4] = {1, 0, 1, 1};   // <-- CAMBIA AQUI el codigo correcto
bool accesoConcedido  = false;

void drawUnDigito(int i) {
  tft.fillRect(20 + i * 60, 115, 40, 32, NEGRO);
  tft.setTextSize(3);
  tft.setTextColor(digitoActual[i] ? AZUL2 : AZUL);
  tft.setCursor(20 + i * 60, 115);
  tft.print(digitoActual[i]);
}

void drawDigitosContrasena() {
  for (int i = 0; i < 4; i++) drawUnDigito(i);
}

void drawPasswordScreen() {
  tft.fillScreen(NEGRO);

  tft.drawLine(0, 25, 319, 25, AZUL);
  texto("MENU", 5, 8);
  texto("TekNode MK1", 125, 7, AZUL2);

  texto("CONFIG", 20, 45, AZUL2, 3);
  texto("Codigo BT / WIFI", 20, 85, AZUL, 2);

  drawDigitosContrasena();

  texto("El codigo se valida solo", 20, 190, AZUL, 1);
  texto("BACK = MENU", 20, 210, AZUL, 1);
}

void validarContrasena() {
  bool ok = true;
  for (int i = 0; i < 4; i++) {
    if (digitoActual[i] != codigoCorrecto[i]) ok = false;
  }
  accesoConcedido = ok;

  tft.fillRect(20, 160, 280, 20, NEGRO);
  tft.setTextSize(2);
  if (ok) {
    tft.setTextColor(AZUL2);
    tft.setCursor(20, 160);
    tft.print("ACCESO CONCEDIDO");
    // Aqui puedes disparar la conexion real de bluetooth/wifi
    // (por ejemplo activar SoftwareSerial del modulo BT, o
    // llamar a tu funcion de conexion WiFi.begin()).
  } else {
    tft.setTextColor(AZUL);
    tft.setCursor(20, 160);
    tft.print("CODIGO INCORRECTO");
  }
}

void entrarAContrasena() {
  tekState = TEK_PASSWORD;
  for (int i = 0; i < 4; i++) {
    digitoActual[i] = (digitalRead(pinDigito[i]) == LOW) ? 1 : 0;
  }
  drawPasswordScreen();
  validarContrasena();
}

void loopContrasena() {
  bool cambio = false;

  for (int i = 0; i < 4; i++) {
    int valor = (digitalRead(pinDigito[i]) == LOW) ? 1 : 0;
    if (valor != digitoActual[i]) {
      digitoActual[i] = valor;
      drawUnDigito(i);
      cambio = true;
    }
  }

  if (cambio) {
    validarContrasena();
  }

  if (buttonPressed(BTN_BACK)) {
    volverAlMenu();
    return;
  }
}

/* ============================================================================
   WIFI — CONFIGURAR SSID / CONTRASEÑA Y CONECTAR
   Menu: SSID | CONTRASENA | CONECTAR | ESTADO
   El nombre y la contraseña se escriben con un editor de texto que
   usa las mismas 4 teclas (PREV/NEXT recorren el alfabeto, SELECT
   confirma la letra, BACK guarda y sale).
   ============================================================================ */

#define WIFI_MAX_LEN 32

char wifiSSID[WIFI_MAX_LEN + 1] = "";
char wifiPASS[WIFI_MAX_LEN + 1] = "";

enum WifiState { WIFI_MENU, WIFI_EDIT, WIFI_ESTADO };
WifiState wifiState = WIFI_MENU;

int wifiMenuSel = 0;
const char* wifiMenuItems[4] = {"SSID", "CONTRASENA", "CONECTAR", "ESTADO"};

// "<" = borrar ultima letra, luego espacio y el resto del alfabeto/numeros
const char charsetEdicion[] = "< ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.@!";
const int charsetLen = sizeof(charsetEdicion) - 1;

char editBuffer[WIFI_MAX_LEN + 1];
int editLen = 0;
int editCharIdx = 1; // arranca en espacio
char* editDestino = NULL;
bool editEsPass = false;

// -------------------- editor de texto (SSID / contraseña) --------------------

void drawEditLinea() {
  tft.fillRect(20, 80, 280, 30, NEGRO);
  tft.setTextSize(2);
  tft.setCursor(20, 80);

  tft.setTextColor(AZUL);
  for (int i = 0; i < editLen; i++) {
    tft.print(editBuffer[i]);
  }

  // letra actual, resaltada, esperando confirmar con SELECT
  tft.setTextColor(AZUL2);
  tft.print(charsetEdicion[editCharIdx]);
}

void drawEditScreen() {
  tft.fillScreen(NEGRO);
  tft.drawLine(0, 25, 319, 25, AZUL);
  texto("MENU", 5, 8);
  texto("TekNode MK1", 125, 7, AZUL2);

  texto(editEsPass ? "CONTRASENA WIFI" : "NOMBRE WIFI (SSID)", 20, 45, AZUL2, 2);

  drawEditLinea();

  texto("PREV/NEXT = letra   SELECT = ok", 20, 165, AZUL, 1);
  texto("BORRAR = borrar   BACK = guardar/salir", 20, 185, AZUL, 1);
}

void iniciarEdicionTexto(char* destino, bool esPass) {
  editDestino = destino;
  editEsPass = esPass;
  strncpy(editBuffer, destino, WIFI_MAX_LEN);
  editBuffer[WIFI_MAX_LEN] = '\0';
  editLen = strlen(editBuffer);
  editCharIdx = 2; // arranca en "A" (0="<", 1=" ", 2="A")
  drawEditScreen();
}

void loopEdicionTexto() {
  if (buttonPressed(BTN_NEXT)) {
    editCharIdx = (editCharIdx + 1) % charsetLen;
    drawEditLinea();
  }

  if (buttonPressed(BTN_PREV)) {
    editCharIdx = (editCharIdx - 1 + charsetLen) % charsetLen;
    drawEditLinea();
  }

  if (buttonPressed(BTN_BORRAR)) {
    if (editLen > 0) {
      editLen--;
      editBuffer[editLen] = '\0';
      drawEditLinea();
    }
  }

  if (buttonPressed(BTN_SELECT)) {
    char c = charsetEdicion[editCharIdx];
    if (c == '<') {
      if (editLen > 0) editLen--;
    } else if (editLen < WIFI_MAX_LEN) {
      editBuffer[editLen] = c;
      editLen++;
    }
    editBuffer[editLen] = '\0';
    editCharIdx = 1; // vuelve a espacio para la siguiente letra
    drawEditLinea();
  }

  if (buttonPressed(BTN_BACK)) {
    editBuffer[editLen] = '\0';
    strncpy(editDestino, editBuffer, WIFI_MAX_LEN);
    editDestino[WIFI_MAX_LEN] = '\0';
    wifiState = WIFI_MENU;
    drawWifiMenu();
  }
}

// -------------------- menu wifi --------------------

void drawWifiMenu() {
  tft.fillScreen(NEGRO);
  tft.drawLine(0, 25, 319, 25, AZUL);
  texto("MENU", 5, 8);
  texto("TekNode MK1", 125, 7, AZUL2);
  texto("WIFI", 20, 45, AZUL2, 3);

  for (int i = 0; i < 4; i++) {
    uint16_t color = (i == wifiMenuSel) ? AZUL2 : AZUL;
    tft.setTextSize(2);
    tft.setTextColor(color);
    tft.setCursor(20, 85 + i * 25);
    tft.print(i == wifiMenuSel ? "> " : "  ");
    tft.print(wifiMenuItems[i]);

    if (i == 0) {
      tft.print(": ");
      tft.print(strlen(wifiSSID) ? wifiSSID : "(vacio)");
    }
    if (i == 1) {
      tft.print(": ");
      tft.print(strlen(wifiPASS) ? wifiPASS : "(vacio)");
    }
  }

  texto("SELECT = entrar   BACK = MENU", 20, 210, AZUL, 1);
}

void drawWifiFaltanDatos() {
  tft.fillScreen(NEGRO);
  tft.drawLine(0, 25, 319, 25, AZUL);
  texto("MENU", 5, 8);
  texto("TekNode MK1", 125, 7, AZUL2);
  texto("WIFI - ERROR", 20, 45, AZUL2, 2);

  texto("FALTAN DATOS", 20, 90, AZUL, 2);
  tft.setTextWrap(true);
  texto("Completa el SSID y la contrasena antes de conectar", 20, 120, AZUL, 1);
  tft.setTextWrap(false);

  texto("BACK = WIFI", 20, 210, AZUL, 1);
}

void drawWifiEstado() {
  tft.fillScreen(NEGRO);
  tft.drawLine(0, 25, 319, 25, AZUL);
  texto("MENU", 5, 8);
  texto("TekNode MK1", 125, 7, AZUL2);
  texto("WIFI - ESTADO", 20, 45, AZUL2, 2);

  wl_status_t st = WiFi.status();
  tft.setTextSize(2);
  tft.setCursor(20, 90);

  if (st == WL_CONNECTED) {
    tft.setTextColor(AZUL2);
    tft.print("CONECTADO");
    tft.setTextSize(1);
    tft.setCursor(20, 120);
    tft.setTextColor(AZUL);
    tft.print("IP: ");
    tft.print(WiFi.localIP());
  } else if (st == WL_NO_SSID_AVAIL) {
    tft.setTextColor(AZUL);
    tft.print("RED NO ENCONTRADA");
  } else if (st == WL_CONNECT_FAILED) {
    tft.setTextColor(AZUL);
    tft.print("CONTRASENA INCORRECTA");
  } else {
    tft.setTextColor(AZUL);
    tft.print("NO CONECTADO");
  }

  // datos de depuracion: codigo de estado y el SSID entre corchetes
  // (los corchetes ayudan a detectar un espacio de mas al final)
  tft.setTextSize(1);
  tft.setTextColor(AZUL);
  tft.setCursor(20, 145);
  tft.print("codigo status: ");
  tft.print((int)st);
  tft.setCursor(20, 160);
  tft.print("SSID: [");
  tft.print(wifiSSID);
  tft.print("]");

  texto("BACK = WIFI", 20, 210, AZUL, 1);
}

bool intentarConectarWifi() {
  tft.fillScreen(NEGRO);
  texto("CONECTANDO...", 20, 90, AZUL2, 2);
  texto(wifiSSID, 20, 120, AZUL, 2);
  texto("BACK = cancelar", 20, 210, AZUL, 1);

  Serial.print("SSID: [");
  Serial.print(wifiSSID);
  Serial.println("]");
  Serial.print("PASS: [");
  Serial.print(wifiPASS);
  Serial.println("]");

  WiFi.mode(WIFI_STA);
  WiFi.begin(wifiSSID, wifiPASS);

  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 15000) {
    if (buttonPressed(BTN_BACK)) {
      WiFi.disconnect(true);
      Serial.println("Conexion cancelada por el usuario");
      return false; // cancelado por el usuario
    }
    Serial.print("status: ");
    Serial.println(WiFi.status());
    delay(300);
  }

  Serial.print("status final: ");
  Serial.println(WiFi.status());

  return true;
}

void entrarAWifi() {
  tekState = TEK_WIFI;
  wifiState = WIFI_MENU;
  wifiMenuSel = 0;
  drawWifiMenu();
}

void loopWifi() {
  if (wifiState == WIFI_MENU) {
    if (buttonPressed(BTN_PREV)) { wifiMenuSel = (wifiMenuSel - 1 + 4) % 4; drawWifiMenu(); }
    if (buttonPressed(BTN_NEXT)) { wifiMenuSel = (wifiMenuSel + 1) % 4; drawWifiMenu(); }

    if (buttonPressed(BTN_SELECT)) {
      if (wifiMenuSel == 0) {
        iniciarEdicionTexto(wifiSSID, false);
        wifiState = WIFI_EDIT;
      } else if (wifiMenuSel == 1) {
        iniciarEdicionTexto(wifiPASS, true);
        wifiState = WIFI_EDIT;
      } else if (wifiMenuSel == 2) {
        if (strlen(wifiSSID) == 0 || strlen(wifiPASS) == 0) {
          wifiState = WIFI_ESTADO;
          drawWifiFaltanDatos();
        } else {
          bool conectado = intentarConectarWifi();
          if (conectado) {
            wifiState = WIFI_ESTADO;
            drawWifiEstado();
          } else {
            wifiState = WIFI_MENU;
            drawWifiMenu();
          }
        }
      } else if (wifiMenuSel == 3) {
        wifiState = WIFI_ESTADO;
        drawWifiEstado();
      }
    }

    if (buttonPressed(BTN_BACK)) {
      volverAlMenu();
      return;
    }
  }
  else if (wifiState == WIFI_EDIT) {
    loopEdicionTexto();
  }
  else if (wifiState == WIFI_ESTADO) {
    if (buttonPressed(BTN_BACK)) {
      wifiState = WIFI_MENU;
      drawWifiMenu();
    }
  }
}

/* ============================================================================
   BRAZO — CONTROLADOR DE SERVOS (integrado dentro de TekNode)
   ============================================================================ */

#define NUM_SERVOS 5
#define SERVOMIN 120
#define SERVOMAX 620

int SERVO_STEP = 1;
#define SERVO_INTERVAL 15

int servoCanal[NUM_SERVOS] = {0, 1, 2, 3, 4};
int angulo[NUM_SERVOS]     = {90, 90, 90, 90, 90};

int servoMin[NUM_SERVOS] = {0, 50, 0, 0, 0};
int servoMax[NUM_SERVOS] = {180, 140, 180, 180, 180};

int linkPartner[NUM_SERVOS] = {-1, 2, 1, -1, -1};
int linkSign[NUM_SERVOS]    = {1, -1, -1, 1, 1};

enum ArmState { ARM_SELECT, ARM_MOVE };
ArmState armState = ARM_SELECT;

int servoActual = 1;
int prevAngulo = -1;
unsigned long lastServoMove = 0;

int anguloAPulso(int ang) {
  return map(ang, 5, 175, SERVOMIN, SERVOMAX);
}

void moveServoWithLink(int i, int delta) {
  int nuevoAngulo = angulo[i] + delta;
  if (nuevoAngulo < servoMin[i]) nuevoAngulo = servoMin[i];
  if (nuevoAngulo > servoMax[i]) nuevoAngulo = servoMax[i];
  angulo[i] = nuevoAngulo;
  pwm.setPWM(servoCanal[i], 0, anguloAPulso(angulo[i]));

  int j = linkPartner[i];
  if (j != -1) {
    int deltaJ = delta * linkSign[i];
    int nuevoAnguloJ = angulo[j] + deltaJ;
    if (nuevoAnguloJ < servoMin[j]) nuevoAnguloJ = servoMin[j];
    if (nuevoAnguloJ > servoMax[j]) nuevoAnguloJ = servoMax[j];
    angulo[j] = nuevoAnguloJ;
    pwm.setPWM(servoCanal[j], 0, anguloAPulso(angulo[j]));
  }
}

void drawServoNumber() {
  tft.fillRect(164, 40, 36, 24, NEGRO);
  tft.setTextSize(3);
  tft.setTextColor(AZUL2);
  tft.setCursor(164, 40);
  if (servoActual < 10) tft.print("0");
  tft.print(servoActual);
}

void drawArmSelectArrows() {
  tft.drawLine(45, 165, 55, 157, AZUL2);
  tft.drawLine(45, 165, 55, 173, AZUL2);
  tft.drawLine(203, 165, 193, 157, AZUL2);
  tft.drawLine(203, 165, 193, 173, AZUL2);
}

void drawArmSelectScreen() {
  tft.fillScreen(NEGRO);

  tft.setTextSize(3);
  tft.setTextColor(BLANCO);
  tft.setCursor(20, 40);
  tft.print("< ");
  tft.print("SERVO-");

  drawServoNumber();

  tft.setTextColor(BLANCO);
  tft.setCursor(200, 40);
  tft.print(" >");

  texto("PREV SELECT NEXT", 20, 120, BLANCO, 2);
  texto("BACK = MENU", 20, 140, BLANCO, 2);

  drawArmSelectArrows();
}

void drawAngleNumber() {
  int a = angulo[servoActual - 1];
  tft.fillRect(140, 80, 80, 16, NEGRO);
  tft.setTextSize(2);
  tft.setTextColor(AZUL2);
  tft.setCursor(140, 80);
  if (a < 100) tft.print(" ");
  if (a < 10)  tft.print(" ");
  tft.print(a);
  tft.print((char)247);
}

void drawArmMoveScreen() {
  tft.fillScreen(NEGRO);

  tft.setTextSize(3);
  tft.setTextColor(AZUL);
  tft.setCursor(20, 30);
  tft.print("SERVO-");
  tft.setTextColor(AZUL2);
  if (servoActual < 10) tft.print("0");
  tft.print(servoActual);

  texto("ANGULO: ", 20, 80, AZUL, 2);
  drawAngleNumber();

  texto("PREV + NEXT -", 20, 120, AZUL, 2);
  texto("BACK = SELECT", 20, 140, AZUL, 2);
}

void entrarABrazo() {
  tekState = TEK_BRAZO;
  armState = ARM_SELECT;
  prevAngulo = -1;
  drawArmSelectScreen();
}

void loopBrazo() {
  if (armState == ARM_SELECT) {
    if (buttonPressed(BTN_PREV)) {
      servoActual = (servoActual - 2 + NUM_SERVOS) % NUM_SERVOS + 1;
      drawServoNumber();
    }
    if (buttonPressed(BTN_NEXT)) {
      servoActual = (servoActual % NUM_SERVOS) + 1;
      drawServoNumber();
    }
    if (buttonPressed(BTN_SELECT)) {
      armState = ARM_MOVE;
      prevAngulo = -1;
      drawArmMoveScreen();
    }
    if (buttonPressed(BTN_BACK)) {
      volverAlMenu();
      return;
    }
  }

  else if (armState == ARM_MOVE) {
    int i = servoActual - 1;
    unsigned long now = millis();

    if (buttonPressed(BTN_BACK)) {
      armState = ARM_SELECT;
      drawArmSelectScreen();
      return;
    }

    if (now - lastServoMove > SERVO_INTERVAL) {
      bool changed = false;

      if (digitalRead(BTN_PREV) == LOW && angulo[i] < servoMax[i]) {
        moveServoWithLink(i, SERVO_STEP);
        changed = true;
        lastServoMove = now;
      }
      if (digitalRead(BTN_NEXT) == LOW && angulo[i] > servoMin[i]) {
        moveServoWithLink(i, -SERVO_STEP);
        changed = true;
        lastServoMove = now;
      }
      if (changed && angulo[i] != prevAngulo) {
        drawAngleNumber();
        prevAngulo = angulo[i];
      }
    }
  }
}

// ------------------------------------------------------------
// Selección desde el menú circular
// ------------------------------------------------------------
void seleccionarMenu() {
  // menuSeleccion siempre representa la opción que está
  // actualmente en el centro de la rueda.

  if (menuSeleccion == 0) {
    // BRAZO
    entrarABrazo();
  }
  else if (menuSeleccion == 1) {
    // WIFI
    entrarAWifi();
  }
  else if (menuSeleccion == 2) {
    // DATOS
    tekState = TEK_DETALLE;
    dibujarDetalle(2);
  }
  else if (menuSeleccion == 3) {
    // CONFIG -> pantalla de contraseña BT / WIFI
    entrarAContrasena();
  }
  else if (menuSeleccion == 4) {
    // EXTRA
    tekState = TEK_DETALLE;
    dibujarDetalle(4);
  }
}

// ------------------------------------------------------------
// Interfaz principal
// ------------------------------------------------------------
void dibujarTekNode() {
  tft.fillScreen(NEGRO);

  tft.drawLine(0, 25, 319, 25, AZUL);
  texto("MENU", 5, 8);
  texto("TekNode MK1", 125, 7, AZUL2);

  tft.drawLine(92, 26, 92, 239, AZUL);
  texto("USER", 8, 34, AZUL2);
  bloque(8, 48, 70, 20);
  bloque(8, 88, 70, 20);
  bloque(8, 128, 70, 20);
  bloque(8, 168, 70, 20);

  dibujarMenuCircular();
}

// ------------------------------------------------------------
// SETUP
// ------------------------------------------------------------
void setup() {
  Serial.begin(115200);

  pinMode(BTN_PREV, INPUT_PULLUP);
  pinMode(BTN_SELECT, INPUT_PULLUP);
  pinMode(BTN_NEXT, INPUT_PULLUP);
  pinMode(BTN_BACK, INPUT_PULLUP);

  pinMode(BTN_PIN0, INPUT_PULLUP);
  pinMode(BTN_PIN1, INPUT_PULLUP);
  pinMode(BTN_PIN2, INPUT_PULLUP);
  pinMode(BTN_PIN3, INPUT_PULLUP);

  pinMode(BTN_BORRAR, INPUT_PULLUP);

  SPI.begin(18, -1, 23, TFT_CS);
  Wire.begin(); // I2C por defecto en ESP32: SDA=21, SCL=22

  tft.init(240, 320);
  tft.setRotation(1);

  pwm.begin();
  pwm.setPWMFreq(50);
  for (int i = 0; i < NUM_SERVOS; i++) {
    pwm.setPWM(servoCanal[i], 0, anguloAPulso(angulo[i]));
  }

  dibujarTekNode();
}

// ------------------------------------------------------------
// LOOP
// ------------------------------------------------------------
void loop() {

  if (tekState == TEK_MENU) {
    if (buttonPressed(BTN_PREV)) moverMenu(-1);
    if (buttonPressed(BTN_NEXT)) moverMenu(1);

    if (ruedaQuieta() && buttonPressed(BTN_SELECT)) {
      seleccionarMenu();
      return;
    }

    actualizarMenuCircular();
  }
  else if (tekState == TEK_DETALLE) {
    if (buttonPressed(BTN_BACK)) volverAlMenu();
  }
  else if (tekState == TEK_BRAZO) {
    loopBrazo();
  }
  else if (tekState == TEK_PASSWORD) {
    loopContrasena();
  }
  else if (tekState == TEK_WIFI) {
    loopWifi();
  }
}
