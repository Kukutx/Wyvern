// provision.h 的单元测试：网页配网的表单解析、校验、合并和输出。在电脑上运行：pio test -e native
#include <string.h>
#include <unity.h>

#include "provision.h"

using env::ConfigError;
using env::NetConfig;

void setUp() {}
void tearDown() {}

static NetConfig base() {
  NetConfig c;
  memset(&c, 0, sizeof(c));
  env::copyText(c.ssid, sizeof(c.ssid), "Home");
  env::copyText(c.pass, sizeof(c.pass), "secret123");
  c.mqttPort = 1883;
  env::copyText(c.name, sizeof(c.name), "env-node");
  return c;
}

static int err(ConfigError e) { return static_cast<int>(e); }

static void test_url_decode() {
  char out[16];
  TEST_ASSERT_TRUE(env::urlDecode("a+b%20c", 7, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("a b c", out);
  TEST_ASSERT_TRUE(env::urlDecode("%E4%BD%A0%e5%a5%bd", 18, out, sizeof(out)));  // “你好”，大小写都行
  TEST_ASSERT_EQUAL_STRING("\xE4\xBD\xA0\xE5\xA5\xBD", out);
  TEST_ASSERT_TRUE(env::urlDecode("", 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(env::urlDecode("%4", 2, out, sizeof(out)));   // 不完整
  TEST_ASSERT_FALSE(env::urlDecode("%zz", 3, out, sizeof(out)));  // 不是十六进制
  TEST_ASSERT_FALSE(env::urlDecode("a%00b", 5, out, sizeof(out)));  // 不能夹带 \0
  TEST_ASSERT_FALSE(env::urlDecode("a%0Ab", 5, out, sizeof(out)));  // 控制字符
  TEST_ASSERT_FALSE(env::urlDecode("0123456789abcdef", 16, out, sizeof(out)));  // 写不下（要留 \0）
  TEST_ASSERT_TRUE(env::urlDecode("0123456789abcde", 15, out, sizeof(out)));
}

static void test_form_value() {
  char out[16];
  const char* body = "ss=1&ssid=My+Net&pass=&empty&ssid=second";
  TEST_ASSERT_EQUAL(1, env::formValue(body, "ssid", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("My Net", out);  // 同名字段只认第一个，不会匹配到 "ss"
  TEST_ASSERT_EQUAL(1, env::formValue(body, "pass", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL(1, env::formValue(body, "empty", out, sizeof(out)));  // 没有 = 的字段，值为空
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL(0, env::formValue(body, "name", out, sizeof(out)));
  TEST_ASSERT_EQUAL(0, env::formValue("", "ssid", out, sizeof(out)));
  TEST_ASSERT_EQUAL(-1, env::formValue("ssid=%zz", "ssid", out, sizeof(out)));
  TEST_ASSERT_EQUAL(-1, env::formValue("ssid=aaaaaaaaaaaaaaaaaaaa", "ssid", out, sizeof(out)));
}

static void test_validate() {
  NetConfig c = base();
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::validate(c)));

  c = base();
  env::copyText(c.pass, sizeof(c.pass), "short");
  TEST_ASSERT_EQUAL(err(ConfigError::Pass), err(env::validate(c)));
  env::copyText(c.pass, sizeof(c.pass), "0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF");
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::validate(c)));  // 64 位十六进制 PSK
  c.pass[63] = 'g';
  TEST_ASSERT_EQUAL(err(ConfigError::Pass), err(env::validate(c)));
  env::copyText(c.pass, sizeof(c.pass), "\xE5\xAF\x86\xE7\xA0\x81\xE5\xAF\x86\xE7\xA0\x81");  // WPA2 口令只能是 ASCII
  TEST_ASSERT_EQUAL(err(ConfigError::Pass), err(env::validate(c)));

  c = base();
  c.ssid[0] = '\0';
  TEST_ASSERT_EQUAL(err(ConfigError::Ssid), err(env::validate(c)));  // 有密码没名称
  c.pass[0] = '\0';
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::validate(c)));  // 都空：只开热点

  c = base();
  env::copyText(c.ssid, sizeof(c.ssid), "\xE5\xAE\xB6\xE9\x87\x8C");  // 中文 Wi-Fi 名称可以
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::validate(c)));

  c = base();
  env::copyText(c.mqttHost, sizeof(c.mqttHost), "homeassistant.local");
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::validate(c)));
  env::copyText(c.mqttHost, sizeof(c.mqttHost), "bad host");
  TEST_ASSERT_EQUAL(err(ConfigError::MqttHost), err(env::validate(c)));
  env::copyText(c.mqttHost, sizeof(c.mqttHost), "-x.lan");
  TEST_ASSERT_EQUAL(err(ConfigError::MqttHost), err(env::validate(c)));

  c = base();
  c.mqttPort = 0;
  TEST_ASSERT_EQUAL(err(ConfigError::MqttPort), err(env::validate(c)));

  c = base();
  env::copyText(c.name, sizeof(c.name), "!!!");
  TEST_ASSERT_EQUAL(err(ConfigError::Name), err(env::validate(c)));
  env::copyText(c.name, sizeof(c.name), "");
  TEST_ASSERT_EQUAL(err(ConfigError::Name), err(env::validate(c)));
}

