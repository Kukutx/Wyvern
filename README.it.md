# Wyvern

[![repo-check](https://github.com/Kukutx/Wyvern/actions/workflows/repo-check.yml/badge.svg?branch=master)](https://github.com/Kukutx/Wyvern/actions/workflows/repo-check.yml)
[![templates](https://github.com/Kukutx/Wyvern/actions/workflows/templates.yml/badge.svg?branch=master)](https://github.com/Kukutx/Wyvern/actions/workflows/templates.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

[English](README.md) · [简体中文](README.zh-CN.md) · **Italiano**

Wyvern raccoglie progetti hardware ed embedded: sensori, controllo e integrazione hardware–software su Arduino, ESP32, STM32 e RP2040. Tutti i progetti condividono la stessa struttura, la stessa pipeline di build, lo stesso stile di documentazione e gli stessi controlli. Un nuovo progetto si crea con un solo comando; per ogni pull request e ogni commit su master partono i test unitari e la compilazione del firmware e, sulle schede che Velxio sa simulare, la CI verifica anche il progetto di simulazione e, per i progetti Uno e Nano, esegue gratuitamente l'intero scenario di test simulato.

Il nome viene dalla viverna dell'araldica europea: un drago piccolo e agile, con due sole zampe, adatto a dispositivi embedded di piccole dimensioni.

La documentazione dei singoli progetti è in cinese. Questo README e la [versione cinese](README.zh-CN.md) trattano gli stessi contenuti.

## Progetti

<!-- projects:start -->
| Progetto | Scheda | Descrizione |
| --- | --- | --- |
| [smart-car](projects/smart-car/) | ESP32 + Python | Auto robot a due motori comandata dal browser del telefono o con istruzioni in linguaggio naturale a un'AI che sa interpretare le immagini; opzionali encoder sulle ruote, inseguimento di linea, scansione con servo, fotocamera e comandi vocali offline |
| [env-node](projects/env-node/) | ESP32 + BME280 / DHT22 | Nodo ambientale: temperatura, umidità e pressione, grafici delle ultime 24 ore nel browser, integrazione con Prometheus e Home Assistant, Wi-Fi e MQTT configurabili dal telefono, hotspot di riserva; [si installa dal browser](https://kukutx.github.io/Wyvern/flash/) |
| [plant-waterer](projects/plant-waterer/) | Arduino Uno + sensore di umidità del terreno | Irrigatore automatico: annaffia a piccole dosi quando il terreno è secco, con protezione per serbatoio vuoto, guasto del sensore e limite giornaliero, display LCD e simulazione gratuita su Velxio |
| [ble-beacon](projects/ble-beacon/) | ESP32-C3 + BME280 | Sensore di temperatura e umidità a batteria: si sveglia ogni minuto, trasmette via Bluetooth (BTHome) solo quando i valori cambiano e per il resto del tempo resta in deep sleep; Home Assistant lo rileva da solo, senza Wi-Fi |
| [macropad](projects/macropad/) | Raspberry Pi Pico | Tastierino macro USB: il computer lo vede come una normale tastiera; ogni tasto invia una scorciatoia, un testo o un tasto multimediale, con azioni diverse per pressione breve e prolungata, e simulazione gratuita su Velxio |
| [fan-controller](projects/fan-controller/) | STM32F411CE Black Pill + ventola a 4 pin | Controllo ventola: regola una ventola PC a 4 pin in base a una curva di temperatura (PWM hardware a 25 kHz), ne legge i giri e passa al massimo se la ventola si blocca o il sensore si guasta; la curva si imposta via seriale e resta salvata anche senza alimentazione |
| [lora-link](projects/lora-link/) | ESP32 + SX1276 / SX1262 | Collegamento LoRa punto-punto: porta temperatura e umidità da centinaia di metri fino a qualche chilometro, senza Wi-Fi; pacchetti firmati contro le falsificazioni, numeri di sequenza contro i replay, invii distanziati in automatico entro il duty cycle europeo dell'1% e una riga JSON per pacchetto sul gateway |
| [motion-light](projects/motion-light/) | Arduino Nano + sensore PIR + fotoresistenza | Luce notturna con sensore di movimento: si accende gradualmente quando è buio e passa qualcuno, si spegne dopo un ritardo e non scambia la propria luce per quella del giorno; il [tutorial](docs/tutorial.md) la costruisce da zero, con simulazione gratuita su Velxio |
<!-- projects:end -->

## Per iniziare

1. Installa [VS Code](https://code.visualstudio.com/) con l'estensione PlatformIO IDE, Git e Python 3.10 o successivo. Driver e problemi tipici su Windows sono descritti nella [guida all'installazione](docs/getting-started.md) (in cinese).
2. Clona il repository:

   ```bash
   git clone https://github.com/Kukutx/Wyvern.git
   cd Wyvern
   ```

3. Crea un progetto dal modello (`boards` elenca le schede disponibili):

   ```bash
   python tools/wyvern.py boards
   python tools/wyvern.py new my-sensor --board esp32 --title "Registratore di temperatura"
   ```

   Il progetto generato compila, si carica sulla scheda e ha già test unitari e workflow di CI. Cerca `TODO(new-project)` e sostituisci i segnaposto con i tuoi contenuti, compresa la riga del progetto nelle tabelle dei README in inglese e in italiano.

4. Compila, carica e apri il monitor seriale:

   ```bash
   cd projects/my-sensor/firmware
   pio run -t upload
   pio device monitor        # READY indica che l'avvio è riuscito; scrivi help per l'elenco dei comandi
   ```

5. Prima di fare commit, esegui `python tools/wyvern.py check`.

## Struttura

```
Wyvern/
├── projects/<nome>/        una cartella per ogni progetto hardware
│   ├── README.md           funzioni, componenti, collegamenti, caricamento, uso, problemi noti
│   ├── ROADMAP.md          cosa è fatto e cosa viene dopo
│   ├── firmware/           progetto PlatformIO; la cartella dei sorgenti è anche uno sketch Arduino IDE
│   ├── hardware/bom.csv    distinta dei componenti; la tabella nel README viene generata da qui
│   ├── docs/               collegamenti e altre note
│   └── sim/                facoltativo: simulazione Velxio (circuito + passi di test automatici)
├── libraries/              librerie Arduino condivise tra progetti, incluse con symlink://
├── templates/              modello per nuovi progetti e preset delle schede (boards.json)
├── tools/                  strumenti del repository: wyvern.py (new, check, BOM, sim-pack, sim), sim/ (simulazione locale per Uno e Nano) e altri
├── docs/                   documentazione generale
└── .github/                workflow di CI; i passi di build comuni sono in actions/firmware/
```

## Convenzioni

- **Firmware** compilato con PlatformIO. La cartella dei sorgenti è anche una cartella di sketch che l'Arduino IDE apre direttamente.
- **Un'unica fonte**: pin e parametri stanno in `config.h`. Password Wi-Fi e token vanno in `secrets.h`, escluso da git; nel repository c'è solo `secrets.example.h`. I componenti si elencano solo in `hardware/bom.csv` e la tabella del README viene generata a partire da lì.
- **Logica testabile**: tutto ciò che non tocca l'hardware va in header con test unitari eseguiti sul computer (`pio test -e native`).
- **La sicurezza sta nel firmware**: timeout, limiti e arresti non dipendono dalla rete, da un PC o da un servizio cloud.
- **Prima la simulazione**: senza la scheda a portata di mano, verifica la logica su [Velxio](https://velxio.dev/).
- **CI**: un workflow GitHub Actions per progetto, tutti basati sui passi comuni di [`.github/actions/firmware`](.github/actions/firmware/action.yml). Per ogni pull request e ogni commit su master si eseguono i test, si compila il firmware e lo si carica come artifact.

Le regole complete sono in [CONTRIBUTING.md](CONTRIBUTING.md) (in cinese).

## Documentazione (in cinese)

| Documento | Contenuto |
| --- | --- |
| [Guida all'installazione](docs/getting-started.md) | Strumenti e driver, primo caricamento, debug via seriale, problemi comuni |
| [Tutorial](docs/tutorial.md) | Costruisce da zero la luce notturna con sensore di movimento: requisiti, componenti, generazione del progetto, prima la logica pura e i test, hardware, simulazione, pull request |
| [Schede](docs/boards.md) | Livelli logici, pin utilizzabili, pin critici all'avvio, metodi di caricamento, supporto alla simulazione |
| [Collegamenti e distinta componenti](docs/wiring-and-bom.md) | Come documentare collegamenti e componenti; alimentazione, livelli logici, massa comune |
| [Convenzioni per il firmware](docs/firmware-guide.md) | Struttura, loop non bloccante, interrupt, configurazione e segreti, log, comandi seriali, test |
| [Simulazione con Velxio](docs/velxio.md) | Simulare nel browser, scrivere test di simulazione, eseguirli in CI |
| [Risoluzione dei problemi](docs/troubleshooting.md) | Per sintomo: errori di caricamento, riavvii continui, seriale illeggibile, sensori non rilevati, motori, Wi-Fi, errori di compilazione |

## Preset delle schede

| Preset | Scheda | Livello logico | Wi-Fi | Velxio |
| --- | --- | --- | --- | --- |
| `esp32` | ESP32 DevKit V1 | 3,3 V | ✓ | ✓ |
| `esp32s3` | ESP32-S3-DevKitC-1 | 3,3 V | ✓ | ✓ |
| `esp32c3` | ESP32-C3-DevKitM-1 | 3,3 V | ✓ | ✓ |
| `uno` | Arduino Uno R3 | 5 V | | ✓ |
| `nano` | Arduino Nano | 5 V | | ✓ |
| `blackpill` | STM32F411CE Black Pill | 3,3 V | | solo editor web (a pagamento) |
| `pico` | Raspberry Pi Pico | 3,3 V | | ✓ |

Per aggiungere una scheda basta una nuova voce in [`templates/boards.json`](templates/boards.json): la CI genera un progetto con quel preset e lo compila.

## Licenza

[MIT](LICENSE)
