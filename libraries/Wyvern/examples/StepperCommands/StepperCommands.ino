// 串口控制步进电机：28BYJ-48 + ULN2003 驱动板，梯形加减速，走到目标正好停下。
// 演示 Stepper、LineReader + CommandLine 串口命令、Logger。
// 接线：ULN2003 的 IN1..IN4 接 kIn1..kIn4，驱动板 5V 单独供电，GND 和开发板共地。
// 换成 A4988 / DRV8825 时把下面的 fourWire 改成 Stepper::stepDir(STEP, DIR, EN)。
//
// 串口监视器（115200，行尾选“换行”）输入：
//   to 2048      走到位置 2048（半步模式下一圈 4096 步）
//   move -512    相对当前位置走 -512 步
//   speed 600    最高速度，步/秒
//   accel 1200   加速度，步/秒²（0 = 不加减速）
//   stop         按加速度减速停下      halt  立即停
//   off / on     线圈断电 / 上电       where 打印位置和速度

#include <Wyvern.h>

#if defined(ARDUINO_ARCH_ESP32)
const uint8_t kIn1 = 16, kIn2 = 17, kIn3 = 18, kIn4 = 19;
#elif defined(ARDUINO_ARCH_STM32)
const uint8_t kIn1 = PA4, kIn2 = PA5, kIn3 = PA6, kIn4 = PA7;
#elif defined(ARDUINO_ARCH_ESP8266)
const uint8_t kIn1 = 5, kIn2 = 4, kIn3 = 14, kIn4 = 12;  // NodeMCU D1 / D2 / D5 / D6
#elif defined(ARDUINO_ARCH_RP2040)
const uint8_t kIn1 = 10, kIn2 = 11, kIn3 = 12, kIn4 = 13;
#else
const uint8_t kIn1 = 8, kIn2 = 9, kIn3 = 10, kIn4 = 11;
#endif

wyvern::Stepper motor = wyvern::Stepper::fourWire(kIn1, kIn2, kIn3, kIn4);
wyvern::LineReader<48> reader;
wyvern::Logger<Print> logger(Serial);
bool wasRunning = false;

// 读一个整数参数，格式不对时打印用法并返回 false
bool argLong(int argc, char** argv, long lo, long hi, long& out) {
  if (argc == 2 && wyvern::parseLongArg(argv[1], lo, hi, &out)) return true;
  logger.warn("cli", F("%s 需要一个 %ld..%ld 的整数"), argv[0], lo, hi);
  return false;
}

void cmdTo(int argc, char** argv) {
  long v;
  if (argLong(argc, argv, -1000000L, 1000000L, v)) motor.moveTo(v);
}
void cmdMove(int argc, char** argv) {
  long v;
  if (argLong(argc, argv, -1000000L, 1000000L, v)) motor.move(v);
}
void cmdSpeed(int argc, char** argv) {
  long v;
  if (argLong(argc, argv, 1, 2000, v)) motor.setMaxSpeed(static_cast<float>(v));
}
void cmdAccel(int argc, char** argv) {
  long v;
  if (argLong(argc, argv, 0, 20000, v)) motor.setAcceleration(static_cast<float>(v));
}
void cmdStop(int, char**) { motor.stop(); }
void cmdHalt(int, char**) { motor.halt(); }
void cmdOff(int, char**) { motor.enable(false); }
void cmdOn(int, char**) { motor.enable(true); }
void cmdWhere(int, char**) {
  logger.info("pos", F("位置 %ld，目标 %ld，速度 %d 步/秒"), motor.position(), motor.target(),
              static_cast<int>(motor.speed()));
}

const wyvern::Command kCommands[] = {
    {"to", "to <位置>        走到绝对位置", cmdTo},
    {"move", "move <步数>      相对移动", cmdMove},
    {"speed", "speed <步/秒>    最高速度 1..2000", cmdSpeed},
    {"accel", "accel <步/秒²>   加速度，0 = 不加减速", cmdAccel},
    {"stop", "stop             减速停下", cmdStop},
    {"halt", "halt             立即停", cmdHalt},
    {"off", "off              线圈断电", cmdOff},
    {"on", "on               线圈上电", cmdOn},
    {"where", "where            打印位置", cmdWhere},
};
wyvern::CommandLine commands(kCommands,
                             sizeof(kCommands) / sizeof(kCommands[0]));  // 别叫 cli：AVR、ESP8266 上 cli() 是关中断的宏

void setup() {
  Serial.begin(115200);
  motor.begin();
  motor.setMaxSpeed(800);
  motor.setAcceleration(1500);
  commands.printHelp(Serial);
}

void loop() {
  motor.run(micros());  // 越频繁越平稳，loop 里不要有 delay
  if (reader.poll(Serial)) {
    wyvern::CommandLine::Result r = commands.dispatch(reader.line());
    if (r == wyvern::CommandLine::Unknown) commands.printHelp(Serial);
    if (r == wyvern::CommandLine::TooManyArgs) logger.warn("cli", F("参数太多"));
  }
  bool running = motor.running();
  if (wasRunning && !running) logger.info("pos", F("到达 %ld"), motor.position());
  wasRunning = running;
}