static void test_apply_form_keeps_or_clears_passwords() {
  NetConfig c = base();
  env::copyText(c.mqttHost, sizeof(c.mqttHost), "10.0.0.2");
  env::copyText(c.mqttUser, sizeof(c.mqttUser), "ha");
  env::copyText(c.mqttPass, sizeof(c.mqttPass), "mqttpw");

  // 名称没变、密码留空：保留原密码
  TEST_ASSERT_EQUAL(err(ConfigError::None),
                    err(env::applyForm(c, "ssid=Home&pass=&mqtt_host=10.0.0.2&mqtt_port=1884&mqtt_user=ha&mqtt_pass=&name=Lab")));
  TEST_ASSERT_EQUAL_STRING("secret123", c.pass);
  TEST_ASSERT_EQUAL_STRING("mqttpw", c.mqttPass);
  TEST_ASSERT_EQUAL_UINT16(1884, c.mqttPort);
  TEST_ASSERT_EQUAL_STRING("Lab", c.name);

  // 换了网络、密码留空：视为开放网络；换了用户名、密码留空：不带密码
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::applyForm(c, "ssid=Cafe&pass=&mqtt_user=other&mqtt_pass=")));
  TEST_ASSERT_EQUAL_STRING("Cafe", c.ssid);
  TEST_ASSERT_EQUAL_STRING("", c.pass);
  TEST_ASSERT_EQUAL_STRING("other", c.mqttUser);
  TEST_ASSERT_EQUAL_STRING("", c.mqttPass);

  // 填了新密码就用新的
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::applyForm(c, "ssid=Cafe&pass=new+pass%21")));
  TEST_ASSERT_EQUAL_STRING("new pass!", c.pass);
}

static void test_apply_form_rejects_without_changing_anything() {
  NetConfig c = base();
  const NetConfig before = c;
  TEST_ASSERT_EQUAL(err(ConfigError::MqttPort), err(env::applyForm(c, "name=Other&mqtt_port=65536")));
  TEST_ASSERT_EQUAL(err(ConfigError::MqttPort), err(env::applyForm(c, "mqtt_port=12a")));
  TEST_ASSERT_EQUAL(err(ConfigError::MqttPort), err(env::applyForm(c, "mqtt_port=")));
  TEST_ASSERT_EQUAL(err(ConfigError::Pass), err(env::applyForm(c, "pass=1234567")));
  TEST_ASSERT_EQUAL(err(ConfigError::Ssid), err(env::applyForm(c, "ssid=%01")));
  TEST_ASSERT_EQUAL(err(ConfigError::Ssid), err(env::applyForm(c, "ssid=123456789012345678901234567890123")));  // 33 字节
  TEST_ASSERT_EQUAL(err(ConfigError::Name), err(env::applyForm(c, "name=---")));
  TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(c));

  // 只提交部分字段：其余不变
  TEST_ASSERT_EQUAL(err(ConfigError::None), err(env::applyForm(c, "name=Kitchen")));
  TEST_ASSERT_EQUAL_STRING("Home", c.ssid);
  TEST_ASSERT_EQUAL_STRING("secret123", c.pass);
  TEST_ASSERT_EQUAL_STRING("Kitchen", c.name);
}

static void test_config_json_has_no_passwords() {
  NetConfig c = base();
  env::copyText(c.mqttUser, sizeof(c.mqttUser), "ha");
  env::copyText(c.mqttPass, sizeof(c.mqttPass), "mqttpw");
  char buf[512];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeConfigJson(o, c, true, false);
  }
  TEST_ASSERT_EQUAL_STRING(
      "{\"ssid\":\"Home\",\"has_pass\":true,\"mqtt_host\":\"\",\"mqtt_port\":1883,\"mqtt_user\":\"ha\","
      "\"has_mqtt_pass\":true,\"name\":\"env-node\",\"via_ap\":true,\"saved\":false}",
      buf);
  TEST_ASSERT_NULL(strstr(buf, "secret123"));
  TEST_ASSERT_NULL(strstr(buf, "mqttpw"));
}

static void test_scan_results_are_tidied() {
  env::ScanEntry e[6] = {
      {"Home", -70, false}, {"", -30, true}, {"Cafe \"Free\"", -60, true},
      {"Home", -50, false}, {"Office", -80, false}, {"Home", -90, false},
  };
  const size_t n = env::tidyScan(e, 6);
  TEST_ASSERT_EQUAL_UINT32(3, n);
  TEST_ASSERT_EQUAL_STRING("Home", e[0].ssid);
  TEST_ASSERT_EQUAL_INT32(-50, e[0].rssi);  // 同名留信号最强的
  TEST_ASSERT_EQUAL_STRING("Cafe \"Free\"", e[1].ssid);
  TEST_ASSERT_EQUAL_STRING("Office", e[2].ssid);

  char buf[256];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeScanJson(o, e, 2, false);
  }
  TEST_ASSERT_EQUAL_STRING(
      "{\"scanning\":false,\"networks\":[{\"ssid\":\"Home\",\"rssi\":-50,\"open\":false},"
      "{\"ssid\":\"Cafe \\\"Free\\\"\",\"rssi\":-60,\"open\":true}]}",
      buf);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_url_decode);
  RUN_TEST(test_form_value);
  RUN_TEST(test_validate);
  RUN_TEST(test_apply_form_keeps_or_clears_passwords);
  RUN_TEST(test_apply_form_rejects_without_changing_anything);
  RUN_TEST(test_config_json_has_no_passwords);
  RUN_TEST(test_scan_results_are_tidied);
  return UNITY_END();
}
