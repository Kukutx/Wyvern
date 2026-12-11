// 掉电保存的设置：用串口命令改闪灯周期、开关和名字，save 之后断电重启仍然有效。
// 演示 ConfigTable 参数表、Settings（ESP32 存 NVS，AVR / ESP8266 / STM32 / RP2040 / Uno R4 存 EEPROM）、CommandLine。
//
// 串口监视器（115200，行尾选“换行”）输入：
//   get                 打印全部设置        get period     打印一项
//   set period 250      闪灯周期（毫秒）    set blink off  停止闪灯
//   set name kitchen    设备名（最多 15 个字节）
//   save                保存                defaults       恢复默认值（还要 save 才会写入）

#include <Wyvern.h>

#ifdef LED_BUILTIN
const uint8_t kLedPin = LED_BUILTIN;
#else
const uint8_t kLedPin = 2;
#endif

// 要保存的内容：只放定长成员。增删或改动字段后把 kConfigVersion 加 1，旧记录会被当作无效、改用默认值
struct Config {
  uint16_t periodMs;
  bool blink;
  char name[16];
};
const uint16_t kConfigVersion = 2;
const Config kDefaults = {500, true, "wyvern"};

Config cfg = kDefaults;
// 每个参数的名字和范围只写在这里：串口命令、范围检查、出错提示都从这张表来
const wyvern::ConfigField kFields[] = {
    wyvern::intField("period", cfg.periodMs, 20, 10000),
    wyvern::boolField("blink", cfg.blink),
    wyvern::textField("name", cfg.name),
};
wyvern::ConfigTable config(kFields, sizeof(kFields) / sizeof(kFields[0]));

wyvern::Settings<Config> settings(kConfigVersion);
wyvern::Every blinkTimer(kDefaults.periodMs);
wyvern::LineReader<48> reader;
wyvern::Logger<Print> logger(Serial);
bool ledOn = false;

void apply() {
  blinkTimer.setPeriod(cfg.periodMs);
  if (!cfg.blink) {
    ledOn = false;
    digitalWrite(kLedPin, LOW);
  }
}

// get / set 共用：config.command() 按参数个数区分打印全部、打印一项、修改一项
void cmdConfig(int argc, char** argv) {
  if (config.command(argc, argv, Serial)) apply();
}

void cmdSave(int, char**) {
  if (settings.save(cfg)) {
    logger.info("cfg", F("已保存"));
  } else {
    logger.warn("cfg", F("保存失败（这个平台没有可用的存储）"));
  }
}

void cmdDefaults(int, char**) {
  cfg = kDefaults;
  apply();
  config.print(Serial);
}

const wyvern::Command kCommands[] = {
    {"get", "get [名字]         打印设置", cmdConfig},
    {"set", "set <名字> <值>    修改设置", cmdConfig},
    {"save", "save               保存", cmdSave},
    {"defaults", "defaults           恢复默认值", cmdDefaults},
};
wyvern::CommandLine commands(kCommands, sizeof(kCommands) / sizeof(kCommands[0]));

void setup() {
  Serial.begin(115200);
  pinMode(kLedPin, OUTPUT);
  if (!settings.begin()) logger.warn("cfg", F("这个平台没有可用的存储，设置不会保存"));
  wyvern::SettingsStatus st = settings.load(cfg, kDefaults);
  logger.info("cfg", F("读取设置：%s"), wyvern::settingsStatusName(st));  // 第一次上电是 empty
  apply();
  config.print(Serial);
}

void loop() {
  if (reader.poll(Serial) && commands.dispatch(reader.line()) == wyvern::CommandLine::Unknown) {
    commands.printHelp(Serial);
  }
  if (cfg.blink && blinkTimer.due(millis())) {
    ledOn = !ledOn;
    digitalWrite(kLedPin, ledOn ? HIGH : LOW);
  }
}
