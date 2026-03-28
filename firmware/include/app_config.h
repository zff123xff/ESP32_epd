#pragma once

#include <Arduino.h>

namespace AppConfig {

constexpr char kDeviceId[] = "69c55e7b7f2e6c302f60ed03_esp32";


// TLS root CA PEM for HTTPS server validation.
// Leave empty to allow insecure TLS during development.
constexpr char kTlsRootCaPem[] = "";

constexpr uint32_t kHttpTimeoutMs = 12000;

// Huawei Cloud IoTDA (MQTT over TLS)
constexpr char kHuaweiIotHost[] = "1958c530ee.st1.iotda-device.cn-north-4.myhuaweicloud.com";
constexpr uint16_t kHuaweiIotPort = 8883;
constexpr char kHuaweiDeviceId[] = "69c55e7b7f2e6c302f60ed03_esp32";
constexpr char kHuaweiDeviceSecret[] = "ESP32esp";
// Optional explicit MQTT client id. Leave empty to auto-generate:
// <device_id>_0_0_<yyyyMMddHH> based on NTP time.
constexpr char kHuaweiMqttClientId[] = "";
constexpr char kNtpServer1[] = "ntp.aliyun.com";
constexpr char kNtpServer2[] = "ntp1.aliyun.com";
constexpr long kNtpGmtOffsetSec = 0;
constexpr int kNtpDaylightOffsetSec = 0;
// Topic templates, %s will be replaced by device id.
constexpr char kHuaweiSubTopicTemplate[] = "$oc/devices/69c55e7b7f2e6c302f60ed03_esp32/sys/messages/down";
constexpr char kHuaweiStatusTopicTemplate[] = "$oc/devices/69c55e7b7f2e6c302f60ed03_esp32/sys/messages/up";

constexpr int kPinEpdCs = 3;
constexpr int kPinEpdDc = 4;
constexpr int kPinEpdRst = 5;
constexpr int kPinEpdClk = 6;
constexpr int kPinEpdMosi = 7;
constexpr int kPinEpdBusy = 8;
constexpr int kPinSpiMiso = 2;

constexpr int kPinKey2 = 1;
constexpr int kPinKey1Boot = 9;

constexpr uint16_t kEpdWidth = 122;
constexpr uint16_t kEpdHeight = 250;
constexpr size_t kEpdRowBytes = (kEpdWidth + 7) / 8;
constexpr size_t kEpdBufferSize = kEpdRowBytes * kEpdHeight;

// Most 2.13-inch B/W panels use active-low busy.
constexpr uint8_t kBusyActiveLevel = HIGH;

}  // namespace AppConfig
