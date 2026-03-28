# ESP32C3 FH4 2.13 寸黑白墨水屏云端演示工程

这个工程按你现在的目标做了重构，设备端不再使用原例程里的本地网页上传模式，改成云端下发任务。

## 工程内容

### firmware

PlatformIO 工程，适合放到 VSCode 的 PlatformIO 中直接打开。

核心能力：

1. 固定 WiFi 联网
2. 轮询云服务器获取新任务
3. 下载 122x250 黑白 1bit 原始图像
4. 刷新 2.13 寸黑白墨水屏
5. 回传任务状态
6. KEY2 按键触发测试棋盘图

### cloud_server

FastAPI 云端演示服务，包含：

1. 图片上传接口
2. 云端图片预处理，输出适合墨水屏的 1bit 数据
3. 设备轮询任务接口
4. 设备状态上报接口
5. 本地管理页静态资源托管

### local_web

一个本地轻量前端页面，用浏览器打开即可。它不是微信小程序代码，但能先把整条链路跑通。等设备联调稳定后，再把这组接口换接到真正的小程序前端就可以。

## 你需要先改的地方

先改 `firmware/include/app_config.h`：

1. `kWifiSsid`
2. `kWifiPassword`
3. `kServerBaseUrl`

如果你的云服务器地址是 `http://192.168.2.100:8000`，这里就填这个地址。

还要在运行 FastAPI 服务时设置环境变量，让设备能拿到正确下载地址：

Windows PowerShell:

```powershell
$env:SERVER_HOST="192.168.2.100"
$env:SERVER_PORT="8000"
uvicorn main:app --host 0.0.0.0 --port 8000 --reload
```

Linux 或 macOS:

```bash
export SERVER_HOST=192.168.2.100
export SERVER_PORT=8000
uvicorn main:app --host 0.0.0.0 --port 8000 --reload
```

## 云端启动方法

先进入 `cloud_server` 目录安装依赖：

```bash
pip install -r requirements.txt
```

再启动：

```bash
uvicorn main:app --host 0.0.0.0 --port 8000 --reload
```

打开浏览器访问：

```text
http://127.0.0.1:8000/web/index.html
```

## PlatformIO 侧使用方法

1. 用 VSCode 打开 `firmware` 目录
2. 修改 `app_config.h`
3. 编译并烧录到 ESP32C3
4. 打开串口监视器观察日志

上电后设备会：

1. 初始化墨水屏
2. 清屏
3. 先显示一张测试棋盘图
4. 联网并轮询云端任务

## 图像格式说明

云端输出为每行 16 字节，总共 250 行，所以完整图像大小是 4000 字节。

像素规则：

1. 白色位为 1
2. 黑色位为 0
3. 每个字节高位在前

## 关于 2.13 寸屏幕型号

这份代码当前按常见 122x250 黑白 2.13 寸屏去写，初始化流程适合大多数 SSD1680 类控制器。

如果你这块 24PIN 屏属于另一个子版本，可能会出现两类情况：

1. 能通信但刷新异常
2. Busy 电平逻辑相反

如果出现第二种情况，把 `app_config.h` 里的 `kBusyActiveLevel` 从 `LOW` 改成 `HIGH` 再试一次。

如果出现第一种情况，需要针对你的具体屏幕控制器微调 `src/epd_213_bw.cpp` 里的初始化寄存器序列。
