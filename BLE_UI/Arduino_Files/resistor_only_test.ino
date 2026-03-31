#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <SPI.h>

constexpr float DECIMAL_OFF_TOUCH = 0.1f;
constexpr uint8_t NUM_ROWS = 8;
constexpr uint8_t NUM_COLS = 8;
volatile uint32_t counter = 0;

constexpr int PIN_CS_EXPANDER  = 4;
constexpr int PIN_CS_TOUCH     = 5;
constexpr int PIN_SPI_MOSI     = 23;
constexpr int PIN_SPI_MISO     = 19;
constexpr int PIN_SPI_SCK      = 18;

// MCP23S18 (A2:A0 tied low).
constexpr uint8_t MCP23S18_OPCODE_WRITE = 0x40;
constexpr uint8_t MCP23S18_REG_IODIRA   = 0x00; // GPA direction (N1..N8)
constexpr uint8_t MCP23S18_REG_IODIRB   = 0x01; // GPB direction (P1..P8)
constexpr uint8_t MCP23S18_REG_IOCON    = 0x0A;
constexpr uint8_t MCP23S18_REG_OLATA    = 0x14;
constexpr uint8_t MCP23S18_REG_OLATB    = 0x15;
constexpr uint8_t MCP23S18_IOCON_VALUE  = 0b00101000; // HAEN=1, SEQOP=1

static BLEUUID serviceUUID("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
static BLEUUID rxCharUUID ("6E400002-B5A3-F393-E0A9-E50E24DCCA9E");
static BLEUUID txCharUUID ("6E400003-B5A3-F393-E0A9-E50E24DCCA9E");

BLEServer *pServer = nullptr;
BLECharacteristic *pRxChar = nullptr;
BLECharacteristic *pTxChar = nullptr;
uint64_t currentBits = 0;
uint64_t currentAppTimestamp = 0; // ms since epoch from iOS payload
uint64_t ackTimestamp = 0;
bool deviceConnected = false;
bool pendingAck = false;
char logBuf[128] = {0};

uint8_t expanderRowsN = 0xFF; // GPA0..7 => N1..N8, active-low (0 = MOSFET ON)
uint8_t expanderColsP = 0xFF; // GPB0..7 => P1..P8, active-low (0 = MOSFET ON)
SPISettings expanderSpi(8000000, MSBFIRST, SPI_MODE0);

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *) override { deviceConnected = true; }
  void onDisconnect(BLEServer *s) override {
    deviceConnected = false;
    s->startAdvertising();
  }
};

class RxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String v = c->getValue();
    bool haveBits = false;
    uint64_t bits = currentBits;
    uint64_t ts = currentAppTimestamp;

    if (v.length() >= 8) {
      memcpy(&bits, v.c_str(), sizeof(uint64_t));
      haveBits = true;
    }
    if (v.length() >= 16) {
      memcpy(&ts, v.c_str() + 8, sizeof(uint64_t));
    }

    noInterrupts();
    if (haveBits) currentBits = bits;
    currentAppTimestamp = ts;
    ackTimestamp = ts;
    pendingAck = true; // echo after this pattern has been applied on outputs
    interrupts();
  }
};

void selectExpander() {
  digitalWrite(PIN_CS_TOUCH, HIGH);
  digitalWrite(PIN_CS_EXPANDER, LOW);
}

void writeExpanderReg(uint8_t reg, uint8_t value);
void initExpander();
void setAllMosfetsOff();
void setColumn(uint8_t col, bool on);
void setRow(uint8_t row, bool on);

void setup() {
  Serial.begin(115200);
  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);
  pinMode(PIN_CS_EXPANDER, OUTPUT);
  pinMode(PIN_CS_TOUCH, OUTPUT);
  digitalWrite(PIN_CS_EXPANDER, HIGH);
  digitalWrite(PIN_CS_TOUCH, HIGH);

  initExpander();

  BLEDevice::init("ESP32C6-BLE-UI");
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new ServerCallbacks());
  BLEService *svc = pServer->createService(serviceUUID);
  pRxChar = svc->createCharacteristic(
      rxCharUUID,
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  pRxChar->setCallbacks(new RxCallbacks());
  pTxChar = svc->createCharacteristic(txCharUUID, BLECharacteristic::PROPERTY_NOTIFY);
  pTxChar->addDescriptor(new BLE2902());
  svc->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(serviceUUID);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  adv->setMinPreferred(0x12);
  BLEDevice::startAdvertising();

  Serial.println("Resistor-only test ready.");
}

void loop() {
  static bool applied = false;
  static unsigned long lastLog = 0;
  uint64_t timestampSnapshot;
  bool shouldAck;
  noInterrupts();
  timestampSnapshot = ackTimestamp;
  shouldAck = pendingAck;
  pendingAck = false;
  interrupts();

  if (!applied) {
    // Force all outputs off, then enable only row0/col0 (N1/P1).
    selectExpander();
    expanderRowsN = 0xFF;
    expanderColsP = 0xFF;
    expanderRowsN &= ~(1u << 0); // N1 ON (active low)
    expanderColsP &= ~(1u << 0); // P1 ON (active low)
    writeExpanderReg(MCP23S18_REG_OLATA, expanderRowsN);
    writeExpanderReg(MCP23S18_REG_OLATB, expanderColsP);
    applied = true;
  }

  if (shouldAck && deviceConnected && pTxChar) {
    uint8_t payload[8];
    memcpy(payload, &timestampSnapshot, sizeof(uint64_t));
    pTxChar->setValue(payload, sizeof(payload));
    pTxChar->notify();
  }

  // periodic log every 2s
  if (deviceConnected && pTxChar && (millis() - lastLog) > 2000) {
    lastLog = millis();
    snprintf(logBuf, sizeof(logBuf), "Resistor steady: row0,col0 ON; rows=0x%02X cols=0x%02X", expanderRowsN, expanderColsP);
    size_t len = strnlen(logBuf, sizeof(logBuf));
    uint8_t buf[1 + 128];
    buf[0] = 0xEE;
    memcpy(buf + 1, logBuf, len);
    pTxChar->setValue(buf, 1 + len);
    pTxChar->notify();
  }

  delay(10);
}

void writeExpanderReg(uint8_t reg, uint8_t value) {
  selectExpander();
  SPI.beginTransaction(expanderSpi);
  SPI.transfer(MCP23S18_OPCODE_WRITE);
  SPI.transfer(reg);
  SPI.transfer(value);
  SPI.endTransaction();
  digitalWrite(PIN_CS_EXPANDER, HIGH);
}

void initExpander() {
  writeExpanderReg(MCP23S18_REG_IOCON, MCP23S18_IOCON_VALUE);
  writeExpanderReg(MCP23S18_REG_OLATA, 0xFF); // N1..N8 off
  writeExpanderReg(MCP23S18_REG_OLATB, 0xFF); // P1..P8 off
  writeExpanderReg(MCP23S18_REG_IODIRA, 0x00); // GPA outputs
  writeExpanderReg(MCP23S18_REG_IODIRB, 0x00); // GPB outputs
  expanderRowsN = 0xFF;
  expanderColsP = 0xFF;
}
