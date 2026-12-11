#pragma once
// 可调参数表：把设置结构体的成员登记成“名字 + 类型 + 范围”，按名字读写、串口命令修改、导出 JSON。
// 每个参数的名字、范围、显示格式只在表里写一次，命令行、遥测、网页接口都从这里取。
//
//   struct Config { uint16_t periodMs; float gain; bool beep; char name[16]; };
//   Config cfg = {500, 1.5f, true, "wyvern"};
//   const wyvern::ConfigField kFields[] = {
//       wyvern::intField("period", cfg.periodMs, 20, 10000),
//       wyvern::floatField("gain", cfg.gain, 0.0f, 10.0f, 2),  // 显示 2 位小数
//       wyvern::boolField("beep", cfg.beep),                     // 接受 1/0、true/false、on/off
//       wyvern::textField("name", cfg.name),                     // 长度按数组大小检查
//   };
//   wyvern::ConfigTable config(kFields, sizeof(kFields) / sizeof(kFields[0]));
//
//   config.set("period", "250");          // 返回 ConfigStatus::Ok，格式不对或越界时不改动
//   void cmdConfig(int argc, char** argv) { config.command(argc, argv, Serial); }  // set / get 命令
//   config.toJson(json);                  // 在当前 JSON 对象里写 "period":250,"gain":1.50,...
//
// - 整数成员可以是任意宽度、有无符号（uint8_t、int16_t、long……），范围用 long 表示。
// - 解析用 parseLongArg / parseFloatArg：带空白、多余字符、十六进制、越界一律拒绝，不做猜测式修正。
// - 表里存的是成员地址，表和结构体要一样长寿（通常都是全局变量）。

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "wyvern_cli.h"
#include "wyvern_json.h"

namespace wyvern {

enum class ConfigType : uint8_t { Int, Float, Bool, Text };

enum class ConfigStatus : uint8_t { Ok, UnknownField, BadValue, OutOfRange, TooLong };

inline const char* configStatusName(ConfigStatus s) {
  switch (s) {
    case ConfigStatus::Ok:
      return "ok";
    case ConfigStatus::UnknownField:
      return "unknown-field";
    case ConfigStatus::BadValue:
      return "bad-value";
    case ConfigStatus::OutOfRange:
      return "out-of-range";
    case ConfigStatus::TooLong:
      return "too-long";
  }
  return "?";
}

struct ConfigField {
  const char* name;
  ConfigType type;
  uint8_t decimals;  // Float 显示几位小数
  void* value;
  union {
    struct {
      long lo, hi;
    } i;  // Int 的范围
    struct {
      float lo, hi;
    } f;          // Float 的范围
    size_t size;  // Text 的数组大小（含结尾的 0）
  } range;
  bool (*writeInt)(void* p, long v);  // 按成员的真实类型读写整数；放不进该类型时不写、返回 false
  long (*readInt)(const void* p);
};

namespace detail {

template <class T>
bool configWriteInt(void* p, long v) {
  const T t = static_cast<T>(v);
  const bool isUnsigned = static_cast<T>(-1) > static_cast<T>(0);
  if (static_cast<long>(t) != v || (isUnsigned && v < 0)) return false;
  *static_cast<T*>(p) = t;
  return true;
}

template <class T>
long configReadInt(const void* p) {
  return static_cast<long>(*static_cast<const T*>(p));
}

inline ConfigField configField(const char* name, ConfigType type, void* value) {
  ConfigField f;
  memset(&f, 0, sizeof(f));
  f.name = name;
  f.type = type;
  f.value = value;
  return f;
}

// 整数写成十进制，返回长度；cap 不够时返回 0
inline size_t configFormatLong(char* out, size_t cap, long v) {
  char tmp[3 * sizeof(long) + 1];  // 每个字节最多约 2.4 位十进制，再加负号
  size_t n = 0;
  unsigned long u = v < 0 ? 0ul - static_cast<unsigned long>(v) : static_cast<unsigned long>(v);
  do {
    tmp[n++] = static_cast<char>('0' + u % 10u);
    u /= 10u;
  } while (u);
  if (v < 0) tmp[n++] = '-';
  if (n + 1 > cap) return 0;
  for (size_t k = 0; k < n; k++) out[k] = tmp[n - 1 - k];
  out[n] = '\0';
  return n;
}

}  // namespace detail

// 整数参数：value 可以是任意整数类型，取值限制在 [lo, hi]，同时要放得进 value 的类型（uint8_t 写 300 算越界）
template <class T>
ConfigField intField(const char* name, T& value, long lo, long hi) {
  static_assert(static_cast<T>(1) / static_cast<T>(2) == 0, "intField 只接受整数成员；小数用 floatField");
  static_assert(sizeof(T) <= sizeof(long), "intField 的成员不能比 long 宽");
  ConfigField f = detail::configField(name, ConfigType::Int, &value);
  f.range.i.lo = lo < hi ? lo : hi;
  f.range.i.hi = lo < hi ? hi : lo;
  f.writeInt = &detail::configWriteInt<T>;
  f.readInt = &detail::configReadInt<T>;
  return f;
}

inline ConfigField floatField(const char* name, float& value, float lo, float hi, uint8_t decimals = 3) {
  ConfigField f = detail::configField(name, ConfigType::Float, &value);
  f.range.f.lo = lo < hi ? lo : hi;
  f.range.f.hi = lo < hi ? hi : lo;
  f.decimals = decimals;
  return f;
}

inline ConfigField boolField(const char* name, bool& value) {
  return detail::configField(name, ConfigType::Bool, &value);
}

template <size_t N>
ConfigField textField(const char* name, char (&value)[N]) {
  static_assert(N >= 2, "textField 的数组至少 2 个字节");
  ConfigField f = detail::configField(name, ConfigType::Text, value);
  f.range.size = N;
  return f;
}

class ConfigTable {
 public:
  ConfigTable(const ConfigField* fields, uint8_t count) : fields_(fields), count_(count) {}

