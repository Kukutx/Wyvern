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

接真摄像头、要用按颜色找东西（`find_object`、`approach_object`）时再装 `pip install -e ".[vision]"`，它带上 Pillow 用来解 JPEG；模拟器不需要。

## 先用模拟器试

不需要小车，也不需要 ESP32。模拟器是一个 3m × 3m 的虚拟房间（四面墙红、绿、蓝、黄），地上有一圈 80cm × 100cm 的黑线，
车在中间压着线。它装齐了所有可选模块：码盘、电池、舵机扫描、循迹和摄像头，行为和固件一致（指令过期停车、闭环动作要续期、离墙 20cm 拒绝前进）：

```bash
wyvern-ai chat --car sim
```

可以试试“走个正方形再回到起点”“沿着黑线走 10 秒”“扫一下哪边最空，往那边走 50 厘米”“看看前面是什么颜色的墙”。
每句话执行完会打印车的位置和朝向。

模拟器有三个场景，用 `--world` 切换，`wyvern-ai worlds` 列出全部：

| 场景 | 内容 | 适合试 |
| --- | --- | --- |
| `room`（默认） | 上面说的 3m × 3m 空房间 | 基本动作、循迹 |
| `living-room` | 5m × 4m 客厅：沙发、茶几、书架，地上有红杯子（藏在茶几后面）、蓝球、黄色玩具箱和绿植 | 建图、绕障导航、“去蓝色的球那儿” |
| `maze` | 3m × 3m 迷宫，出口角落放着红杯子 | 自动探索、走出迷宫 |

想要自己的场景：`wyvern-ai worlds --export living-room > my-room.json` 导出一份，改墙、家具和物体的位置与颜色，
再用 `--world my-room.json` 加载。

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
| `wyvern-ai map --explore 60 --out map.png` | 不用模型，自动探索 60 秒后把地图和记住的地点存成图片；不加参数只打印摘要 |
| `wyvern-ai replay 文件.jsonl` | 回放 `--record` 记下的对话和动作；`--svg a.svg` 画出轨迹，`--rerun` 在模拟器里重放并对比结果 |
| `wyvern-ai worlds` | 列出模拟器场景；`--export 名称` 导出成 JSON |
| `wyvern-ai mcp` | 作为 MCP 服务器运行，让 Claude Desktop、Claude Code 等客户端直接控车，见下文 |

参数也可以用环境变量设置：

| 环境变量 | 对应参数 | 默认 |
| --- | --- | --- |
| `WYVERN_CAR_URL` | `--car` | `http://wyvern-car.local` |
| `WYVERN_CAR_TOKEN` | `--token` | 空（固件设置了 `API_TOKEN` 时必填） |
| `WYVERN_AI_PROVIDER` | `--provider` | `claude` |
| `WYVERN_AI_MODEL` | `--model` | Claude：`claude-opus-5-5`；本地：`bonsai-2:9b` |
| `WYVERN_AI_BASE_URL` | `--base-url` | `http://localhost:11434/v1` |
| `WYVERN_AI_EFFORT` | `--effort` | `low` |
| `WYVERN_SIM_WORLD` | `--world` | `room` |
| `WYVERN_MAP` | `--map` | 真车：`wyvern-map.json`；模拟器：不保存；`none` 都不保存 |
| `WYVERN_RECORD` | `--record` | 空（不记录）；填目录时按时间自动起文件名 |
| `WYVERN_CAMERA_FOV` | | `60`（摄像头水平视角，度，按颜色测方位用） |
| `WYVERN_CAMERA_HEIGHT_CM` | | `8`（镜头离地高度，按颜色估距离用） |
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
| `find_object(color)` | 摄像头 | 在网关本地按颜色找东西，返回方位和大致距离，不用把图交给模型 |
| `approach_object(color, stop_cm, speed)` | 摄像头 | 原地转着找，找到后对准、分段靠近，停在它跟前 |
| `look_around(speed)` | 超声波 | 原地转一圈，把四周记进地图 |
| `navigate_to(x, y, speed)` | 超声波 | 按地图规划路线绕开障碍，边走边重新感知、重新规划 |
| `explore(seconds, speed)` | 超声波 | 自动探索建图，去还没探过的地方 |
| `get_map()` / `clear_map()` | 超声波 | 看地图俯视图和摘要 / 清空障碍（家具挪过时） |
| `remember_place(name)` / `go_to_place(name)` / `forget_place(name)` | | 记住当前位置和朝向 / 回到那里（“起点”始终可用）/ 删掉 |

