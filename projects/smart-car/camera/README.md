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
   用 Arduino IDE：打开 `WyvernCam/WyvernCam.ino`，开发板选 “AI Thinker ESP32-CAM”，分区选带 PSRAM 的默认项。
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

## 安全

摄像头拍的是家里。建议在 `secrets.h` 里设置 `CAM_TOKEN`，和小车的 `API_TOKEN` 用同一个值，网关会自动带上。设置后浏览器访问要加 `?token=口令`。
