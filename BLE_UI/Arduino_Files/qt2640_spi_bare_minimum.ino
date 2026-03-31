// QT2640 bare-minimum SPI contact test
// Goal: verify any SPI response from Device ID register (addr 0x000).
// No BLE, no matrix driving, no expander transactions.

#include <SPI.h>

// ESP32-C6 pin mapping from your project
constexpr int PIN_CS_TOUCH = 5;
constexpr int PIN_CS_EXPANDER = 4; // kept HIGH to avoid bus contention
constexpr int PIN_SPI_MOSI = 23;
constexpr int PIN_SPI_MISO = 19;
constexpr int PIN_SPI_SCK = 18;
constexpr int PIN_TOUCH_DRDY = 20;
constexpr int PIN_TOUCH_CHANGE = 21;

constexpr uint8_t QT_READ_FLAG = 0x80;
constexpr uint8_t QT_EXPECTED_DEVICE_ID = 0x1A;
constexpr uint32_t INTERBYTE_GUARD_US = 100; // datasheet minimum
constexpr uint32_t DRDY_TIMEOUT_US = 6000;
constexpr uint32_t LOOP_PERIOD_MS = 1000;

struct ReadResult {
  uint8_t hdrRx0;
  uint8_t hdrRx1;
  uint8_t hdrRx2;
  uint8_t data0;
  uint8_t crcL;
  uint8_t crcH;
  uint16_t crcCalc;
  bool timedOut;
  bool crcOk;
};

uint32_t lastByteUs = 0;

void printHex2(uint8_t v) {
  if (v < 16) Serial.print('0');
  Serial.print(v, HEX);
}

void printHex4(uint16_t v) {
  if (v < 0x1000) Serial.print('0');
  if (v < 0x0100) Serial.print('0');
  if (v < 0x0010) Serial.print('0');
  Serial.print(v, HEX);
}

uint16_t crc16Fold(uint16_t crc, uint8_t data) {
  crc ^= (uint16_t)data << 8;
  for (uint8_t i = 0; i < 8; ++i) {
    if (crc & 0x8000) crc = (uint16_t)((crc << 1) ^ 0x1021);
    else              crc <<= 1;
  }
  return crc;
}

bool waitDrdyHigh() {
  while ((uint32_t)(micros() - lastByteUs) < INTERBYTE_GUARD_US) {}
  uint32_t start = micros();
  while (digitalRead(PIN_TOUCH_DRDY) == LOW) {
    if ((micros() - start) > DRDY_TIMEOUT_US) return false;
  }
  return true;
}

uint8_t xferByte(uint8_t tx, bool useDrdy, bool &timedOut) {
  if (useDrdy && !waitDrdyHigh()) timedOut = true;
  uint8_t rx = SPI.transfer(tx);
  lastByteUs = micros();
  return rx;
}

ReadResult readDeviceIdOnce(uint8_t spiMode, uint32_t hz, bool useDrdy) {
  ReadResult r{};
  r.timedOut = false;

  // Read addr=0x000, len=1
  const uint8_t hdr0 = 0x00;
  const uint8_t hdr1 = QT_READ_FLAG;
  const uint8_t hdr2 = 0x01;

  r.crcCalc = 0;
  r.crcCalc = crc16Fold(r.crcCalc, hdr0);
  r.crcCalc = crc16Fold(r.crcCalc, hdr1);
  r.crcCalc = crc16Fold(r.crcCalc, hdr2);

  digitalWrite(PIN_CS_EXPANDER, HIGH);
  digitalWrite(PIN_CS_TOUCH, LOW);
  SPI.beginTransaction(SPISettings(hz, MSBFIRST, spiMode));

  r.hdrRx0 = xferByte(hdr0, useDrdy, r.timedOut);
  r.hdrRx1 = xferByte(hdr1, useDrdy, r.timedOut);
  r.hdrRx2 = xferByte(hdr2, useDrdy, r.timedOut);
  r.data0 = xferByte(0x00, useDrdy, r.timedOut);
  r.crcCalc = crc16Fold(r.crcCalc, r.data0);
  r.crcL = xferByte(0x00, useDrdy, r.timedOut);
  r.crcH = xferByte(0x00, useDrdy, r.timedOut);

  SPI.endTransaction();
  digitalWrite(PIN_CS_TOUCH, HIGH);

  uint16_t crcRx = (uint16_t)r.crcL | ((uint16_t)r.crcH << 8);
  r.crcOk = (!r.timedOut && (crcRx == r.crcCalc));
  return r;
}

