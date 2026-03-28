$path = Join-Path $PSScriptRoot '..\firmware\src\main.cpp'
$path = (Resolve-Path $path).Path
$content = Get-Content -Path $path -Raw

$content = [regex]::Replace(
    $content,
    'struct TaskInfo \{\s*bool hasTask = false;\s*String taskId;\s*String imageUrl;\s*uint32_t version = 0;\s*size_t expectedBytes = AppConfig::kEpdBufferSize;\s*\};',
@'
struct TaskInfo {
    bool hasTask = false;
    String taskId;
    String imageUrl;
    String reportUrl;
    uint32_t version = 0;
    size_t expectedBytes = AppConfig::kEpdBufferSize;
};
'@)

$content = [regex]::Replace(
    $content,
    'bool gHasPendingMqttTask = false;\s*char gMqttHost\[128\] = \{0\};',
@'
bool gHasPendingMqttTask = false;
String gCurrentReportUrl;
char gMqttHost[128] = {0};
'@)

$content = [regex]::Replace(
    $content,
    'task\.taskId = String\(static_cast<const char\*>\(src\["task_id"\] \| src\["id"\] \| requestId\.c_str\(\)\)\);\s*task\.imageUrl = String\(static_cast<const char\*>\(src\["image_url"\] \| src\["imageUrl"\] \| src\["url"\] \| ""\)\);\s*task\.version = src\["version"\] \| 0;\s*task\.expectedBytes = src\["expected_bytes"\] \| AppConfig::kEpdBufferSize;\s*task\.taskId\.trim\(\);\s*task\.imageUrl\.trim\(\);\s*return !task\.imageUrl\.isEmpty\(\);',
@'
task.taskId = String(static_cast<const char*>(src["task_id"] | src["id"] | requestId.c_str()));
    task.imageUrl = String(static_cast<const char*>(src["image_url"] | src["imageUrl"] | src["url"] | ""));
    task.reportUrl = String(static_cast<const char*>(src["report_url"] | src["reportUrl"] | ""));
    task.version = src["version"] | 0;
    task.expectedBytes = src["expected_bytes"] | AppConfig::kEpdBufferSize;
    task.taskId.trim();
    task.imageUrl.trim();
    task.reportUrl.trim();
    return !task.imageUrl.isEmpty();
'@)

$content = [regex]::Replace(
    $content,
    'void publishStatusToHuaweiIot\(const String& taskId, const String& state, const String& detail\);',
@'
void publishStatusToHuaweiIot(const String& taskId, const String& state, const String& detail);
bool postStatusHttpToCloud(const String& reportUrl, const String& taskId, const String& state, const String& detail);
void postStatusToCloud(const String& taskId, const String& state, const String& detail, const String& reportUrl = "");
'@)

$content = [regex]::Replace(
    $content,
    'void postStatusToCloud\(const String& taskId, const String& state, const String& detail\) \{\s*if \(WiFi\.status\(\) != WL_CONNECTED\) \{\s*return;\s*\}\s*publishStatusToHuaweiIot\(taskId, state, detail\);\s*\}',
@'
bool postStatusHttpToCloud(const String& reportUrl, const String& taskId, const String& state, const String& detail) {
    if (WiFi.status() != WL_CONNECTED || reportUrl.isEmpty()) {
        return false;
    }

    HTTPClient http;
    WiFiClientSecure tlsClient;
    http.setTimeout(AppConfig::kHttpTimeoutMs);
    if (!beginHttp(http, tlsClient, reportUrl)) {
        Serial.println("[HTTP] report begin failed");
        return false;
    }

    http.addHeader("Content-Type", "application/json");

    DynamicJsonDocument doc(512);
    doc["device_id"] = AppConfig::kDeviceId;
    doc["task_id"] = taskId;
    doc["state"] = state;
    doc["detail"] = detail;
    doc["version"] = 1;
    doc["ip"] = WiFi.localIP().toString();
    doc["rssi"] = WiFi.RSSI();

    String payload;
    serializeJson(doc, payload);

    const int code = http.POST(reinterpret_cast<const uint8_t*>(payload.c_str()), payload.length());
    if (code < 200 || code >= 300) {
        Serial.printf("[HTTP] report POST failed, code=%d\n", code);
        const String body = http.getString();
        if (!body.isEmpty()) {
            Serial.println(body);
        }
        http.end();
        return false;
    }

    http.end();
    return true;
}

void postStatusToCloud(const String& taskId, const String& state, const String& detail, const String& reportUrl) {
    if (WiFi.status() != WL_CONNECTED) {
        return;
    }
    publishStatusToHuaweiIot(taskId, state, detail);
    const String targetReportUrl = reportUrl.isEmpty() ? gCurrentReportUrl : reportUrl;
    postStatusHttpToCloud(targetReportUrl, taskId, state, detail);
}
'@)

$content = [regex]::Replace(
    $content,
    'std::vector<uint8_t> frame;\s*postStatusToCloud\(task\.taskId, "DOWNLOADING", "NEW IMAGE"\);\s*if \(!downloadBinary\(task\.imageUrl, frame\)\) \{\s*setUiStatus\("ERROR", "DOWNLOAD FAIL", task\.taskId, true\);\s*postStatusToCloud\(task\.taskId, "ERROR", "DOWNLOAD FAIL"\);\s*return;\s*\}\s*if \(frame\.size\(\) != task\.expectedBytes\) \{\s*Serial\.printf\("\[TASK\] unexpected frame size=%u\\n", static_cast<unsigned>\(frame\.size\(\)\)\);\s*setUiStatus\("ERROR", "FRAME SIZE FAIL", task\.taskId, true\);\s*postStatusToCloud\(task\.taskId, "ERROR", "FRAME SIZE FAIL"\);\s*return;\s*\}\s*gImageFrame = std::move\(frame\);\s*gHasImage   = true;\s*saveLastTask\(task\.taskId\);\s*gUiTaskId = task\.taskId;\s*if \(gScreenMode == ScreenMode::IMAGE\) \{\s*displayStoredImage\(true\);\s*\} else \{\s*setUiStatus\("IMAGE READY", "PRESS K2 VIEW", task\.taskId, true\);\s*postStatusToCloud\(task\.taskId, "IMAGE_READY", "PRESS K2 VIEW"\);\s*\}',
@'
std::vector<uint8_t> frame;
    postStatusToCloud(task.taskId, "DOWNLOADING", "NEW IMAGE", task.reportUrl);

    if (!downloadBinary(task.imageUrl, frame)) {
        setUiStatus("ERROR", "DOWNLOAD FAIL", task.taskId, true);
        postStatusToCloud(task.taskId, "ERROR", "DOWNLOAD FAIL", task.reportUrl);
        return;
    }

    if (frame.size() != task.expectedBytes) {
        Serial.printf("[TASK] unexpected frame size=%u\n", static_cast<unsigned>(frame.size()));
        setUiStatus("ERROR", "FRAME SIZE FAIL", task.taskId, true);
        postStatusToCloud(task.taskId, "ERROR", "FRAME SIZE FAIL", task.reportUrl);
        return;
    }

    gImageFrame = std::move(frame);
    gHasImage   = true;
    gCurrentReportUrl = task.reportUrl;
    saveLastTask(task.taskId);
    gUiTaskId = task.taskId;

    if (gScreenMode == ScreenMode::IMAGE) {
        displayStoredImage(true);
    } else {
        setUiStatus("IMAGE READY", "PRESS K2 VIEW", task.taskId, true);
        postStatusToCloud(task.taskId, "IMAGE_READY", "PRESS K2 VIEW", task.reportUrl);
    }
}
'@)

Set-Content -Path $path -Value $content -Encoding UTF8
