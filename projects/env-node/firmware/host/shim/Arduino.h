#pragma once
// 让 EnvNode.ino 原样在电脑上编译运行的替身：Arduino 核心、Wi-Fi、网页服务器、闪存、BME280。
// 只实现 env-node 用到的接口。TCP 走真的套接字，所以 PubSubClient、mqtt_link.h、web.h 跑的就是固件里的代码；
// 传感器读数、Wi-Fi 是否连着由标准输入里的 ! 命令控制（见 main.cpp）。仅限 Linux、macOS（POSIX 套接字）。

#include <arpa/inet.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#define ESP32 1
#define PROGMEM
#define pgm_read_byte_near(p) (*reinterpret_cast<const uint8_t*>(p))
#define HIGH 1
#define LOW 0
#define OUTPUT 1
typedef bool boolean;
typedef uint8_t byte;

// ---- 由 main.cpp 设置的环境 ----

namespace host {

struct World {
  double speed = 1;  // 时间走得比真实快多少倍
  int httpPort = 0;  // 0 = 不开网页
  uint64_t mac = 0;
  bool wifi = true;
  bool sensor = true;
  float t = 21.5f, h = 48.0f, p = 1013.0f;
  bool wander = true;  // 读数随时间缓慢变化；用 ! 命令设过值之后停在那个值
  std::map<std::string, std::string> flash;
  std::deque<char> serialIn;
  std::vector<std::pair<uint32_t, bool>> led;  // 最近的电平变化
};

inline World& world() {
  static World w;
  return w;
}

inline double elapsedS() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() * world().speed;
}

}  // namespace host

inline uint32_t millis() { return static_cast<uint32_t>(static_cast<uint64_t>(host::elapsedS() * 1000.0)); }
inline void delay(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }  // 不加速，免得空转
inline void yield() { std::this_thread::yield(); }
inline int64_t esp_timer_get_time() { return static_cast<int64_t>(host::elapsedS() * 1e6); }

inline void pinMode(uint8_t, uint8_t) {}
inline void digitalWrite(uint8_t, uint8_t v) {
  std::vector<std::pair<uint32_t, bool>>& led = host::world().led;
  if (led.empty() || led.back().second != (v == HIGH)) led.emplace_back(millis(), v == HIGH);
  if (led.size() > 64) led.erase(led.begin());
}

// ---- 文本 ----

class String {
 public:
  String() {}
  String(const char* s) : s_(s ? s : "") {}
  String(const std::string& s) : s_(s) {}
  const char* c_str() const { return s_.c_str(); }
  unsigned length() const { return static_cast<unsigned>(s_.size()); }
  int indexOf(char c) const {
    const size_t at = s_.find(c);
    return at == std::string::npos ? -1 : static_cast<int>(at);
  }
  String substring(int from, int to) const {
    return String(s_.substr(static_cast<size_t>(from), static_cast<size_t>(to - from)));
  }
  void toLowerCase() {
    for (char& c : s_) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  }
  bool operator==(const String& o) const { return s_ == o.s_; }
  friend String operator+(const String& a, const String& b) { return String(a.s_ + b.s_); }

 private:
  std::string s_;
};

class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) = 0;
  virtual size_t write(const uint8_t* b, size_t n) {
    size_t done = 0;
    while (done < n && write(b[done]) == 1) ++done;
    return done;
  }
};

class Stream : public Print {
 public:
  virtual int available() = 0;
  virtual int read() = 0;
};

class IPAddress {
 public:
  IPAddress() {}
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) : v_{a, b, c, d} {}
  uint8_t operator[](int i) const { return v_[i]; }
  bool operator==(const IPAddress& o) const { return memcmp(v_, o.v_, 4) == 0; }
  String toString() const {
    char buf[16];
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u", v_[0], v_[1], v_[2], v_[3]);
    return String(buf);
  }

 private:
  uint8_t v_[4] = {0, 0, 0, 0};
};

class Client : public Stream {
 public:
  virtual int connect(IPAddress ip, uint16_t port) = 0;
  virtual int connect(const char* name, uint16_t port) = 0;
  using Print::write;
  virtual void flush() = 0;
  virtual void stop() = 0;
  virtual uint8_t connected() = 0;
};