  uint8_t count() const { return count_; }
  const ConfigField& at(uint8_t i) const { return fields_[i]; }

  const ConfigField* find(const char* name) const {
    if (!name) return nullptr;
    for (uint8_t i = 0; i < count_; i++) {
      if (strcmp(fields_[i].name, name) == 0) return &fields_[i];
    }
    return nullptr;
  }

  // 按名字设置；解析失败、越界、文字太长时不改动，返回原因
  ConfigStatus set(const char* name, const char* text) const {
    const ConfigField* f = find(name);
    if (!f) return ConfigStatus::UnknownField;
    return set(*f, text);
  }

  static ConfigStatus set(const ConfigField& f, const char* text) {
    if (!text) return ConfigStatus::BadValue;
    switch (f.type) {
      case ConfigType::Int: {
        long v;
        if (!parseLongArg(text, -2147483647L - 1, 2147483647L, &v)) return ConfigStatus::BadValue;
        if (v < f.range.i.lo || v > f.range.i.hi || !f.writeInt(f.value, v)) return ConfigStatus::OutOfRange;
        return ConfigStatus::Ok;
      }
      case ConfigType::Float: {
        float v;
        if (!parseFloatArg(text, -3.4e38f, 3.4e38f, &v)) return ConfigStatus::BadValue;
        if (v < f.range.f.lo || v > f.range.f.hi) return ConfigStatus::OutOfRange;
        *static_cast<float*>(f.value) = v;
        return ConfigStatus::Ok;
      }
      case ConfigType::Bool: {
        bool v;
        if (!parseBool(text, &v)) return ConfigStatus::BadValue;
        *static_cast<bool*>(f.value) = v;
        return ConfigStatus::Ok;
      }
      case ConfigType::Text: {
        size_t len = strlen(text);
        if (len >= f.range.size) return ConfigStatus::TooLong;
        memcpy(f.value, text, len + 1);
        return ConfigStatus::Ok;
      }
    }
    return ConfigStatus::BadValue;
  }

  // 当前值写成文字（set() 能原样读回），以 0 结尾；cap 不够时返回 false。
  // 不返回长度：文本字段可以是空串，长度 0 和“放不下”分不开
  static bool format(const ConfigField& f, char* out, size_t cap) {
    if (!out || cap == 0) return false;
    switch (f.type) {
      case ConfigType::Int:
        return detail::configFormatLong(out, cap, f.readInt(f.value)) > 0;
      case ConfigType::Float:
        return formatFixed(out, cap, static_cast<double>(*static_cast<const float*>(f.value)), f.decimals) > 0;
      case ConfigType::Bool:
        if (cap < 2) return false;
        out[0] = *static_cast<const bool*>(f.value) ? '1' : '0';
        out[1] = '\0';
        return true;
      case ConfigType::Text: {
        size_t len = strlen(static_cast<const char*>(f.value));
        if (len + 1 > cap) return false;
        memcpy(out, f.value, len + 1);
        return true;
      }
    }
    return false;
  }

