## What changed

<!-- One or two sentences on the change and its reason, in English. Which project, which module. -->

## How it was checked

- [ ] Unit tests (`pio test -e native` or `python -m pytest tools/tests`)
- [ ] It compiles (CI)
- [ ] Simulation (a Velxio scenario, or the web version by hand)
- [ ] On a real board

<!-- For a real board: its model and what you saw. -->

## Checklist

- [ ] `python tools/wyvern.py check` passes
- [ ] Wiring changed: `config.h` and `docs/wiring.md` agree
- [ ] Parts changed: only `hardware/bom.csv` was edited, then `check --fix` was run
- [ ] Behaviour changed: `FW_VERSION` is raised and `ROADMAP.md` updated
- [ ] The root README changed: its Chinese, English and Italian versions agree
- [ ] No `secrets.h`, build output or local paths are committed
