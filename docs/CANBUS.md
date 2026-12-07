# CAN och ISO-TP (milstolpe 3)

Dongeln pratar med BMS:en över e-Nirons diagnosbuss: **500 kbit/s**, ISO
15765-4 på OBD2 pinne 6/14. Den lyssnar på all trafik som tidigare, men ställer
sedan milstolpe 3 också en enda fråga var 10:e sekund och läser svaret.

```text
request  -> 0x7E4 : 04 22 01 01 09 00 00 00        (UDS 0x22 ReadDataByIdentifier)
svar     <- 0x7EC : 10 3E ...                      (first frame, 62 byte)
         -> 0x7E4 : 30 00 00 00 00 00 00 00        (flow control, BS=0, STmin=0)
svar     <- 0x7EC : 21 ...  22 ...  23 ...  28 ... (consecutive frames SN 1..8)
```

Ur den ihopsatta payloaden (62 byte) är byte 8 SOC skalad /2: `0x69` = 105 ->
**52,5 %**.

## Vad som får sändas

Två saker, och inget annat:

1. UDS-tjänst **0x22** (ReadDataByIdentifier) som en ISO-TP single frame.
2. **Flow control** (`0x30` + block size + STmin), som ISO-TP kräver för att
   ECU:n ska skicka sina consecutive frames.

Skyddet sitter i tre lager:

| Lager | Fil | Vad det gör |
|---|---|---|
| Konfiguration | `components/isotp/sensor.py` | Avvisar varje `request:` som inte börjar på `0x22`, som är längre än 7 byte eller som saknar dataidentifierare. `esphome config` failar. |
| Transport (körning) | `components/isotp/isotp_protocol.cpp` (`Link::start`) | Samma kontroll igen, innan någon frame når bussen. Ingen frame skickas vid avslag. |
| Test | `tests/host/isotp_tests.cpp` | Matar 13 förbjudna tjänster (0x10, 0x11, 0x14, 0x27, 0x28, 0x2E, 0x2F, 0x31, 0x34, 0x36, 0x3D, 0x3E, 0x85) genom grinden och kräver att bussen förblir tyst. |

Dessutom: **requesten kan aldrig bli en multi-frame-sändning**. Komponenten
vägrar allt längre än 7 byte, så den kan inte skicka first frame eller
consecutive frames mot bilen — bara enskilda läsningar och flow control.

`mode: NORMAL` i `niro-obd.yaml` behövs sedan milstolpe 3: en TWAI i
`LISTENONLY` kan inte sända flow control. Read-only-garantin ligger alltså inte
längre i controlläget, utan i koden ovan. Det förutsätter att SN65HVD230:s
D-pinne (GPIO5) är inkopplad; utan den går inga frames ut, TX-felräknaren stiger
och SOC-sensorn blir `unknown`.

## Loggen

Varje exchange loggas på INFO (per frame på DEBUG):

```text
[I][isotp:123]: request  tx=0x7E4 [04 22 01 01 09 00 00 00]
[I][isotp:123]: first frame 0x7EC [10 3E 62 01 01 EF FB E7] total=62 bytes, 6 in this frame
[I][isotp:123]: flow control -> 0x7E4 [BS=0 STmin=0]
[D][isotp:123]: consecutive frame 1 SN=1 [21 ED 69 00 00 00 00 00] 7 bytes (13/62)
[D][isotp:123]: consecutive frame 2 SN=2 [22 00 00 0E 26 0D 0C 0D] 7 bytes (20/62)
...
[D][isotp:123]: consecutive frame 8 SN=8 [28 03 00 00 00 00 0B B8] 7 bytes (62/62)
[I][isotp:123]: response complete: 62 bytes
```

Utdraget är från värdtestet (samma C++-kod, simulerad ECU). På enheten syns
INFO-raderna med `logger: level: INFO`; vill man se varje consecutive frame i
enhetens logg höjs nivån till `DEBUG`.

## Tider och fel

