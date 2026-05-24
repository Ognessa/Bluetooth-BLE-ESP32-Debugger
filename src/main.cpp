#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <BluetoothSerial.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <ArduinoWebsockets.h>
#include "secrets.h"

using namespace websockets;

// --- Nordic UART Service UUIDs ---
#define NUS_SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define NUS_CHAR_RX_UUID "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define NUS_CHAR_TX_UUID "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

// --- Globals ---
WebServer httpServer(80);
WebsocketsServer wsServer;
WebsocketsClient wsClients[4]; // максимум 4 браузери одночасно
Preferences preferences;
String currentMode = "ble";
bool pendingRestart = false;

// BLE
BLEServer *bleServer = nullptr;
BLECharacteristic *txChar = nullptr;
bool bleConnected = false;
String bleDeviceName = "";

// Classic BT
BluetoothSerial SerialBT;
bool btConnected = false;
String btDeviceName = "";

// ================================================================
// WebSocket broadcast
// ================================================================

void notifyWsClients(const String &json)
{
    for (auto &client : wsClients)
    {
        if (client.available())
        {
            client.send(json);
        }
    }
}

void sendSystemStatus(WebsocketsClient *client = nullptr)
{
    JsonDocument doc;
    doc["type"] = "sys_status";
    doc["mode"] = currentMode;
    doc["heap"] = ESP.getFreeHeap();
    doc["ble_connected"] = bleConnected;
    doc["bt_connected"] = btConnected;
    if (bleConnected)
        doc["ble_device"] = bleDeviceName;
    if (btConnected)
        doc["bt_device"] = btDeviceName;
    String out;
    serializeJson(doc, out);
    if (client)
        client->send(out);
    else
        notifyWsClients(out);
}

void sendBleStatus(bool connected, const String &device = "")
{
    JsonDocument doc;
    doc["type"] = "ble_status";
    doc["connected"] = connected;
    if (connected)
        doc["device"] = device;
    String out;
    serializeJson(doc, out);
    notifyWsClients(out);
}

void sendBtStatus(bool connected, const String &device = "")
{
    JsonDocument doc;
    doc["type"] = "bt_status";
    doc["connected"] = connected;
    if (connected)
        doc["device"] = device;
    String out;
    serializeJson(doc, out);
    notifyWsClients(out);
}

// ================================================================
// WebSocket message handler
// ================================================================

void handleWsMessage(WebsocketsClient &client, const String &msg)
{
    JsonDocument doc;
    if (deserializeJson(doc, msg) != DeserializationError::Ok)
        return;

    String msgType = doc["type"].as<String>();
    String payload = doc["data"].as<String>();

    if (msgType == "ble_tx" && bleConnected && txChar)
    {
        txChar->setValue((uint8_t *)payload.c_str(), payload.length());
        txChar->notify();
        Serial.printf("[BLE TX] %s\n", payload.c_str());
    }
    else if (msgType == "bt_tx" && btConnected)
    {
        SerialBT.println(payload);
        Serial.printf("[BT TX] %s\n", payload.c_str());
    }
    else if (msgType == "ble_disconnect" && bleConnected)
    {
        bleServer->disconnect(0);
        Serial.println("[BLE] Примусове відключення");
    }
    else if (msgType == "bt_disconnect" && btConnected)
    {
        SerialBT.disconnect();
        Serial.println("[BT] Примусове відключення");
    }
    else if (msgType == "set_mode")
    {
        String newMode = doc["mode"].as<String>();
        if (newMode == "ble" || newMode == "bt")
        {
            Serial.printf("[CMD] Перемикаємось на режим: %s\n", newMode.c_str());

            JsonDocument resp;
            resp["type"] = "restarting";
            resp["mode"] = newMode;
            String out;
            serializeJson(resp, out);
            notifyWsClients(out);

            preferences.begin("config", false);
            preferences.putString("mode", newMode);
            preferences.end();
            pendingRestart = true;
        }
    }
}

// ================================================================
// BLE callbacks
// ================================================================

class BleServerCallbacks : public BLEServerCallbacks
{
    void onConnect(BLEServer *s) override
    {
        bleConnected = true;
        bleDeviceName = BLEDevice::getAddress().toString().c_str();
        Serial.printf("[BLE] Підключено: %s\n", bleDeviceName.c_str());
        sendBleStatus(true, bleDeviceName);
        sendSystemStatus();
    }

    void onDisconnect(BLEServer *s) override
    {
        bleConnected = false;
        Serial.println("[BLE] Відключено");
        sendBleStatus(false);
        sendSystemStatus();
        BLEDevice::startAdvertising();
    }
};

class BleRxCallbacks : public BLECharacteristicCallbacks
{
    void onWrite(BLECharacteristic *c) override
    {
        String data = c->getValue();
        data.trim();
        if (data.length() == 0)
            return;
        Serial.printf("[BLE RX] %s\n", data.c_str());

        JsonDocument doc;
        doc["type"] = "ble_rx";
        doc["data"] = data;
        doc["device"] = bleDeviceName;
        String out;
        serializeJson(doc, out);
        notifyWsClients(out);
    }
};

// ================================================================
// Classic BT callbacks
// ================================================================

