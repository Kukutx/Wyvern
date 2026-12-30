# 接口

设备地址可以是路由器分配的 IP、`http://<节点 ID>.local/`（mDNS，节点 ID 在开机串口日志和网页标题下面），或者热点模式下的 `http://192.168.4.1/`。

数据接口只支持 GET，不需要登录，带 `Access-Control-Allow-Origin: *`，别的网页可以直接读取。设备只应放在可信的局域网里。设置接口（`/api/config`、`/api/scan`）另有保护，见文末“网络设置”。

数值单位：温度 °C，湿度 %RH，气压 hPa。没有的值写 `null`（如 DHT22 的气压、传感器还没读到数时）。

## GET /api/now

当前读数。

```json
{"node":"env-node-a1b2c3","fw":"0.2.0","sensor":"bme280","ok":true,
 "t":21.6,"h":48.0,"p":1013.3,"dew":10.1,"age_s":3,"uptime_s":3600,"rssi":-61}
```

| 字段 | 含义 |
| --- | --- |
| `ok` | 传感器正常。连续 3 次读失败后为 `false`，读数全部为 `null` |
| `dew` | 露点，由温度和湿度算出 |
| `age_s` | 最后一次成功读数距今的秒数 |
| `rssi` | Wi-Fi 信号强度（dBm），没连路由器时为 `null` |

## GET /api/info

设备信息与配置。

```json
{"node":"env-node-a1b2c3","fw":"0.2.0","sensor":"bme280","sensor_ok":true,"sensor_errors":0,
 "pressure":true,"sample_s":5,"bucket_s":60,"history_max":1440,"uptime_s":3600,
 "wifi":true,"rssi":-61,"ip":"192.168.1.50","mqtt":false}
```

`sensor_errors` 是开机以来读失败的总次数。`pressure` 表示传感器能不能测气压。

## GET /api/history?minutes=N

最近 N 分钟的历史，不带参数时返回全部（最多 24 小时）。每个点是一个时间桶（默认 60 秒）内读数的平均值；那段时间没读到数时为 `null`。

```json
{"bucket_s":60,"age_s":7,"count":3,"t":[20.00,null,21.25],"h":[50.0,null,51.0],"p":[1000.0,null,null]}
```

数组从旧到新。设备没有实时时钟，时间由读取方推算：第 `i` 个点的时间 = 现在 − `age_s` − (`count` − 1 − `i`) × `bucket_s` 秒。

历史保存在内存里，重启后清空。

## GET /api/history.csv?minutes=N

同样的数据，CSV 格式，浏览器会当作文件下载。第一列是相对现在的秒数（负数），可以直接在表格软件里画图。

```
seconds_ago,temperature_c,humidity_pct,pressure_hpa,dew_point_c
-127,20.00,50.0,1000.0,9.3
-67,,,,
-7,21.25,51.0,,10.7
```

## GET /metrics

Prometheus 文本格式。传感器故障时温湿度等指标不输出（Prometheus 看到的是“没有数据”，不是 0）。

| 指标 | 类型 | 说明 |
| --- | --- | --- |
| `wyvern_temperature_celsius` | gauge | 温度 |
| `wyvern_humidity_percent` | gauge | 相对湿度 |
| `wyvern_pressure_pascals` | gauge | 气压（帕，按 Prometheus 习惯用基本单位） |
| `wyvern_dew_point_celsius` | gauge | 露点 |
| `wyvern_sensor_up` | gauge | 传感器正常为 1 |
| `wyvern_sensor_errors_total` | counter | 开机以来读失败次数 |
| `wyvern_uptime_seconds` | gauge | 开机秒数 |
| `wyvern_wifi_rssi_dbm` | gauge | Wi-Fi 信号强度，没连路由器时不输出 |
| `wyvern_info` | gauge | 恒为 1，标签里带固件版本和传感器型号 |

每个指标都带标签 `node="<节点 ID>"`。抓取配置示例：

```yaml
scrape_configs:
  - job_name: wyvern
    scrape_interval: 30s
    static_configs:
      - targets: ["192.168.1.50:80"]
```

## MQTT

在设置页或 `secrets.h` 里填了 MQTT 服务器才会启用。`<id>` 是节点 ID。

| 主题 | 保留 | 内容 |
| --- | --- | --- |
| `wyvern/<id>/state` | 是 | 和 `/api/now` 相同的 JSON，每 60 秒一次；传感器故障或恢复时立即发送 |
| `wyvern/<id>/status` | 是 | `online`；断线后由服务器按遗嘱消息改成 `offline` |
| `homeassistant/sensor/<id>/<key>/config` | 是 | Home Assistant 自动发现配置，连上时发送一次 |
| `homeassistant/button/<id>/identify/config` | 是 | 同上，Identify 按钮 |

