#!/usr/bin/env node
// Arduino Uno / Nano 项目的本地仿真：用 avr8js（Wokwi 和 Velxio 的 AVR 内核同源）运行编译好的固件，
// 按 sim/scenario.yaml 一步步驱动和检查。免费、不联网；CI 在没有 Velxio 令牌时用它跑 AVR 项目。
//
//   cd tools/sim && npm ci
//   node tools/sim/avr-run.mjs projects/plant-waterer/sim
//
// 支持的元件：开发板（wokwi-arduino-uno / -nano）、电位器（control: value）、按键（control: pressed）、
// LCD1602 I2C（应答 I2C 并还原屏幕文字），LED 和电阻只是连线。场景步骤：wait-serial、write-serial、
// delay、set-control、expect-pin；take-screenshot 跳过并打印 LCD 内容。
// --echo 把固件的串口输出原样写到 stderr，和每步的结果分开。
// --timeout 和 velxio-cli run 一样，是整个场景的仿真时间预算（毫秒），默认 10000。
// 完整的电路仿真（传感器模型、网络、截图对比）仍以 Velxio 为准，见 docs/velxio.md。

import { readFileSync, existsSync } from 'node:fs';
import { resolve, dirname } from 'node:path';
import { parse as parseYaml } from 'yaml';
import {
  CPU, avrInstruction, AVRTimer, timer0Config, timer1Config, timer2Config, AVRUSART, usart0Config,
  AVRIOPort, portBConfig, portCConfig, portDConfig, PinState, AVRADC, adcConfig, AVRTWI, twiConfig,
  AVREEPROM, EEPROMMemoryBackend, AVRClock, clockConfig,
} from 'avr8js';

const FREQ = 16e6;
const BOARDS = { 'arduino-uno': 'wokwi-arduino-uno', 'arduino-nano': 'wokwi-arduino-nano' };

class ScenarioError extends Error {}

// ---------- 读取工程 ----------

