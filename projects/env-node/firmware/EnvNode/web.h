#pragma once
// 网页与 HTTP 接口。接口格式见 ../../docs/api.md，输出由 report.h 生成。

#include <Arduino.h>
#include <WebServer.h>
#include <stdlib.h>

#include "config.h"
#include "report.h"
#include "state.h"
#include "web_page.h"

namespace web {

inline WebServer& server() {
  static WebServer s(HTTP_PORT);
  return s;
}

// 分块发送：边生成边发，历史数据再长也不用占一整块内存
struct ChunkSink {
  void write(const char* s, size_t n) { server().sendContent(s, n); }
};

inline void beginChunked(const char* type) {
  server().setContentLength(CONTENT_LENGTH_UNKNOWN);
  server().sendHeader("Cache-Control", "no-store");
  server().send(200, type, "");
}

inline void endChunked() { server().sendContent(""); }

// ?minutes=N → 要输出的桶数，限制在 1 到 HISTORY_SIZE；不带参数时输出全部
inline size_t requestedBuckets() {
  if (!server().hasArg("minutes")) return HISTORY_SIZE;
  const long minutes = strtol(server().arg("minutes").c_str(), nullptr, 10);
  if (minutes <= 0) return 1;
  const unsigned long buckets = (static_cast<unsigned long>(minutes) * 60UL + HISTORY_BUCKET_S - 1) /
                                HISTORY_BUCKET_S;
  return buckets > HISTORY_SIZE ? HISTORY_SIZE : static_cast<size_t>(buckets);
}

inline void handleIndex() {
  server().sendHeader("Cache-Control", "no-cache");
  server().send_P(200, "text/html; charset=utf-8", kIndexHtml, sizeof(kIndexHtml) - 1);
}

inline void handleNow() {
  char buf[384];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeNowJson(o, node::snapshot());
  }
  server().sendHeader("Cache-Control", "no-store");
  server().send(200, "application/json", buf);
}

inline void handleInfo() {
  char buf[512];
  env::BufferSink sink(buf, sizeof(buf));
  {
    env::TextOut<env::BufferSink> o(sink);
    env::writeInfoJson(o, node::snapshot(), SAMPLE_PERIOD_MS / 1000UL, HISTORY_BUCKET_S,
                       HISTORY_SIZE);
  }
  server().sendHeader("Cache-Control", "no-store");
  server().send(200, "application/json", buf);
}

inline void handleHistoryJson() {
  const size_t n = requestedBuckets();
  beginChunked("application/json");
  {
    ChunkSink sink;
    env::TextOut<ChunkSink> o(sink);
    env::writeHistoryJson(o, node::state().history.ring(), n, HISTORY_BUCKET_S, node::historyAgeS());
  }
  endChunked();
}

inline void handleHistoryCsv() {
  const size_t n = requestedBuckets();
  char disposition[80];
  snprintf(disposition, sizeof(disposition), "attachment; filename=\"%s-history.csv\"",
           node::state().id);
  server().sendHeader("Content-Disposition", disposition);
  beginChunked("text/csv; charset=utf-8");
  {
    ChunkSink sink;
    env::TextOut<ChunkSink> o(sink);
    env::writeHistoryCsv(o, node::state().history.ring(), n, HISTORY_BUCKET_S, node::historyAgeS());
  }
  endChunked();
}

inline void handleMetrics() {
  beginChunked("text/plain; version=0.0.4; charset=utf-8");
  {
    ChunkSink sink;
    env::TextOut<ChunkSink> o(sink);
    env::writeMetrics(o, node::snapshot());
  }
  endChunked();
}

inline void handleNotFound() {
  server().send(404, "application/json", "{\"error\":\"not found\"}");
}

inline void begin() {
  WebServer& s = server();
  s.enableCORS(true);  // 允许别的网页（如 Grafana 面板）直接读接口
  s.on("/", HTTP_GET, handleIndex);
  s.on("/api/now", HTTP_GET, handleNow);
  s.on("/api/info", HTTP_GET, handleInfo);
  s.on("/api/history", HTTP_GET, handleHistoryJson);
  s.on("/api/history.csv", HTTP_GET, handleHistoryCsv);
  s.on("/metrics", HTTP_GET, handleMetrics);
  s.on("/favicon.ico", HTTP_GET, []() { server().send(204); });
  s.onNotFound(handleNotFound);
  s.begin();
}

inline void loop() { server().handleClient(); }

}  // namespace web
