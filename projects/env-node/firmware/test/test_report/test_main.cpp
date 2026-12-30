// text_out.h、report.h 的单元测试，在电脑上运行：pio test -e native
#include <math.h>
#include <string.h>
#include <unity.h>

#include <string>

#include "report.h"

using env::Sample;

void setUp() {}
void tearDown() {}

struct StringSink {
  std::string out;
  int writes = 0;
  void write(const char* s, size_t n) {
    out.append(s, n);
    ++writes;
  }
};

template <class F>
static std::string render(F f) {
  StringSink sink;
  {
    env::TextOut<StringSink> o(sink);
    f(o);
  }
  return sink.out;
}

static env::Snapshot snapshot() {
  env::Snapshot s;
  s.nodeId = "env-node-a1b2c3";
  s.fw = "0.1.0";
  s.sensor = "bme280";
  s.uptimeS = 3600;
  s.sensorOk = true;
  s.sensorErrors = 2;
  s.now = Sample{21.56f, 48.04f, 1013.26f};
  s.ageS = 3;
  s.hasPressure = true;
  s.wifi = true;
  s.rssi = -61;
  s.ip = "192.168.1.50";
  s.mqtt = false;
  return s;
}

static void test_format_fixed() {
  char buf[24];
  env::formatFixed(buf, 21.56f, 1);
  TEST_ASSERT_EQUAL_STRING("21.6", buf);
  env::formatFixed(buf, 21.54f, 1);
  TEST_ASSERT_EQUAL_STRING("21.5", buf);
  env::formatFixed(buf, -0.04f, 1);
  TEST_ASSERT_EQUAL_STRING("0.0", buf);
  env::formatFixed(buf, -3.25f, 2);
  TEST_ASSERT_EQUAL_STRING("-3.25", buf);
  env::formatFixed(buf, 101325.0f, 0);
  TEST_ASSERT_EQUAL_STRING("101325", buf);
  env::formatFixed(buf, 0.5f, 0);
  TEST_ASSERT_EQUAL_STRING("1", buf);
  env::formatFixed(buf, 7.0f, 3);
  TEST_ASSERT_EQUAL_STRING("7.000", buf);
}

static void test_text_out_numbers_strings_and_buffering() {
  StringSink sink;
  {
    env::TextOut<StringSink> o(sink);
    o.i32(-42).ch(' ').u32(4294967295u).ch(' ').num(NAN, 1).ch(' ').num(NAN, 1, "").ch('|');
    o.str("a\"b\\c\n");
    for (int i = 0; i < 300; ++i) o.ch('x');  // 超过内部缓冲，应分多次写出
  }
  TEST_ASSERT_EQUAL_STRING("-42 4294967295 null |\"a\\\"b\\\\c\\u000a\"", sink.out.substr(0, 36).c_str());
  TEST_ASSERT_EQUAL_UINT(36 + 300, sink.out.size());
  TEST_ASSERT_TRUE(sink.writes >= 2);
}

static void test_buffer_sink_truncates_safely() {
  char buf[8];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    o.raw("hello world");
  }
  TEST_ASSERT_TRUE(sink.overflow);
  TEST_ASSERT_EQUAL_STRING("hello w", buf);
}

static void test_now_json() {
  const env::Snapshot s = snapshot();
  const std::string json = render([&](env::TextOut<StringSink>& o) { env::writeNowJson(o, s); });
  TEST_ASSERT_EQUAL_STRING(
      "{\"node\":\"env-node-a1b2c3\",\"fw\":\"0.1.0\",\"sensor\":\"bme280\",\"ok\":true,"
      "\"t\":21.6,\"h\":48.0,\"p\":1013.3,\"dew\":10.1,\"age_s\":3,\"uptime_s\":3600,\"rssi\":-61}",
      json.c_str());
}

static void test_now_json_uses_null_for_missing_values() {
  env::Snapshot s = snapshot();
  s.sensor = "dht22";
  s.hasPressure = false;
  s.wifi = false;
  s.now = Sample{NAN, NAN, 1000.0f};
  const std::string json = render([&](env::TextOut<StringSink>& o) { env::writeNowJson(o, s); });
  TEST_ASSERT_NOT_NULL(strstr(json.c_str(), "\"t\":null,\"h\":null,\"p\":null,\"dew\":null"));
  TEST_ASSERT_NOT_NULL(strstr(json.c_str(), "\"rssi\":null}"));
}

static void test_now_json_hides_stale_readings_on_sensor_fault() {
  env::Snapshot s = snapshot();
  s.sensorOk = false;
  const std::string json = render([&](env::TextOut<StringSink>& o) { env::writeNowJson(o, s); });
  TEST_ASSERT_NOT_NULL(strstr(json.c_str(), "\"ok\":false,\"t\":null,\"h\":null,\"p\":null,\"dew\":null,\"age_s\":3"));
}

