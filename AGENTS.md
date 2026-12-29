# AGENTS.md

给 AI 编程助手和代码审查工具的仓库说明。Codex、GitHub Copilot（代码审查和编码助手）、Claude Code（项目里没有 CLAUDE.md 时）都会读这个文件，所以这里是唯一的一份，不再另建各家专用的说明文件。

人类贡献者的完整流程见 [CONTRIBUTING.md](CONTRIBUTING.md)，安全设计见 [SECURITY.md](SECURITY.md) 和各项目的 `docs/security.md`。

## 仓库结构

- `projects/<项目>/`：每个硬件项目一个目录，含 `firmware/`（PlatformIO，`src_dir` 指向 Arduino 草图目录）、`docs/`、`hardware/bom.csv`、`sim/`。电脑端程序放项目内的子目录，例如 `projects/smart-car/ai-bridge/`（Python）。
- `libraries/Wyvern/`：多个项目共用的固件库，纯逻辑在 `src/wyvern_*.h`，有 native 单测和模糊测试。
- `templates/`、`tools/`：新项目模板、开发板预设和仓库工具。
- `.github/workflows/`：每个项目一个工作流，另有仓库级的 security、fuzz、native-tests 等。

## 常用检查

| 改了什么 | 本地先跑 |
|---|---|
| 固件纯逻辑 | `python tools/native_test.py`（Unity + ASan/UBSan） |
| 解析外部输入的代码、状态机 | `python tools/native_fuzz.py --time 60`，以及 `--regress` |
| ai-bridge（Python） | 在 `projects/smart-car/ai-bridge/` 下 `ruff check .`、`mypy wyvern_ai`、`pytest` |
| 项目结构、文档链接、BOM | `python tools/wyvern.py check` |
| 工作流 | `zizmor --offline .github/workflows` |

固件编译靠 CI（PlatformIO），PR 上所有检查都要绿。

## 约定

- 固件按 C++11 写（AVR 和 ESP32 Arduino 2.x 默认 gnu++11），native 单测和模糊测试用 gnu++17。依赖 Arduino 的头文件把纯逻辑放在 `#ifdef ARDUINO` 之外，才能在电脑上测。
- 计时一律用 `now - last >= period` 比较；不要存绝对截止时间再用有符号差值判断，`millis()` 49.7 天回绕后会出错。按差值计时的锁要在 `loop()` 里每轮调用 `tick()`。
- 开发板平台在全仓库固定同一个确切版本，升级时 `templates/boards.json` 和各项目一起改。Dependabot 不管 PlatformIO，新版本由 `pio-updates` 工作流（`tools/pio_updates.py`）每周开 issue 提醒。
- 仓库设置（分支规则集、密钥扫描、Dependabot 开关等）以 `tools/repo_settings.py` 为准：要改设置就改这个脚本，再用 `--apply` 应用，不要只在网页上改。
- 口令、WiFi 密码只放 `secrets.h`（已被 `.gitignore` 排除），仓库里只有 `secrets.example.h`。测试里的假口令所在行加 `gitleaks:allow`。
- 唯一真源：smart-car 固件里的常量和纯逻辑与 `ai-bridge/wyvern_ai/firmware_logic.py` 由 `test_firmware_parity.py` 对照，改一边要同步另一边；ai-bridge 的参数校验只在 `wyvern_ai/validate.py`。多个项目共用的固件代码放 `libraries/Wyvern`，不在项目之间复制。
- 项目文档、代码注释用中文；`.github/` 里的文字（名称、说明、提示、注释）用英文。根 README 有三个版本：`README.md`（英文，GitHub 首页）、`README.zh-CN.md`（中文）、`README.it.md`（意大利语），改一个要同步另外两个。写法平实，先写结论。
- GitHub 上的内容一律用英文，不管对话用什么语言：分支名、提交信息、合并请求的标题和正文、评审、评论、发布说明。提交和合并请求的标题写成 `type(scope): what changes`，一个提交做一件事。

## Code Review Rules

只报会造成实际问题的缺陷（安全漏洞、会让设备失控或损坏的逻辑错误、数据泄露、CI 被绕过），不报代码风格和个人偏好。

### 固件安全

- 家庭网络（STA）来的请求必须过口令校验；热点（AP）网段放行、`/api/stop` 永远放行是有意设计。新接口漏掉 `net_guard.h` 的校验、会让车动的请求没要求 `X-Wyvern` 头，都算漏洞。
- 外部输入（HTTP 参数、WebSocket 消息、串口命令）必须走 `protocol.h` 的严格解析：只接受十进制，拒绝 `nan`、`inf`、指数写法和越界值。
- 控制电机、水泵、加热等执行器的代码必须有不依赖网络的超时停机；去掉或绕过控制循环看门狗（`motor_guard.h`）算严重问题。
- 口令、令牌不能出现在日志、串口输出、错误信息或网页里。
- OTA 只在设置了 `OTA_PASSWORD` 时开启；回滚确认（`verifyRollbackLater`、`confirmBoot`）和口令错误退避不能被削弱。

### AI 网关（ai-bridge）

- 访问小车和摄像头一律走 `car.py` 的 `http_get`（不走系统代理、不跟随重定向、有大小上限）；新代码直接用 `urllib`、`requests` 访问设备算问题。
- 决定车走多远的参数（距离、角度、坐标、时长）超范围要拒绝并告诉模型范围，不能悄悄夹紧；NaN、布尔值、错误类型要报错。
- 错误信息经 `guard.redact` 脱敏；含隐私的本地文件用 `guard.open_private`（权限 0600）。

### 工作流和依赖

- 第三方 action 必须固定到完整提交 SHA，并在注释里写版本号。
- 默认 `permissions: contents: read`，写权限只给需要的 job；`actions/checkout` 要 `persist-credentials: false`；每个 job 有 `timeout-minutes`。
- 不允许 `pull_request_target` 检出 PR 代码；`run:` 里不能直接展开 `${{ github.event.* }}` 等外部可控的值，要先放进 `env:`。
- 不允许为了让 CI 变绿而跳过、删除或放宽测试和安全检查。
