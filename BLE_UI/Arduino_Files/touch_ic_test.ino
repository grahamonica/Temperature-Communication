// QT2640 contact test only.
// Goal: prove SPI contact by reading Device ID (address 0x000 should be 0x1A).
// Sends a zero touch matrix heartbeat to the phone plus BLE log lines for diagnostics.

#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <SPI.h>

constexpr int PIN_CS_TOUCH = 5;
constexpr int PIN_SPI_MOSI = 23;
constexpr int PIN_SPI_MISO = 19;
constexpr int PIN_SPI_SCK = 18;
constexpr int PIN_TOUCH_CHANGE = 21;
constexpr int PIN_TOUCH_DRDY = 20;

constexpr uint8_t QT_DEVICE_ID = 0x1A;
constexpr uint8_t QT_READ_FLAG = 0x80;
constexpr uint32_t INTERBYTE_GUARD_US = 100;
constexpr uint32_t DRDY_TIMEOUT_US = 6000;
constexpr uint32_t LOOP_PERIOD_MS = 1000;

static BLEUUID serviceUUID("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
static BLEUUID rxCharUUID("6E400002-B5A3-F393-E0A9-E50E24DCCA9E");
static BLEUUID txCharUUID("6E400003-B5A3-F393-E0A9-E50E24DCCA9E");

static BLECharacteristic *txChar = nullptr;
static bool bleConnected = false;
static uint32_t lastTransferUs = 0;

struct ReadResult {
  uint8_t hdrRx0 = 0;
  uint8_t hdrRx1 = 0;
  uint8_t hdrRx2 = 0;
  uint8_t data0 = 0;
  uint8_t crcL = 0;
  uint8_t crcH = 0;
  uint16_t crcCalc = 0;
  bool timedOut = false;
  bool crcOk = false;
};

class DummyCB : public BLECharacteristicCallbacks {};

class ServerCB : public BLEServerCallbacks {
  void onConnect(BLEServer *server) override {
    (void)server;
    bleConnected = true;
  }

  void onDisconnect(BLEServer *server) override {
    (void)server;
    bleConnected = false;
    BLEDevice::startAdvertising();
  }
};

uint16_t crc16Fold(uint16_t crc, uint8_t data) {
  crc ^= (uint16_t)data << 8;
  for (uint8_t i = 0; i < 8; ++i) {
    if (crc & 0x8000) {
      crc = (uint16_t)((crc << 1) ^ 0x1021);
    } else {
      crc <<= 1;
    }
  }
  return crc;
}

bool waitDrdyHigh() {
  while ((uint32_t)(micros() - lastTransferUs) < INTERBYTE_GUARD_US) {
  }

  uint32_t start = micros();
  while (digitalRead(PIN_TOUCH_DRDY) == LOW) {
    if ((micros() - start) > DRDY_TIMEOUT_US) {
      return false;
    }
  }
  return true;
}

uint8_t xferByte(uint8_t tx, bool &timedOut) {
  if (!waitDrdyHigh()) {
    timedOut = true;
  }
  uint8_t rx = SPI.transfer(tx);
  lastTransferUs = micros();
  return rx;
}

void sendLog(const String &msg) {
  Serial.println(msg);
  if (!bleConnected || txChar == nullptr) {
    return;
  }

  const size_t maxLen = 120;
  String clipped = msg;
  if (clipped.length() > maxLen) {
    clipped = clipped.substring(0, maxLen);
  }

  uint8_t packet[1 + maxLen] = {0};
  packet[0] = 0xEE;
  memcpy(packet + 1, clipped.c_str(), clipped.length());
  txChar->setValue(packet, 1 + clipped.length());
  txChar->notify();
}

void sendZeroTouchHeartbeat() {
  if (!bleConnected || txChar == nullptr) {
    return;
  }

  uint8_t packet[9] = {0};
  packet[0] = 0xCC;
  txChar->setValue(packet, sizeof(packet));
  txChar->notify();
}

void printPinDiagnostics() {
  Serial.printf("Pins CS_TOUCH=%d DRDY=%d CHANGE=%d\n",
                digitalRead(PIN_CS_TOUCH),
                digitalRead(PIN_TOUCH_DRDY),
                digitalRead(PIN_TOUCH_CHANGE));

  pinMode(PIN_SPI_MISO, INPUT_PULLUP);
  delay(1);
  int misoUp = digitalRead(PIN_SPI_MISO);
  pinMode(PIN_SPI_MISO, INPUT_PULLDOWN);
  delay(1);
  int misoDown = digitalRead(PIN_SPI_MISO);
  pinMode(PIN_SPI_MISO, INPUT);

  Serial.printf("MISO pull-test up=%d down=%d\n", misoUp, misoDown);
}

ReadResult readDeviceIdOnce() {
  ReadResult result;
  const uint8_t hdr0 = 0x00;
  const uint8_t hdr1 = QT_READ_FLAG;
  const uint8_t hdr2 = 0x01;

  result.crcCalc = 0;
  result.crcCalc = crc16Fold(result.crcCalc, hdr0);
  result.crcCalc = crc16Fold(result.crcCalc, hdr1);
  result.crcCalc = crc16Fold(result.crcCalc, hdr2);

  bool timedOut = false;
  SPI.beginTransaction(SPISettings(1'000'000, MSBFIRST, SPI_MODE3));
  digitalWrite(PIN_CS_TOUCH, LOW);

  result.hdrRx0 = xferByte(hdr0, timedOut);
  result.hdrRx1 = xferByte(hdr1, timedOut);
  result.hdrRx2 = xferByte(hdr2, timedOut);
  result.data0 = xferByte(0x00, timedOut);
  result.crcCalc = crc16Fold(result.crcCalc, result.data0);
  result.crcL = xferByte(0x00, timedOut);
  result.crcH = xferByte(0x00, timedOut);

  digitalWrite(PIN_CS_TOUCH, HIGH);
  SPI.endTransaction();

  result.timedOut = timedOut;
  uint16_t crcRx = (uint16_t)result.crcL | ((uint16_t)result.crcH << 8);
  result.crcOk = (!result.timedOut && crcRx == result.crcCalc);
  return result;
}

void logReadResult(const ReadResult &r) {
  char line[180];
  snprintf(line, sizeof(line),
           "ID read hdr=%02X %02X %02X data=0x%02X crcRx=%02X %02X crcCalc=%04X crcOk=%u tmo=%u DRDY=%d CHANGE=%d",
           r.hdrRx0, r.hdrRx1, r.hdrRx2,
           r.data0,
           r.crcL, r.crcH,
           r.crcCalc,
           r.crcOk ? 1 : 0,
           r.timedOut ? 1 : 0,
           digitalRead(PIN_TOUCH_DRDY),
           digitalRead(PIN_TOUCH_CHANGE));
  sendLog(String(line));

  if (r.crcOk && r.data0 == QT_DEVICE_ID) {
    sendLog("QT2640 CONTACT OK");
  } else {
    sendLog("QT2640 NO CONTACT");
  }
}

void setup() {
  Serial.begin(115200);
  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);
  pinMode(PIN_CS_TOUCH, OUTPUT);
  pinMode(PIN_TOUCH_DRDY, INPUT_PULLUP);
  pinMode(PIN_TOUCH_CHANGE, INPUT_PULLUP);
  digitalWrite(PIN_CS_TOUCH, HIGH);

  BLEDevice::init("ESP32C6-BLE-UI");
  BLEServer *server = BLEDevice::createServer();
  server->setCallbacks(new ServerCB());
  BLEService *service = server->createService(serviceUUID);
  service->createCharacteristic(rxCharUUID,
                                BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR)
      ->setCallbacks(new DummyCB());
  txChar = service->createCharacteristic(txCharUUID, BLECharacteristic::PROPERTY_NOTIFY);
  txChar->addDescriptor(new BLE2902());
  service->start();
  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(serviceUUID);
  advertising->setScanResponse(true);
  BLEDevice::startAdvertising();

  sendLog("touch_ic_test: QT2640 contact test only");
  printPinDiagnostics();
}

void loop() {
  static uint32_t lastMs = 0;
  uint32_t now = millis();
  if ((now - lastMs) < LOOP_PERIOD_MS) {
    return;
  }
  lastMs = now;

  ReadResult result = readDeviceIdOnce();
  logReadResult(result);
  sendZeroTouchHeartbeat();
}