static void test_info_json() {
  const env::Snapshot s = snapshot();
  const std::string json =
      render([&](env::TextOut<StringSink>& o) { env::writeInfoJson(o, s, 5, 60, 1440); });
  TEST_ASSERT_NOT_NULL(strstr(json.c_str(), "\"sample_s\":5,\"bucket_s\":60,\"history_max\":1440"));
  TEST_ASSERT_NOT_NULL(strstr(json.c_str(), "\"ip\":\"192.168.1.50\",\"mqtt\":false}"));
}

static env::Ring<8> sampleRing() {
  env::Ring<8> ring;
  ring.push(env::pack(Sample{20.0f, 50.0f, 1000.0f}));
  ring.push(env::pack(Sample{NAN, NAN, NAN}));
  ring.push(env::pack(Sample{21.25f, 51.0f, NAN}));
  return ring;
}

static void test_history_json_is_columnar_with_gaps() {
  const env::Ring<8> ring = sampleRing();
  const std::string all =
      render([&](env::TextOut<StringSink>& o) { env::writeHistoryJson(o, ring, 100, 60, 7); });
  TEST_ASSERT_EQUAL_STRING(
      "{\"bucket_s\":60,\"age_s\":7,\"count\":3,\"t\":[20.00,null,21.25],"
      "\"h\":[50.0,null,51.0],\"p\":[1000.0,null,null]}",
      all.c_str());

  const std::string last =
      render([&](env::TextOut<StringSink>& o) { env::writeHistoryJson(o, ring, 1, 60, 7); });
  TEST_ASSERT_EQUAL_STRING(
      "{\"bucket_s\":60,\"age_s\":7,\"count\":1,\"t\":[21.25],\"h\":[51.0],\"p\":[null]}",
      last.c_str());

  env::Ring<8> empty;
  const std::string none =
      render([&](env::TextOut<StringSink>& o) { env::writeHistoryJson(o, empty, 100, 60, 0); });
  TEST_ASSERT_EQUAL_STRING("{\"bucket_s\":60,\"age_s\":0,\"count\":0,\"t\":[],\"h\":[],\"p\":[]}",
                           none.c_str());
}

static void test_history_csv() {
  const env::Ring<8> ring = sampleRing();
  const std::string csv =
      render([&](env::TextOut<StringSink>& o) { env::writeHistoryCsv(o, ring, 100, 60, 7); });
  TEST_ASSERT_EQUAL_STRING(
      "seconds_ago,temperature_c,humidity_pct,pressure_hpa,dew_point_c\r\n"
      "-127,20.00,50.0,1000.0,9.3\r\n"
      "-67,,,,\r\n"
      "-7,21.25,51.0,,10.7\r\n",
      csv.c_str());
}

static void test_metrics_follow_prometheus_text_format() {
  const env::Snapshot s = snapshot();
  const std::string m = render([&](env::TextOut<StringSink>& o) { env::writeMetrics(o, s); });
  TEST_ASSERT_NOT_NULL(strstr(m.c_str(),
                              "# HELP wyvern_temperature_celsius Air temperature.\n"
                              "# TYPE wyvern_temperature_celsius gauge\n"
                              "wyvern_temperature_celsius{node=\"env-node-a1b2c3\"} 21.56\n"));
  TEST_ASSERT_NOT_NULL(strstr(m.c_str(), "wyvern_pressure_pascals{node=\"env-node-a1b2c3\"} 101326\n"));
  TEST_ASSERT_NOT_NULL(strstr(m.c_str(), "wyvern_sensor_up{node=\"env-node-a1b2c3\"} 1\n"));
  TEST_ASSERT_NOT_NULL(strstr(m.c_str(), "wyvern_sensor_errors_total{node=\"env-node-a1b2c3\"} 2\n"));
  TEST_ASSERT_NOT_NULL(strstr(m.c_str(), "wyvern_wifi_rssi_dbm{node=\"env-node-a1b2c3\"} -61\n"));
  TEST_ASSERT_NOT_NULL(
      strstr(m.c_str(), "wyvern_info{node=\"env-node-a1b2c3\",fw=\"0.1.0\",sensor=\"bme280\"} 1\n"));
  TEST_ASSERT_EQUAL('\n', m[m.size() - 1]);
}

static void test_metrics_omit_stale_values() {
  env::Snapshot s = snapshot();
  s.sensorOk = false;
  s.hasPressure = false;
  s.wifi = false;
  const std::string m = render([&](env::TextOut<StringSink>& o) { env::writeMetrics(o, s); });
  TEST_ASSERT_NULL(strstr(m.c_str(), "wyvern_temperature_celsius{"));
  TEST_ASSERT_NULL(strstr(m.c_str(), "wyvern_pressure_pascals"));
  TEST_ASSERT_NULL(strstr(m.c_str(), "wyvern_wifi_rssi_dbm"));
  TEST_ASSERT_NOT_NULL(strstr(m.c_str(), "wyvern_sensor_up{node=\"env-node-a1b2c3\"} 0\n"));
}