function readToml(path) {
  const out = {};
  for (const raw of readFileSync(path, 'utf8').split(/\r?\n/)) {
    const line = raw.replace(/\s+#.*$/, '').trim();
    const m = line.match(/^([A-Za-z_][\w-]*)\s*=\s*(?:"([^"]*)"|(\d+))$/);
    if (m) out[m[1]] = m[2] !== undefined ? m[2] : Number(m[3]);
  }
  return out;
}

function loadHex(path) {
  const flash = new Uint8Array(0x8000);
  for (const line of readFileSync(path, 'utf8').split(/\r?\n/)) {
    if (!line.startsWith(':')) continue;
    const bytes = Buffer.from(line.slice(1), 'hex');
    const [len, hi, lo, type] = bytes;
    if (type === 0) flash.set(bytes.subarray(4, 4 + len), (hi << 8) | lo);
  }
  return new Uint16Array(flash.buffer);
}

// 开发板引脚名 → 端口与位；A0~A5 同时是 ADC 通道
function boardPin(name) {
  if (/^\d+$/.test(name)) {
    const n = Number(name);
    if (n <= 7) return { port: 'D', bit: n };
    if (n <= 13) return { port: 'B', bit: n - 8 };
  }
  const a = name.match(/^A([0-5])$/);
  if (a) return { port: 'C', bit: Number(a[1]), adc: Number(a[1]) };
  return null;  // 电源、GND 等
}

function parseDuration(v) {
  if (typeof v === 'number') return v / 1000;
  const m = String(v).trim().match(/^(\d+(?:\.\d+)?)\s*(us|ms|s)?$/);
  if (!m) throw new ScenarioError(`看不懂的时长：${v}`);
  const n = Number(m[1]);
  return m[2] === 's' ? n : m[2] === 'us' ? n / 1e6 : n / 1000;
}

function parseLevel(v) {
  if (v === 1 || v === true || v === '1' || /^(high|true)$/i.test(String(v))) return 1;
  if (v === 0 || v === false || v === '0' || /^(low|false)$/i.test(String(v))) return 0;
  throw new ScenarioError(`看不懂的电平：${v}`);
}

// ---------- LCD1602（PCF8574 转接板，4 位模式）----------

class Lcd1602 {
  constructor() {
    this.rows = [Array(16).fill(' '), Array(16).fill(' ')];
    this.addr = 0;
    this.fourBit = false;
    this.pending = null;
    this.last = 0;
  }
  // 转接板的 8 位输出：P0=RS P1=RW P2=EN P3=背光 P4~P7=D4~D7
  write(byte) {
    const enFell = (this.last & 0x04) && !(byte & 0x04);
    this.last = byte;
    if (!enFell) return;
    const nibble = byte >> 4;
    const rs = byte & 0x01;
    if (!this.fourBit) {  // 上电初始化阶段：每个脉冲都是一条 8 位命令的高 4 位
      if (nibble === 0x2) this.fourBit = true;
      return;
    }
    if (this.pending === null) {
      this.pending = nibble;
      return;
    }
    const value = (this.pending << 4) | nibble;
    this.pending = null;
    if (rs) this.data(value);
    else this.command(value);
  }
  command(c) {
    if (c === 0x01) {
      this.rows.forEach((r) => r.fill(' '));
      this.addr = 0;
    } else if (c === 0x02) {
      this.addr = 0;
    } else if (c & 0x80) {
      this.addr = c & 0x7f;
    }
  }
  data(ch) {
    const row = this.addr >= 0x40 ? 1 : 0;
    const col = this.addr - (row ? 0x40 : 0);
    if (col >= 0 && col < 16) this.rows[row][col] = String.fromCharCode(ch);
    this.addr++;
  }
  text() {
    return this.rows.map((r) => r.join(''));
  }
}

// ---------- 仿真器 ----------

class Machine {
  constructor(program) {
    this.cpu = new CPU(program);
    this.timers = [timer0Config, timer1Config, timer2Config].map((c) => new AVRTimer(this.cpu, c));
    this.clock = new AVRClock(this.cpu, FREQ, clockConfig);
    this.ports = {
      B: new AVRIOPort(this.cpu, portBConfig),
      C: new AVRIOPort(this.cpu, portCConfig),
      D: new AVRIOPort(this.cpu, portDConfig),
    };
    this.adc = new AVRADC(this.cpu, adcConfig);
    this.eeprom = new AVREEPROM(this.cpu, new EEPROMMemoryBackend(1024));
    this.usart = new AVRUSART(this.cpu, usart0Config, FREQ);
    this.serial = Buffer.alloc(0);
    this.usart.onByteTransmit = (b) => {
      this.serial = Buffer.concat([this.serial, Buffer.from([b])]);
      if (this.echo) process.stderr.write(Buffer.from([b]));
    };
    this.rxQueue = [];
    this.twi = new AVRTWI(this.cpu, twiConfig, FREQ);
    this.i2c = new Map();  // 地址 → 设备
    const twi = this.twi;
    const devices = this.i2c;
    let current = null;
    twi.eventHandler = {
      start: () => twi.completeStart(),
      stop: () => { current = null; twi.completeStop(); },
      connectToSlave: (addr, write) => {
        current = write ? devices.get(addr) || null : null;
        twi.completeConnect(devices.has(addr));
      },
      writeByte: (value) => { if (current) current.write(value); twi.completeWrite(true); },
      readByte: () => twi.completeRead(0xff),
    };
  }

  get seconds() {
    return this.cpu.cycles / FREQ;
  }

  // 运行到 untilSeconds，或 check() 返回 true 为止
  run(untilSeconds, check) {
    const end = untilSeconds * FREQ;
    const slice = 1600;  // 每 0.1 ms 检查一次条件、喂一次串口
    while (this.cpu.cycles < end) {
      const stop = Math.min(end, this.cpu.cycles + slice);
      while (this.cpu.cycles < stop) {
        avrInstruction(this.cpu);
        this.cpu.tick();
      }
      if (this.rxQueue.length && !this.usart.rxBusy) this.usart.writeByte(this.rxQueue.shift());
      if (check && check()) return true;
    }
    return false;
  }
}

// ---------- 场景 ----------

function main() {
  const args = process.argv.slice(2);
  const simDir = args.find((a) => !a.startsWith('--'));
  if (!simDir) {
    console.error('用法：node tools/sim/avr-run.mjs <sim 目录> [--hex 路径] [--timeout 毫秒] [--echo]');
    process.exit(2);
  }
  const opt = (name, def) => {
    const i = args.indexOf(name);
    return i >= 0 ? args[i + 1] : def;
  };
  const dir = resolve(simDir);
  const toml = readToml(resolve(dir, 'velxio.toml'));
  const boardKind = toml.board;
  if (!BOARDS[boardKind]) {
    console.log(`跳过：${boardKind} 不是 AVR 开发板，本地仿真只支持 ${Object.keys(BOARDS).join('、')}`);
    return 0;
  }
  const hexPath = resolve(dir, opt('--hex', toml.firmware || ''));
  if (!existsSync(hexPath)) throw new ScenarioError(`找不到固件 ${hexPath}，先运行 pio run -e sim`);
  const diagram = JSON.parse(readFileSync(resolve(dir, toml.diagram || 'diagram.json'), 'utf8'));
  const scenario = parseYaml(readFileSync(resolve(dir, toml.scenario || 'scenario.yaml'), 'utf8'));
  const budgetMs = Number(opt('--timeout', 10000));
  if (!(budgetMs > 0)) throw new ScenarioError(`--timeout 要是正数（毫秒），收到 ${opt('--timeout')}`);
  const budget = budgetMs / 1000;

  const m = new Machine(loadHex(hexPath));
  m.echo = args.includes('--echo');

  // 元件与开发板引脚的对应关系
  const board = diagram.parts.find((p) => p.type === BOARDS[boardKind]);
  if (!board) throw new ScenarioError(`diagram.json 里没有 ${BOARDS[boardKind]}`);
  const links = new Map();  // "part:pin" → 开发板引脚名
  for (const [a, b] of diagram.connections || []) {
    const [pa, ...ra] = a.split(':');
    const [pb, ...rb] = b.split(':');
    if (pa === board.id) links.set(b, ra.join(':'));
    if (pb === board.id) links.set(a, rb.join(':'));
  }
  const parts = new Map(diagram.parts.map((p) => [p.id, p]));
  const lcds = [];
  const controls = new Map();  // 元件 id → (control, value) => void
  for (const p of diagram.parts) {
    const attrs = p.attrs || {};
    if (p.type === 'wokwi-potentiometer') {
      const pin = boardPin(links.get(`${p.id}:SIG`) || '');
      if (!pin || pin.adc === undefined) continue;
      const set = (v) => { m.adc.channelValues[pin.adc] = (Number(v) / 1023) * 5; };
      set(attrs.value || 0);
      controls.set(p.id, (control, v) => {
        if (control !== 'value') throw new ScenarioError(`电位器 ${p.id} 只有 value 控制量`);
        set(v);
      });
    } else if (p.type === 'wokwi-pushbutton') {
      const side = ['1.l', '1.r', '2.l', '2.r'].find((s) => boardPin(links.get(`${p.id}:${s}`) || ''));
      if (!side) continue;
      const pin = boardPin(links.get(`${p.id}:${side}`));
      const other = ['1.l', '1.r', '2.l', '2.r'].map((s) => links.get(`${p.id}:${s}`)).find((n) => n && !boardPin(n));
      const activeHigh = /^(5V|3V3|3\.3V|VCC)/i.test(other || '');
      const port = m.ports[pin.port];
      port.setPin(pin.bit, !activeHigh);  // 松开：上拉为高（接 VCC 的按键为低）
      controls.set(p.id, (control, v) => {
        if (control !== 'pressed') throw new ScenarioError(`按键 ${p.id} 只有 pressed 控制量`);
        const pressed = parseLevel(v) === 1;
        port.setPin(pin.bit, pressed === activeHigh);
      });
    } else if (p.type === 'wokwi-lcd1602-i2c' || (p.type === 'wokwi-lcd1602' && attrs.pins === 'i2c')) {
      const lcd = new Lcd1602();
      m.i2c.set(Number(attrs.i2cAddress || 0x27), lcd);
      lcds.push([p.id, lcd]);
    }
  }

  const show = () => lcds.forEach(([id, lcd]) => lcd.text().forEach((r, i) => console.log(`     ${id}[${i}] |${r}|`)));
  const log = (msg) => console.log(`ok   ${msg} at ${m.seconds.toFixed(3)} s`);
  let cursor = 0;

  const steps = scenario.steps || [];
  try {
    runSteps(steps);
  } catch (e) {
    if (e instanceof ScenarioError) {
      console.log(`     串口输出（最后 800 字节）：\n${m.serial.subarray(-800).toString('utf8')}`);
      show();
    }
    throw e;
  }
  console.log(`PASS ${scenario.name || ''}：${steps.length} 步，仿真时间 ${m.seconds.toFixed(2)} s`);
  show();
  return 0;

  function runSteps(steps) {
  for (const step of steps) {
    const [kind] = Object.keys(step).filter((k) => k !== 'name');
    const v = step[kind];
    if (kind === 'wait-serial') {
      const needle = Buffer.from(String(v), 'utf8');
      const found = () => m.serial.indexOf(needle, cursor) >= 0;
      if (!found() && !m.run(budget, found)) {
        throw new ScenarioError(`仿真时间预算 ${budgetMs} ms 用完，还没看到串口输出 ${JSON.stringify(v)}`);
      }
      cursor = m.serial.indexOf(needle, cursor) + needle.length;
      log(`wait-serial ${JSON.stringify(v)}`);
    } else if (kind === 'write-serial') {
      const bytes = Array.isArray(v) ? v : [...Buffer.from(String(v), 'utf8')];
      m.rxQueue.push(...bytes);
      log(`write-serial ${JSON.stringify(v)}`);
    } else if (kind === 'delay') {
      const until = m.seconds + parseDuration(v);
      m.run(Math.min(until, budget));
      if (until > budget) throw new ScenarioError(`仿真时间预算 ${budgetMs} ms 在 delay ${v} 中途用完`);
      log(`delay ${v}`);
    } else if (kind === 'set-control') {
      const id = v['part-id'];
      const fn = controls.get(id);
      if (!fn) throw new ScenarioError(`本地仿真不支持元件 ${id}（${parts.get(id)?.type || '不存在'}）的控制量`);
      fn(v.control, v.value);
      log(`set-control ${id}.${v.control} = ${v.value}`);
    } else if (kind === 'expect-pin') {
      if (v['part-id'] !== board.id) throw new ScenarioError('本地仿真的 expect-pin 只支持开发板引脚');
      const pin = boardPin(String(v.pin));
      if (!pin) throw new ScenarioError(`开发板没有引脚 ${v.pin}`);
      const want = parseLevel(v.expected !== undefined ? v.expected : v.value);
      const got = m.ports[pin.port].pinState(pin.bit) === PinState.High ? 1 : 0;
      if (got !== want) throw new ScenarioError(`${board.id}:${v.pin} 期望 ${want}，实际 ${got}`);
      log(`expect-pin ${board.id}:${v.pin} expected ${want}`);
    } else if (kind === 'take-screenshot') {
      console.log(`skip take-screenshot ${v['part-id']}（本地仿真不截图）`);
      show();
    } else {
      throw new ScenarioError(`本地仿真不支持步骤 ${kind}`);
    }
  }
  }
}

try {
  process.exitCode = main();
} catch (e) {
  if (e instanceof ScenarioError) {
    console.error(`FAIL ${e.message}`);
    process.exitCode = 1;
  } else {
    throw e;
  }
}
