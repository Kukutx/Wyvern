## 做了什么

<!-- 一两句话说明改动和原因。涉及哪个项目、哪个模块。 -->

## 怎么验证的

- [ ] 单元测试（`pio test -e native` 或 `python -m unittest discover -s tools/tests`）
- [ ] 编译通过（CI）
- [ ] 仿真（Velxio 场景或网页版手动）
- [ ] 真板验证

<!-- 真板验证时写一下开发板型号和观察到的结果。 -->

## 检查清单

- [ ] `python tools/wyvern.py check` 通过
- [ ] 改了接线：`config.h` 和 `docs/wiring.md` 已同步
- [ ] 改了物料：只改了 `hardware/bom.csv`，并运行了 `check --fix`
- [ ] 行为有变化：已升级 `FW_VERSION`，已更新 `ROADMAP.md`
- [ ] 改了根 README：中文、英文、意大利语三个版本已同步
- [ ] 没有提交 `secrets.h`、编译产物或本机路径
