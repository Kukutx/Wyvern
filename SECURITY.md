# 安全策略 · Security Policy · Politica di sicurezza

[中文](#中文) · [English](#english) · [Italiano](#italiano)

## 中文

### 报告漏洞

请不要在公开 Issue 里描述漏洞细节。通过仓库的 [Security → Report a vulnerability](https://github.com/Kukutx/Wyvern/security/advisories/new) 私下提交；如果该入口不可用，开一个只写“需要私下报告安全问题”的 Issue，我们会联系你。

报告里请尽量写清：受影响的项目和文件、复现步骤、影响（例如“同一局域网的设备可以不带口令控制小车”），以及你建议的修复方式。

这是个人维护的开源项目，会尽快确认并修复，但不承诺固定的响应时间。修复发布后会在提交说明里致谢（如果你愿意）。

### 范围

- 固件的局域网接口（HTTP、WebSocket、OTA 无线升级）和热点配置
- 电脑端程序（如 AI 网关）的网页和接口
- GitHub Actions 工作流与依赖

小车类项目的安全设计（鉴权、失联停车、看门狗、AI 指令限制）见各项目的 `docs/security.md`，例如 [smart-car](projects/smart-car/docs/security.md)。

### 支持的版本

只维护 `master` 分支的最新代码，请先确认问题在最新版本上仍然存在。

## English

### Reporting a vulnerability

Please do not post vulnerability details in a public issue. Use [Security → Report a vulnerability](https://github.com/Kukutx/Wyvern/security/advisories/new) in this repository to report it privately. If that option is unavailable, open an issue that only says you need to report a security problem privately, and we will get in touch.

Please include the affected project and files, steps to reproduce, the impact (for example, "a device on the same LAN can drive the car without a token"), and a suggested fix if you have one.

This is a personally maintained open-source project. Reports are acknowledged and fixed as quickly as possible, but there is no guaranteed response time. With your permission, you will be credited in the commit that ships the fix.

### Scope

- Firmware LAN interfaces (HTTP, WebSocket, OTA updates) and access point configuration
- Web pages and APIs of the desktop programs (such as the AI gateway)
- GitHub Actions workflows and dependencies

The security design of the robot projects (authentication, stop on link loss, watchdogs, limits on AI commands) is described in each project's `docs/security.md`, for example [smart-car](projects/smart-car/docs/security.md).

### Supported versions

Only the latest code on `master` is maintained. Please check that the issue still occurs there.

## Italiano

### Segnalare una vulnerabilità

Non pubblicare i dettagli di una vulnerabilità in una issue pubblica. Usa [Security → Report a vulnerability](https://github.com/Kukutx/Wyvern/security/advisories/new) in questo repository per segnalarla in privato. Se l'opzione non è disponibile, apri una issue scrivendo soltanto che devi segnalare un problema di sicurezza in privato: ti contatteremo noi.

Indica il progetto e i file coinvolti, i passaggi per riprodurre il problema, l'impatto (ad esempio "un dispositivo sulla stessa rete locale può guidare la macchinina senza token") e, se ne hai una, la correzione che proponi.

Il progetto è open source e mantenuto da una sola persona. Le segnalazioni vengono prese in carico e corrette il prima possibile, ma senza tempi di risposta garantiti. Se sei d'accordo, verrai citato nel commit che contiene la correzione.

### Ambito

- Interfacce di rete locale del firmware (HTTP, WebSocket, aggiornamenti OTA) e configurazione dell'access point
- Pagine web e API dei programmi per computer (come il gateway AI)
- Workflow di GitHub Actions e dipendenze

La progettazione della sicurezza dei progetti robotici (autenticazione, arresto in caso di perdita del collegamento, watchdog, limiti sui comandi dell'AI) è descritta nel file `docs/security.md` di ciascun progetto, ad esempio [smart-car](projects/smart-car/docs/security.md).

### Versioni supportate

Viene mantenuto solo il codice più recente sul ramo `master`. Verifica che il problema si presenti ancora lì.
