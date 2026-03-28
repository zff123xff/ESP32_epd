#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <PubSubClient.h>
#include <time.h>
#include <mbedtls/md.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <vector>

#include "app_config.h"
#include "epd_213_bw.h"

namespace {

struct TaskInfo {
    bool hasTask = false;
    String taskId;
    String imageUrl;
    uint32_t version = 0;
    size_t expectedBytes = AppConfig::kEpdBufferSize;
};

struct GlyphDef {
    char ch;
    uint8_t cols[5];
};

constexpr GlyphDef kFont[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00}},
    {'-', {0x08, 0x08, 0x08, 0x08, 0x08}},
    {'.', {0x00, 0x00, 0x00, 0x18, 0x18}},
    {':', {0x00, 0x18, 0x00, 0x18, 0x00}},
    {'/', {0x20, 0x10, 0x08, 0x04, 0x02}},
    {'_', {0x40, 0x40, 0x40, 0x40, 0x40}},
    {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}},
    {'1', {0x00, 0x42, 0x7F, 0x40, 0x00}},
    {'2', {0x62, 0x51, 0x49, 0x49, 0x46}},
    {'3', {0x22, 0x49, 0x49, 0x49, 0x36}},
    {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}},
    {'5', {0x2F, 0x49, 0x49, 0x49, 0x31}},
    {'6', {0x3E, 0x49, 0x49, 0x49, 0x32}},
    {'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
    {'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
    {'9', {0x26, 0x49, 0x49, 0x49, 0x3E}},
    {'A', {0x7E, 0x09, 0x09, 0x09, 0x7E}},
    {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
    {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
    {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
    {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
    {'F', {0x7F, 0x09, 0x09, 0x09, 0x01}},
    {'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}},
    {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
    {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
    {'J', {0x20, 0x40, 0x41, 0x3F, 0x01}},
    {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
    {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
    {'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}},
    {'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
    {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}},
    {'P', {0x7F, 0x09, 0x09, 0x09, 0x06}},
    {'Q', {0x3E, 0x41, 0x51, 0x21, 0x5E}},
    {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
    {'S', {0x46, 0x49, 0x49, 0x49, 0x31}},
    {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
    {'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}},
    {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
    {'W', {0x7F, 0x20, 0x18, 0x20, 0x7F}},
    {'X', {0x63, 0x14, 0x08, 0x14, 0x63}},
    {'Y', {0x03, 0x04, 0x78, 0x04, 0x03}},
    {'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
};

constexpr char kBleServiceUuid[]    = "8b32a0d2-7d3f-4cb6-8e46-b5a67cb42201";
constexpr char kBleConfigCharUuid[] = "8b32a0d2-7d3f-4cb6-8e46-b5a67cb42202";
constexpr char kBleStatusCharUuid[] = "8b32a0d2-7d3f-4cb6-8e46-b5a67cb42203";
constexpr uint32_t kWifiConnectTimeoutMs = 20000;
constexpr uint32_t kWifiRetryIntervalMs  = 10000;
constexpr uint32_t kMenuRefreshGuardMs   = 800;
constexpr uint32_t kMenuRefreshCoalesceMs = 250;
constexpr uint32_t kBleLongPressMs       = 1800;
constexpr uint32_t kBleCfgAssembleTimeoutMs = 3000;
constexpr uint32_t kBleCfgFinalizeDelayMs   = 300;
constexpr size_t   kBleCfgMaxBytes = 384;
constexpr uint32_t kMqttRetryIntervalMs = 5000;
constexpr uint32_t kNtpSyncTimeoutMs = 12000;
constexpr size_t   kMqttTopicBufSize = 160;
constexpr size_t   kUtcHourLen = 10;
constexpr uint16_t kMqttKeepAliveSec = 60;
constexpr size_t   kHttpReadChunkSize = 1024;

Preferences gPrefs;
Epd213Bw gEpd(
    AppConfig::kPinEpdCs,
    AppConfig::kPinEpdDc,
    AppConfig::kPinEpdRst,
    AppConfig::kPinEpdBusy,
    AppConfig::kPinEpdClk,
    AppConfig::kPinEpdMosi,
    AppConfig::kPinSpiMiso,
    AppConfig::kEpdWidth,
    AppConfig::kEpdHeight,
    AppConfig::kBusyActiveLevel);
WiFiClientSecure gMqttTlsClient;
PubSubClient gMqttClient(gMqttTlsClient);

BLEServer*         gBleServer       = nullptr;
BLECharacteristic* gBleConfigChar   = nullptr;
BLECharacteristic* gBleStatusChar   = nullptr;
bool gBleActive          = false;
bool gBleConfigPending   = false;
bool gBleClientConnected = false;
bool gWifiConnectRequested = false;
String gBleCfgRxBuffer;
uint32_t gBleCfgLastRxAt = 0;

String gWifiSsid;
String gWifiPassword;
String gLastTaskId;
String gLastDisplayedTaskId;
String gUiState    = "BOOT";
String gUiDetail   = "DEVICE START";
String gUiTaskId;
String gMenuKey;
uint32_t gNextWifiRetryAt = 0;
uint32_t gLastMenuDrawAt  = 0;
uint32_t gNextMqttRetryAt = 0;
uint32_t gMenuPendingSince = 0;
bool gMenuRefreshPending   = false;
bool gMenuRefreshForced    = false;
char gMqttSubTopic[kMqttTopicBufSize] = {0};
char gMqttCmdTopic[kMqttTopicBufSize] = {0};
char gMqttStatusTopic[kMqttTopicBufSize] = {0};
TaskInfo gPendingMqttTask;
bool gHasPendingMqttTask = false;
char gMqttHost[128] = {0};
char gMqttClientId[128] = {0};
bool gNtpSynced = false;

std::vector<uint8_t> gImageFrame;
bool gHasImage = false;

enum class ScreenMode {
    MENU,
    IMAGE,
};

ScreenMode gScreenMode = ScreenMode::MENU;

char normalizeGlyphChar(char c) {
    if (c >= 'a' && c <= 'z') {
        return static_cast<char>(c - 'a' + 'A');
    }
    return c;
}

const uint8_t* findGlyph(char c) {
    const char target = normalizeGlyphChar(c);
    for (const auto& glyph : kFont) {
        if (glyph.ch == target) {
            return glyph.cols;
        }
    }
    return kFont[0].cols;
}

void setPixel(std::vector<uint8_t>& frame, int x, int y, bool black) {
    if (x < 0 || y < 0 || x >= AppConfig::kEpdWidth || y >= AppConfig::kEpdHeight) {
        return;
    }
    const size_t idx = static_cast<size_t>(y) * AppConfig::kEpdRowBytes + static_cast<size_t>(x / 8);
    const uint8_t bit = static_cast<uint8_t>(0x80U >> (x % 8));
    if (black) {
        frame[idx] &= static_cast<uint8_t>(~bit);
    } else {
        frame[idx] |= bit;
    }
}

void fillRect(std::vector<uint8_t>& frame, int x, int y, int w, int h, bool black) {
    for (int yy = 0; yy < h; ++yy) {
        for (int xx = 0; xx < w; ++xx) {
            setPixel(frame, x + xx, y + yy, black);
        }
    }
}

void drawRect(std::vector<uint8_t>& frame, int x, int y, int w, int h, bool black) {
    if (w <= 0 || h <= 0) {
        return;
    }
    fillRect(frame, x, y, w, 1, black);
    fillRect(frame, x, y + h - 1, w, 1, black);
    fillRect(frame, x, y, 1, h, black);
    fillRect(frame, x + w - 1, y, 1, h, black);
}

void drawChar(std::vector<uint8_t>& frame, int x, int y, char c, int scale = 1) {
    const uint8_t* cols = findGlyph(c);
    for (int col = 0; col < 5; ++col) {
        for (int row = 0; row < 7; ++row) {
            const bool black = ((cols[col] >> row) & 0x01U) != 0;
            if (black) {
                fillRect(frame, x + col * scale, y + row * scale, scale, scale, true);
            }
        }
    }
}

void drawText(std::vector<uint8_t>& frame, int x, int y, const String& text, int scale = 1) {
    int cursorX = x;
    for (size_t i = 0; i < text.length(); ++i) {
        drawChar(frame, cursorX, y, text[i], scale);
        cursorX += 6 * scale;
    }
}

String limitText(String text, size_t maxLen) {
    text.trim();
    if (text.length() <= maxLen) {
        return text;
    }
    if (maxLen <= 3) {
        return text.substring(0, maxLen);
    }
    return text.substring(0, maxLen - 3) + "...";
}

String shortTaskId(const String& taskId) {
    if (taskId.isEmpty()) {
        return "-";
    }
    if (taskId.length() <= 12) {
        return taskId;
    }
    return taskId.substring(0, 8) + ".." + taskId.substring(taskId.length() - 2);
}

void buildMqttTopic(char* out, size_t outSize, const char* tmpl, const char* deviceId) {
    if (out == nullptr || outSize == 0) {
        return;
    }
    snprintf(out, outSize, tmpl, deviceId);
}

void sanitizeMqttHost(char* out, size_t outSize, const char* rawHost) {
    if (out == nullptr || outSize == 0 || rawHost == nullptr) {
        return;
    }
    String host = String(rawHost);
    host.trim();
    if (host.startsWith("https://")) {
        host = host.substring(8);
    } else if (host.startsWith("http://")) {
        host = host.substring(7);
    }
    const int slash = host.indexOf('/');
    if (slash > 0) {
        host = host.substring(0, slash);
    }
    host.toCharArray(out, outSize);
}

void buildUtcHourString(char* out, size_t outSize) {
    if (out == nullptr || outSize == 0) {
        return;
    }
    out[0] = '\0';
    time_t nowTs = time(nullptr);
    struct tm tmUtc = {};
    if (nowTs > 1700000000 && gmtime_r(&nowTs, &tmUtc) != nullptr) {
        snprintf(out, outSize, "%04d%02d%02d%02d",
                 tmUtc.tm_year + 1900,
                 tmUtc.tm_mon + 1,
                 tmUtc.tm_mday,
                 tmUtc.tm_hour);
    }
}

const char* mqttStateToText(int state) {
    switch (state) {
        case MQTT_CONNECTION_TIMEOUT: return "MQTT_CONNECTION_TIMEOUT";
        case MQTT_CONNECTION_LOST: return "MQTT_CONNECTION_LOST";
        case MQTT_CONNECT_FAILED: return "MQTT_CONNECT_FAILED";
        case MQTT_DISCONNECTED: return "MQTT_DISCONNECTED";
        case MQTT_CONNECTED: return "MQTT_CONNECTED";
        case MQTT_CONNECT_BAD_PROTOCOL: return "MQTT_CONNECT_BAD_PROTOCOL";
        case MQTT_CONNECT_BAD_CLIENT_ID: return "MQTT_CONNECT_BAD_CLIENT_ID";
        case MQTT_CONNECT_UNAVAILABLE: return "MQTT_CONNECT_UNAVAILABLE";
        case MQTT_CONNECT_BAD_CREDENTIALS: return "MQTT_CONNECT_BAD_CREDENTIALS";
        case MQTT_CONNECT_UNAUTHORIZED: return "MQTT_CONNECT_UNAUTHORIZED";
        default: return "MQTT_STATE_UNKNOWN";
    }
}

bool hmacSha256Hex(const char* key, const char* msg, char* outHex, size_t outSize) {
    if (key == nullptr || msg == nullptr || outHex == nullptr || outSize < 65) {
        return false;
    }
    unsigned char out[32] = {0};
    const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (md == nullptr) {
        return false;
    }
    const int rc = mbedtls_md_hmac(
        md,
        reinterpret_cast<const unsigned char*>(key), strlen(key),
        reinterpret_cast<const unsigned char*>(msg), strlen(msg),
        out);
    if (rc != 0) {
        return false;
    }
    for (size_t i = 0; i < 32; ++i) {
        snprintf(outHex + i * 2, outSize - i * 2, "%02x", out[i]);
    }
    outHex[64] = '\0';
    return true;
}

bool ensureNtpTimeReady() {
    if (gNtpSynced) {
        return true;
    }
    if (WiFi.status() != WL_CONNECTED) {
        return false;
    }

    configTime(
        AppConfig::kNtpGmtOffsetSec,
        AppConfig::kNtpDaylightOffsetSec,
        AppConfig::kNtpServer1,
        AppConfig::kNtpServer2);

    const uint32_t start = millis();
    while (millis() - start < kNtpSyncTimeoutMs) {
        time_t nowTs = time(nullptr);
        if (nowTs > 1700000000) {
            gNtpSynced = true;
            struct tm tmNow = {};
            gmtime_r(&nowTs, &tmNow);
            Serial.printf("[NTP] synced UTC %04d-%02d-%02d %02d:%02d:%02d\n",
                          tmNow.tm_year + 1900,
                          tmNow.tm_mon + 1,
                          tmNow.tm_mday,
                          tmNow.tm_hour,
                          tmNow.tm_min,
                          tmNow.tm_sec);
            return true;
        }
        delay(200);
    }
    Serial.println("[NTP] sync timeout");
    return false;
}

bool isHttpsUrl(const String& url) {
    return url.startsWith("https://");
}

bool beginHttp(HTTPClient& http, WiFiClientSecure& tlsClient, const String& url) {
    if (!isHttpsUrl(url)) {
        return http.begin(url);
    }

    if (strlen(AppConfig::kTlsRootCaPem) > 0) {
        tlsClient.setCACert(AppConfig::kTlsRootCaPem);
    } else {
        tlsClient.setInsecure();
    }
    return http.begin(tlsClient, url);
}

bool parseTaskFromJsonPayload(const String& payload, TaskInfo& task) {
    DynamicJsonDocument doc(2048);
    if (deserializeJson(doc, payload)) {
        return false;
    }

    JsonVariant root = doc.as<JsonVariant>();
    JsonVariant src = root;
    String requestId = String(static_cast<const char*>(root["request_id"] | root["mid"] | ""));

    if (!root["paras"].isNull()) {
        src = root["paras"];
    }
    if (!root["data"].isNull()) {
        src = root["data"];
    }
    if (!root["content"].isNull()) {
        src = root["content"];
    }
    if (!root["command"].isNull() && !root["command"]["paras"].isNull()) {
        src = root["command"]["paras"];
    }

    // IoTDA system message often wraps payload as JSON string in "data".
    const String dataText = String(static_cast<const char*>(root["data"] | ""));
    if (!dataText.isEmpty() && dataText.startsWith("{")) {
        DynamicJsonDocument nestedDoc(2048);
        if (!deserializeJson(nestedDoc, dataText)) {
            JsonVariant nested = nestedDoc.as<JsonVariant>();
            src = nested;
            if (!nested["paras"].isNull()) {
                src = nested["paras"];
            }
            if (requestId.isEmpty()) {
                requestId = String(static_cast<const char*>(nested["request_id"] | nested["mid"] | ""));
            }
        }
    }

    task.hasTask = true;
    task.taskId = String(static_cast<const char*>(src["task_id"] | src["id"] | requestId.c_str()));
    task.imageUrl = String(static_cast<const char*>(src["image_url"] | src["imageUrl"] | src["url"] | ""));
    task.version = src["version"] | 0;
    task.expectedBytes = src["expected_bytes"] | AppConfig::kEpdBufferSize;
    task.taskId.trim();
    task.imageUrl.trim();
    return !task.imageUrl.isEmpty();
}

void bleSetStatus(const String& text) {
    Serial.printf("[BLE] %s\n", text.c_str());
    if (gBleStatusChar != nullptr) {
        gBleStatusChar->setValue(text.c_str());
        if (gBleClientConnected) {
            gBleStatusChar->notify();
        }
    }
}

void saveConfig() {
    // WiFi credentials are intentionally not persisted.
}

void loadConfig() {
    gWifiSsid        = "";
    gWifiPassword    = "";
    gLastTaskId      = gPrefs.getString("last_task_id", "");
    gLastDisplayedTaskId = gPrefs.getString("last_disp_task_id", "");
}

void saveLastTask(const String& taskId) {
    gLastTaskId = taskId;
    gPrefs.putString("last_task_id", taskId);
}

void saveLastDisplayedTask(const String& taskId) {
    gLastDisplayedTaskId = taskId;
    gPrefs.putString("last_disp_task_id", taskId);
}

bool parseProvisionPayload(const String& payload, String& ssid, String& password) {
    String text = payload;
    text.trim();
    if (text.isEmpty()) {
        return false;
    }

    if (text.startsWith("{")) {
        DynamicJsonDocument doc(384);
        const DeserializationError err = deserializeJson(doc, text);
        if (err) {
            return false;
        }
        ssid     = String(static_cast<const char*>(doc["ssid"]     | ""));
        password = String(static_cast<const char*>(doc["password"] | ""));
        ssid.trim();
        password.trim();
        return !ssid.isEmpty() && !password.isEmpty();
    }

    text.replace("\r\n", "\n");
    text.replace('\r', '\n');
    // Some BLE apps send literal "\n" instead of real newlines.
    text.replace("\\r\\n", "\n");
    text.replace("\\n", "\n");
    // Normalize fullwidth comma (UTF-8: EF BC 8C) to ASCII comma.
    text.replace("\xEF\xBC\x8C", ",");

    const int firstNl = text.indexOf('\n');
    if (firstNl > 0) {
        ssid = text.substring(0, firstNl);
        String rest = text.substring(firstNl + 1);
        const int secondNl = rest.indexOf('\n');
        if (secondNl >= 0) {
            password = rest.substring(0, secondNl);
        } else {
            password = rest;
        }
        ssid.trim();
        password.trim();
        if (!ssid.isEmpty() && !password.isEmpty()) {
            return true;
        }
    }

    int comma = text.indexOf(',');
    if (comma > 0) {
        ssid = text.substring(0, comma);
        String rest = text.substring(comma + 1);
        int comma2 = rest.indexOf(',');
        if (comma2 >= 0) {
            password = rest.substring(0, comma2);
        } else {
            password = rest;
        }
        ssid.trim();
        password.trim();
        if (!ssid.isEmpty() && !password.isEmpty()) {
            return true;
        }
    }

    const int sep = text.indexOf('|');
    if (sep > 0) {
        ssid     = text.substring(0, sep);
        password = text.substring(sep + 1);
        ssid.trim();
        password.trim();
        return !ssid.isEmpty() && !password.isEmpty();
    }

    const int line = text.indexOf('\n');
    if (line > 0) {
        ssid     = text.substring(0, line);
        password = text.substring(line + 1);
        ssid.trim();
        password.trim();
        return !ssid.isEmpty() && !password.isEmpty();
    }

    return false;
}

void renderMenu(bool force = false);
void flushPendingMenuRefresh();
void setUiStatus(const String& state, const String& detail, const String& taskId = "", bool force = false);
void startBleProvisioning();
void stopBleProvisioning();
void enterProvisioningMode();
void handleBleConfigAssembly();
void initMqttClient();
bool ensureMqttConnected();
void handleMqtt();
void mqttMessageCallback(char* topic, uint8_t* payload, unsigned int length);
void publishStatusToHuaweiIot(const String& taskId, const String& state, const String& detail);

class ConfigCallbacks : public BLECharacteristicCallbacks {
public:
    void onWrite(BLECharacteristic* characteristic) override {
        const std::string value = characteristic->getValue();
        if (value.empty()) {
            bleSetStatus("CFG EMPTY");
            return;
        }
        const uint32_t now = millis();
        if (gBleCfgLastRxAt == 0 || (now - gBleCfgLastRxAt) > kBleCfgAssembleTimeoutMs) {
            gBleCfgRxBuffer = "";
        }
        gBleCfgLastRxAt = now;

        const String chunk(value.c_str());
        gBleCfgRxBuffer += chunk;
        Serial.printf("[BLE] cfg chunk=%u total=%u\n",
                      static_cast<unsigned>(value.size()),
                      static_cast<unsigned>(gBleCfgRxBuffer.length()));

        if (gBleCfgRxBuffer.length() > kBleCfgMaxBytes) {
            gBleCfgRxBuffer = "";
            bleSetStatus("CFG TOO LONG");
            return;
        }
        bleSetStatus("CFG RX");
    }
};

class ServerCallbacks : public BLEServerCallbacks {
public:
    void onConnect(BLEServer* /*server*/) override {
        gBleClientConnected = true;
        bleSetStatus("BLE CONNECTED");
    }

    void onDisconnect(BLEServer* server) override {
        gBleClientConnected = false;
        BLEAdvertising* adv = server->getAdvertising();
        if (adv != nullptr) {
            adv->start();
        }
        bleSetStatus("BLE READY");
    }
};

void startBleProvisioning() {
    gScreenMode = ScreenMode::MENU;
    if (gBleServer == nullptr) {
        String bleName = String(AppConfig::kDeviceId) + "-CFG";
        BLEDevice::init(bleName.c_str());
        gBleServer = BLEDevice::createServer();
        gBleServer->setCallbacks(new ServerCallbacks());

        BLEService* service = gBleServer->createService(kBleServiceUuid);
        
        gBleConfigChar = service->createCharacteristic(
            kBleConfigCharUuid,
            BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
        gBleConfigChar->setCallbacks(new ConfigCallbacks());
        {
            BLEDescriptor* desc = new BLEDescriptor(BLEUUID((uint16_t)0x2901));
            desc->setValue("WiFi Config:\nssid\npass");
            gBleConfigChar->addDescriptor(desc);
        }

        gBleStatusChar = service->createCharacteristic(
            kBleStatusCharUuid,
            BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
        {
            BLEDescriptor* desc = new BLEDescriptor(BLEUUID((uint16_t)0x2901));
            desc->setValue("Device Status");
            gBleStatusChar->addDescriptor(desc);
        }
        gBleStatusChar->addDescriptor(new BLE2902());
        gBleStatusChar->setValue("BLE READY");

        service->start();
    }

    BLEAdvertising* advertising = BLEDevice::getAdvertising();
    advertising->addServiceUUID(kBleServiceUuid);
    advertising->setScanResponse(true);
    advertising->setMinPreferred(0x06);
    advertising->setMinPreferred(0x12);
    advertising->start();

    gBleActive = true;
    gWifiConnectRequested = false;
    bleSetStatus("BLE READY");
    gUiState  = "BLE CONFIG";
    gUiDetail = "2 LINES SSID/P";
    renderMenu(true);
}

void stopBleProvisioning() {
    BLEAdvertising* advertising = BLEDevice::getAdvertising();
    if (advertising != nullptr) {
        advertising->stop();
    }
    gBleActive = false;
    
    // 濡傛灉鍐呭瓨涓嶈冻锛屽彇娑堜笅闈袱琛岀殑娉ㄩ噴锛?    // Serial.println("[BLE] Releasing memory for TLS...");
    // BLEDevice::deinit(true); 
    
    bleSetStatus("BLE STOP");
}

void enterProvisioningMode() {
    gWifiConnectRequested = false;
    gHasPendingMqttTask = false;
    gNtpSynced = false;
    if (gMqttClient.connected()) {
        gMqttClient.disconnect();
    }
    if (WiFi.status() == WL_CONNECTED) {
        WiFi.disconnect(true, true);
    }
    setUiStatus("BLE CONFIG", "2 LINES SSID/P", gUiTaskId, true);
    startBleProvisioning();
}

void handleBleConfigAssembly() {
    if (gBleCfgRxBuffer.isEmpty()) {
        return;
    }

    const uint32_t now = millis();
    if ((now - gBleCfgLastRxAt) < kBleCfgFinalizeDelayMs) {
        return;
    }
    if ((now - gBleCfgLastRxAt) > kBleCfgAssembleTimeoutMs) {
        gBleCfgRxBuffer = "";
        bleSetStatus("CFG TIMEOUT");
        return;
    }

    String ssid;
    String password;
    if (!parseProvisionPayload(gBleCfgRxBuffer, ssid, password)) {
        gBleCfgRxBuffer = "";
        bleSetStatus("CFG BAD FORMAT");
        return;
    }

    gWifiSsid     = ssid;
    gWifiPassword = password;
    saveConfig();
    gBleConfigPending = true;
    gWifiConnectRequested = true;
    gBleCfgRxBuffer = "";
    bleSetStatus("CFG SAVED");
}

void mqttMessageCallback(char* topic, uint8_t* payload, unsigned int length) {
    String body;
    body.reserve(length + 1);
    for (unsigned int i = 0; i < length; ++i) {
        body += static_cast<char>(payload[i]);
    }

    Serial.printf("[MQTT] topic=%s len=%u\n", topic, length);
    Serial.printf("[MQTT] payload=%s\n", body.c_str());

    TaskInfo task;
    if (!parseTaskFromJsonPayload(body, task)) {
        Serial.println("[MQTT] invalid task payload");
        return;
    }
    if (task.taskId.isEmpty()) {
        task.taskId = String(millis());
    }

    gPendingMqttTask = task;
    gHasPendingMqttTask = true;
    setUiStatus("DOWNLOADING", "MQTT", task.taskId, true);
}

void initMqttClient() {
    buildMqttTopic(gMqttSubTopic, sizeof(gMqttSubTopic), AppConfig::kHuaweiSubTopicTemplate, AppConfig::kHuaweiDeviceId);
    buildMqttTopic(gMqttCmdTopic, sizeof(gMqttCmdTopic), "$oc/devices/%s/sys/commands/#", AppConfig::kHuaweiDeviceId);
    buildMqttTopic(gMqttStatusTopic, sizeof(gMqttStatusTopic), AppConfig::kHuaweiStatusTopicTemplate, AppConfig::kHuaweiDeviceId);
    sanitizeMqttHost(gMqttHost, sizeof(gMqttHost), AppConfig::kHuaweiIotHost);
    gMqttClient.setServer(gMqttHost, AppConfig::kHuaweiIotPort);
    gMqttClient.setCallback(mqttMessageCallback);
    gMqttClient.setKeepAlive(kMqttKeepAliveSec);
    gMqttClient.setBufferSize(2048);
    Serial.printf("[MQTT] host=%s port=%u keepalive=%us\n", gMqttHost, AppConfig::kHuaweiIotPort, kMqttKeepAliveSec);
}

bool ensureMqttConnected() {
    if (gMqttClient.connected()) return true;
    if (millis() < gNextMqttRetryAt) return false;

    if (!ensureNtpTimeReady()) {
        gNextMqttRetryAt = millis() + kMqttRetryIntervalMs;
        return false;
    }

    if (strlen(AppConfig::kTlsRootCaPem) > 0) {
        gMqttTlsClient.setCACert(AppConfig::kTlsRootCaPem);
    } else {
        gMqttTlsClient.setInsecure();
    }
    gMqttTlsClient.setHandshakeTimeout(30);

    char utcHour[16] = {0};
    buildUtcHourString(utcHour, sizeof(utcHour));
    if (strlen(utcHour) != kUtcHourLen) {
        Serial.printf("[MQTT] invalid UTC hour string: '%s'\n", utcHour);
        gNextMqttRetryAt = millis() + kMqttRetryIntervalMs;
        return false;
    }

    char passHex[65] = {0};
    hmacSha256Hex(utcHour, AppConfig::kHuaweiDeviceSecret, passHex, sizeof(passHex));

    const int signTypes[] = {0, 1};
    int lastState = MQTT_DISCONNECTED;
    for (size_t i = 0; i < sizeof(signTypes) / sizeof(signTypes[0]); ++i) {
        const int signType = signTypes[i];
        snprintf(gMqttClientId, sizeof(gMqttClientId), "%s_0_%d_%s", AppConfig::kHuaweiDeviceId, signType, utcHour);

        Serial.printf("[MQTT] Connecting to %s\n", gMqttHost);
        Serial.printf(" - ClientID: %s\n", gMqttClientId);
        Serial.printf(" - Username: %s\n", AppConfig::kHuaweiDeviceId);
        Serial.printf(" - KeepAlive: %us\n", kMqttKeepAliveSec);
        Serial.printf(" - Free Heap: %d\n", ESP.getFreeHeap());

        if (gMqttClient.connect(gMqttClientId, AppConfig::kHuaweiDeviceId, passHex)) {
            Serial.printf("[MQTT] SUCCESS! signType=%d\n", signType);
            const bool subMsg = gMqttClient.subscribe(gMqttSubTopic, 0);
            const bool subCmd = gMqttClient.subscribe(gMqttCmdTopic, 0);
            Serial.printf("[MQTT] subscribe msg=%d topic=%s\n", subMsg ? 1 : 0, gMqttSubTopic);
            Serial.printf("[MQTT] subscribe cmd=%d topic=%s\n", subCmd ? 1 : 0, gMqttCmdTopic);
            return true;
        }

        lastState = gMqttClient.state();
        Serial.printf("[MQTT] FAILED signType=%d, state=%d (%s)\n", signType, lastState, mqttStateToText(lastState));
        if (lastState < 0) {
            char sslErr[128] = {0};
            gMqttTlsClient.lastError(sslErr, sizeof(sslErr));
            Serial.printf("[MQTT] TLS detail: %s\n", sslErr);
            break;
        }
    }

    if (lastState >= 0) {
        Serial.println("[MQTT] Broker rejected CONNECT. Check exact cloud device_id, secret, and auth mode (SECRET/CERT).");
    }

    gNextMqttRetryAt = millis() + kMqttRetryIntervalMs;
    return false;
}

void publishStatusToHuaweiIot(const String& taskId, const String& state, const String& detail) {
    if (!gMqttClient.connected()) {
        return;
    }

    DynamicJsonDocument doc(512);
    doc["device_id"] = AppConfig::kDeviceId;
    doc["task_id"] = taskId;
    doc["state"] = state;
    doc["detail"] = detail;
    doc["ip"] = WiFi.localIP().toString();
    doc["rssi"] = WiFi.RSSI();
    doc["ts"] = millis();

    String payload;
    serializeJson(doc, payload);
    gMqttClient.publish(gMqttStatusTopic, payload.c_str(), false);
}

void handleMqtt() {
    if (ensureMqttConnected()) {
        gMqttClient.loop();
    }
}

void postStatusToCloud(const String& taskId, const String& state, const String& detail) {
    if (WiFi.status() != WL_CONNECTED) {
        return;
    }
    publishStatusToHuaweiIot(taskId, state, detail);
}

void setUiStatus(const String& state, const String& detail, const String& taskId, bool force) {
    gUiState  = state;
    gUiDetail = detail;
    if (!taskId.isEmpty()) {
        gUiTaskId = taskId;
    }

    if (gScreenMode == ScreenMode::MENU || !gHasImage) {
        renderMenu(force);
    }
}

void renderMenu(bool force) {
    const uint32_t now = millis();
    const String wifiLine   = gWifiSsid.isEmpty() ? String("NOT SET") : limitText(gWifiSsid, 18);
    const String ipLine     = WiFi.status() == WL_CONNECTED ? limitText(WiFi.localIP().toString(), 18) : String("NO WIFI");
    const String imageLine  = gHasImage ? String("READY") : String("EMPTY");
    const String bleLine    = gBleActive ? String("ON") : String("OFF");
    const String stateLine  = limitText(gUiState, 18);
    const String detailLine = limitText(gUiDetail, 18);
    const String taskLine   = limitText(shortTaskId(gUiTaskId), 18);
    const String menuKey    = stateLine + "|" + detailLine + "|" + taskLine + "|" + wifiLine + "|" + ipLine + "|" + imageLine + "|" + bleLine;
    if (!force && menuKey == gMenuKey) {
        return;
    }

    const bool hasRenderedMenu = gLastMenuDrawAt != 0;
    const bool hitGuardWindow = hasRenderedMenu && (now - gLastMenuDrawAt) < kMenuRefreshGuardMs;
    const bool shouldCoalesce = hitGuardWindow || (force && (now - gLastMenuDrawAt) < kMenuRefreshCoalesceMs);
    if (shouldCoalesce) {
        gMenuRefreshPending = true;
        gMenuRefreshForced  = gMenuRefreshForced || force || (menuKey != gMenuKey);
        if (gMenuPendingSince == 0) {
            gMenuPendingSince = now;
        }
        return;
    }

    gMenuRefreshPending = false;
    gMenuRefreshForced  = false;
    gMenuPendingSince   = 0;
    gMenuKey        = menuKey;
    gLastMenuDrawAt = now;

    std::vector<uint8_t> frame(AppConfig::kEpdBufferSize, 0xFF);
    drawRect(frame, 0, 0, AppConfig::kEpdWidth, AppConfig::kEpdHeight, true);
    drawText(frame, 6, 6, "  MENU", 2);

    drawText(frame, 6, 30, "STATE", 1);
    drawText(frame, 6, 42, stateLine, 1);
    drawRect(frame, 4, 26, AppConfig::kEpdWidth - 8, 25, true);

    drawText(frame, 6, 56, "DETAIL", 1);
    drawText(frame, 6, 68, detailLine, 1);

    drawText(frame, 6, 84, "TASK", 1);
    drawText(frame, 6, 96, taskLine, 1);

    drawText(frame, 6, 112, "WIFI", 1);
    drawText(frame, 6, 124, wifiLine, 1);

    drawText(frame, 6, 140, "IP", 1);
    drawText(frame, 6, 152, ipLine, 1);

    drawText(frame, 6, 168, "IMAGE", 1);
    drawText(frame, 6, 180, imageLine, 1);

    drawText(frame, 64, 168, "BLE", 1);
    drawText(frame, 64, 180, bleLine, 1);

    drawRect(frame, 4, 196, AppConfig::kEpdWidth - 8, 48, true);
    drawText(frame, 8, 204, "K2 TOGGLE", 1);
    drawText(frame, 8, 216, "IMG/MENU", 1);
    drawText(frame, 8, 228, "K1 CFG", 1);

    gEpd.displayFrame(frame.data(), frame.size());
}

void flushPendingMenuRefresh() {
    if (!gMenuRefreshPending) {
        return;
    }

    const uint32_t now = millis();
    if ((now - gLastMenuDrawAt) < kMenuRefreshGuardMs) {
        return;
    }
    if (gMenuPendingSince != 0 && (now - gMenuPendingSince) < kMenuRefreshCoalesceMs) {
        return;
    }

    const bool force = gMenuRefreshForced;
    gMenuRefreshPending = false;
    gMenuRefreshForced  = false;
    gMenuPendingSince   = 0;
    renderMenu(force);
}

bool displayStoredImage(bool reportDone) {
    if (!gHasImage || gImageFrame.size() != AppConfig::kEpdBufferSize) {
        setUiStatus("IMAGE", "NO IMAGE", gUiTaskId, true);
        return false;
    }

    if (!gEpd.displayFrame(gImageFrame.data(), gImageFrame.size())) {
        setUiStatus("ERROR", "DISPLAY FAIL", gUiTaskId, true);
        postStatusToCloud(gUiTaskId, "ERROR", "DISPLAY FAIL");
        return false;
    }

    if (reportDone && !gUiTaskId.isEmpty() && gLastDisplayedTaskId != gUiTaskId) {
        saveLastDisplayedTask(gUiTaskId);
        gUiState  = "DISPLAY OK";
        gUiDetail = "IMAGE ON SCREEN";
        postStatusToCloud(gUiTaskId, "DONE", "IMAGE ON SCREEN");
    }
    return true;
}

TaskInfo pollTask() {
    TaskInfo info;
    if (WiFi.status() != WL_CONNECTED) {
        return info;
    }
    if (gHasPendingMqttTask) {
        gHasPendingMqttTask = false;
        return gPendingMqttTask;
    }
    return info;
}

bool downloadBinary(const String& url, std::vector<uint8_t>& out) {
    HTTPClient http;
    WiFiClientSecure tlsClient;
    http.setTimeout(AppConfig::kHttpTimeoutMs);
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    if (!beginHttp(http, tlsClient, url)) {
        Serial.println("[HTTP] image begin failed");
        return false;
    }

    const int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[HTTP] image GET failed, code=%d\n", code);
        const String body = http.getString();
        if (!body.isEmpty()) {
            Serial.println("[HTTP] response body:");
            Serial.println(body);
        }
        http.end();
        return false;
    }

    const int contentLength = http.getSize();
    if (contentLength > 0) {
        out.reserve(static_cast<size_t>(contentLength));
    }

    WiFiClient* stream = http.getStreamPtr();
    uint8_t buf[kHttpReadChunkSize];
    while (http.connected() && (contentLength > 0 || stream->available())) {
        const size_t available = stream->available();
        if (available == 0) {
            delay(1);
            continue;
        }
        const size_t toRead    = available > sizeof(buf) ? sizeof(buf) : available;
        const int    readBytes = stream->readBytes(buf, toRead);
        if (readBytes > 0) {
            out.insert(out.end(), buf, buf + readBytes);
        }
    }

    http.end();
    return !out.empty();
}

void processTask(const TaskInfo& task) {
    if (!task.hasTask || task.imageUrl.isEmpty()) {
        return;
    }
    if (task.taskId == gLastTaskId && gHasImage) {
        return;
    }

    Serial.printf("[TASK] new task %s\n", task.taskId.c_str());
    Serial.printf("[TASK] image url = %s\n", task.imageUrl.c_str());

    std::vector<uint8_t> frame;
    postStatusToCloud(task.taskId, "DOWNLOADING", "NEW IMAGE");

    if (!downloadBinary(task.imageUrl, frame)) {
        setUiStatus("ERROR", "DOWNLOAD FAIL", task.taskId, true);
        postStatusToCloud(task.taskId, "ERROR", "DOWNLOAD FAIL");
        return;
    }

    if (frame.size() != task.expectedBytes) {
        Serial.printf("[TASK] unexpected frame size=%u\n", static_cast<unsigned>(frame.size()));
        setUiStatus("ERROR", "FRAME SIZE FAIL", task.taskId, true);
        postStatusToCloud(task.taskId, "ERROR", "FRAME SIZE FAIL");
        return;
    }

    gImageFrame = std::move(frame);
    gHasImage   = true;
    saveLastTask(task.taskId);
    gUiTaskId = task.taskId;

    if (gScreenMode == ScreenMode::IMAGE) {
        displayStoredImage(true);
    } else {
        setUiStatus("IMAGE READY", "PRESS K2 VIEW", task.taskId, true);
        postStatusToCloud(task.taskId, "IMAGE_READY", "PRESS K2 VIEW");
    }
}

bool connectWiFiOnce() {
    if (gWifiSsid.isEmpty()) {
        enterProvisioningMode();
        return false;
    }

    if (WiFi.status() == WL_CONNECTED) {
        return true;
    }

    Serial.printf("[WiFi] connecting to %s\n", gWifiSsid.c_str());

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(gWifiSsid.c_str(), gWifiPassword.c_str());

    const uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < kWifiConnectTimeoutMs) {
        delay(300);
        Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf("[WiFi] connected, ip=%s\n", WiFi.localIP().toString().c_str());
        setUiStatus("WIFI OK", "CONNECTED", gUiTaskId, true);
        gWifiConnectRequested = true;
        stopBleProvisioning();
        return true;
    }

    Serial.println("[WiFi] connect failed");
    WiFi.disconnect(true, true);
    setUiStatus("WIFI FAIL", "START BLE CFG", gUiTaskId, true);
    enterProvisioningMode();
    gNextWifiRetryAt = millis() + kWifiRetryIntervalMs;
    return false;
}

void handleBlePendingConfig() {
    if (!gBleConfigPending) {
        return;
    }
    gBleConfigPending = false;
    connectWiFiOnce();
}

void handleButtons() {
    static bool     key2Last        = HIGH;
    static bool     key1Last        = HIGH;
    static uint32_t key1PressAt     = 0;
    static bool     key1LongHandled = false;

    const bool key2Now = digitalRead(AppConfig::kPinKey2);
    const bool key1Now = digitalRead(AppConfig::kPinKey1Boot);

    if (key2Last == HIGH && key2Now == LOW) {
        if (gScreenMode == ScreenMode::MENU) {
            if (gHasImage) {
                gScreenMode = ScreenMode::IMAGE;
                displayStoredImage(true);
            }
        } else {
            gScreenMode = ScreenMode::MENU;
            setUiStatus("WAIT UPLOAD", gHasImage ? "IMAGE READY" : "NO TASK", gUiTaskId, true);
        }
    }
    key2Last = key2Now;

    if (key1Last == HIGH && key1Now == LOW) {
        key1PressAt     = millis();
        key1LongHandled = false;
    }
    if (key1Now == LOW && !key1LongHandled && millis() - key1PressAt >= kBleLongPressMs) {
        key1LongHandled = true;
        enterProvisioningMode();
    }
    if (key1Last == LOW && key1Now == HIGH) {
        const uint32_t pressMs = millis() - key1PressAt;
        if (!key1LongHandled && pressMs > 30) {
            // KEY1 short press: enter provisioning on demand.
            enterProvisioningMode();
        }
        key1PressAt     = 0;
        key1LongHandled = false;
    }
    key1Last = key1Now;
}

}  // namespace

void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.println();
    Serial.println("[BOOT] esp32-c3 2.13 epd client");

    pinMode(AppConfig::kPinKey2,     INPUT_PULLUP);
    pinMode(AppConfig::kPinKey1Boot, INPUT_PULLUP);

    gPrefs.begin("epd-app", false);
    loadConfig();
    initMqttClient();

    gEpd.begin();
    startBleProvisioning();
}

void loop() {
    handleButtons();
    handleBleConfigAssembly();
    handleBlePendingConfig();
    flushPendingMenuRefresh();

    if (WiFi.status() != WL_CONNECTED) {
        if (gWifiConnectRequested && !gBleActive && millis() >= gNextWifiRetryAt) {
            gNextWifiRetryAt = millis() + kWifiRetryIntervalMs;
            connectWiFiOnce();
        }
        delay(20);
        return;
    }

    handleMqtt();

    const TaskInfo task = pollTask();
    processTask(task);

    delay(20);
}


