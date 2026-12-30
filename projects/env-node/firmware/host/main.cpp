// 虚拟节点：把 EnvNode.ino 原样编译到电脑上运行，不需要开发板。由 virtual_node.py 编译和启动。
//
// 标准输入的一行：以 ! 开头的控制假的硬件，其余的当作串口输入交给固件（如 status、identify）。
//   !t 28.5   !h 70   !p 990     读数固定在这个值
//   !sensor off|on               拔掉、插回传感器
//   !wifi off|on                 路由器断开、恢复
//   !led                         打印状态灯最近一秒亮的比例（0~1）
//   !quit                        断电：不和 MQTT 服务器告别

#include "EnvNode.ino"

SerialPort Serial;
EspClass ESP;
WiFiClass WiFi;
MDNSResponder MDNS;
ArduinoOTAClass ArduinoOTA;
TwoWire Wire;

static double ledShare() {
  const std::vector<std::pair<uint32_t, bool>>& led = host::world().led;
  const uint32_t end = millis();
  const uint32_t from = end - 1000;
  double lit = 0;
  for (size_t i = 0; i < led.size(); ++i) {
    const uint32_t a = led[i].first < from ? from : led[i].first;
    const uint32_t b = i + 1 < led.size() ? led[i + 1].first : end;
    if (led[i].second && b > a) lit += b - a;
  }
  return lit / 1000.0;
}

static void control(const std::string& line) {
  host::World& w = host::world();
  const size_t space = line.find(' ');
  const std::string what = line.substr(1, space == std::string::npos ? space : space - 1);
  const std::string value = space == std::string::npos ? "" : line.substr(space + 1);
  if (what == "quit") _exit(0);
  if (what == "led") {
    printf("[host] led %.2f\n", ledShare());
  } else if (what == "sensor") {
    w.sensor = value == "on";
  } else if (what == "wifi") {
    w.wifi = value == "on";
  } else if ((what == "t" || what == "h" || what == "p") && !value.empty()) {
    w.wander = false;
    (what == "t" ? w.t : what == "h" ? w.h : w.p) = strtof(value.c_str(), nullptr);
  } else {
    printf("[host] 不认识：%s\n", line.c_str());
  }
  fflush(stdout);
}

static void readInput() {
  static std::string line;
  static bool closed = false;
  pollfd in{0, POLLIN, 0};
  while (!closed && poll(&in, 1, 0) > 0) {
    char c;
    if (read(0, &c, 1) != 1) {
      closed = true;  // 没有标准输入时接着运行
      return;
    }
    if (c != '\n') {
      line += c;
      continue;
    }
    if (!line.empty() && line[0] == '!') {
      control(line);
    } else {
      for (const char s : line) host::world().serialIn.push_back(s);
      host::world().serialIn.push_back('\n');
    }
    line.clear();
  }
}

static const char* setting(const char* name, const char* fallback) {
  const char* v = getenv(name);
  return v ? v : fallback;
}

int main() {
  signal(SIGPIPE, SIG_IGN);
  host::World& w = host::world();
  w.speed = atof(setting("NODE_SPEED", "1"));
  w.httpPort = atoi(setting("NODE_HTTP_PORT", "0"));
  w.t = strtof(setting("NODE_TEMPERATURE", "21.5"), nullptr);
  w.h = strtof(setting("NODE_HUMIDITY", "48"), nullptr);
  // 芯片给出的 MAC 低字节在前；这里按平常的写法（高字节在前）传入 12 位十六进制
  const uint64_t mac = strtoull(setting("NODE_MAC", "246f28a1b2c3"), nullptr, 16);
  for (int i = 0; i < 6; ++i) w.mac |= ((mac >> (8 * (5 - i))) & 0xff) << (8 * i);
  // 和在设置页上填过一样
  w.flash["ssid"] = "host";
  w.flash["pass"] = "";
  w.flash["mqtt_host"] = setting("NODE_MQTT_HOST", "127.0.0.1");
  w.flash["mqtt_port"] = setting("NODE_MQTT_PORT", "1883");
  w.flash["mqtt_user"] = setting("NODE_MQTT_USER", "");
  w.flash["mqtt_pass"] = setting("NODE_MQTT_PASS", "");
  w.flash["name"] = setting("NODE_NAME", "env-node");

  setup();
  for (;;) {
    readInput();
    loop();
  }
}
