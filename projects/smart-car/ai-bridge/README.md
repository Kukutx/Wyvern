# AI 网关（ai-bridge）

在电脑上运行，用自然语言控制小车：

```
你：前进 50 厘米，然后右转 90 度，再看看前面有多远
  · 直行 50 cm
  · 右转 90°
  · 读取状态：前方 112.0 cm
AI：已前进约 50 厘米并右转，前方大约 1.1 米没有障碍。
```

模型可以用云端 Claude，也可以用本地 Ollama，随时切换。方案说明见 [../docs/ai.md](../docs/ai.md)。

## 安装

需要 Python 3.10 以上。

```bash
cd projects/smart-car/ai-bridge
python -m venv .venv
source .venv/bin/activate          # Windows: .venv\Scripts\activate
pip install -e ".[all]"            # 只用 Claude 装 .[claude]，只用本地模型装 .[local]
```

## 先用模拟器试

不需要小车，也不需要 ESP32。模拟器是一个 3m × 3m 的虚拟房间（四面墙红、绿、蓝、黄），地上有一圈 80cm × 100cm 的黑线，
车在中间压着线。它装齐了所有可选模块：码盘、电池、舵机扫描、循迹和摄像头，行为和固件一致（指令过期停车、闭环动作要续期、离墙 20cm 拒绝前进）：

```bash
wyvern-ai chat --car sim
```

可以试试“走个正方形再回到起点”“沿着黑线走 10 秒”“扫一下哪边最空，往那边走 50 厘米”“看看前面是什么颜色的墙”。
每句话执行完会打印车的位置和朝向。

## 选模型

**云端 Claude（默认）**：先登录一次，二选一：

```bash
ant auth login                     # 浏览器登录 Claude Console 账号
export ANTHROPIC_API_KEY=sk-ant-…  # 或者用 API key
```

默认模型 `claude-opus-5-5`，effort 为 low（短指令、低延迟）。可用 `--model`、`--effort medium` 调整。默认模型开启了服务端拒答回退：被安全策略拒绝时由服务端自动换模型重试；仍被拒绝时网关会停车并提示。

**本地 Ollama**：

```bash
ollama pull bonsai-2:9b            # 约 3.2GB，支持工具调用
wyvern-ai chat --car sim --provider ollama
```