设备只订阅一个主题：

| 主题 | 内容 | 作用 |
| --- | --- | --- |
| `wyvern/<id>/identify` | `PRESS`，一字不差 | 状态灯长亮短灭 30 秒，用来找板子；再发一次重新计时。其他内容不理会 |

谁能发指令由 MQTT 服务器的账号和权限决定；这条指令只动状态灯。

自动发现会创建温度、湿度、气压（BME280）、露点、Wi-Fi 信号五个实体和一个 Identify 按钮，归在同一个设备下。Home Assistant 之外，[Lindworm](https://github.com/Kukutx/Lindworm) 也读这份配置。换成 DHT22 后，设备会清掉之前的气压实体。主题前缀在 `config.h` 的 `MQTT_TOPIC_PREFIX`、`HA_DISCOVERY_PREFIX` 里改。

## 串口

波特率 115200，每行一条命令。

| 命令 | 作用 |
| --- | --- |
| `help` | 显示帮助 |
| `status` | 当前读数，和 `/api/now` 相同的 JSON |
| `history [n]` | 最近 n 个历史点，CSV，默认 10 个 |
| `net` | Wi-Fi、热点和 MQTT 状态，以及设置来自网页还是编译时 |
| `identify` | 状态灯长亮短灭 30 秒 |
| `setup` | 打开热点，在网页上设置 Wi-Fi 和 MQTT |
| `forget` | 清除网页里保存的设置并重启 |
| `reboot` | 重启 |

## 网络设置

设置页 `GET /setup` 用下面三个接口。它们都要求：

- 请求头带 `X-Wyvern: 1`，`Host` 是设备自己的地址（热点 IP、局域网 IP 或 `<节点 ID>.local`）。别的网站的页面发不出这样的请求，用来防跨站请求伪造和 DNS 重绑定；
- 经设备热点访问；或者设了 `OTA_PASSWORD` 时，在局域网里用摘要认证登录（用户名 `admin`，口令是 `OTA_PASSWORD`）。

不满足时返回 `403`，`{"ok":false,"error":"forbidden"}` 或 `{"ok":false,"error":"hotspot_only"}`；需要登录时返回 `401`。

### GET /api/config

当前设置。密码只说明有没有，不返回内容。

```json
{"ssid":"Home","has_pass":true,"mqtt_host":"192.168.1.10","mqtt_port":1883,"mqtt_user":"ha",
 "has_mqtt_pass":true,"name":"env-node","via_ap":true,"saved":true}
```

`saved` 表示当前设置来自网页保存的内容（否则来自编译时的 `secrets.h` / `config.h`）。

### POST /api/config

请求体是表单编码（`ssid=Home&pass=...&mqtt_host=...&mqtt_port=1883&mqtt_user=...&mqtt_pass=...&name=env-node`），`Content-Type` 用 `text/plain`。没提交的字段保持不变。密码留空表示不改，前提是对应的名字（Wi-Fi 名称、MQTT 用户名）没变；名字改了而密码留空，视为没有密码。

| 字段 | 规则 |
| --- | --- |
| `ssid` | 最长 32 字节，可以是中文；留空表示不连路由器，只开热点 |
| `pass` | 空（开放网络），或 8~63 个 ASCII 字符，或 64 位十六进制 |
| `mqtt_host` | 空（不用 MQTT），或主机名 / IPv4，只含字母、数字、点、连字符 |
| `mqtt_port` | 1~65535 |
| `mqtt_user`、`mqtt_pass` | 最长 64 个 ASCII 字符 |
| `name` | 1~24 个 ASCII 字符，至少一个字母或数字；节点 ID 由它和 MAC 后缀组成 |

成功：`{"ok":true,"restart_ms":1500,"url":"http://kitchen-a1b2c3.local/"}`，设置写入闪存，1.5 秒后重启。字段不合法：`400`，`{"ok":false,"field":"pass"}`，什么都不改。

```bash
# 连着设备热点时
curl -H 'X-Wyvern: 1' -H 'Content-Type: text/plain' --data 'ssid=Home&pass=my-password' http://192.168.4.1/api/config
```

### GET /api/scan[?refresh=1]

附近的 Wi-Fi，同名只留信号最强的，按信号排序。扫描在后台进行（约 3 秒），`scanning` 为 `true` 时过一秒再请求；这期间 `networks` 是上一次的结果（第一次扫描时为空）。`refresh=1` 重新扫描。

```json
{"scanning":false,"networks":[{"ssid":"Home","rssi":-48,"open":false},{"ssid":"Cafe","rssi":-74,"open":true}]}
```

