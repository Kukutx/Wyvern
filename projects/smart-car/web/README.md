# 网页前端（遥控页 + AI 网关页）

两个页面的源码都在这里，`build.py` 把它们各自打包成一个单文件页面：

| 页面 | 源码 | 产物 | 谁来提供 |
| --- | --- | --- | --- |
| 手机遥控页 | `src/car/` | `firmware/SmartCar/web_page.h`（gzip 字节数组） | ESP32 固件，`http://192.168.4.1` |
| AI 网关页 | `src/gateway/` | `ai-bridge/wyvern_ai/static/gateway.html` | `wyvern-ai web`，`http://localhost:8765` |

产物要提交进仓库（Arduino IDE 和 Velxio 用户不需要 Python 也能直接编译），但不要手改：改 `src/` 后运行

```bash
python projects/smart-car/web/build.py
```

CI 会运行 `build.py --check`，产物不是由当前源码生成时失败。只用 Python 标准库，没有 npm 依赖。

## 页面能做什么

**遥控页**

- 四种操控：摇杆（可选浮动摇杆）、双摇杆（一手油门一手方向，可左手模式）、坦克（左右轮各一条）、按键（按住走、松手停）。竖屏和横屏各有布局。
- 转向灵敏度、精细控制曲线（小幅推动更细腻，推到底仍是全速）、速度预设和滑块。
- 键盘（方向键 / WASD，空格停车，+ − 调速，1 2 3 预设）和手柄（左摇杆或十字键，B 停车，LB / RB 调速）。
- 深色 / 浅色 / 跟随系统，5 种强调色；中文、英文、意大利语，默认跟随系统语言。设置存在浏览器里。
- 状态：前方距离（含避障阈值刻度）、左右轮输出、电池、闭环动作进度、扫描和循迹模式；别人（AI 网关、串口）在控制时会提示。
- 触感反馈（Android）、全屏、屏幕常亮（仅 https 或 localhost 下可用）。
- 装了循迹传感器时顶栏多一个循迹按钮（三个点对应左、中、右传感器，压到黑线为实心），点一下开始循迹，再点或推摇杆、按停车即结束；页面在循迹期间每 0.6 秒读一次状态为固件续期，切到后台就停。丢线或到时间会提示。

**AI 网关页**

- 对话里实时显示模型正在执行的每一步，不用等整句执行完。
- 状态卡片：前方距离（数字按远近变色，下面是最近 30 秒的走势和避障阈值虚线）、左右轮输出、电池、模式；摄像头（拍一张或实时画面）。
- 布局：手机上单栏滚动；电脑上对话在左、状态和地图在右；屏幕够宽（≥1180px）时分三栏，地图单独占一列并按窗口高度放大。
- 地图：栅格地图、记住的地点、导航路线、轨迹、超声波测距线；模拟器里还有墙、家具、黑线和物体。点地图加途经点、按住拖动画路线，“出发”后车按路线走，执行中按钮变成“停车”；地点按钮一键回去。触屏上直接拖是滚动页面，按住片刻（振动）再拖才画线。右上角可以把地图放大到顶栏以下的整个区域（急停仍可见），放大时直接拖就能画线。键盘也能规划路线：地图获得焦点后方向键移动十字光标（Shift 步子大些），Enter 加途经点，Backspace 撤销。
- 手动驾驶：八方向按键，按住走、松开停，慢 / 中 / 快三档；电脑上用 WASD 或方向键。AI 或路线在执行时按键锁住并提示。
- 语音输入（Chrome / Edge，localhost 或 https），识别语言跟随界面或单独设置，可选说完自动发送。
- Esc 急停，`/` 跳到输入框；中文输入法选词时按回车不会误发送；刷新页面对话记录不丢。
- 可以“安装为应用”（Chrome / Edge 地址栏的安装按钮），之后像桌面程序一样单独开窗口；清单由 `web.py` 按页面的标题、图标、主题色生成。

## 安全相关的行为

这些是有意的设计，改页面时请保持：

- **页面不抢控制权**：只有本页在开车时才发指令；打开页面、切换布局、打开设置都不发停车，免得打断 AI 网关正在执行的动作。停车按钮、空格、手柄 B 键是明确的停车操作，任何时候都发。
- **停车必须送达**：松手后通过 WebSocket 发一次停车；走 HTTP 时失败会重试，正在发送的移动指令回来后再补发一次。停车按钮另外调用 `/api/stop`，跳过斜坡立即刹车。
- **切后台、锁屏、窗口失焦即停**（按键可能收不到松开事件）。固件那边还有 500ms 收不到心跳自动停车兜底。
- **口令**：链接里的 `#token=` 读入后从地址栏抹掉；口令错误（401/429）时暂停所有请求，避免反复用错口令触发固件的锁定。
- **连接**：WebSocket 断开后按 0.5s、1s、2s … 8s 退避重连，期间自动改走 HTTP；开着但 2.5 秒没收到推送视为僵死，主动重连；HTTP 请求 1.5 秒超时。经代理访问（如 Velxio 网关）或固件声明没有 WebSocket 时只用 HTTP。
- AI 网关页有严格的 CSP（只允许页面自带脚本的哈希），所以源码里不要写内联事件属性（`onclick=`）和 `style=` 属性，样式都放 CSS。