任何支持工具调用（tools）的模型都能用，在 [ollama.com/search?c=tool](https://ollama.com/search?c=tool) 里挑，用 `--model` 指定。LM Studio、llama.cpp server 等 OpenAI 兼容服务用 `--provider openai --base-url http://…/v1`。小模型对多步骤指令的拆解不如云端可靠，复杂任务建议用 Claude。

## 连接真车

1. 固件里配置家里 WiFi：复制 `firmware/SmartCar/secrets.example.h` 为 `secrets.h`，填 WiFi 名和密码，重新烧录。
2. 电脑和小车在同一个网络里，确认能打开 `http://wyvern-car.local`（Windows 上 `.local` 解析不了时，用串口打印的 IP）。
3. 标定一次速度（需要卷尺）：

   ```bash
   wyvern-ai calibrate --car http://wyvern-car.local
   ```

   结果保存在当前目录的 `calibration.json`，之后自动读取。装了测速码盘的车，`move`/`turn` 由固件闭环完成，可以跳过这一步。

4. 开始控制：

   ```bash
   wyvern-ai web --car http://wyvern-car.local
   ```

   浏览器打开 `http://localhost:8765`，可以打字，也可以点 🎤 说话（Chrome / Edge，支持中文、英文、意大利语）。红色“急停”按钮随时可用。

5. 接了[车载摄像头](../camera/)时加 `--camera http://wyvern-cam.local`，模型就能用 `look` 看画面。

也可以接 Velxio 仿真里的小车：`--car` 填 Velxio IoT Gateway 的地址即可，见 [../docs/velxio-sim.md](../docs/velxio-sim.md)。

## 命令一览

| 命令 | 作用 |
| --- | --- |
| `wyvern-ai chat` | 命令行对话，Ctrl+C 急停，`/reset` 清空对话记忆 |
| `wyvern-ai web` | 网页界面（`--host 0.0.0.0` 允许手机访问：自动生成访问口令，终端打印带口令的链接；手机上只能打字） |
| `wyvern-ai say "前进50厘米"` | 执行一句后退出，适合脚本调用 |
| `wyvern-ai status` | 查看固件版本、已装模块、前方距离、电池、里程计 |
| `wyvern-ai look --out a.jpg` | 用摄像头拍一张存下来 |
| `wyvern-ai calibrate` | 标定直行速度和转向角速度（没有码盘时需要） |

参数也可以用环境变量设置：

| 环境变量 | 对应参数 | 默认 |
| --- | --- | --- |
| `WYVERN_CAR_URL` | `--car` | `http://wyvern-car.local` |
| `WYVERN_CAR_TOKEN` | `--token` | 空（固件设置了 `API_TOKEN` 时必填） |
| `WYVERN_AI_PROVIDER` | `--provider` | `claude` |
| `WYVERN_AI_MODEL` | `--model` | Claude：`claude-opus-5-5`；本地：`bonsai-2:9b` |
| `WYVERN_AI_BASE_URL` | `--base-url` | `http://localhost:11434/v1` |
| `WYVERN_AI_EFFORT` | `--effort` | `low` |
| `WYVERN_CAMERA_URL` | `--camera` | 空（模拟器自带摄像头；`none` 关闭） |
| `WYVERN_CAMERA_TOKEN` | | 同 `WYVERN_CAR_TOKEN` |
| `WYVERN_CALIBRATION` | | `calibration.json` |
| `WYVERN_WEB_TOKEN` | | 网页访问口令；`--host` 不是本机地址时不设就自动生成 |
| `WYVERN_WEB_HOSTS` | | 额外允许的主机名（逗号分隔），用电脑名而不是 IP 访问网页时填 |

## 模型能做的动作

网关启动后读小车的 `/api/info`，只把这辆车能做的动作交给模型：

| 工具 | 需要 | 说明 |
| --- | --- | --- |
| `move(distance_cm, speed)` | | 直行，负数后退，单次最多 3 米；有码盘时固件闭环 |
| `turn(degrees, speed)` | | 原地转向，正数右转 |
| `go_to(x, y, speed)` | | 开到坐标点：起点为原点、起点车头方向为 +y、右手边为 +x，单位 cm |
| `get_pose()` / `reset_pose()` | | 读位置（有码盘用里程计，否则推算）/ 把当前位置设为原点 |
| `drive(x, y, speed, duration_ms)` | | 底层摇杆控制，用于弧线、慢速 |
| `stop()` / `get_status()` / `wait(seconds)` | | 停车 / 前方距离、电池等 / 原地等待 |
| `scan(from_deg, to_deg, step_deg)` | 舵机 | 左右扫描测距，返回最空旷的方向 |
| `follow_line(seconds, speed)` | 循迹模块 | 沿黑线走，丢线自动停 |
| `look()` | 摄像头 | 拍照交给模型看（本地模型需要支持看图） |

一句指令内最多 20 次工具调用、累计行驶 60 秒，超过就停车，让模型先问你。

## 开发

```bash
pip install -e ".[all,dev]"
pytest
```

测试不访问网络：模型用假客户端代替，小车用模拟器和一个假的固件 HTTP 服务。
`tests/test_firmware_parity.py` 用 g++ 编译固件头文件，和 `firmware_logic.py` 逐项比对（没有 g++ 时跳过这部分）。

```
wyvern_ai/
├── car.py             # 接口定义、真车 HTTP 客户端、CarInfo/CarStatus
├── sim.py             # 全功能模拟器
├── firmware_logic.py  # 固件纯逻辑的 Python 移植（混控、避障、循迹），供模拟器使用
├── camera.py          # ESP32-CAM 客户端、模拟器摄像头
├── motion.py          # 动作层：闭环/计时、go_to、循迹、扫描、位置估计
├── tools.py           # 按能力生成工具定义、执行、安全限额
├── prompts.py         # 按能力生成系统提示词
├── providers/
│   ├── claude.py          # Anthropic 官方 SDK
│   └── openai_compat.py   # Ollama / LM Studio 等
├── runtime.py         # 按配置组装
├── web.py             # 网页界面的接口和安全校验
├── static/gateway.html  # 网页（由 ../web/build.py 生成，不要手改）
└── __main__.py        # 命令行
```
