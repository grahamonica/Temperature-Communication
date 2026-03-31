// Main test: drives touch + resistor matrix with BLE-controlled pattern.
// BLE payload:
//   bytes 0..7  = 8x8 row-major enable bitfield (bit 0 = row0,col0)
//   bytes 8..15 = app timestamp in ms since epoch (optional; parsed for compatibility)

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <SPI.h>

// ---------------- Constants ----------------
constexpr float DECIMAL_ON_TOUCH  = 0.2f;   // duty fraction when touched
constexpr float DECIMAL_OFF_TOUCH = 0.1f;   // duty fraction when not touched
constexpr uint8_t NUM_ROWS = 8;
constexpr uint8_t NUM_COLS = 8;
volatile uint32_t counter = 0;
constexpr uint16_t TOUCH_THRESHOLD = 2000;  // kept for tuning hooks; status bytes are already thresholded

// ESP32-C6 pinout from schematic.
constexpr int PIN_CS_EXPANDER  = 4;   // CS_EXP
constexpr int PIN_CS_TOUCH     = 5;   // CS_TOUCH
constexpr int PIN_SPI_MOSI     = 23;
constexpr int PIN_SPI_MISO     = 19;
constexpr int PIN_SPI_SCK      = 18;
constexpr int PIN_TOUCH_CHANGE = 21;  // optional interrupt, not required for polling loop
constexpr int PIN_TOUCH_DRDY   = 20;  // touch IC DRDY

// MCP23S18 (A2:A0 = 0, so opcode is 0x40/0x41).
constexpr uint8_t MCP23S18_OPCODE_WRITE = 0x40;
constexpr uint8_t MCP23S18_REG_IODIRA   = 0x00;  // GPA direction (N1..N8)
constexpr uint8_t MCP23S18_REG_IODIRB   = 0x01;  // GPB direction (P1..P8)
constexpr uint8_t MCP23S18_REG_IOCON    = 0x0A;  // BANK=0 address map
constexpr uint8_t MCP23S18_REG_OLATA    = 0x14;  // output latch GPA
constexpr uint8_t MCP23S18_REG_OLATB    = 0x15;  // output latch GPB
constexpr uint8_t MCP23S18_IOCON_VALUE  = 0b00101000; // HAEN=1, SEQOP=1

// AT42QT2640 touch status register range.
constexpr uint8_t TOUCH_REG_DETECT_BASE = 0x06;   // Detect Status Y0
constexpr uint8_t TOUCH_REG_DETECT_COUNT = 8;     // Y0..Y7 => keys 0..63
constexpr uint16_t TOUCH_ADDR_DEVICE_ID = 0x000;
constexpr uint16_t TOUCH_INTERBYTE_MIN_US = 100;  // Datasheet: wait >=100us before checking DRDY
constexpr uint16_t TOUCH_DRDY_TIMEOUT_US = 6000;
constexpr uint8_t TOUCH_READ_FLAG = 0x80;         // Header byte 2 bit7 = 1 for read

