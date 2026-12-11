# 更新记录

版本号规则见 README 的“版本”一节。

## 0.2.0（2026-12-11）

新增
- `wyvern_button.h`：`ButtonLogic` 单击 / 双击 / 长按 / 连发，`Button` 读引脚。
- `wyvern_quadrature.h`：`QuadratureDecoder` 查表正交解码，`RotaryEncoder` 中断或轮询计数。
- `wyvern_stepper.h`：`StepPlanner` 梯形加减速规划，`Stepper` 支持 step/dir 驱动板和四线单极电机。
- `wyvern_thermistor.h`：NTC 阻值和温度换算（B 值、Steinhart–Hart）。
- `wyvern_log.h`：`Logger` 分级日志、`RateLimiter` 限频。
- `wyvern_cli.h`：`CommandLine` 串口命令表、`parseLongArg` / `parseFloatArg`。
- `wyvern_scheduler.h`：`Scheduler` 多个周期任务。
- `HcSr04::end()`：解除中断、释放中断槽位。
- `LineReader::line()` 增加可写版本，可直接交给 `CommandLine::dispatch` 就地拆分。
- 示例 `KnobDimmer`、`StepperCommands`、`NtcThermometer`。
- `API.md`：从头文件注释生成的接口文档。

## 0.1.0（2026-12-11）

首个版本：数值工具、定时、滤波、PID、按行读串口、两轮差速混控、码盘闭环、里程计、循迹、电池，
以及 PwmOut、HBridgeMotor、HcSr04、PulseCounter、ServoOut 硬件封装。smart-car 固件改用本库。
