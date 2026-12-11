// 掉电保存的设置：用串口命令改闪灯周期和名字，save 之后断电重启仍然有效。
// 演示 Settings（ESP32 存 NVS，AVR / ESP8266 / STM32 / RP2040 存 EEPROM）、CommandLine、Logger。
//
// 串口监视器（115200，行尾选“换行”）输入：
//   show            打印当前设置          period 250    闪灯周期（毫秒）
//   name kitchen    设备名（最多 15 个字符）
//   save            保存                  defaults      恢复默认值（还要 save 才会写入）

#include <Wyvern.h>
#include <string.h>

#ifdef LED_BUILTIN
const uint8_t kLedPin = LED_BUILTIN;
#else
const uint8_t kLedPin = 2;
#endif

// 要保存的内容：只放定长成员。增删或改动字段后把 kConfigVersion 加 1，旧记录会被当作无效、改用默认值
struct Config {
  uint16_t periodMs;
  char name[16];
};
const uint16_t kConfigVersion = 1;
const Config kDefaults = {500, "wyvern"};

wyvern::Settings<Config> settings(kConfigVersion);
Config cfg;
wyvern::Every blink(kDefaults.periodMs);
wyvern::LineReader<48> reader;
wyvern::Logger<Print> logger(Serial);
bool ledOn = false;

void apply() { blink.setPeriod(cfg.periodMs); }

void cmdShow(int, char**) { logger.info("cfg", "period=%u name=%s", static_cast<unsigned>(cfg.periodMs), cfg.name); }

void cmdPeriod(int argc, char** argv) {
  long v;
  if (argc != 2 || !wyvern::parseLongArg(argv[1], 20, 10000, &v)) {
    logger.warn("cfg", "用法：period <20..10000>");
    return;
  }
  cfg.periodMs = static_cast<uint16_t>(v);
  apply();
  cmdShow(0, nullptr);
}

void cmdName(int argc, char** argv) {
  if (argc != 2 || strlen(argv[1]) >= sizeof(cfg.name)) {
    logger.warn("cfg", "用法：name <最多 %u 个字符>", static_cast<unsigned>(sizeof(cfg.name) - 1));
    return;
  }
  strncpy(cfg.name, argv[1], sizeof(cfg.name) - 1);
  cfg.name[sizeof(cfg.name) - 1] = '\0';
  cmdShow(0, nullptr);
}

void cmdSave(int, char**) {
  logger.info("cfg", "%s", settings.save(cfg) ? "已保存" : "保存失败（这个平台没有可用的存储）");
}

void cmdDefaults(int, char**) {
  cfg = kDefaults;
  apply();
  cmdShow(0, nullptr);
}

const wyvern::Command kCommands[] = {
    {"show", "show              打印当前设置", cmdShow},
    {"period", "period <毫秒>     闪灯周期 20..10000", cmdPeriod},
    {"name", "name <名字>       设备名", cmdName},
    {"save", "save              保存", cmdSave},
    {"defaults", "defaults          恢复默认值", cmdDefaults},
};
wyvern::CommandLine commands(kCommands, sizeof(kCommands) / sizeof(kCommands[0]));

void setup() {
  Serial.begin(115200);
  pinMode(kLedPin, OUTPUT);
  if (!settings.begin()) logger.warn("cfg", "这个平台没有可用的存储，设置不会保存");
  wyvern::SettingsStatus st = settings.load(cfg, kDefaults);
  logger.info("cfg", "读取设置：%s", wyvern::settingsStatusName(st));  // 第一次上电是 empty
  apply();
  cmdShow(0, nullptr);
}

void loop() {
  if (reader.poll(Serial) && commands.dispatch(reader.line()) == wyvern::CommandLine::Unknown) {
    commands.printHelp(Serial);
  }
  if (blink.due(millis())) {
    ledOn = !ledOn;
    digitalWrite(kLedPin, ledOn ? HIGH : LOW);
  }
}