const char *modeName(uint8_t m) {
  switch (m) {
    case SPI_MODE0: return "MODE0";
    case SPI_MODE1: return "MODE1";
    case SPI_MODE2: return "MODE2";
    case SPI_MODE3: return "MODE3";
    default: return "MODE?";
  }
}

void printResult(const char *tag, uint8_t mode, uint32_t hz, bool useDrdy, const ReadResult &r) {
  Serial.print(tag);
  Serial.print(" ");
  Serial.print(modeName(mode));
  Serial.print("@");
  Serial.print(hz);
  Serial.print(" DRDYchk=");
  Serial.print(useDrdy ? "1" : "0");
  Serial.print(" hdrRx=");
  printHex2(r.hdrRx0); Serial.print(" ");
  printHex2(r.hdrRx1); Serial.print(" ");
  printHex2(r.hdrRx2);
  Serial.print(" data=0x");
  printHex2(r.data0);
  Serial.print(" crcRx=");
  printHex2(r.crcL); Serial.print(" ");
  printHex2(r.crcH);
  Serial.print(" crcCalc=");
  printHex4(r.crcCalc);
  Serial.print(" crcOk=");
  Serial.print(r.crcOk ? "1" : "0");
  Serial.print(" tmo=");
  Serial.print(r.timedOut ? "1" : "0");
  Serial.print(" DRDY=");
  Serial.print(digitalRead(PIN_TOUCH_DRDY));
  Serial.print(" CHANGE=");
  Serial.println(digitalRead(PIN_TOUCH_CHANGE));
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("QT2640 bare-minimum SPI test boot");

  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);

  pinMode(PIN_CS_TOUCH, OUTPUT);
  pinMode(PIN_CS_EXPANDER, OUTPUT);
  pinMode(PIN_TOUCH_DRDY, INPUT_PULLUP);
  pinMode(PIN_TOUCH_CHANGE, INPUT_PULLUP);
  digitalWrite(PIN_CS_TOUCH, HIGH);
  digitalWrite(PIN_CS_EXPANDER, HIGH);
  delay(5);

  Serial.print("CS latch states CS_TOUCH=");
  Serial.print(digitalRead(PIN_CS_TOUCH));
  Serial.print(" CS_EXPANDER=");
  Serial.println(digitalRead(PIN_CS_EXPANDER));

  Serial.print("Boot pins DRDY=");
  Serial.print(digitalRead(PIN_TOUCH_DRDY));
  Serial.print(" CHANGE=");
  Serial.println(digitalRead(PIN_TOUCH_CHANGE));

  pinMode(PIN_SPI_MISO, INPUT_PULLUP);
  delay(1);
  int misoUp = digitalRead(PIN_SPI_MISO);
  pinMode(PIN_SPI_MISO, INPUT_PULLDOWN);
  delay(1);
  int misoDn = digitalRead(PIN_SPI_MISO);
  pinMode(PIN_SPI_MISO, INPUT);
  Serial.print("MISO pull-test up=");
  Serial.print(misoUp);
  Serial.print(" down=");
  Serial.println(misoDn);
}

void loop() {
  static uint32_t lastMs = 0;
  uint32_t now = millis();
  if (now - lastMs < LOOP_PERIOD_MS) return;
  lastMs = now;

  const uint8_t modes[] = {SPI_MODE3, SPI_MODE0, SPI_MODE1, SPI_MODE2};
  const uint32_t speeds[] = {1000000, 400000, 100000};

  bool gotExpected = false;
  for (uint8_t mi = 0; mi < 4; ++mi) {
    for (uint8_t si = 0; si < 3; ++si) {
      ReadResult withDrdy = readDeviceIdOnce(modes[mi], speeds[si], true);
      printResult("read", modes[mi], speeds[si], true, withDrdy);
      if (withDrdy.crcOk && withDrdy.data0 == QT_EXPECTED_DEVICE_ID) gotExpected = true;

      ReadResult noDrdy = readDeviceIdOnce(modes[mi], speeds[si], false);
      printResult("read", modes[mi], speeds[si], false, noDrdy);
      if (noDrdy.crcOk && noDrdy.data0 == QT_EXPECTED_DEVICE_ID) gotExpected = true;
    }
  }

  if (gotExpected) {
    Serial.println("SUCCESS: saw DeviceID 0x1A with valid CRC.");
  } else {
    Serial.println("NO CONTACT: never saw DeviceID 0x1A + valid CRC.");
  }
  Serial.println("---");
}
