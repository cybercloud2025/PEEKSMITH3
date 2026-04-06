/*
  ╔══════════════════════════════════════════════════════╗
  ║          PEEKSMITH 3 CLONE — LilyGo T-QT Pro S3     ║
  ║          Protocolo BLE: 0xFFE0 / 0xFFE1             ║
  ║          Pantalla: 128x128 GC9107                    ║
  ╚══════════════════════════════════════════════════════╝
  
  REGLAS DE ORO:
  - Identico al PeekSmith 3 en nombre y protocolo BLE
  - Botones: GPIO 0 (Arriba) | GPIO 47 (Abajo)
  - Apagado: Pulsacion larga (3s) en Boton 0
  - Sin motor de vibracion (preparado para añadir en GPIO 10)
*/

#include <TFT_eSPI.h>
#include <SPI.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <esp_sleep.h>
#include <Preferences.h>

// ============================================================
// CONFIGURACION DE PINES - LilyGo T-QT Pro S3
// ============================================================
#define BTN_UP       0     // GPIO 0  - Boton superior
#define BTN_DOWN     47    // GPIO 47 - Boton inferior
#define VIBRO_PIN    10    // GPIO 10 - Motor vibracion (opcional)
#define BAT_ADC_PIN  4     // GPIO 4  - Lectura bateria

// ============================================================
// BLE UUIDs — CLON EXACTO DEL PEEKSMITH 3
// ============================================================
#define PEEKSMITH_NAME          "PEEKSMITH-3"
#define BLE_SERVICE_UUID        "0000FFE0-0000-1000-8000-00805F9B34FB"
#define BLE_CHAR_FFE1_UUID      "0000FFE1-0000-1000-8000-00805F9B34FB"  // TX/RX Principal
#define BLE_CHAR_FFE2_UUID      "0000FFE2-0000-1000-8000-00805F9B34FB"  // Notificaciones
#define BLE_CHAR_FFE3_UUID      "0000FFE3-0000-1000-8000-00805F9B34FB"  // Control
#define BLE_CHAR_FFFF_UUID      "0000FFFF-0000-1000-8000-00805F9B34FB"  // Estado

// ============================================================
// COLORES (Paleta oscura como el original)
// ============================================================
#define COL_BG        TFT_BLACK
#define COL_TEXT      TFT_WHITE
#define COL_ACCENT    0x07FF    // Cyan vibrante
#define COL_WARN      0xFD20    // Naranja
#define COL_SUCCESS   0x07E0    // Verde
#define COL_DIM       0x4228    // Gris oscuro

// ============================================================
// ESTADO GLOBAL
// ============================================================
TFT_eSPI tft = TFT_eSPI();
Preferences prefs;

enum AppState { STATE_IDLE, STATE_CONNECTED, STATE_MESSAGE, STATE_MENU, STATE_SLEEPING };
AppState currentState = STATE_IDLE;

BLEServer*          pServer         = nullptr;
BLECharacteristic*  pCharFFE1       = nullptr;
BLECharacteristic*  pCharFFE2       = nullptr;
BLECharacteristic*  pCharFFE3       = nullptr;
BLECharacteristic*  pCharFFFF       = nullptr;

bool     bleConnected    = false;
bool     bleWasConnected = false;
String   currentMessage  = "";
String   pendingMessage  = "";
bool     newMessageReady = false;

// ============================================================
// BOTONES: Deteccion de pulsacion corta y larga
// ============================================================
unsigned long btn0PressTime  = 0;
unsigned long btn47PressTime = 0;
bool          btn0Held       = false;
bool          btn47Held      = false;
bool          btn0WasDown    = false;
bool          btn47WasDown   = false;

#define LONG_PRESS_MS  3000   // 3s para apagado
#define SHORT_PRESS_MS  80    // Debounce

// ============================================================
// BATERIA
// ============================================================
int  batteryPercent  = 0;
unsigned long lastBatRead = 0;

// ============================================================
// CALLBACKS BLE
// ============================================================
class PeekSmithServerCB : public BLEServerCallbacks {
  void onConnect(BLEServer* pSvr) override {
    bleConnected = true;
    Serial.println("[BLE] Dispositivo conectado");
    drawConnectedScreen();
  }
  void onDisconnect(BLEServer* pSvr) override {
    bleConnected    = false;
    bleWasConnected = true;
    Serial.println("[BLE] Dispositivo desconectado");
    // Reiniciar advertising
    BLEDevice::startAdvertising();
    drawIdleScreen();
  }
};