void onBtCallback(esp_spp_cb_event_t event, esp_spp_cb_param_t *param)
{
    if (event == ESP_SPP_SRV_OPEN_EVT)
    {
        btConnected = true;
        uint8_t *addr = param->srv_open.rem_bda;
        char mac[18];
        snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                 addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);
        btDeviceName = String(mac);
        Serial.printf("[BT] Підключено: %s\n", btDeviceName.c_str());
        sendBtStatus(true, btDeviceName);
        sendSystemStatus();
    }
    else if (event == ESP_SPP_CLOSE_EVT)
    {
        btConnected = false;
        Serial.println("[BT] Відключено");
        sendBtStatus(false);
        sendSystemStatus();
    }
}

// ================================================================
// HTTP роутинг
// ================================================================

void setupHTTP()
{
    httpServer.on("/", HTTP_GET, []()
                  {
        File f = LittleFS.open("/index.html", "r");
        if (!f) { httpServer.send(404, "text/plain", "Not found"); return; }
        httpServer.streamFile(f, "text/html");
        f.close(); });

    httpServer.on("/app.js", HTTP_GET, []()
                  {
        File f = LittleFS.open("/app.js", "r");
        if (!f) { httpServer.send(404, "text/plain", "Not found"); return; }
        httpServer.streamFile(f, "application/javascript");
        f.close(); });

    httpServer.begin();
    Serial.println("[HTTP] Сервер запущено на порту 80");
}

// ================================================================
// BLE / BT setup
// ================================================================

void setupBLE()
{
    BLEDevice::init("ESP32-Debugger");

    bleServer = BLEDevice::createServer();
    bleServer->setCallbacks(new BleServerCallbacks());

    BLEService *service = bleServer->createService(NUS_SERVICE_UUID);

    txChar = service->createCharacteristic(
        NUS_CHAR_TX_UUID,
        BLECharacteristic::PROPERTY_NOTIFY |
        BLECharacteristic::PROPERTY_READ
    );
    txChar->addDescriptor(new BLE2902());
    txChar->setAccessPermissions(ESP_GATT_PERM_READ | ESP_GATT_PERM_WRITE);

    BLECharacteristic *rxChar = service->createCharacteristic(
        NUS_CHAR_RX_UUID,
        BLECharacteristic::PROPERTY_WRITE |
        BLECharacteristic::PROPERTY_WRITE_NR
    );
    rxChar->setAccessPermissions(ESP_GATT_PERM_READ | ESP_GATT_PERM_WRITE);
    rxChar->setCallbacks(new BleRxCallbacks());

    service->start();

    BLEAdvertising *adv = BLEDevice::getAdvertising();
    adv->addServiceUUID(NUS_SERVICE_UUID);
    adv->setScanResponse(true);
    adv->start();

    Serial.println("[BLE] Рекламується як 'ESP32-Debugger'");
}

void setupBT()
{
    SerialBT.register_callback(onBtCallback);
    SerialBT.begin("ESP32-Debugger");
    Serial.println("[BT] Classic BT запущено як 'ESP32-Debugger'");
}

// ================================================================
// Setup
// ================================================================

void setup()
{
    Serial.begin(115200);
    delay(1000);

    preferences.begin("config", true);
    currentMode = preferences.getString("mode", "ble");
    preferences.end();
    Serial.printf("[CONFIG] Режим: %s\n", currentMode.c_str());

    if (!LittleFS.begin())
    {
        Serial.println("[FS] Помилка монтування LittleFS!");
    }
    else
    {
        Serial.println("[FS] LittleFS змонтовано");
    }

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    Serial.print("[WiFi] Підключаємось");
    while (WiFi.status() != WL_CONNECTED)
    {
        delay(500);
        Serial.print(".");
    }
    Serial.printf("\n[WiFi] IP: %s\n", WiFi.localIP().toString().c_str());

    if (currentMode == "ble")
    {
        setupBLE();
    }
    else
    {
        setupBT();
    }

    setupHTTP();

    wsServer.listen(81); // WebSocket на порту 81
    Serial.println("[WS] WebSocket сервер запущено на порту 81");
    Serial.printf("[MEM] Free heap: %u bytes\n", ESP.getFreeHeap());
}

// ================================================================
// Loop
// ================================================================

void loop()
{
    if (pendingRestart)
    {
        delay(500);
        ESP.restart();
    }

    // HTTP запити
    httpServer.handleClient();

    // Нові WebSocket підключення
    if (wsServer.poll())
    {
        WebsocketsClient newClient = wsServer.accept();
        if (newClient.available())
        {
            for (int i = 0; i < 4; i++)
            {
                if (!wsClients[i].available())
                {
                    wsClients[i] = std::move(newClient);
                    wsClients[i].onMessage([i](WebsocketsMessage msg)
                                           { handleWsMessage(wsClients[i], msg.data().c_str()); });
                    Serial.println("[WS] Браузер підключився");
                    sendSystemStatus(&wsClients[i]);
                    break;
                }
            }
        }
    }

    // Обробка повідомлень від браузерів
    for (auto &client : wsClients)
    {
        if (client.available())
        {
            client.poll();
        }
    }

    // Classic BT дані
    if (currentMode == "bt" && SerialBT.available())
    {
        String data = SerialBT.readStringUntil('\n');
        data.trim();
        if (data.length() > 0)
        {
            Serial.printf("[BT RX] %s\n", data.c_str());
            JsonDocument doc;
            doc["type"] = "bt_rx";
            doc["data"] = data;
            doc["device"] = btDeviceName;
            String out;
            serializeJson(doc, out);
            notifyWsClients(out);
        }
    }
}