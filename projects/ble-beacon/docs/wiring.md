# 接线

写法规范见仓库的 [接线与物料清单规范](../../../docs/wiring-and-bom.md)。动手前先断电，接完对照下表逐根检查。

## 电源

```
锂电池 + ──┬──▶ 开发板 5V 引脚（板载稳压到 3.3V）
           └──▶ R1 220kΩ ──┬──▶ GPIO3
                           ├── R2 220kΩ ──▶ GND
                           └── C1 100nF ──▶ GND
锂电池 − ─────▶ GND
BME280 由开发板 3V3 供电，所有 GND 接在一起
```

- **USB 和电池不要同时接**：调试时拔掉电池，用 USB 供电，这时电量读数没有意义（可把 `config.h` 的 `BATTERY_ENABLED` 设为 0）。
- 分压电阻一直接在电池上，两个 220kΩ 常驻耗电约 8µA。阻值再大 ADC 读数会不稳，C1 就是为了稳住读数。
- 满电 4.2V 分压后是 2.1V，在 ESP32-C3 ADC 的量程内。

## 信号

| 开发板引脚 | 接到 | 作用 | 备注 |
| --- | --- | --- | --- |
| GPIO6 | BME280 SDA | I2C 数据 | 模块自带上拉电阻 |
| GPIO7 | BME280 SCL | I2C 时钟 | |
| GPIO3 | R1 和 R2 之间 | 电池电压 | 只能用 ADC1 的 GPIO0–4 |
| GPIO4 | D1（经 R3 220Ω）→ GND | 调试指示灯 | 可选，不接也能用 |
| 3V3 | BME280 VCC | 传感器供电 | |
| GND | BME280 GND、R2、C1、电池 − | 共地 | |

用 DHT22 代替 BME280 时：DHT22 的 VCC 接 3V3、DATA 接 GPIO10、GND 接 GND，`config.h` 里把 `SENSOR_KIND` 改成 `SENSOR_KIND_DHT22`。

## 注意

- 逻辑电平 3.3V，BME280 模块要选 3.3V 的（多数模块带稳压，3.3V、5V 都能接）。
- GPIO2、8、9 上电时被读取，不要接外设；板载 RGB 灯在 GPIO8。其余限制见 [开发板速查](../../../docs/boards.md#esp32-c3-devkitm-1esp32c3)。
