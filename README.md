# Wyvern · 双足飞龙

硬件与嵌入式开发基座：Arduino、STM32、ESP32 等平台上的传感器、控制与软硬件集成项目。

## 目录约定

```
Wyvern/
├── projects/            # 每个硬件项目一个子目录
│   └── <项目名>/
│       ├── README.md    # 项目说明、物料清单、接线、上手步骤
│       ├── firmware/    # 固件（优先 PlatformIO，同时兼容 Arduino IDE）
│       ├── docs/        # 接线图、仿真说明等补充资料
│       └── hardware/    # 可选：原理图、PCB、3D 打印件
└── README.md
```

- 固件统一用 PlatformIO 管理依赖和板型；源码目录同时是一个 Arduino IDE 能直接打开的草图文件夹。
- 本地 WiFi 密码等敏感配置写在 `secrets.h`，已在 `.gitignore` 中排除。
- 没有实物时，先用 [Velxio](https://velxio.dev/) 在浏览器里仿真，再上真板。

## 项目列表

| 项目 | 平台 | 说明 |
| --- | --- | --- |
| [smart-car](projects/smart-car/) | ESP32 + Python | 手机网页遥控、自然语言 AI 控制（能看图）的双电机小车；可选码盘闭环、循迹、舵机扫描、摄像头、离线语音 |