class PeekSmithCharCB : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* pChar) override {
    std::string val = pChar->getValue();
    if (val.length() > 0) {
      pendingMessage = String(val.c_str());
      newMessageReady = true;
      Serial.print("[BLE] Recibido: ");
      Serial.println(pendingMessage);
    }
  }
};

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n[PEEKSMITH CLONE] Iniciando...");

  // Botones
  pinMode(BTN_UP,   INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(VIBRO_PIN, OUTPUT);
  digitalWrite(VIBRO_PIN, LOW);

  // Pantalla
  tft.init();
  tft.setRotation(0);         // 128x128 vertical
  tft.fillScreen(COL_BG);

  // Splash de arranque
  drawBootScreen();
  delay(1200);

  // BLE
  initBLE();

  // Bateria (primera lectura)
  readBattery();

  // Pantalla de espera
  drawIdleScreen();

  Serial.println("[PEEKSMITH CLONE] Listo!");
}

// ============================================================
// LOOP PRINCIPAL
// ============================================================
void loop() {
  handleButtons();

  // Bateria cada 30s
  if (millis() - lastBatRead > 30000) readBattery();

  // Nuevo mensaje recibido
  if (newMessageReady) {
    newMessageReady = false;
    currentMessage  = pendingMessage;
    currentState    = STATE_MESSAGE;
    showMessage(currentMessage);
  }

  // Reconexion BLE
  if (!bleConnected && bleWasConnected) {
    bleWasConnected = false;
    currentState    = STATE_IDLE;
    drawIdleScreen();
  }

  delay(20);
}

// ============================================================
// INICIALIZAR BLE
// ============================================================
void initBLE() {
  // Nombre unico con los ultimos bytes de la MAC
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_BT);
  char devName[20];
  snprintf(devName, sizeof(devName), "PEEKSMITH-%02X%02X%02X", mac[3], mac[4], mac[5]);

  BLEDevice::init(devName);
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new PeekSmithServerCB());

  // --- Servicio 0xFFE0 ---
  BLEService* pService = pServer->createService(BLE_SERVICE_UUID);

  // Caracteristica FFE1 (Principal: NOTIFY + WRITE)
  pCharFFE1 = pService->createCharacteristic(
    BLE_CHAR_FFE1_UUID,
    BLECharacteristic::PROPERTY_READ   |
    BLECharacteristic::PROPERTY_NOTIFY |
    BLECharacteristic::PROPERTY_WRITE_NR
  );
  pCharFFE1->addDescriptor(new BLE2902());
  pCharFFE1->setCallbacks(new PeekSmithCharCB());
  pCharFFE1->setValue("PEEKSMITH_READY");

  // Caracteristica FFE2
  pCharFFE2 = pService->createCharacteristic(
    BLE_CHAR_FFE2_UUID,
    BLECharacteristic::PROPERTY_NOTIFY |
    BLECharacteristic::PROPERTY_WRITE_NR
  );
  pCharFFE2->addDescriptor(new BLE2902());
  pCharFFE2->setCallbacks(new PeekSmithCharCB());

  // Caracteristica FFE3
  pCharFFE3 = pService->createCharacteristic(
    BLE_CHAR_FFE3_UUID,
    BLECharacteristic::PROPERTY_READ   |
    BLECharacteristic::PROPERTY_NOTIFY |
    BLECharacteristic::PROPERTY_WRITE_NR
  );
  pCharFFE3->addDescriptor(new BLE2902());
  pCharFFE3->setCallbacks(new PeekSmithCharCB());

  // Caracteristica FFFF
  pCharFFFF = pService->createCharacteristic(
    BLE_CHAR_FFFF_UUID,
    BLECharacteristic::PROPERTY_READ   |
    BLECharacteristic::PROPERTY_NOTIFY |
    BLECharacteristic::PROPERTY_WRITE_NR
  );
  pCharFFFF->addDescriptor(new BLE2902());
  pCharFFFF->setCallbacks(new PeekSmithCharCB());

  pService->start();

  // Advertising
  BLEAdvertising* pAdv = BLEDevice::getAdvertising();
  pAdv->addServiceUUID(BLE_SERVICE_UUID);
  pAdv->setScanResponse(true);
  pAdv->setMinPreferred(0x06);
  BLEDevice::startAdvertising();

  Serial.print("[BLE] Anunciando como: ");
  Serial.println(devName);
}