| Parameter | Standard | Betydelse |
|---|---|---|
| `first_frame_timeout` | 150 ms | Väntan på single frame eller first frame efter requesten. |
| `consecutive_frame_timeout` | 150 ms | Väntan på varje consecutive frame efter flow control. |
| `block_size` | 0x00 | 0 = en enda flow control räcker, ECU:n skickar allt. |
| `st_min` | 0x00 | 0 = ECU:n skickar så fort den kan. |
| `padding` | 0x00 | Paddning av de frames vi sänder (0xAA accepteras också vid mottagning). |
| `max_response_length` | 256 byte | Tak; ett first frame som annonserar mer avvisas. |

Felfallen ger `unknown` i Home Assistant, aldrig 0:

- ingen frame alls (bilen sover, tändningen av, D-pinnen inte inkopplad),
- timeout på first frame eller consecutive frame,
- fel sekvensnummer, trasig frame, för lång annonserad längd,
- negativt svar (`7F 22 xx`, NRC loggas),
- svar för en annan dataidentifierare (`62 xx xx` som inte matchar requesten),
- värde utanför `min_value`/`max_value` (då loggas payloadens första 16 byte, så
  ett felaktigt byte-offset syns direkt).

## Entiteter i Home Assistant

| Entitet | Typ | Betydelse |
|---|---|---|
| `Batteri SOC` | sensor, 10 s, `%`, `battery`, `measurement` | BMS:ens laddningsgrad ur `22 01 01 09`. `unknown` när bilen inte svarar. |
| `CAN frames per sekund` | sensor, 1 s | Trafik just nu. Hundratals när bilen är vaken, 0 när den sover. |
| `CAN frames totalt` | sensor, 10 s, diagnostic | Räknare sedan boot. |
| `CAN TX-felräknare` | sensor, 5 s, diagnostic | Ska vara 0. Stiger när en frame inte kan sändas (D-pinne ej inkopplad, ingen ACK på bussen). |
| `CAN RX-felräknare` | sensor, 5 s, diagnostic | Stiger vid dålig signal/terminering, inte vid normal trafik. |
| `CAN bus off` | binary_sensor, 5 s, diagnostic | `problem` om styrenheten gått i bus-off. |
| `CAN senaste frame` | text_sensor, 1 s | Senaste taktade frame, samma format som CAN-loggen. |

## Vad CAN-loggen visar

Varje mottagen standard-frame (11-bit) går genom `on_frame`. Triggern är
`can_id: 0x000` med `can_id_mask: 0x000`: `canbus` jämför
`can_id == (mottaget_id & can_id_mask)`, så masken 0 gör triggern till ett
jokertecken för samtliga ID:n. (Med mask `0x7FF` hade bara ID 0 matchat —
inget annat.) Extended-ID-frame matchas inte, men diagnosbussen på pinne 6/14
använder 11-bitars ID:n.

Loggraden skrivs högst fyra gånger i sekunden (250 ms takt) oavsett busstrafik:

```text
[I][can:123]: 0x1A0 dlc=8 [F1 00 00 00 00 00 00 3C] t=48213 ms
```

`t` är uptime i ms. Räknaren `CAN frames totalt` räknar *alla* frames, inte bara
de som loggas — takten påverkar bara utskriften.

`canbus`-komponentens egen logg är nedstängd till WARN i `logger.logs`, annars
skulle varje frame skrivas på DEBUG (hundratals rader/s om nivån höjs).

## Förväntat resultat

Med tändningen på och bilen vaken:

- `CAN frames per sekund` i spannet ~100–800 (e-Niro har en livlig diagnosbuss).
  Exakt siffra mäts första gången och skrivs in här.
- `Batteri SOC` visar ett värde inom ±2 procentenheter av bilens egen visning.
- `CAN TX-felräknare` = 0, `CAN bus off` = av.

Med bilen avstängd och sovande: 0 frames/s inom någon minut, och SOC blir
`unknown` (requesten får inget svar). Det är den signal som deep sleep-logiken
(milstolpe 6) ska använda.

## Logiktest på värddatorn

Bägge sviterna kräver bara `g++` och `python3` — ingen ESP32, inget ESPHome.