static void test_home_assistant_discovery() {
  const env::HaDevice d = {"env-node-a1b2c3", "Env node", "0.1.0", "Wyvern env-node",
                           "http://env-node-a1b2c3.local/", "wyvern"};
  const env::HaSensor& temp = env::kHaSensors[0];
  const std::string topic = render(
      [&](env::TextOut<StringSink>& o) { env::writeHaTopic(o, "homeassistant", d.nodeId, temp); });
  TEST_ASSERT_EQUAL_STRING("homeassistant/sensor/env-node-a1b2c3/t/config", topic.c_str());

  const std::string cfg = render([&](env::TextOut<StringSink>& o) { env::writeHaConfig(o, d, temp); });
  TEST_ASSERT_EQUAL_STRING(
      "{\"name\":\"Temperature\",\"unique_id\":\"env-node-a1b2c3_t\","
      "\"state_topic\":\"wyvern/env-node-a1b2c3/state\",\"value_template\":\"{{ value_json.t }}\","
      "\"device_class\":\"temperature\",\"unit_of_measurement\":\"\xC2\xB0" "C\","
      "\"state_class\":\"measurement\",\"suggested_display_precision\":1,"
      "\"availability_topic\":\"wyvern/env-node-a1b2c3/status\","
      "\"device\":{\"identifiers\":[\"env-node-a1b2c3\"],\"name\":\"Env node\","
      "\"model\":\"Wyvern env-node\",\"manufacturer\":\"Wyvern\",\"sw_version\":\"0.1.0\","
      "\"configuration_url\":\"http://env-node-a1b2c3.local/\"}}",
      cfg.c_str());

  const std::string rssi =
      render([&](env::TextOut<StringSink>& o) { env::writeHaConfig(o, d, env::kHaSensors[4]); });
  TEST_ASSERT_NOT_NULL(strstr(rssi.c_str(), "\"entity_category\":\"diagnostic\""));
}

static void test_home_assistant_identify_button() {
  const env::HaDevice d = {"env-node-a1b2c3", "Env node", "0.2.0", "Wyvern env-node", "", "wyvern"};
  const std::string topic =
      render([&](env::TextOut<StringSink>& o) { env::writeHaIdentifyTopic(o, "homeassistant", d.nodeId); });
  TEST_ASSERT_EQUAL_STRING("homeassistant/button/env-node-a1b2c3/identify/config", topic.c_str());
  const std::string cfg = render([&](env::TextOut<StringSink>& o) { env::writeHaIdentifyConfig(o, d); });
  TEST_ASSERT_EQUAL_STRING(
      "{\"name\":\"Identify\",\"unique_id\":\"env-node-a1b2c3_identify\","
      "\"command_topic\":\"wyvern/env-node-a1b2c3/identify\",\"payload_press\":\"PRESS\","
      "\"device_class\":\"identify\",\"entity_category\":\"config\","
      "\"availability_topic\":\"wyvern/env-node-a1b2c3/status\","
      "\"device\":{\"identifiers\":[\"env-node-a1b2c3\"],\"name\":\"Env node\","
      "\"model\":\"Wyvern env-node\",\"manufacturer\":\"Wyvern\",\"sw_version\":\"0.2.0\"}}",
      cfg.c_str());
}

static void test_home_assistant_payloads_fit_mqtt_buffer() {
  // 固件把 PubSubClient 缓冲区设为 1024 字节，这里留出余量
  const env::HaDevice d = {"a-very-long-node-name-here-a1b2c3", "A very long device name here",
                           "10.20.30", "Wyvern env-node",
                           "http://a-very-long-node-name-here-a1b2c3.local/", "wyvern"};
  for (size_t i = 0; i < env::kHaSensorCount; ++i) {
    const std::string cfg =
        render([&](env::TextOut<StringSink>& o) { env::writeHaConfig(o, d, env::kHaSensors[i]); });
    TEST_ASSERT_TRUE(cfg.size() < 800);
  }
  const std::string button = render([&](env::TextOut<StringSink>& o) { env::writeHaIdentifyConfig(o, d); });
  TEST_ASSERT_TRUE(button.size() < 800);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_format_fixed);
  RUN_TEST(test_text_out_numbers_strings_and_buffering);
  RUN_TEST(test_buffer_sink_truncates_safely);
  RUN_TEST(test_now_json);
  RUN_TEST(test_now_json_uses_null_for_missing_values);
  RUN_TEST(test_now_json_hides_stale_readings_on_sensor_fault);
  RUN_TEST(test_info_json);
  RUN_TEST(test_history_json_is_columnar_with_gaps);
  RUN_TEST(test_history_csv);
  RUN_TEST(test_metrics_follow_prometheus_text_format);
  RUN_TEST(test_metrics_omit_stale_values);
  RUN_TEST(test_home_assistant_discovery);
  RUN_TEST(test_home_assistant_identify_button);
  RUN_TEST(test_home_assistant_payloads_fit_mqtt_buffer);
  return UNITY_END();
}
