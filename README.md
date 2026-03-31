# BLE_UI

`BLE_UI` is an iOS app plus a set of ESP32-C6 test sketches for a BLE-driven 8x8 matrix project.

The app is written in SwiftUI and talks to the board over the Nordic UART Service (NUS) profile. It can:

- connect to an ESP32-C6 over BLE
- send a 64-bit matrix bitfield to the board
- display latency samples echoed back from the device
- show touch-matrix bytes, register dumps, and diagnostic log lines
- import depth/photo assets, including `.zip` bundles when `ZIPFoundation` is available

## Project Layout

- `BLE_UI/`: SwiftUI iOS app source
- `BLE_UI.xcodeproj/`: Xcode project
- `BLE_UI/Arduino_Files/`: ESP32-C6 sketches used for BLE, resistor-matrix, and touch IC bring-up
- `BLE_UITests/` and `BLE_UIUITests/`: default Xcode test targets

## Arduino Sketches

- `main_test.ino`: main integration sketch for BLE-controlled matrix driving plus QT2640 touch reads
- `touch_ic_test.ino`: focused QT2640 contact test that logs Device ID read attempts over BLE
- `qt2640_spi_bare_minimum.ino`: lowest-level SPI-only QT2640 bring-up test
- `resistor_only_test.ino`: resistor-matrix validation without touch IC scanning
- `sketch.ino`: minimal BLE smoke test for NUS payload reception

## BLE Payloads

The app and sketches use Nordic UART Service UUIDs:

- Service: `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`
- RX (write to ESP32): `6E400002-B5A3-F393-E0A9-E50E24DCCA9E`
- TX (notify from ESP32): `6E400003-B5A3-F393-E0A9-E50E24DCCA9E`

Common message formats:

- app -> board: `8` bytes of matrix bitfield, optionally followed by `8` bytes of timestamp
- board -> app: `8` bytes timestamp echo for latency
- board -> app: `0xCC` + `8` touch bytes
- board -> app: `0xDD` + `16` debug register bytes
- board -> app: `0xEE` + UTF-8 diagnostic text

## Running The App

1. Open `BLE_UI.xcodeproj` in Xcode.
2. Let Swift Package Manager resolve `ZIPFoundation`.
3. Build and run the `BLE_UI` scheme on an iPhone or iPad with Bluetooth enabled.
4. Flash one of the sketches in `BLE_UI/Arduino_Files/` to your ESP32-C6.
5. Power the board, then tap `Connect` in the app.

## Repo Hygiene

This repo now ignores local Xcode user state and macOS Finder files so the Git history stays focused on source code and project assets.