```sh
sh tests/host/run_isotp_tests.sh     # ISO-TP-transporten mot en simulerad ECU
python3 tests/host/lambda_tests.py   # YAML-lambdorna (frame-logg, frames/s)
```

`run_isotp_tests.sh` kompilerar **exakt samma** `isotp_protocol.cpp` som
firmwaren använder (den är fri från ESPHome-beroenden) och kör 121 kontroller:
single frame, den riktiga 62-byte-tracen, sekvensnummer som rullar över F->0
(200 byte), fel sekvensnummer, bägge timeouterna, negativt svar, DID-mismatch,
flow control med BS/STmin, paddning 0xAA, trunkering av sista consecutive
frame, skräptrafik från andra CAN-ID:n och grinden mot skriv-tjänster. Körs även
rent under AddressSanitizer + UBSan.

`tests/host/config-guard.yaml` är ett negativt test: `esphome config
tests/host/config-guard.yaml` **ska** faila med "only UDS service 0x22 ... may
be sent".

`lambda_tests.py` hämtar den faktiska lambda-texten ur `niro-obd.yaml`
(kopierar den alltså inte), kompilerar den mot små stubbade
`id()`/`millis()`/`ESP_LOGI` och kontrollerar frame-format, DLC 0,
taktbegränsningen 4 rader/s, `millis()`-wrap, buffertlängd, att triggerns mask
0x000 matchar alla ID:n samt frames/s-deltat.

## Verifiering på bänken (utan bil)

**Viktigt sedan milstolpe 3:** dongeln sänder nu, och i `NORMAL`-läge kräver
TWAI att någon annan nod ACK:ar. En ensam dongel på en buss utan mottagare får
TX-fel — det är förväntat, inte ett fel i koden.

500 kbit/s, **120 Ω i vardera änden** av den korta busslingan (mät ~60 Ω mellan
CAN-H och CAN-L med allt avstängt), gemensam jord mellan noderna.

**A. Andra ESP32 med `can-sender.example.yaml`.** En C3/S3 med SN65HVD230
(D inkopplad) ack:ar och kan skicka testframes. För att också provköra ISO-TP
krävs en simulator som svarar på `22 01 01 09` med first frame + consecutive
frames — den finns inte i repot än; tills vidare bevisar värdtestet protokollet
och bänken bara att fysiken fungerar.

**B. USB-CAN-adapter (CANable/candleLight) + can-utils.**

```sh
sudo ip link set can0 up type can bitrate 500000
candump can0                        # se dongelns request var 10:e sekund
```

Adaptern ACK:ar, så dongeln får inga TX-fel. Uteblir `22 01 01 09` helt är det
D-pinnen, GPIO5 eller transceivern — inte mjukvaran.

## Ännu inte verifierat

Ingen ESP32-C3 och ingen bil fanns tillgängliga när den här milstolpen byggdes.
Bevisat: `esphome config` validerar, firmware bygger för `esp32-c3`/esp-idf
(flash 47,0 %, RAM 31,8 %), och transporten klarar single frame-,
multi-frame- och felscenarierna på värddatorn.

Kvar, i den här ordningen:

1. Bänk: att en frame faktiskt går ut och ACK:as (`CAN TX-felräknare` = 0,
   requesten syns i `candump`).
2. Bil med tändningen på: att BMS:en svarar på `22 01 01 09` och att SOC hamnar
   inom ±2 procentenheter av bilens egen visning.
3. Om bilen svarar med negativt svar (t.ex. NRC 0x13) på den fyra byte långa
   requesten: byt `request: "22 01 01 09"` mot `request: "22 01 01"` i
   `niro-obd.yaml`. Den tre-byte-varianten är den som finns i den dokumenterade
   tracen; fyra-byte-varianten kommer från WiCAN-profilen. Bägge är
   0x22-läsningar.
4. Att SOC-byte 8 stämmer på just den här bilen. Om värdet hamnar utanför
   `min_value`/`max_value` loggar komponenten payloadens första 16 byte —
   jämför då med tabellen i README och justera `byte:`.