// ============================================================
// DIBUJAR PANTALLA DE ARRANQUE
// ============================================================
void drawBootScreen() {
  tft.fillScreen(COL_BG);

  // Logo / marco superior
  tft.drawRoundRect(4, 4, 120, 120, 8, COL_ACCENT);
  tft.drawRoundRect(6, 6, 116, 116, 6, 0x0410); // Sombra interna

  // Titulo
  tft.setTextColor(COL_ACCENT);
  tft.setTextSize(2);
  tft.setCursor(8, 20);
  tft.print("PEEK");
  tft.setTextColor(TFT_WHITE);
  tft.print("SMITH");

  tft.setTextColor(COL_DIM);
  tft.setTextSize(1);
  tft.setCursor(36, 46);
  tft.print("CLONE v1.0");

  // Separador
  tft.drawFastHLine(10, 57, 108, COL_DIM);

  // Icono BLE
  tft.setTextColor(COL_ACCENT);
  tft.setTextSize(1);
  tft.setCursor(55, 66);
  tft.print("BLE");

  tft.setTextColor(COL_DIM);
  tft.setCursor(22, 82);
  tft.print("Iniciando...");

  // Barra de progreso animada
  for (int i = 0; i <= 100; i += 5) {
    int barW = (i * 96) / 100;
    tft.fillRoundRect(16, 100, barW, 8, 3, COL_ACCENT);
    delay(20);
  }
}

// ============================================================
// PANTALLA IDLE (esperando conexion)
// ============================================================
void drawIdleScreen() {
  currentState = STATE_IDLE;
  tft.fillScreen(COL_BG);

  // Estado BLE
  tft.setTextColor(COL_DIM);
  tft.setTextSize(1);
  tft.setCursor(8, 8);
  tft.print("NO CONECTADO");

  // Icono de bluetooth grande (simulado con texto)
  tft.setTextColor(COL_ACCENT);
  tft.setTextSize(4);
  tft.setCursor(44, 32);
  tft.print(">");

  // Instruccion
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(1);
  tft.setCursor(12, 78);
  tft.print("Abre la app y");
  tft.setCursor(14, 90);
  tft.print("conecta el BLE");

  // Bateria
  drawBatteryIcon();

  // Separador inferior
  tft.drawFastHLine(0, 118, 128, COL_DIM);
  tft.setTextColor(COL_DIM);
  tft.setTextSize(1);
  tft.setCursor(8, 120);
  tft.print("PEEKSMITH CLONE");
}

// ============================================================
// PANTALLA CONECTADO
// ============================================================
void drawConnectedScreen() {
  currentState = STATE_CONNECTED;
  tft.fillScreen(COL_BG);

  tft.setTextColor(COL_SUCCESS);
  tft.setTextSize(1);
  tft.setCursor(8, 8);
  tft.print("CONECTADO");

  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(2);
  tft.setCursor(8, 40);
  tft.print("Listo...");

  tft.setTextColor(COL_DIM);
  tft.setTextSize(1);
  tft.setCursor(8, 65);
  tft.print("Esperando datos");

  drawBatteryIcon();
}

// ============================================================
// MOSTRAR MENSAJE (la funcion "PEEK" principal)
// ============================================================
void showMessage(String msg) {
  tft.fillScreen(COL_BG);
  msg.trim();

  // Calcular tamano de fuente automaticamente segun longitud
  int len = msg.length();
  uint8_t textSize;
  int startY;

  if (len <= 4) {
    textSize = 5;
    startY   = 30;
  } else if (len <= 8) {
    textSize = 4;
    startY   = 35;
  } else if (len <= 14) {
    textSize = 3;
    startY   = 45;
  } else if (len <= 24) {
    textSize = 2;
    startY   = 50;
  } else {
    textSize = 1;
    startY   = 8;
  }

  // Texto del mensaje
  tft.setTextWrap(true);
  tft.setTextColor(TFT_WHITE);
  tft.setTextSize(textSize);
  tft.setCursor(4, startY);
  tft.print(msg);

  // Indicador de estado
  tft.setTextColor(COL_SUCCESS);
  tft.setTextSize(1);
  tft.setCursor(8, 118);
  tft.print("OK");

  drawBatteryIcon();

  Serial.print("[DISPLAY] Mostrando: ");
  Serial.println(msg);
}