// ---- 串口：标准输入输出 ----

struct SerialPort {
  void begin(long) {}
  void flush() { fflush(stdout); }
  int available() { return static_cast<int>(host::world().serialIn.size()); }
  int read() {
    std::deque<char>& in = host::world().serialIn;
    if (in.empty()) return -1;
    const char c = in.front();
    in.pop_front();
    return static_cast<unsigned char>(c);
  }
  void println(const char* s = "") {
    fputs(s, stdout);
    fputc('\n', stdout);
    fflush(stdout);
  }
  size_t write(const uint8_t* b, size_t n) {
    const size_t done = fwrite(b, 1, n, stdout);
    fflush(stdout);
    return done;
  }
  __attribute__((format(printf, 2, 3))) void printf(const char* f, ...) {
    va_list args;
    va_start(args, f);
    vfprintf(stdout, f, args);
    va_end(args);
    fflush(stdout);
  }
};
extern SerialPort Serial;

struct EspClass {
  uint64_t getEfuseMac() { return host::world().mac; }
  [[noreturn]] void restart() {
    fflush(stdout);
    _exit(0);  // 和真板一样不和 MQTT 服务器告别
  }
};
extern EspClass ESP;

// ---- Wi-Fi ----

enum { WL_DISCONNECTED = 6, WL_CONNECTED = 3 };
enum { WIFI_STA = 1, WIFI_AP_STA = 3 };
enum { WIFI_AUTH_OPEN = 0 };
#define WIFI_SCAN_RUNNING (-1)

struct WiFiClass {
  bool begun = false;
  int status() { return begun && host::world().wifi ? WL_CONNECTED : WL_DISCONNECTED; }
  void begin(const char*, const char*) { begun = true; }
  void disconnect() { begun = false; }
  void persistent(bool) {}
  void setHostname(const char*) {}
  void setAutoReconnect(bool) {}
  void mode(int) {}
  void softAP(const char*, const char*) {}
  void softAPdisconnect(bool) {}
  int softAPgetStationNum() { return 0; }
  IPAddress localIP() { return IPAddress(127, 0, 0, 1); }
  IPAddress softAPIP() { return IPAddress(192, 168, 4, 1); }
  int RSSI() { return -55; }
  int RSSI(int) { return -55; }
  String SSID(int) { return String("host"); }
  int encryptionType(int) { return WIFI_AUTH_OPEN; }
  int16_t scanComplete() { return 0; }
  void scanDelete() {}
  int16_t scanNetworks(bool) { return 0; }
};
extern WiFiClass WiFi;

class WiFiClient : public Client {
 public:
  WiFiClient() {}
  explicit WiFiClient(int fd) : fd_(fd) {}
  WiFiClient(const WiFiClient&) = delete;
  WiFiClient& operator=(const WiFiClient&) = delete;
  ~WiFiClient() override { stop(); }

  int connect(IPAddress ip, uint16_t port) override { return connect(ip.toString().c_str(), port); }
  int connect(const char* name, uint16_t port) override {
    stop();
    if (!host::world().wifi) return 0;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(name, std::to_string(port).c_str(), &hints, &found) != 0) return 0;
    fd_ = socket(AF_INET, SOCK_STREAM, 0);
    const bool ok = fd_ >= 0 && ::connect(fd_, found->ai_addr, found->ai_addrlen) == 0;
    freeaddrinfo(found);
    if (!ok) {
      stop();
      return 0;
    }
    const int one = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return 1;
  }
  int available() override {
    int n = 0;
    return fd_ >= 0 && ioctl(fd_, FIONREAD, &n) == 0 ? n : 0;
  }
  int read() override {
    uint8_t c;
    return fd_ >= 0 && recv(fd_, &c, 1, 0) == 1 ? c : -1;
  }
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* b, size_t n) override {
    size_t done = 0;
    while (fd_ >= 0 && done < n) {
      const ssize_t sent = send(fd_, b + done, n - done, MSG_NOSIGNAL);
      if (sent <= 0) {
        stop();
        break;
      }
      done += static_cast<size_t>(sent);
    }
    return done;
  }
  void flush() override {}
  void stop() override {
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
  }
  uint8_t connected() override {
    if (fd_ < 0) return 0;
    if (!host::world().wifi) return 0;
    uint8_t c;
    const ssize_t n = recv(fd_, &c, 1, MSG_PEEK | MSG_DONTWAIT);
    return n > 0 || (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK));
  }
  IPAddress localIP() { return IPAddress(127, 0, 0, 1); }

 private:
  int fd_ = -1;
};