## 不用硬件调试：假固件

```bash
pip install -e projects/smart-car/ai-bridge        # 用到其中的模拟器
python projects/smart-car/web/dev_server.py         # 打开终端里打印的地址
```

`dev_server.py` 实现了固件的全部接口和 WebSocket，小车用 AI 网关的模拟器（3m × 3m 房间）。页面每次刷新都从源码现场构建。常用参数：

| 参数 | 作用 |
| --- | --- |
| `--host 0.0.0.0` | 手机在同一网络里访问 |
| `--no-ws` | 只走 HTTP，相当于 Velxio 网关 |
| `--latency 300 --loss 10` | 每个请求加 300ms 延迟、丢 10% 的包，看弱网表现 |
| `--token xxxxxxxxxxxx` | 要求口令，相当于通过家庭网络访问 |
| `--forbid` | 控制接口返回 403，相当于家庭网络里固件没设口令 |

AI 网关也能连它：`wyvern-ai web --car http://localhost:8080`。

## 测试

```bash
pip install -e "projects/smart-car/ai-bridge[dev]" playwright
python -m playwright install chromium
pytest -q projects/smart-car/web/tests
```

包括构建检查（产物一致、文案三语齐全且占位符一致、体积预算、gzip 能解开）和浏览器测试（连接、操控、停车只发一次、循迹开始/续期/丢线/推摇杆结束、HTTP 回退、四种布局、键盘、避障拦截、设置保存、三语、口令、403、可访问名称、横屏不溢出、网关页 CSP 下无报错、实时步骤、输入法回车、急停、地图点选和拖动画路线并实际开过去、执行中停车、去记住的地点、触屏按住画线与直接拖滚动、按住方向键行驶松开即停、输入框里打字不会开车、实时画面、手机上单列滚动）。本机已有 Chromium 时可以设 `WYVERN_CHROMIUM=/path/to/chrome` 跳过下载。

无障碍扫描（axe-core）检查两个页面在深浅色、五种强调色、告警和错误状态下的对比度、按钮名称、缩放等，没装 axe-core 时自动跳过。axe-core 的版本由 `web/package-lock.json` 固定（Dependabot 每周检查更新），CI 用 `npm ci` 按锁文件安装：

```bash
npm ci --prefix projects/smart-car/web --ignore-scripts
pytest -q projects/smart-car/web/tests/test_a11y.py
```

配色都在 `src/shared/base.css`，按 WCAG AA 校过（正文 4.5:1）。`--danger` 用于文字和指示色，白字按钮用 `--danger-bg`；加新颜色时跑一遍上面的扫描。

## 目录

```
web/
├── build.py           # 打包：合并、压缩、校验文案、生成产物
├── dev_server.py      # 假固件 + WebSocket + 弱网模拟
├── src/
│   ├── shared/        # 两个页面共用
│   │   ├── base.css       # 设计令牌（颜色、圆角、强调色）和基础组件
│   │   ├── core.js        # 设置存储、三语、主题、提示、口令、带超时的 fetch
│   │   ├── boot.js        # <head> 里先套主题，避免闪烁
│   │   ├── icons.svg      # 图标，构建时只保留用到的
│   │   └── strings.json   # 共用文案
│   ├── car/           # 遥控页：index.html、car.css、car.js、strings.json
│   └── gateway/       # AI 网关页：index.html、gateway.css、strings.json，脚本分成几个模块
│       ├── gateway.js     # 主文件：请求、对话、状态轮询、设置；在 hooks 里广播 info / status / theme / lang / reset
│       ├── camera.js      # 摄像头、实时画面
│       ├── drive.js       # 手动驾驶
│       ├── map.js         # 地图、路线、地点
│       ├── trend.js       # 状态卡里的前方距离走势
│       └── zz-start.js    # 最后一个：调用 start() 启动
└── tests/
```

一个页面的脚本按“与页面同名的 `.js` 在前，其余按文件名排序”拼进同一个作用域，所以模块之间可以直接调用函数；
但模块不读彼此的内部变量，需要主文件的数据时订阅 `hooks`。加新卡片时照这个办法新建一个文件即可，不用改 `build.py`。

文案格式：`{"key": {"zh": "…", "en": "…", "it": "…"}}`。HTML 里用 `data-t="key"`（文本）、`data-t-tip`（aria-label 和 title）、`data-t-aria`、`data-t-ph`（placeholder），脚本里用 `t('key', {变量})`。少一种语言或用了未定义的 key，构建直接失败。
