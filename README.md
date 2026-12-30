# Wyvern

[![repo-check](https://github.com/Kukutx/Wyvern/actions/workflows/repo-check.yml/badge.svg?branch=master)](https://github.com/Kukutx/Wyvern/actions/workflows/repo-check.yml)
[![templates](https://github.com/Kukutx/Wyvern/actions/workflows/templates.yml/badge.svg?branch=master)](https://github.com/Kukutx/Wyvern/actions/workflows/templates.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**English** · [简体中文](README.zh-CN.md) · [Italiano](README.it.md)

Wyvern is a home for hardware and embedded projects: sensors, control and hardware–software integration on Arduino, ESP32, STM32 and RP2040. Every project follows the same layout, build pipeline, documentation style and checks. A new project is one command away, and every pull request and every commit on master runs the unit tests and builds the firmware; on boards that Velxio can simulate, CI also checks the simulation project, and for Uno and Nano projects it runs the full simulated test scenario at no cost.

The name comes from the wyvern of European heraldry: a small, quick, two-legged dragon, which suits small embedded devices.

Project documentation is written in Chinese. This README and the [Chinese one](README.zh-CN.md) cover the same ground.

## Projects

<!-- projects:start -->
| Project | Board | Description |
| --- | --- | --- |
| [smart-car](projects/smart-car/) | ESP32 + Python | Two-motor robot car driven from a phone browser or by plain-language AI commands, including image understanding; optional wheel encoders, line following, servo scanning, camera and offline voice control |
| [env-node](projects/env-node/) | ESP32 + BME280 / DHT22 | Environment node: temperature, humidity and pressure, 24-hour charts in the browser, Prometheus and Home Assistant integration, Wi-Fi and MQTT set up from a phone, fallback hotspot; [installs from the browser](https://kukutx.github.io/Wyvern/flash/) |
| [plant-waterer](projects/plant-waterer/) | Arduino Uno + soil moisture sensor | Plant waterer: waters in short pulses when the soil gets dry, with tank, sensor-fault and daily-limit protection, an LCD, and a free Velxio simulation |
| [ble-beacon](projects/ble-beacon/) | ESP32-C3 + BME280 | Battery-powered temperature and humidity beacon: wakes once a minute, broadcasts over Bluetooth (BTHome) only when readings change, and deep-sleeps the rest of the time; Home Assistant discovers it automatically, no Wi-Fi needed |
| [macropad](projects/macropad/) | Raspberry Pi Pico | USB macro keypad: shows up as a regular keyboard; each key sends a shortcut, a piece of text or a media key, with separate actions for tap and hold, and a free Velxio simulation |
| [fan-controller](projects/fan-controller/) | STM32F411CE Black Pill + 4-pin fan | Fan controller: drives a 4-pin PC fan from a temperature curve (25 kHz hardware PWM), reads its speed and falls back to full speed if the fan stalls or the sensor fails; the curve is set over serial and survives power-off |
| [lora-link](projects/lora-link/) | ESP32 + SX1276 / SX1262 | Point-to-point LoRa sensor link: brings temperature and humidity back from hundreds of metres to a few kilometres away without Wi-Fi; signed packets against spoofing, sequence numbers against replay, automatic pacing within the EU 1% duty cycle, and one JSON line per packet on the gateway |
| [motion-light](projects/motion-light/) | Arduino Nano + PIR sensor + photoresistor | Motion night light: fades on when it is dark and someone walks by, fades off after a delay, and is not fooled into "daylight" by its own glow; the [tutorial](docs/tutorial.md) builds it from scratch, with a free Velxio simulation |
<!-- projects:end -->

## Getting started

1. Install [VS Code](https://code.visualstudio.com/) with the PlatformIO IDE extension, Git, and Python 3.10 or newer. Drivers and Windows-specific issues are covered in the [setup guide](docs/getting-started.md) (Chinese).
2. Clone the repository:

   ```bash
   git clone https://github.com/Kukutx/Wyvern.git
   cd Wyvern
   ```

3. Create a project from the template (`boards` lists the available board presets):

   ```bash
   python tools/wyvern.py boards
   python tools/wyvern.py new my-sensor --board esp32 --title "Temperature logger"
   ```

   The generated project already builds, uploads, has unit tests and a CI workflow. Search for `TODO(new-project)` and fill in your own content, including the project row in the English and Italian README tables.

4. Build, upload and open the serial monitor:

   ```bash
   cd projects/my-sensor/firmware
   pio run -t upload
   pio device monitor        # READY means it booted; type help for the command list
   ```

5. Before committing, run `python tools/wyvern.py check`.

## Layout

```
Wyvern/
├── projects/<name>/        one directory per hardware project
│   ├── README.md           features, parts, wiring, flashing, usage, troubleshooting
│   ├── ROADMAP.md          done and next
│   ├── firmware/           PlatformIO project; the source folder is also an Arduino IDE sketch
│   ├── hardware/bom.csv    bill of materials; the table in the README is generated from it
│   ├── docs/               wiring and other notes
│   └── sim/                optional: Velxio simulation (circuit + automated test steps)
├── libraries/              Arduino libraries shared across projects, referenced with symlink://
├── templates/              new-project template and board presets (boards.json)
├── tools/                  repository tools: wyvern.py (new, check, BOM, sim-pack, sim), sim/ (local Uno / Nano simulation) and more
├── docs/                   general documentation
└── .github/                CI workflows; the shared build steps live in actions/firmware/
```

## Conventions

- **Firmware** is built with PlatformIO. The source folder doubles as a sketch folder that the Arduino IDE opens directly.
- **One source of truth**: pins and parameters live in `config.h`. Wi-Fi passwords and tokens go in `secrets.h`, which is git-ignored; the repository only holds `secrets.example.h`. Parts are listed only in `hardware/bom.csv`, and the README table is generated from it.
- **Testable logic**: anything that does not touch hardware goes into headers with unit tests that run on your computer (`pio test -e native`).
- **Safety lives in the firmware**: timeouts, limits and cut-offs never depend on the network, a PC or a cloud service.
- **Simulate first**: without the hardware at hand, check the logic in [Velxio](https://velxio.dev/).
- **CI**: one GitHub Actions workflow per project, all sharing the steps in [`.github/actions/firmware`](.github/actions/firmware/action.yml). Pull requests and commits on master run the tests, build the firmware and upload it as an artifact.

The full rules are in [CONTRIBUTING.md](CONTRIBUTING.md) (Chinese).

## Documentation (Chinese)

| Document | Contents |
| --- | --- |
| [Setup guide](docs/getting-started.md) | Tools and drivers, first upload, serial debugging, common problems |
| [Tutorial](docs/tutorial.md) | Builds the motion night light from scratch: requirements, parts, generating the project, pure logic and unit tests first, hardware, simulation, pull request |
| [Board reference](docs/boards.md) | Logic levels, usable pins, boot-sensitive pins, upload methods, simulation support |
| [Wiring and BOM rules](docs/wiring-and-bom.md) | How to document wiring and parts; power, logic levels, grounding |
| [Firmware conventions](docs/firmware-guide.md) | Layout, non-blocking loop, interrupts, configuration and secrets, logging, serial commands, tests |
| [Velxio simulation](docs/velxio.md) | Simulating in the browser, writing simulation tests, running them in CI |
| [Troubleshooting](docs/troubleshooting.md) | By symptom: upload errors, boot loops, garbled serial output, sensors not detected, motor problems, Wi-Fi, build errors |

## Board presets

| Preset | Board | Logic | Wi-Fi | Velxio |
| --- | --- | --- | --- | --- |
| `esp32` | ESP32 DevKit V1 | 3.3V | ✓ | ✓ |
| `esp32s3` | ESP32-S3-DevKitC-1 | 3.3V | ✓ | ✓ |
| `esp32c3` | ESP32-C3-DevKitM-1 | 3.3V | ✓ | ✓ |
| `uno` | Arduino Uno R3 | 5V | | ✓ |
| `nano` | Arduino Nano | 5V | | ✓ |
| `blackpill` | STM32F411CE Black Pill | 3.3V | | web editor only (paid) |
| `pico` | Raspberry Pi Pico | 3.3V | | ✓ |

Adding a board means adding one entry to [`templates/boards.json`](templates/boards.json); CI then generates a project for it and builds it.

## License

[MIT](LICENSE)