// ---------------- BLE state ----------------
static BLEUUID serviceUUID("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
static BLEUUID rxCharUUID ("6E400002-B5A3-F393-E0A9-E50E24DCCA9E");
static BLEUUID txCharUUID ("6E400003-B5A3-F393-E0A9-E50E24DCCA9E");

BLEServer *pServer = nullptr;
BLECharacteristic *pRxChar = nullptr;
uint64_t currentBits = 0;
uint64_t currentAppTimestamp = 0;
bool deviceConnected = false;
unsigned long lastMsgMs = 0;

// ---------------- Touch buffer ----------------
bool touchMatrix[NUM_ROWS][NUM_COLS]; // true if touched
uint8_t expanderRowsN = 0xFF; // GPA0..7 => N1..N8, active-low (0 = MOSFET ON)
uint8_t expanderColsP = 0xFF; // GPB0..7 => P1..P8, active-low (0 = MOSFET ON)
uint32_t touchLastTransferUs = 0;
uint32_t touchReadCrcFailCount = 0;
uint32_t touchReadTimeoutCount = 0;
bool touchLinkReady = false;

SPISettings expanderSpi(8000000, MSBFIRST, SPI_MODE0);
SPISettings touchSpi(1000000, MSBFIRST, SPI_MODE3); // QT2640 requires idle-high clock

// ---------------- Forward declarations ----------------
void selectExpander();
void initExpander();
void writeExpanderReg(uint8_t reg, uint8_t value);
void setAllMosfetsOff();
void readTouchMatrix();
void setColumn(uint8_t col, bool on);
void setRow(uint8_t row, bool on);
bool bitAt(uint8_t row, uint8_t col, uint64_t bits);
bool touchWaitReady(uint32_t timeoutUs = TOUCH_DRDY_TIMEOUT_US);
uint8_t touchTransferByte(uint8_t tx, bool &timedOut);
uint16_t touchCrc16Fold(uint16_t crc, uint8_t data);
bool touchReadBlock(uint16_t addr, uint16_t len, uint8_t *outData);
bool touchSyncCommunications(uint32_t timeoutMs = 800);

// ---------------- BLE callbacks ----------------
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
    if (v.length() == 0) return;
    if (v.length() >= 8) {
      memcpy(&currentBits, v.c_str(), sizeof(uint64_t));
    }
    if (v.length() >= 16) {
      memcpy(&currentAppTimestamp, v.c_str() + 8, sizeof(uint64_t));
    }
    lastMsgMs = millis();
  }
};

// ---------------- Setup ----------------
void setup() {
  Serial.begin(115200);
  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);
  pinMode(PIN_CS_EXPANDER, OUTPUT);
  pinMode(PIN_CS_TOUCH, OUTPUT);
  pinMode(PIN_TOUCH_DRDY, INPUT_PULLUP);
  pinMode(PIN_TOUCH_CHANGE, INPUT_PULLUP);
  digitalWrite(PIN_CS_EXPANDER, HIGH);
  digitalWrite(PIN_CS_TOUCH, HIGH);
  randomSeed((uint32_t)micros());

  initExpander();
  touchLinkReady = touchSyncCommunications();
  if (!touchLinkReady) {
    Serial.println("QT2640 sync failed; touch data may be invalid.");
  }

  BLEDevice::init("ESP32C6-BLE-UI");
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new ServerCallbacks());

  BLEService *svc = pServer->createService(serviceUUID);
  pRxChar = svc->createCharacteristic(
      rxCharUUID,
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  pRxChar->setCallbacks(new RxCallbacks());
  svc->createCharacteristic(txCharUUID, BLECharacteristic::PROPERTY_NOTIFY)
      ->addDescriptor(new BLE2902());
  svc->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(serviceUUID);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  adv->setMinPreferred(0x12);
  BLEDevice::startAdvertising();

  Serial.println("Main test ready. Advertising...");
}

