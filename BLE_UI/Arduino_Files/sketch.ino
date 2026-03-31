// ESP32-C6 BLE UART-style server for BLE_UI app
// Uses Nordic UART Service UUIDs to interoperate with Bluefruit Connect / nRF Connect.

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

// Nordic UART Service UUIDs (NUS)
static BLEUUID serviceUUID("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
static BLEUUID rxCharUUID("6E400002-B5A3-F393-E0A9-E50E24DCCA9E"); // central writes here
static BLEUUID txCharUUID("6E400003-B5A3-F393-E0A9-E50E24DCCA9E"); // peripheral notifies here (unused for now)

BLEServer *pServer = nullptr;
BLECharacteristic *pRxChar = nullptr;
BLECharacteristic *pTxChar = nullptr;

bool deviceConnected = false;
uint64_t received_pins = 0;       // last 64-bit payload received
unsigned long time_received = 0;  // millis() at last message
String lastMessage = "none";

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *server) override {
    deviceConnected = true;
    Serial.println("Central connected.");
  }
  void onDisconnect(BLEServer *server) override {
    deviceConnected = false;
    Serial.println("Central disconnected. Restart advertising.");
    server->startAdvertising();
  }
};

class RxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *characteristic) override {
    String value = characteristic->getValue();
    if (value.length() == 0) return;

    // Expect 8 bytes little-endian representing 64-bit bitfield
    uint64_t bits = 0;
    size_t copyLen = value.length() > sizeof(uint64_t) ? sizeof(uint64_t) : value.length();
    memcpy(&bits, value.c_str(), copyLen);

    received_pins = bits;
    time_received = millis();

    char buf[40];
    snprintf(buf, sizeof(buf), "Received 0x%016llX", (unsigned long long)bits);
    lastMessage = buf;
    Serial.println(lastMessage);
  }
};

void setup() {
  Serial.begin(115200);
  Serial.println("Starting BLE UART server...");

  BLEDevice::init("ESP32C6-BLE-UI");
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new ServerCallbacks());

  BLEService *pService = pServer->createService(serviceUUID);

  pRxChar = pService->createCharacteristic(
      rxCharUUID,
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  pRxChar->setCallbacks(new RxCallbacks());

  pTxChar = pService->createCharacteristic(
      txCharUUID,
      BLECharacteristic::PROPERTY_NOTIFY);
  pTxChar->addDescriptor(new BLE2902());  // client config

  pService->start();

  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(serviceUUID);
  pAdvertising->setScanResponse(true);
  pAdvertising->setMinPreferred(0x06);  // helps with iOS
  pAdvertising->setMinPreferred(0x12);
  BLEDevice::startAdvertising();

  Serial.println("Advertising started. Waiting for central...");
}

void loop() {
  static unsigned long lastPrint = 0;
  unsigned long now = millis();

  if (now - lastPrint >= 2000) { // every 2 seconds
    lastPrint = now;
    unsigned long since = time_received == 0 ? 0 : (now - time_received);
    Serial.print("Last msg: ");
    Serial.print(lastMessage);
    Serial.print(" | received_pins=0x");
    Serial.print((unsigned long long)received_pins, HEX);
    Serial.print(" | ms since last: ");
    Serial.println(since);
  }
}