struct DNSServer {
  void start(int, const char*, IPAddress) {}
  void stop() {}
  void processNextRequest() {}
};

struct MDNSResponder {
  bool begin(const char*) { return true; }
  void addService(const char*, const char*, int) {}
};
extern MDNSResponder MDNS;

typedef int ota_error_t;
struct ArduinoOTAClass {
  void setHostname(const char*) {}
  void setPassword(const char*) {}
  void onStart(std::function<void()>) {}
  void onError(std::function<void(ota_error_t)>) {}
  void begin() {}
  void handle() {}
};
extern ArduinoOTAClass ArduinoOTA;

// ---- 网页服务器：一次处理一个请求，够看仪表盘和取数据；改设置要登录，这里不支持 ----

enum HTTPMethod { HTTP_GET, HTTP_POST };
enum { DIGEST_AUTH = 1 };
#define CONTENT_LENGTH_UNKNOWN (static_cast<size_t>(-1))

class WebServer {
 public:
  explicit WebServer(int) {}
  void enableCORS(bool) {}
  void collectHeaders(const char**, int) {}
  void on(const char* path, HTTPMethod m, std::function<void()> f) { routes_[{path, m}] = std::move(f); }
  void onNotFound(std::function<void()> f) { notFound_ = std::move(f); }

