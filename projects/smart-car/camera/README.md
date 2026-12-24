# 车载摄像头（ESP32-CAM）

给小车加一双“眼睛”：AI 网关的 `look` 工具通过它拍照，交给多模态模型看；手机上也能看实时画面。

## 需要的东西

| 物品 | 说明 |
|---|---|
| AI-Thinker ESP32-CAM | 自带 OV2640 摄像头和 4MB PSRAM，约 6~8 欧元 |
| ESP32-CAM-MB 底板 | 带 USB 口，用来烧录和供电；没有的话用 USB 转 TTL 模块 |
| 供电 | 5V，至少 1A。和小车共用电池时从降压模块的 5V 取电，**不要**接 3.3V |

摄像头装在车头，镜头朝前，和超声波同一个方向。装倒了在 `config.h` 里把 `CAM_VFLIP` 改成 1。

## 烧录

1. 复制 `WyvernCam/secrets.example.h` 为 `WyvernCam/secrets.h`。填家里 WiFi 就接入家里；留空则接入小车自己的热点 `Wyvern-Car`。
2. 用 PlatformIO：在本目录运行 `pio run -t upload`，再 `pio device monitor` 看串口里打印的 IP。
   用 Arduino IDE：先在仓库根目录运行一次 `python tools/link_arduino_libs.py`（无线升级代码在共享库 `libraries/Wyvern` 里），再打开 `WyvernCam/WyvernCam.ino`，开发板选 “AI Thinker ESP32-CAM”，“Partition Scheme” 选 “Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS)”（默认的 Huge APP 没有升级分区，选它就用不了无线升级；PlatformIO 已在 `platformio.ini` 里设好）。
3. 没有 MB 底板时，烧录前要把 IO0 接 GND，烧完断开再上电。

## 使用

- 浏览器打开 `http://wyvern-cam.local`（或串口里的 IP）看实时画面。
- AI 网关：`wyvern-ai chat --car http://wyvern-car.local --camera http://wyvern-cam.local`，然后说“看看前面有什么”。
- 只拍一张：`wyvern-ai look --camera http://wyvern-cam.local`。

| 接口 | 说明 |
|---|---|
| `GET /capture` | 一张 JPEG |
| `GET :81/stream` | MJPEG 视频流 |
| `GET /status` | 分辨率、画质、信号强度等 |
| `GET /control?res=qvga\|vga\|svga&quality=10..63&flash=0\|1&vflip=0\|1&hmirror=0\|1` | 调参数 |

默认 QVGA（320×240）：给模型看足够，图片约 10KB，传输和推理都快。

## 无线升级

摄像头装到车上以后就不方便再插 USB 了。在 `secrets.h` 里设置 `OTA_PASSWORD`（至少 8 位）并用 USB 烧录一次，之后摄像头连上网络（家里 WiFi 或小车热点）就能无线更新：

```bash
export WYVERN_OTA_PASSWORD=你的口令        # Windows PowerShell：$env:WYVERN_OTA_PASSWORD="你的口令"
pio run -e esp32cam-ota -t upload          # 找不到 wyvern-cam.local 时加 --upload-port 摄像头的IP
```

Arduino IDE 里选网络端口 `wyvern-cam` 上传。升级时视频流会断开，写完自动重启；失败也会重启，继续运行旧固件。
分区表必须是带升级分区的（见上面“烧录”），从默认的 Huge APP 换过来后第一次要用 USB 烧。

## 安全

摄像头拍的是家里。建议在 `secrets.h` 里设置 `CAM_TOKEN`，和小车的 `API_TOKEN` 用同一个值，网关会自动带上。设置后浏览器访问要加 `?token=口令`。
