# niro-obd

DIY OBD-läsare för Kia e-Niro DE (SHP26G): ESP32-C3 + SN65HVD230 på en
vinklad OBD2-kabel, som publicerar batteridata till Home Assistant via ESPHome.
**Read-only** — inga skrivningar på CAN-bussen.

Detta är en platshållare. Fullständig README (arkitektur, CAN-tabell,
säkerhetsregler) skrivs separat.

## Status

| # | Milstolpe | Status |
|---|-----------|--------|
| 1 | ESPHome på ESP32-C3, WiFi + OTA, ingen CAN | config validerar; hårdvaruverifiering kvar |
| 2 | Passiv CAN-lyssning 500 kbit/s | planerad |
| 3 | ISO-TP + SOC ur `22 01 01 9` | planerad |
| 4 | Fler sensorer (LV_V, temperaturer, cellspänningar, SOH, mätarställning) | planerad |
| 5 | Publicering i HA med `state_class` för långtidsstatistik | planerad |

## Snabbstart

```sh
cp secrets.yaml.example secrets.yaml   # fyll i WiFi + generera nycklar
esphome config niro-obd.yaml           # validera
esphome run niro-obd.yaml              # första flashningen sker över USB
```

Därefter sker uppdateringar trådlöst med `esphome run` (OTA).

Hårdvara, inkoppling och säkerhet: [docs/HARDWARE.md](docs/HARDWARE.md).

## Licens

MIT, se [LICENSE](LICENSE).
