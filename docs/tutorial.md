# 新手教程：从零做一个感应夜灯

这篇教程从“想在走廊装个感应夜灯”开始，按仓库约定的流程一步步做完：想清楚需求、选元件、生成项目、先写纯逻辑和单元测试、接硬件、仿真、写文档、提交，最后上真板。做完得到的就是 [`projects/motion-light`](../projects/motion-light/) 里的代码，每一步都可以对照着看。

开始前请先按 [上手指南](getting-started.md) 装好工具，并跑通过一次 `hello` 项目。教程里的命令都在仓库根目录执行，除非特别说明。

## 1. 先想清楚要做什么

一句话需求：**天黑以后有人经过，灯亮；人走了，过一会儿灭。**

把它拆成输入、输出和规则：

| | 内容 |
| --- | --- |
| 输入 | 环境亮度（光敏电阻）、有没有人（人体红外传感器） |
| 输出 | 灯的亮度（MOSFET 开关 12V 灯带，PWM 调光） |
| 规则 | 天黑并且有人时亮；最后一次有人之后再亮 60 秒；白天不亮 |

然后多想一步：真实环境里，这几条规则会在哪里出问题？

- **傍晚亮度在阈值附近晃**：读数一会儿 299 一会儿 301，灯会“犹豫”。用两个阈值：低于 300 算天黑，高于 450 才算天亮，中间保持原判断（回差）。
- **车灯扫过、有人挡了一下光**：读数短暂变化。越过阈值要持续 5 秒才改判断。
- **灯照到光敏电阻**：灯一亮，读数变高，被判成天亮，灯灭；一灭又是天黑……来回闪。灯亮着、以及刚灭的 3 秒内，不判断明暗。
- **人一直在**：人体传感器持续有信号，灯一直亮，延时从人离开时才开始算。
- **刚通电**：HC-SR501 上电后约 1 分钟输出不稳定，这段时间不认。
- **一直开着**：`millis()` 约 49.7 天回绕一次，计时不能存绝对时间点（见 [固件约定](firmware-guide.md#主循环不阻塞)）。

这一步写在纸上就行，但它决定了后面代码的结构和要写哪些测试。边界情况在这里想到，比装好以后在现场调省事得多。

**验收条件**也在这时定下来：白天有人不亮、天黑没人不亮、天黑有人亮、人走后延时内还亮、延时到了熄灭、灯光不会让它来回闪。后面的单元测试和仿真场景就按这几条写。

## 2. 选开发板和元件

开发板选 **Arduino Nano**：5V 逻辑，和 HC-SR501、光敏电阻分压直接配合；有 PWM 和模拟输入；便宜；而且仓库对 Uno、Nano 提供免费的本地仿真，CI 每次都能把测试场景跑一遍。各开发板的取舍见 [开发板速查](boards.md)。

| 元件 | 为什么选它 |
| --- | --- |
| HC-SR501 人体红外模块 | 常见、便宜，输出就是一个高低电平；延时和灵敏度可调 |
| GL5528 光敏电阻 + 10kΩ 电阻 | 组成分压接 A0，越亮读数越大。不同批次阻值差别大，所以阈值要装好后标定 |
| 逻辑电平 N 沟道 MOSFET（IRLZ44N 或 AO3400） | 用 5V 的引脚开关 12V 灯带。**不要用 IRF520 模块**：它要 10V 栅压才能完全导通，5V 下会发热、灯偏暗 |
| 220Ω、100kΩ 电阻 | 栅极串联电阻；栅极下拉，保证复位期间灯是灭的 |
| 12V LED 灯带和适配器 | 适配器同时经 VIN 给 Nano 供电 |

物料只写在 `hardware/bom.csv` 一处，README 里的表格由工具生成，写法见 [接线与物料清单规范](wiring-and-bom.md)。

## 3. 生成项目

```bash
python tools/wyvern.py new motion-light --board nano --title "感应夜灯"
```

生成的骨架已经能编译、能跑：

- `firmware/platformio.ini`：三个环境，`nano`（真板）、`sim`（仿真，打开 `WYVERN_SIM`）、`native`（电脑上跑单元测试）。
- `firmware/MotionLight/`：`MotionLight.ino` 主程序，`config.h` 放引脚和参数，`app.h` 放串口命令解析、心跳灯这类纯逻辑。
- `test/`、`fuzz/`：单元测试和模糊测试的样例。
- 共享库 [libraries/Wyvern](../libraries/Wyvern/)：按行读串口、开机秒数这类通用部件来自这里，`platformio.ini` 已经引用。写新功能前先翻一下它的[接口说明](../libraries/Wyvern/API.md)，按键、滤波、迟滞、定时这些不用自己再写。
- `sim/`：Velxio 仿真工程，`docs/wiring.md`、`hardware/bom.csv`、`README.md`、`ROADMAP.md`。
- `.github/workflows/motion-light.yml`：CI；根目录三份 README 的项目表各加了一行。

搜索 `TODO(new-project)`，这些是要换成自己内容的地方，`python tools/wyvern.py check` 会提醒还剩哪些。

## 4. 先写纯逻辑：`light.h`

把“什么时候亮、亮多少”这件事写成一个不依赖 Arduino 的类，放在 [`light.h`](../projects/motion-light/firmware/MotionLight/light.h)。它不读引脚、不调 `millis()`，所有输入都从参数传进来：

```cpp
// 返回灯此刻应有的亮度 0..255（PWM 占空比）
uint8_t update(uint32_t now, uint16_t reading, bool motion, Mode mode);
```

这样做的好处是它能在电脑上测试：几秒钟就能模拟“几个月没人”“`millis()` 回绕”这种在真板上根本等不到的情况。

计时按两次调用之间经过的毫秒累加，不存“几点几分该灭灯”这种绝对时间点：

```cpp
dt = now - last_;  // 无符号减法，millis() 回绕后依然正确
last_ = now;

idle_ = motion ? 0 : addSat(idle_, dt);            // 多久没人了（加到上限就不再加）
offFor_ = level_ == 0 ? addSat(offFor_, dt) : 0;   // 灯灭了多久
judge(reading, dt);                                // 明暗判断

// 自动模式：天黑，并且此刻有人或离上次有人不到 holdMs
target_ = (dark_ && (motion || idle_ < p_.holdMs)) ? kFull : 0;
```

第 1 步想到的几个问题，都落在 `judge()` 里：

```cpp
void judge(uint16_t reading, uint32_t dt) {
  if (level_ != 0 || offFor_ < p_.settleMs) {  // 灯没灭透或刚灭：不判断
    crossing_ = false;
    return;
  }
  // 回差：现在是天黑，要高于 brightAbove 才变天亮；现在是天亮，要低于 darkBelow 才变天黑
  const bool wantDark = dark_ ? reading <= p_.brightAbove : reading < p_.darkBelow;
  // ……读数越过阈值后持续 confirmMs 才改判断
}
```

阈值、时间都放在 `Params` 结构里由调用方传入，`light.h` 本身没有一个具体数字。这样单元测试可以用自己的参数，固件用 `config.h` 里的参数，两边互不干扰。

## 5. 写单元测试

测试放在 [`test/test_light/test_main.cpp`](../projects/motion-light/firmware/test/test_light/test_main.cpp)。先写一个小工具，按固定步长推进时间，模拟 `loop()` 反复调用：

```cpp
// 保持输入不变 ms 毫秒，返回最后的亮度
uint8_t run(uint32_t ms, uint16_t reading, bool motion, Mode mode = Mode::Auto) {
  uint8_t level = c.level();
  for (uint32_t t = 0; t < ms; t += kStep) {
    now += kStep;
    level = step(reading, motion, mode);
  }
  return level;
}
```

然后把第 1 步的每条验收条件和边界情况写成一个测试。比如“灯光不会让它误判天亮”：

```cpp
static void test_own_light_does_not_count_as_daylight() {
  Rig r(params());
  r.step(kDark, false);
  r.run(20, kDark, true);
  // 灯亮后照到光敏电阻，读数很高：不改判断，灯一直亮到延时结束
  TEST_ASSERT_EQUAL_UINT8(255, r.run(59000, kBright, false));
  TEST_ASSERT_TRUE(r.c.dark());
  // ……
}
```

运行：

```bash
cd projects/motion-light/firmware
pio test -e native
```

值得专门写测试的，通常是时间相关的边界：刚好到延时的那一毫秒、两次调用隔了很久、`millis()` 回绕、几个月没有输入。`test_light` 一共 19 个测试，都在电脑上跑，一秒钟出结果。

## 6. 参数放进 `config.h`

引脚、阈值、时间全部集中在 [`config.h`](../projects/motion-light/firmware/MotionLight/config.h)，代码里不写具体数字。仿真需要不同参数时，用 `WYVERN_SIM` 分开：

```cpp
#define LIGHT_DARK_BELOW   300  // 读数低于它算天黑
#define LIGHT_BRIGHT_ABOVE 450  // 高于它算天亮。两者之间是回差
#if WYVERN_SIM
#define LIGHT_CONFIRM_MS 500    // 仿真：缩短时间，场景几秒内跑完
#else
#define LIGHT_CONFIRM_MS 5000   // 越过阈值持续这么久才改判断
#endif
```

参数之间有约束时，在 `.ino` 里用 `static_assert` 检查，配错了直接编译不过，而不是上板后行为古怪：

```cpp
static_assert(LIGHT_DARK_BELOW < LIGHT_BRIGHT_ABOVE, "LIGHT_DARK_BELOW 要小于 LIGHT_BRIGHT_ABOVE，两者之间是回差");
```

## 7. 接上硬件：`MotionLight.ino`

`.ino` 只做和硬件打交道的事：读传感器、把结果交给 `light.h`、写引脚、打印日志。主循环每 20 ms 调一次：

```cpp
static void control(uint32_t now) {
  g_reading = readLight();                                   // A0 读 8 次取平均
  g_motion = g_pirReady && digitalRead(PIN_PIR) == HIGH;

  const uint8_t level = g_light.update(now, g_reading, g_motion, g_mode);
  writeLamp(level);  // 先动引脚再打印日志，仿真场景按日志检查引脚

  if (g_light.on() != g_wasOn) {
    g_wasOn = g_light.on();
    Serial.println(g_wasOn ? F("[lamp] 开") : F("[lamp] 关"));
  }
  // ……天黑、天亮也各打印一行
}
```

几条约定（详见 [固件约定](firmware-guide.md)）：

- `loop()` 里不用 `delay()`，用 `now - last >= period` 判断时间到了没有。
- 串口日志用中文，前面带 `[lamp]` 这样的 ASCII 标签，方便过滤；字符串常量包在 `F()` 里，省 Nano 只有 2 KB 的 RAM。
- 启动完成打印一行 `READY`，仿真和脚本以它为准。

加串口命令分三处：`app.h` 的 `Cmd` 枚举加一项、`parseCommand()` 里认出它、`.ino` 的 `handleLine()` 里处理它；再在 `test/test_app` 里补一行解析测试。这个项目加了 `mode auto|on|off` 和标定用的 `watch on|off`。

## 8. 仿真

[`sim/diagram.json`](../projects/motion-light/sim/diagram.json) 用仿真器里有的元件代替真实元件：电位器代替光敏电阻，按键代替人体传感器（一端接 5V，再用 10kΩ 下拉到 GND，按住就是“有人”），LED 代替灯带。

[`sim/scenario.yaml`](../projects/motion-light/sim/scenario.yaml) 把验收条件写成步骤：

```yaml
  - set-control:               # 天黑了
      part-id: ldr
      control: value
      value: 100
  - wait-serial: "[light] 天黑了"
  - set-control:               # 有人来了
      part-id: pir
      control: pressed
      value: 1
  - wait-serial: "[lamp] 开"
  - expect-pin:
      part-id: nano
      pin: "9"
      expected: 1
```

本机运行（需要 Node.js 20 或更新）：

```bash
python tools/wyvern.py sim motion-light
```

仿真确实发现了一个没想到的情况：场景先在白天按了一下“有人”，紧接着把亮度调暗，结果灯一判定天黑就亮了。原因是离上次有人还不到延时时间。这其实是合理的行为（傍晚有人刚经过就天黑了，人很可能还在附近），于是先补了一个单元测试 `test_motion_just_before_dark_still_counts` 把它写成明确的规则，再在场景里多等几秒。仿真和测试对不上时，先判断哪一边是对的，再改另一边。

步骤的完整写法、在网页上手动仿真，见 [Velxio 仿真](velxio.md)。

## 9. 模糊测试（可选）

单元测试检查你想到的情况，模糊测试用随机输入去找你没想到的。[`fuzz/fuzz_light.cpp`](../projects/motion-light/firmware/fuzz/fuzz_light.cpp) 用随机的参数、读数、有人/没人、模式和时间间隔驱动控制器，每一步检查几条不变量：

- 明暗判断只在灯全灭时改变，并且和读数一致；
- 自动模式下灯亮一定是天黑，天黑有人一定亮；
- 亮度朝目标走、不越过，渐变速度不超过设定值。

运行方法见 [固件约定](firmware-guide.md#模糊测试)。

## 10. 写文档

- [`docs/wiring.md`](../projects/motion-light/docs/wiring.md)：电源怎么走、每根信号线接哪、安装注意事项。大电流负载（灯带）单独画出它的电源路径。
- `README.md`：做什么、物料、接线摘要、烧录、使用和标定、串口命令、参数表、常见问题。参数表写“什么时候改”，比写“这是什么”更有用。
- `ROADMAP.md`：已完成和下一步。
- 根目录三份 README 的项目表：中文一行，英文、意大利语各一行。

## 11. 检查和提交

```bash
python tools/wyvern.py check    # 结构、链接、物料表、密钥、仿真工程
```

通过后开分支、提交、开 PR。CI 会跑单元测试、编译真板和仿真固件、用本地仿真跑完场景；PR 页面上能看到结果，编译出的固件也能下载。提交信息和 PR 检查清单见 [CONTRIBUTING.md](../CONTRIBUTING.md)。

## 12. 上真板

按“先低压、后高压，先单件、后整体”的顺序：

1. 只接 USB，D9 接一个 LED 加 220Ω 电阻代替灯带，上传固件，串口看到 `READY`。
2. 接 HC-SR501，等预热结束，在它前面挥手，`watch on` 看 `motion` 变化；调灵敏度电位器。
3. 接光敏电阻，用手遮住、再用手机电筒照，看 `light` 读数的范围；傍晚到了想开灯的亮度时记下读数，按 README 的“使用”一节改阈值。
4. 断电，接 MOSFET、12V 适配器和灯带，检查一遍接线再通电。

遇到问题按现象查 [故障排查](troubleshooting.md)；实测得到的读数和调好的参数写回 `config.h` 和 README，下一个人就不用再测一遍。

## 接下来

- 给夜灯加功能：[ROADMAP](../projects/motion-light/ROADMAP.md) 里列了按键切换模式、参数存 EEPROM 等。
- 想学别的，看对应的示范项目：

| 想学 | 看 |
| --- | --- |
| 状态机、EEPROM 存参数、LCD | [plant-waterer](../projects/plant-waterer/) |
| Wi-Fi、网页、MQTT、手机配网 | [env-node](../projects/env-node/) |
| 电池供电、深度睡眠、BLE 广播 | [ble-beacon](../projects/ble-beacon/) |
| USB 键盘 | [macropad](../projects/macropad/) |
| STM32、硬件 PWM、测速 | [fan-controller](../projects/fan-controller/) |
| LoRa 远距离通信、报文签名 | [lora-link](../projects/lora-link/) |
