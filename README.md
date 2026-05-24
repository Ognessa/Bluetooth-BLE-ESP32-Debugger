# ESP32 BLE/BT Debugger

A web-based console for debugging Bluetooth Low Energy and Bluetooth Classic devices, running on an ESP32. The firmware brings up a Wi-Fi station, an HTTP server with a web UI, and a WebSocket bridge, allowing a browser to exchange messages with a BLE/BT peripheral in real time.

![Debugger main page screenshot](docs/debugger_main_screen.png)

## Features

- **Two operating modes**, switchable directly from the UI (with automatic reboot and selection persisted to NVS):
  - **BLE** — ESP32 acts as a Nordic UART Service (NUS) server, advertised as `ESP32-Debugger`.
  - **BT Classic** — ESP32 brings up SPP (Serial Port Profile) under the name `ESP32-Debugger`.
- **Web console** with color-coded log (RX / TX / system / error), a message input field, and live connection status.
- **WebSocket server** on port 81 — up to 4 simultaneous browser clients, all seeing the same state.
- **JSON protocol** between the browser and ESP32 (typed messages: `sys_status`, `ble_rx`, `bt_rx`, `ble_tx`, `bt_tx`, `set_mode`, `*_disconnect`, `restarting`).
- **Automatic WebSocket reconnect** after the board reboots.

## Stack

- **Platform:** ESP32 (`esp32dev`), Arduino framework via PlatformIO ([pioarduino](https://github.com/pioarduino/platform-espressif32) 53.03.13).
- **Filesystem:** LittleFS (stores `index.html` + `app.js`).
- **Partitions:** `huge_app.csv` — required because BLE + Classic BT + Wi-Fi + WebServer don't fit into the default scheme.
- **Libraries:** `ArduinoJson ^7.0.4`, `ArduinoWebsockets ^0.5.4`.
- **Frontend:** vanilla HTML/CSS/JS, no build step.

## Hardware

- Any ESP32 board with at least 4 MB Flash (ESP32-WROOM-32, DevKit V1, etc.).
- USB cable for flashing.
- **Important:** ESP32-S2 / S3 / C3 **will not work** — they don't have Bluetooth Classic.

## Project structure

```
.
├── platformio.ini          # PlatformIO config
├── include/
│   ├── secrets.h.example   # Template for Wi-Fi credentials
│   └── secrets.h           # Real credentials (gitignored)
├── src/
│   └── main.cpp            # Firmware: WiFi, HTTP, WS, BLE, BT
└── data/                   # LittleFS contents (uploaded separately)
    ├── index.html          # Web UI
    └── app.js              # WebSocket client + UI logic
```

## Setup

### 1. Install PlatformIO

The easiest option is the **PlatformIO IDE** extension for VS Code. Alternatively, use the `pio` CLI:

```bash
pip install platformio
```

### 2. Configure Wi-Fi

```bash
cp include/secrets.h.example include/secrets.h
```

Open `include/secrets.h` and fill in your SSID and password:

```cpp
constexpr const char* WIFI_SSID = "YourWiFiName";
constexpr const char* WIFI_PASS = "YourWiFiPassword";
```

> `secrets.h` is gitignored, so credentials won't end up in the repository.

### 3. Flash the microcontroller

Plug in the ESP32 over USB and run **two steps** in order:

**a) Firmware:**

```bash
pio run -t upload
```

**b) Filesystem** (UI):

```bash
pio run -t uploadfs
```

Or from VS Code: `PlatformIO: Upload` and `PlatformIO: Upload Filesystem Image` in the side panel.

> Both steps are required. Without `uploadfs` the web page won't load — `index.html` lives in LittleFS, not in the firmware binary.

### 4. Find the IP address

Open the Serial monitor (`pio device monitor` or via VS Code) at **115200** baud. After connecting to Wi-Fi, the board will print:

```
[WiFi] IP: 192.168.x.x
```

### 5. Open the web console

In a browser: `http://192.168.x.x` (IP from the previous step).

## Usage

1. Open the page — the header shows a `BLE` / `BT` mode switch and connection status badges.
2. Pick a mode. On change the board reboots (~2 sec) and the browser reconnects automatically.
3. From another device (phone, another board) connect to `ESP32-Debugger`:
   - **BLE mode:** any NUS-compatible client (nRF Connect, Serial Bluetooth Terminal in BLE mode, etc.).
   - **BT mode:** any standard Bluetooth Serial Terminal.
4. Anything the connected peripheral sends shows up in the browser console (green `[BLE ← ...]` or `[BT ← ...]`).
5. The input field + "Надіслати" button send text back in the opposite direction.

### BLE UUIDs (Nordic UART Service)

| Characteristic | UUID                                   | Direction          |
| -------------- | -------------------------------------- | ------------------ |
| Service        | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` | —                  |
| RX (Write)     | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` | client → ESP32     |
| TX (Notify)    | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` | ESP32 → client     |

## Configuration

Serial / upload speed and log level live in `platformio.ini`. Default is `CORE_DEBUG_LEVEL=3` (Info).

## Troubleshooting

- **`Sketch too big`** — make sure `platformio.ini` has `board_build.partitions = huge_app.csv`.
- **Web page doesn't load but WS works** — you forgot to run `pio run -t uploadfs`.
- **Board doesn't appear on Wi-Fi** — check credentials in `secrets.h`; the network must be 2.4 GHz (ESP32 doesn't support 5 GHz).
- **`ESP32-Debugger` not visible to a BT scanner after switching modes** — the board reboots after `set_mode`; wait 3-5 seconds.