// ---------------- Loop scheduler (100 ms frame) ----------------
void loop() {
  static uint32_t frameStartMs = 0;
  static bool ranZeroMsPhase = false;
  static uint8_t colIndex = 0;
  static uint32_t nextColStepMs = 0;

  if (frameStartMs == 0) {
    frameStartMs = millis();
    nextColStepMs = frameStartMs + 10;
  }

  uint32_t now = millis();
  uint32_t phase = now - frameStartMs;

  if (phase >= 100) {
    // Keep frame aligned even if loop jitter skips one or more frames.
    frameStartMs += (phase / 100) * 100;
    ranZeroMsPhase = false;
    colIndex = 0;
    nextColStepMs = frameStartMs + 10;
    now = millis();
    phase = now - frameStartMs;
  }

  if (!ranZeroMsPhase) {
    setAllMosfetsOff();     // "Turn col 8 vals off"
    readTouchMatrix();      // keyscan
    Serial.println(counter);
    ranZeroMsPhase = true;
  }

  if (phase < 10 || phase >= 100 || now < nextColStepMs) {
    return;
  }

  // 10 ms ... 99 ms: drive one column step each 1 ms.
  nextColStepMs = now + 1;
  if (colIndex == 0) {
    counter = 0;
  }

  uint64_t bitsSnapshot;
  noInterrupts();
  bitsSnapshot = currentBits;
  interrupts();

  bool colVals[NUM_ROWS];
  for (uint8_t row = 0; row < NUM_ROWS; ++row) {
    colVals[row] = bitAt(row, colIndex, bitsSnapshot);
  }

  setAllMosfetsOff();
  setColumn(colIndex, true);

  for (uint8_t row = 0; row < NUM_ROWS; ++row) {
    if (!colVals[row]) continue;
    ++counter;
    float p = touchMatrix[row][colIndex] ? DECIMAL_ON_TOUCH : DECIMAL_OFF_TOUCH;
    if (random(1000) < (long)(p * 1000.0f)) {
      setRow(row, true);
    }
  }

  colIndex = (colIndex + 1) % NUM_COLS;
}

// ---------------- Helpers ----------------
bool bitAt(uint8_t row, uint8_t col, uint64_t bits) {
  uint8_t idx = row * NUM_COLS + col;
  return bits & (uint64_t(1) << idx);
}

void selectExpander() {
  digitalWrite(PIN_CS_TOUCH, HIGH);
  digitalWrite(PIN_CS_EXPANDER, LOW);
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
  // Safe startup: load OFF latches first, then make pins outputs.
  writeExpanderReg(MCP23S18_REG_IOCON, MCP23S18_IOCON_VALUE);
  writeExpanderReg(MCP23S18_REG_OLATA, 0xFF); // N1..N8 off (Hi-Z)
  writeExpanderReg(MCP23S18_REG_OLATB, 0xFF); // P1..P8 off (Hi-Z)
  writeExpanderReg(MCP23S18_REG_IODIRA, 0x00); // GPA outputs
  writeExpanderReg(MCP23S18_REG_IODIRB, 0x00); // GPB outputs
  expanderRowsN = 0xFF;
  expanderColsP = 0xFF;
}

bool touchWaitReady(uint32_t timeoutUs) {
  // Required by datasheet: wait >=100 us after previous transfer before checking DRDY.
  while ((uint32_t)(micros() - touchLastTransferUs) < TOUCH_INTERBYTE_MIN_US) {
    // spin
  }

  uint32_t start = micros();
  while (digitalRead(PIN_TOUCH_DRDY) == LOW) {
    if ((micros() - start) > timeoutUs) return false;
  }
  return true;
}

uint8_t touchTransferByte(uint8_t tx, bool &timedOut) {
  timedOut = !touchWaitReady();
  if (timedOut) ++touchReadTimeoutCount;

  // CS is held low across the full SPI sequence (header + data + CRC).
  uint8_t rx = SPI.transfer(tx);
  touchLastTransferUs = micros();
  return rx;
}

uint16_t touchCrc16Fold(uint16_t crc, uint8_t data) {
  crc ^= (uint16_t)data << 8;
  for (uint8_t i = 0; i < 8; ++i) {
    if (crc & 0x8000) crc = (uint16_t)((crc << 1) ^ 0x1021);
    else              crc <<= 1;
  }
  return crc;
}

