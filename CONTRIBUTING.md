# 贡献指南

这份指南写给往 Wyvern 里加项目、改代码、写文档的人，包括用 AI 助手协作的场景。规则不多，目的是让每个项目都能被别人复现、被 CI 验证、被以后的自己看懂。

## 新项目流程

1. **生成骨架**

   ```bash
   python tools/wyvern.py boards
   python tools/wyvern.py new <项目名> --board <预设> --title "一句话说明"
   ```

   项目名用小写字母、数字和连字符（如 `soil-monitor`）。工具会生成项目目录、CI 工作流，并在根 README 的项目表里加一行。

2. **填内容**：搜索 `TODO(new-project)`，逐个替换成真实内容。`python tools/wyvern.py check` 会列出还没填的地方。
3. **物料和接线**：物料写进 `hardware/bom.csv`，接线写进 `docs/wiring.md`，规则见 [接线与物料清单规范](docs/wiring-and-bom.md)。
4. **固件**：按 [固件约定](docs/firmware-guide.md) 写，能抽成纯逻辑的部分写单元测试；解析外部输入的代码和状态机再补模糊测试（`firmware/fuzz/`）。
5. **仿真**（开发板支持时）：在 `sim/diagram.json` 里搭电路，`sim/scenario.yaml` 写至少一个能证明核心功能正常的测试场景，见 [Velxio 仿真](docs/velxio.md)。Uno / Nano 项目用 `python tools/wyvern.py sim <项目名>` 在本机免费跑一遍。
6. **检查后提交**：`python tools/wyvern.py check --fix` 通过后开 PR。

## 修改已有项目

- 行为有变化时，升级 `config.h` 里的 `FW_VERSION`，更新 `ROADMAP.md`。
- 改接线时 `config.h` 和 `docs/wiring.md` 一起改；改物料只改 `bom.csv`，然后 `check --fix`。
- 修 bug 先写一个能复现它的单元测试或仿真场景。
- 真板验证过的结果（标定参数、实测误差、踩过的坑）写回项目 README。

## 提交和 PR

- 一个提交做一件事。提交信息用 `<范围>：<做了什么>`，范围是项目名或 `tools`、`docs`、`ci`、`templates`，例如 `env-node：加 Home Assistant 自动发现`。
- PR 描述写清做了什么、怎么验证的（单元测试、仿真、真板），模板里有检查清单。
- CI 必须全绿：项目工作流（单元测试、编译、仿真检查，Uno / Nano 项目还有本地仿真）、`repo-check`（工具测试和仓库检查），改了模板时还有 `templates`，改了文档时还有 `docs`。

## 文档

- 项目文档和代码注释用中文；`.github/` 里的文字用英文。根 README 维护英文（`README.md`，GitHub 首页）、中文（`README.zh-CN.md`）、意大利语（`README.it.md`）三个版本，改一个就同步改另外两个。
- 写法平实、具体：先写结论和步骤，再写原因；不写空话和夸张的形容词。
- 会变化的事实（第三方服务的计划和限制、库的版本）注明查阅时间和来源。
- 不写价格和店铺链接，它们很快失效。
- 文档里的相对链接由 `check` 自动检查，改名或移动文件后记得跑一遍。
- 所有 Markdown 文档会生成一个文档站（MkDocs，`docs` 工作流在 PR 上严格构建，死链和坏锚点都算失败）。在 `docs/` 新加文档时，把文件名加进 `tools/site/build_site.py` 的 `GUIDE_ORDER`，再在三份根 README 的文档表里各加一行。本地预览：`pip install -r tools/site/requirements.txt`，`python tools/site/build_site.py`，`mkdocs serve -f build/site-src/mkdocs.yml`。

## 工具和模板

- `tools/wyvern.py` 只用 Python 标准库，支持 Python 3.10 以上，Windows、macOS、Linux 都要能用。改动后运行 `python -m pytest tools/tests`（测试依赖 pytest：`pip install "pytest>=9.2,<10"`）。
- 改模板（`templates/project/`）或开发板预设（`templates/boards.json`）后，`templates` 工作流会对每个预设生成项目并编译，本地可以先用 `python tools/wyvern.py new` 生成一个试试。
- 模板占位符：`{{name}}` 是变量，`{{#flag}}…{{/flag}}` 是条件块，文件名以 `.if-<flag>` 结尾的文件只在条件成立时生成。
- 多个项目共用的代码放 `libraries/`，用 `symlink://` 引用，不在项目间复制。

## 安全

- WiFi 密码、API 令牌等只写在 `secrets.h`（已被 `.gitignore` 排除），仓库里放 `secrets.example.h`。
- 万一把密钥提交了：立即在对应服务里作废并更换，再从仓库里删除；只删文件不换密钥是不够的，历史记录里还在。
- 控制执行器（电机、水泵、加热）的固件必须有不依赖网络的超时停机。
