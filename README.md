# ESP32-C3 墨水屏云端演示项目

基于 ESP32-C3 + 2.13 寸黑白墨水屏（122x250）的端到端演示：

1. 设备通过 BLE 配网
2. 连接华为云 IoTDA（MQTT over TLS）接收任务
3. 从华为云 OBS 下载 1bit 图像二进制帧
4. 刷新墨水屏显示
5. 回传任务状态到 IoTDA

项目同时提供 FastAPI 管理后端和本地网页管理页面，便于上传图片并下发任务。

## 仓库结构

- `firmware`：ESP32-C3 PlatformIO 固件工程
- `cloud_server`：FastAPI 服务（图片处理、OBS 上传、IoTDA 下发、状态记录）
- `local_web`：本地管理页面（通过后端接口上传任务和查看设备状态）

## 系统流程

1. 管理端在网页上传图片到 `POST /admin/upload`
2. `cloud_server` 将图片转换为墨水屏帧格式（122x250，1bit，4000 字节）
3. 后端上传帧文件到 OBS，并生成下载 URL
4. 后端通过 IoTDA 应用侧 API 下发消息给设备（包含 `task_id`、`image_url`、`expected_bytes`）
5. 固件收到 MQTT 消息后下载图片，校验长度，缓存并显示
6. 固件通过 IoTDA 上报状态，后端可通过 `GET /admin/tasks` 与 `GET /admin/devices` 查看

## 固件说明（firmware）

### 当前实现要点

- 首次启动进入 BLE 配网模式（服务 + 特征写入 WiFi 信息）
- WiFi 凭据当前不持久化（重启后需重新配网）
- 配网成功后连接 WiFi、同步 NTP、连接 IoTDA MQTT
- 支持从 MQTT 消息解析 `task_id` / `image_url` / `expected_bytes`
- 下载图像并校验帧大小后再显示
- 屏幕支持两种模式：
  - `MENU`：显示状态信息
  - `IMAGE`：显示图像
- 按键行为：
  - `KEY2`：`MENU` / `IMAGE` 切换
  - `KEY1(boot)`：短按或长按（约 1.8s）均进入 BLE 配网

### 关键配置文件

编辑 `firmware/include/app_config.h`：

- `kDeviceId`
- `kHuaweiIotHost`
- `kHuaweiIotPort`
- `kHuaweiDeviceId`
- `kHuaweiDeviceSecret`
- `kHuaweiSubTopicTemplate`
- `kHuaweiStatusTopicTemplate`
- `kTlsRootCaPem`（生产建议配置 CA，开发阶段可留空）
- 引脚定义与 `kBusyActiveLevel`

### 编译与烧录

安装 PlatformIO Core，或使用 VS Code 的 PlatformIO 插件

## 云服务说明（cloud_server）

### 后端能力

- `POST /admin/upload`：上传图片并创建任务（转换、上传 OBS、下发 IoTDA）
- `GET /admin/tasks`：查看任务列表
- `GET /admin/devices`：查看设备状态
- `POST /device/report`：设备状态上报
- `POST /device/heartbeat`：设备心跳
- `GET /health`：服务健康检查
- 挂载 `local_web` 为 `/web`

### 安装依赖

```bash
cd cloud_server
pip install -r requirements.txt
```

### 环境变量

在 `cloud_server/.env` 配置（按需）：

- OBS 相关
  - `HWCLOUD_OBS_SERVER`
  - `HWCLOUD_OBS_BUCKET`
  - `HWCLOUD_OBS_ACCESS_KEY_ID`
  - `HWCLOUD_OBS_SECRET_ACCESS_KEY`
  - `HWCLOUD_OBS_PREFIX`（可选，默认 `epd`）
  - `HWCLOUD_OBS_PUBLIC_BASE_URL`（可选）
  - `HWCLOUD_OBS_SIGNED_URL_EXPIRES`（可选，默认 `86400`）
- IoTDA 应用侧下发相关
  - `HWCLOUD_IOTDA_APP_ENDPOINT`
  - `HWCLOUD_IOTDA_PROJECT_ID`
  - `HWCLOUD_IOTDA_INSTANCE_ID`（可选）
  - `HWCLOUD_IOTDA_REGION_ID`（默认 `cn-north-4`）
  - `HWCLOUD_IOTDA_ACCESS_KEY_ID`
  - `HWCLOUD_IOTDA_SECRET_ACCESS_KEY`
  - `HWCLOUD_IOTDA_TOPIC_FULL_NAME`（可选，默认代码内主题）
  - `HWCLOUD_IOTDA_MESSAGE_NAME`（可选，默认 `epd_image`）
- 服务对外地址（用于生成 `report_url`）
  - `CLOUD_SERVER_PUBLIC_BASE_URL`（例如 `http://<你的IP>:8000`）

### 启动服务

```bash
cd cloud_server
uvicorn main:app --host 0.0.0.0 --port 8000 --reload
```

Windows 也可直接运行：

```powershell
cloud_server\start_server.bat
```

启动后访问：

- `http://127.0.0.1:8000/health`
- `http://127.0.0.1:8000/web/index.html`

## 本地管理页（local_web）

`local_web/index.html` 提供最小管理功能：

1. 设置后端地址
2. 输入设备 ID
3. 上传图片并选择适配方式（`contain` / `cover`）
4. 刷新查看设备和任务状态

## 图像格式说明

- 分辨率：`122 x 250`
- 行字节数：`(122 + 7) / 8 = 16`
- 总大小：`16 x 250 = 4000` 字节
- 像素编码：
  - 白色位为 `1`
  - 黑色位为 `0`
  - 高位在前（MSB first）

## 常见问题

1. 设备一直连不上 MQTT
- 先确认 NTP 已同步（MQTT 鉴权依赖 UTC 小时串）
- 检查 `device_id`、`device_secret`、主题是否与 IoTDA 控制台一致
- 若使用 TLS 校验，确认 `kTlsRootCaPem` 正确

2. 设备收到任务但不显示
- 检查 `expected_bytes` 是否为 `4000`
- 检查下载 URL 是否可访问（OBS 签名是否过期）
- 查看串口日志中 `DOWNLOAD FAIL` 或 `FRAME SIZE FAIL`

3. 屏幕刷新异常或卡 Busy
- 根据屏幕模组尝试调整 `kBusyActiveLevel`（`HIGH` / `LOW`）
- 核对 `epd_213_bw.cpp` 初始化序列是否匹配你的面板控制器

## 开发建议

1. 当前固件未持久化 WiFi，可按需将凭据写入 `Preferences`
2. 建议把 `app_config.h` 中敏感字段迁移为构建时注入
3. 建议在云端增加任务重试、签名 URL 续期和更完整的审计日志
4. 建议加入低功耗运行

## 硬件说明
 本项目使用的硬件是b站up主扫地走人制作的墨水屏，感兴趣可以去他的淘宝墨水屏小店支持一下