  void begin() {
    if (host::world().httpPort == 0) return;
    listen_ = socket(AF_INET, SOCK_STREAM, 0);
    const int one = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // 只给本机看
    a.sin_port = htons(static_cast<uint16_t>(host::world().httpPort));
    if (bind(listen_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(listen_, 8) != 0) {
      perror("[host] 网页端口");
      exit(1);
    }
    fcntl(listen_, F_SETFL, O_NONBLOCK);
  }

  void handleClient() {
    const int fd = listen_ < 0 ? -1 : accept(listen_, nullptr, nullptr);
    if (fd < 0) return;
    timeval patience{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
    std::string in;
    char buf[2048];
    while (in.find("\r\n\r\n") == std::string::npos && in.size() < 16384) {
      const ssize_t n = recv(fd, buf, sizeof(buf), 0);
      if (n <= 0) break;
      in.append(buf, static_cast<size_t>(n));
    }
    fd_ = fd;
    answer(in);
    close(fd);
    fd_ = -1;
  }

  bool hasArg(const char* k) { return args_.count(k) > 0; }
  String arg(const char* k) { return String(args_[k]); }
  bool hasHeader(const char* k) { return !header(k).empty(); }
  String hostHeader() { return String(header("Host")); }
  WiFiClient& client() { return none_; }
  bool authenticate(const char*, const char*) { return false; }
  void requestAuthentication(int, const char*, const char* = "") { send(401, "text/plain", ""); }

  void sendHeader(const char* k, const String& v, bool = false) { extra_ += std::string(k) + ": " + v.c_str() + "\r\n"; }
  void setContentLength(size_t n) { chunked_ = n == CONTENT_LENGTH_UNKNOWN; }
  void send(int code, const char* type = "text/plain", const char* body = "") { reply(code, type, body, strlen(body)); }
  void send_P(int code, const char* type, const char* body, size_t n) { reply(code, type, body, n); }
  void sendContent(const char* s, size_t n) { put(s, n); }
  void sendContent(const char* s) { put(s, strlen(s)); }

 private:
  std::string header(const char* k) {
    size_t at = request_.find("\r\n");
    while (at != std::string::npos && at + 2 < request_.size()) {
      const size_t end = request_.find("\r\n", at + 2);
      const std::string line = request_.substr(at + 2, end - at - 2);
      const size_t colon = line.find(':');
      if (colon == strlen(k) && strncasecmp(line.c_str(), k, colon) == 0) {
        const size_t v = line.find_first_not_of(' ', colon + 1);
        return v == std::string::npos ? "" : line.substr(v);
      }
      at = end;
    }
    return "";
  }
  void answer(const std::string& in) {
    request_ = in;
    args_.clear();
    extra_.clear();
    chunked_ = false;
    const size_t a = in.find(' ');
    const size_t b = a == std::string::npos ? a : in.find(' ', a + 1);
    if (b == std::string::npos) return;
    std::string path = in.substr(a + 1, b - a - 1);
    const size_t q = path.find('?');
    std::string query = q == std::string::npos ? "" : path.substr(q + 1);
    path = path.substr(0, q);
    while (!query.empty()) {
      const size_t amp = query.find('&');
      const std::string one = query.substr(0, amp);
      const size_t eq = one.find('=');
      args_[one.substr(0, eq)] = eq == std::string::npos ? "" : one.substr(eq + 1);
      query = amp == std::string::npos ? "" : query.substr(amp + 1);
    }
    const auto found = routes_.find({path, in.compare(0, 5, "POST ") == 0 ? HTTP_POST : HTTP_GET});
    if (found != routes_.end()) {
      found->second();
    } else {
      notFound_();
    }
  }
  void reply(int code, const char* type, const char* body, size_t n) {
    std::string head = "HTTP/1.1 " + std::to_string(code) + " -\r\nContent-Type: " + type +
                       "\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n" + extra_;
    if (!chunked_) head += "Content-Length: " + std::to_string(n) + "\r\n";
    head += "\r\n";
    put(head.data(), head.size());
    put(body, n);
  }
  // 内容长度未知时直接写到连接关闭为止，不用分块编码
  void put(const char* s, size_t n) {
    while (n > 0) {
      const ssize_t sent = ::send(fd_, s, n, MSG_NOSIGNAL);
      if (sent <= 0) return;
      s += sent;
      n -= static_cast<size_t>(sent);
    }
  }

  std::map<std::pair<std::string, HTTPMethod>, std::function<void()>> routes_;
  std::function<void()> notFound_;
  std::map<std::string, std::string> args_;
  std::string request_, extra_;
  bool chunked_ = false;
  int listen_ = -1;
  int fd_ = -1;
  WiFiClient none_;
};

// ---- 闪存里的设置 ----

class Preferences {
 public:
  bool begin(const char*, bool readOnly) { return !readOnly || !host::world().flash.empty(); }
  void end() {}
  void clear() { host::world().flash.clear(); }
  bool isKey(const char* k) { return host::world().flash.count(k) > 0; }
  size_t getString(const char* k, char* out, size_t cap) {
    const std::string v = host::world().flash[k];
    if (v.size() >= cap) return 0;
    memcpy(out, v.c_str(), v.size() + 1);
    return v.size() + 1;
  }
  uint16_t getUShort(const char* k, uint16_t fallback) {
    return isKey(k) ? static_cast<uint16_t>(atoi(host::world().flash[k].c_str())) : fallback;
  }
  size_t putString(const char* k, const char* v) {
    host::world().flash[k] = v;
    return strlen(v);
  }
  size_t putUShort(const char* k, uint16_t v) {
    host::world().flash[k] = std::to_string(v);
    return 2;
  }
};

// ---- BME280 ----

struct TwoWire {
  bool begin(int, int) { return true; }
};
extern TwoWire Wire;

class Adafruit_BME280 {
 public:
  enum { MODE_FORCED, SAMPLING_X1, FILTER_OFF };
  bool begin(uint8_t, TwoWire*) { return host::world().sensor; }
  void setSampling(int, int, int, int, int) {}
  bool takeForcedMeasurement() { return host::world().sensor; }
  float readTemperature() { return host::world().t + wave(1.2, 1800); }
  float readHumidity() { return host::world().h + wave(4.0, 2700); }
  float readPressure() { return (host::world().p + wave(1.5, 7200)) * 100.0f; }

 private:
  static float wave(double size, double periodS) {
    return host::world().wander ? static_cast<float>(size * sin(host::elapsedS() * 6.283185307 / periodS)) : 0.0f;
  }
};