// ============================================================
// ICONO DE BATERIA (esquina superior derecha)
// ============================================================
void drawBatteryIcon() {
  readBattery();
  int bx = 100, by = 4;
  // Marco
  tft.drawRect(bx, by, 22, 10, COL_DIM);
  tft.fillRect(bx + 22, by + 3, 2, 4, COL_DIM); // Polo +

  // Relleno segun porcentaje
  uint16_t col = (batteryPercent > 40) ? COL_SUCCESS : COL_WARN;
  int fillW = (batteryPercent * 20) / 100;
  if (fillW > 0) tft.fillRect(bx + 1, by + 1, fillW, 8, col);

  // Porcentaje
  tft.setTextColor(COL_DIM);
  tft.setTextSize(1);
  tft.setCursor(bx - 20, by + 1);
  tft.print(batteryPercent);
  tft.print("%");
}

// ============================================================
// LEER BATERIA
// ============================================================
void readBattery() {
  lastBatRead = millis();
  int raw = analogRead(BAT_ADC_PIN);
  // El T-QT Pro usa divisor 1:2, Vref = 3.3V
  float voltage = (raw / 4095.0) * 3.3 * 2.0;
  // Li-Po: 4.2V = 100%, 3.3V = 0%
  batteryPercent = constrain((int)((voltage - 3.3) / 0.9 * 100.0), 0, 100);
}

// ============================================================
// GESTION DE BOTONES
// ============================================================
void handleButtons() {
  unsigned long now = millis();

  // --- Boton UP (GPIO 0) ---
  bool up = (digitalRead(BTN_UP) == LOW);
  if (up && !btn0WasDown) {
    btn0PressTime = now;
    btn0Held      = false;
  }
  if (up && !btn0Held && (now - btn0PressTime > LONG_PRESS_MS)) {
    btn0Held = true;
    goToSleep();   // Apagado por pulsacion larga
  }
  if (!up && btn0WasDown && !btn0Held && (now - btn0PressTime > SHORT_PRESS_MS)) {
    onButtonUpShort();
  }
  btn0WasDown = up;

  // --- Boton DOWN (GPIO 47) ---
  bool dn = (digitalRead(BTN_DOWN) == LOW);
  if (dn && !btn47WasDown) {
    btn47PressTime = now;
    btn47Held      = false;
  }
  if (!dn && btn47WasDown && !btn47Held && (now - btn47PressTime > SHORT_PRESS_MS)) {
    onButtonDownShort();
  }
  btn47WasDown = dn;
}

// ============================================================
// ACCIONES DE BOTONES
// ============================================================
void onButtonUpShort() {
  Serial.println("[BTN] Arriba (corto)");
  if (currentState == STATE_MESSAGE) {
    drawConnectedScreen(); // Volver a espera
    currentState = STATE_CONNECTED;
  }
}

void onButtonDownShort() {
  Serial.println("[BTN] Abajo (corto)");
  // Reenviar el ultimo mensaje si hay uno guardado
  if (currentMessage.length() > 0 && currentState != STATE_MESSAGE) {
    showMessage(currentMessage);
    currentState = STATE_MESSAGE;
  }
}

// ============================================================
// APAGADO (DEEP SLEEP)
// ============================================================
void goToSleep() {
  Serial.println("[POWER] Entrando en Deep Sleep...");

  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_DIM);
  tft.setTextSize(1);
  tft.setCursor(28, 55);
  tft.println("Apagando...");
  delay(800);

  // Apagar pantalla
  tft.fillScreen(COL_BG);

  // Despertar al pulsar GPIO 0
  esp_sleep_enable_ext0_wakeup((gpio_num_t)BTN_UP, LOW);
  esp_deep_sleep_start();
}