  // 在 JSON 当前对象里逐个写 "名字":值（布尔写 true/false）
  void toJson(JsonWriter& j) const {
    for (uint8_t i = 0; i < count_; i++) {
      const ConfigField& f = fields_[i];
      switch (f.type) {
        case ConfigType::Int:
          j.field(f.name, f.readInt(f.value));
          break;
        case ConfigType::Float:
          j.field(f.name, static_cast<double>(*static_cast<const float*>(f.value)), f.decimals);
          break;
        case ConfigType::Bool:
          j.field(f.name, *static_cast<const bool*>(f.value));
          break;
        case ConfigType::Text:
          j.field(f.name, static_cast<const char*>(f.value));
          break;
      }
    }
  }

  // 每个参数打印一行 “名字 = 值”；Out 只要有 print(const char*)
  template <class Out>
  void print(Out& out) const {
    for (uint8_t i = 0; i < count_; i++) printOne(out, fields_[i]);
  }

  // 串口命令：“set <名字> <值>” 修改并打印新值，“get” 打印全部，“get <名字>” 打印一个。
  // argv[0] 是命令名本身（set / get 以外的名字也行，按参数个数区分）。处理了返回 true，用法不对返回 false
  template <class Out>
  bool command(int argc, char** argv, Out& out) const {
    if (argc == 1) {
      print(out);
      return true;
    }
    const ConfigField* f = argc >= 2 ? find(argv[1]) : nullptr;
    if (argc == 2 && f) {
      printOne(out, *f);
      return true;
    }
    if (argc == 3 && f) {
      ConfigStatus s = set(*f, argv[2]);
      if (s == ConfigStatus::Ok) {
        printOne(out, *f);
      } else {
        out.print(f->name);
        out.print(": ");
        out.print(configStatusName(s));
        printRange(out, *f);
        out.print("\n");
      }
      return s == ConfigStatus::Ok;
    }
    if (argc >= 2 && !f) {
      out.print(argv[1]);
      out.print(": unknown-field\n");
    } else if (argc > 0) {
      out.print("用法：");
      out.print(argv[0]);
      out.print(" [名字 [值]]\n");
    }
    return false;
  }

  // 接受 1/0、true/false、on/off
  static bool parseBool(const char* s, bool* out) {
    if (!s || !out) return false;
    if (strcmp(s, "1") == 0 || strcmp(s, "true") == 0 || strcmp(s, "on") == 0) {
      *out = true;
      return true;
    }
    if (strcmp(s, "0") == 0 || strcmp(s, "false") == 0 || strcmp(s, "off") == 0) {
      *out = false;
      return true;
    }
    return false;
  }

 private:
  template <class Out>
  static void printOne(Out& out, const ConfigField& f) {
    out.print(f.name);
    out.print(" = ");
    if (f.type == ConfigType::Text) {
      out.print(static_cast<const char*>(f.value));  // 文字可能比下面的缓冲区长
    } else {
      char buf[24];
      out.print(format(f, buf, sizeof(buf)) ? buf : "?");
    }
    out.print("\n");
  }

  template <class Out>
  static void printRange(Out& out, const ConfigField& f) {
    char a[24], b[24];
    switch (f.type) {
      case ConfigType::Int:
        detail::configFormatLong(a, sizeof(a), f.range.i.lo);
        detail::configFormatLong(b, sizeof(b), f.range.i.hi);
        break;
      case ConfigType::Float:
        if (!formatFixed(a, sizeof(a), static_cast<double>(f.range.f.lo), f.decimals)) a[0] = '\0';
        if (!formatFixed(b, sizeof(b), static_cast<double>(f.range.f.hi), f.decimals)) b[0] = '\0';
        break;
      case ConfigType::Text:
        out.print("（最多 ");
        detail::configFormatLong(a, sizeof(a), static_cast<long>(f.range.size - 1));
        out.print(a);
        out.print(" 个字节）");
        return;
      default:
        out.print("（1/0、true/false、on/off）");
        return;
    }
    out.print("（");
    out.print(a);
    out.print(" .. ");
    out.print(b);
    out.print("）");
  }

  const ConfigField* fields_;
  uint8_t count_;
};

}  // namespace wyvern