bool touchReadBlock(uint16_t addr, uint16_t len, uint8_t *outData) {
  if (len == 0 || len > 0x1FF) return false; // protocol uses 9-bit length

  const uint8_t hdr0 = (uint8_t)(addr & 0xFF);
  const uint8_t hdr1 = (uint8_t)(TOUCH_READ_FLAG | (((len >> 8) & 0x01) << 6) | ((addr >> 8) & 0x07));
  const uint8_t hdr2 = (uint8_t)(len & 0xFF);

  uint16_t crcCalc = 0;
  crcCalc = touchCrc16Fold(crcCalc, hdr0);
  crcCalc = touchCrc16Fold(crcCalc, hdr1);
  crcCalc = touchCrc16Fold(crcCalc, hdr2);

  bool timedOut = false;
  bool t = false;
  digitalWrite(PIN_CS_EXPANDER, HIGH);
  digitalWrite(PIN_CS_TOUCH, LOW);
  SPI.beginTransaction(touchSpi);
  (void)touchTransferByte(hdr0, t); timedOut |= t;
  (void)touchTransferByte(hdr1, t); timedOut |= t;
  (void)touchTransferByte(hdr2, t); timedOut |= t;

  for (uint16_t i = 0; i < len; ++i) {
    outData[i] = touchTransferByte(0x00, t);
    timedOut |= t;
    crcCalc = touchCrc16Fold(crcCalc, outData[i]);
  }

  uint8_t crcLsb = touchTransferByte(0x00, t); timedOut |= t;
  uint8_t crcMsb = touchTransferByte(0x00, t); timedOut |= t;
  SPI.endTransaction();
  digitalWrite(PIN_CS_TOUCH, HIGH);

  uint16_t crcRx = (uint16_t)crcLsb | ((uint16_t)crcMsb << 8);
  if (timedOut || crcRx != crcCalc) {
    ++touchReadCrcFailCount;
    return false;
  }
  return true;
}

bool touchSyncCommunications(uint32_t timeoutMs) {
  uint32_t start = millis();
  uint8_t id = 0;
  while ((millis() - start) < timeoutMs) {
    delay(20); // communications timeout window in datasheet
    if (touchReadBlock(TOUCH_ADDR_DEVICE_ID, 1, &id) && id == 0x1A) {
      Serial.println("QT2640 sync OK (DeviceID=0x1A).");
      return true;
    }
  }
  Serial.print("QT2640 sync timeout, last DeviceID=0x");
  if (id < 16) Serial.print('0');
  Serial.println(id, HEX);
  return false;
}

void readTouchMatrix() {
  uint8_t detect[TOUCH_REG_DETECT_COUNT] = {0};
  bool valid = touchReadBlock(TOUCH_REG_DETECT_BASE, TOUCH_REG_DETECT_COUNT, detect);
  if (!valid && (millis() % 1000) < 5) {
    Serial.print("Touch read fail: crc/timeouts=");
    Serial.print(touchReadCrcFailCount);
    Serial.print("/");
    Serial.println(touchReadTimeoutCount);
  }

  for (uint8_t key = 0; key < 64; ++key) {
    uint8_t byteIdx = key / 8;   // Y register
    uint8_t bitIdx = key % 8;    // X within Y
    bool touched = valid && ((detect[byteIdx] >> bitIdx) & 0x01);
    uint8_t row = key / NUM_COLS;
    uint8_t col = key % NUM_COLS;
    touchMatrix[row][col] = touched;
  }
}

void setAllMosfetsOff() {
  expanderRowsN = 0xFF;
  expanderColsP = 0xFF;
  writeExpanderReg(MCP23S18_REG_OLATA, expanderRowsN);
  writeExpanderReg(MCP23S18_REG_OLATB, expanderColsP);
}

void setColumn(uint8_t col, bool on) {
  if (col >= NUM_COLS) return;
  if (on) expanderColsP &= ~(1u << col); // open-drain active-low
  else    expanderColsP |=  (1u << col);
  writeExpanderReg(MCP23S18_REG_OLATB, expanderColsP);
}

void setRow(uint8_t row, bool on) {
  if (row >= NUM_ROWS) return;
  if (on) expanderRowsN &= ~(1u << row); // open-drain active-low
  else    expanderRowsN |=  (1u << row);
  writeExpanderReg(MCP23S18_REG_OLATA, expanderRowsN);
}