一句指令内最多 20 次工具调用、累计行驶 60 秒，超过就停车，让模型先问你。

## 在其他 AI 客户端里用（MCP）

网关可以作为 [MCP](https://modelcontextprotocol.io/) 服务器运行：Claude Desktop、Claude Code，以及其他支持 MCP 的
IDE 和 Agent 框架把它当成一组工具，由客户端自己的模型调用。这时网关不调模型，也不需要 API key，
工具清单、参数限制和安全约束与上面完全相同。先装依赖：`pip install -e ".[mcp]"`。

Claude Code：

```bash
claude mcp add --transport stdio wyvern -- wyvern-ai mcp --car sim                      # 先用模拟器
claude mcp add --env WYVERN_CAR_TOKEN=口令 --transport stdio wyvern -- wyvern-ai mcp --car http://wyvern-car.local
```

Claude Desktop 等用 JSON 配置的客户端（`command` 写 venv 里 `wyvern-ai` 的完整路径）：

```json
{
  "mcpServers": {
    "wyvern": {
      "command": "/path/to/ai-bridge/.venv/bin/wyvern-ai",
      "args": ["mcp", "--car", "http://wyvern-car.local", "--camera", "http://wyvern-cam.local"],
      "env": {"WYVERN_CAR_TOKEN": "口令"}
    }
  }
}
```

口令放在 `env` 里，不要写进 `args`（命令行参数同一台电脑上的其他用户能看到）。

和网关自己的对话相比有两点不同：一句话的边界由连续调用判断，两次调用间隔超过 30 秒算新的一句，
额度（20 次调用、60 秒行驶）随之恢复；车只有一辆，动作按顺序执行，`stop` 不排队，
会打断正在执行的动作并取消排在它前面的调用。客户端取消请求或退出时网关会停车。
只支持 stdio，不开网络端口。

有几辆车就加几个服务器（名字不同、`--car` 不同），客户端的模型能同时看到并分别指挥它们。

## 建图和导航

小车只有一个前向超声波，网关把每次测距按当时的位置和朝向画进一张 5cm 一格的占用栅格地图：
测到的距离以内是空地，测到的那一点是障碍，没测过的是未知。`navigate_to` 在这张图上用 A* 规划路线，
和障碍保持车身半径的距离；每走 80cm 左右停下来重新看一眼、重新规划，碰到地图上没有的东西会记下来换路。
目标点本身贴着障碍时，停在旁边最近能站的地方。

地图和地点存在 `--map` 指定的 JSON 文件里（真车默认当前目录的 `wyvern-map.json`），网关重启后还在。
小车被搬到别处、或者家具挪过之后，说一声“清空地图”就行，地点会保留。没有码盘时位置靠计时推算，
走得越远误差越大；装码盘后误差小得多，但轮子打滑时码盘也察觉不到。每次原地看一圈时，网关会把新读数和已有地图比对，
对得上就校正车的朝向（结果里的 `pose_fixes`，`get_map` 摘要里的 `pose_fix` 是累计校正量），朝向误差因此不会一直累积。

可以这样用：“熟悉一下这个房间”“记住这里是厨房门口”“去厨房门口”“回起点”“去红色杯子那儿”。

## 网页里直接控制

`wyvern-ai web` 打开的页面除了对话，还有几样不经过模型的直接控制：

- **地图**：栅格地图（看一圈或探索后出现）、记住的地点、导航规划的路线；模拟器里另画出墙、家具、黑线和物体。
  点地图加途经点，按住拖动画一条路线（触屏上先按住片刻，振动后再拖；直接拖是滚动页面；地图放大后直接拖即可），点“出发”后车依次开过去：
  能建图时用 `navigate_to` 绕开障碍，否则用 `go_to` 直线走，太长的路段自动拆开。执行中“出发”变成“停车”。
- **地点**：记住的地点显示成按钮，点一下回到那里（`go_to_place`，会转回当时的朝向）。
- **手动驾驶**：按住方向键行驶，松开即停；电脑上也可以用 WASD 或方向键。每条指令只管 0.4 秒，页面断开车会自己停；
  前方避障照常生效。
- **摄像头**：可以打开“实时画面”连续刷新（上一张回来再取下一张，最快每秒 4 张，切到后台暂停）。

同一时间只有一方能控制小车：AI 在执行或路线在走时，手动驾驶被拒绝；刚手动开过（1 秒内）时，AI 指令和路线被拒绝。
急停按钮和 Esc 任何时候都有效。地图路线是用户亲手画的，单轮行驶时长和调用次数的上限按每一段算，不按整条路线算。

页面用到的接口（同源，要口令时放在 `X-Token` 头里）：

| 接口 | 作用 |
| --- | --- |
| `GET /api/status` | 小车状态、位置（`pose`）、谁在控制（`task`、`manual`）、地图路线进度（`job`） |
| `GET /api/info` | 模型名、小车能力、是否能导航、手动驾驶租期、最多途经点数 |
| `GET /api/map` | 地图快照：栅格（base64，只含探过的范围）、地点、导航路线；模拟器另有墙、家具、黑线、物体。坐标都是动作层的坐标 |
| `POST /api/chat` | `{text}` → `{reply, steps}` |
| `POST /api/drive` | `{x, y, speed}` 手动驾驶一小段；`x = y = 0` 停车 |
| `POST /api/path` | `{points: [[x, y], …], speed?}`，最多 20 个点，后台执行，立即返回 202 |
| `POST /api/place` | `{name, speed?}` 回到记住的地点 |
| `POST /api/stop` | 急停（不需要口令） |
| `POST /api/reset` | 清空对话记忆 |
| `GET /manifest.webmanifest` | “安装为应用”用的清单（不需要口令） |

## 记录和回放

加 `--record 目录/` 后，每句指令、模型的回复、每次工具调用的参数和结果、车的位置都会记进一个 JSONL 文件
（模拟器里还会记真实位置，方便看推算误差）。之后：

```bash
wyvern-ai replay logs/wyvern-20261211-103000.jsonl            # 按时间打印过程
wyvern-ai replay logs/….jsonl --svg trip.svg                  # 画出轨迹
wyvern-ai replay logs/….jsonl --rerun                         # 不调模型，在模拟器里把动作重做一遍并对比
```

`--rerun` 适合改了动作层或固件逻辑之后，确认同样的指令序列还能得到同样的结果。
记录文件里有你说的原话和模型的回复，分享前看一下内容。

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
├── world.py           # 模拟器场景：墙、家具、物体、黑线；内置 room / living-room / maze
├── mapping.py         # 占用栅格地图、A* 路线规划、未探索边界
├── navigation.py      # 建图、导航、自动探索、记住的地点
├── vision.py          # 本地按颜色识别（PNG 自带解码，JPEG 需要 Pillow）、靠近目标
├── skills.py          # 地图、地点、视觉这些可选能力的工具定义和执行
├── telemetry.py       # 记录、回放、轨迹图、模拟器重放
├── validate.py        # 工具参数校验
├── mcp_server.py      # MCP 服务器（stdio），给 Claude Desktop 等客户端用
├── tools.py           # 按能力生成工具定义、执行、安全限额
├── prompts.py         # 按能力生成系统提示词
├── providers/
│   ├── claude.py          # Anthropic 官方 SDK
│   └── openai_compat.py   # Ollama / LM Studio 等
├── runtime.py         # 按配置组装
├── pilot.py           # 网页上的手动驾驶、地图路线、去地点、地图快照（和 AI 对话互斥）
├── web.py             # 网页界面的接口和安全校验
├── static/gateway.html  # 网页（由 ../web/build.py 生成，不要手改）
└── __main__.py        # 命令行
```
