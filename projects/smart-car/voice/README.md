# 离线语音遥控器（ESP32-S3 + ESP-SR）

不用电脑、手机，也不用连互联网：对着一块 ESP32-S3 说话，它在板子上识别命令，再通过 WiFi 发给小车。

识别用乐鑫的 ESP-SR（唤醒词 WakeNet + 命令词 MultiNet），全部在芯片上运行。Arduino 版的 ESP-SR 目前只支持英文命令；
需要中文命令时要改用 ESP-IDF 直接调用 esp-sr，见文末。

## 需要的东西

| 物品 | 说明 | 参考价 |
|---|---|---|
| ESP32-S3-DevKitC-1 N16R8 | 必须带 PSRAM，16MB Flash 放识别模型 | 约 10 欧元 |
| INMP441 I2S 麦克风模块 | 数字麦克风，抗干扰好 | 约 3 欧元 |

接线：

| INMP441 | ESP32-S3 |
|---|---|
| VDD | 3V3 |
| GND | GND |
| L/R | GND（左声道） |
| SCK | GPIO 4 |
| WS | GPIO 5 |
| SD | GPIO 6 |

## 烧录（Arduino IDE）

1. 安装 esp32 开发板包 3.x（开发板管理器搜 esp32，选 Espressif Systems）。
2. 打开 `WyvernVoice/WyvernVoice.ino`，开发板选 “ESP32S3 Dev Module”，并设置：
   - Flash Size：16MB
   - Partition Scheme：**ESP SR 16M (3MB APP/6MB SPIFFS/3.9MB MODEL)**
   - PSRAM：OPI PSRAM
3. 上传。模型文件会随固件一起写入 model 分区。
4. 默认接入小车热点 `Wyvern-Car`。小车在家里 WiFi 上时，复制 `secrets.example.h` 为 `secrets.h` 填好再烧。

命令行编译（CI 用的就是这条）：

```bash
arduino-cli compile --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PartitionScheme=esp_sr_16,PSRAM=opi" WyvernVoice
```

## 使用

先说 **“Hi ESP”** 唤醒，串口会打印“唤醒，请说命令”。之后几秒内可以连续说：

| 说 | 小车 |
|---|---|
| go forward / move forward | 前进 50cm（有码盘）或 1.5 秒 |
| go back / move back | 后退 |
| turn left / turn right | 原地转 90° |
| turn around | 原地转 180° |
| stop now / stop the car / stop moving | 停车 |
| go faster / speed up，go slower / slow down | 调速度档 |
| follow the line | 循迹（需要循迹传感器） |

安全：小车固件对每条指令都设了有效期，闭环动作需要遥控器每 400ms 续期一次。遥控器断电或断网时，小车最多 1.5 秒后自己停下。
前方障碍物拦截仍由小车自己负责。

## 中文命令

esp-sr 本身支持中文命令词（MultiNet 中文模型，用拼音定义命令），但 Arduino 的 ESP_SR 库固定加载英文模型。
要用中文，需要用 ESP-IDF 工程直接调用 esp-sr，`esp_mn_commands_add(id, "qian jin")` 这样用拼音添加命令。已列入路线图。
