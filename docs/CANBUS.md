# CAN och ISO-TP (milstolpe 4)

Dongeln pratar med e-Niro:s styrenheter över diagnosbussen: **500 kbit/s**,
ISO 15765-4 på OBD2 pinne 6/14. Den lyssnar på all trafik som tidigare, och
ställer sedan milstolpe 3 dessutom frågor med ISO-TP och läser svaren: en gång
var 10:e sekund efter batteristatus, en gång i minuten efter batterihälsa och
mätarställning.

```text
request  -> 0x7E4 : 04 22 01 01 09 00 00 00        (UDS 0x22 ReadDataByIdentifier)
svar     <- 0x7EC : 10 3E ...                      (first frame, 62 byte)
         -> 0x7E4 : 30 00 00 00 00 00 00 00        (flow control, BS=0, STmin=0)
svar     <- 0x7EC : 21 ...  22 ...  23 ...  28 ... (consecutive frames SN 1..8)
```

Ur den ihopsatta payloaden (62 byte) är byte 8 SOC skalad /2: `0x69` = 105 ->
**52,5 %**.

## Signalerna i payloaden

Byte-index här är **1-baserade i den ihopsatta UDS-payloaden**: byte 1 = `0x62`,
byte 2-3 = dataidentifieraren, byte 4 = första databyten. Det är samma index som
`byte:` i `niro-obd.yaml`.

Tabellen har tre kolumner med index, eftersom källorna räknar olika:

- **payload** - det firmwaret använder (1-baserat, hela svaret),
- **Torque** - variabelbokstaven i JejuSouls CSV (a = payload-byte 4, dvs
  `bokstavsindex + 3` = payload-byte; aa = 27, ab = 28, ...),
- **WiCAN** - B-numret i `vehicle_profiles/kia/niro-ev.json`.

### `22 01 01 09` - batteristatus (0x7E4 -> 0x7EC), 62 byte

| Signal | payload | Torque | WiCAN | Formel | Enhet |
|---|---|---|---|---|---|
| SOC | 8 | `e` | B10 | `raw/2` | % |
| Ström | 14-15 | `K`,`L` | B17:B18 | `signed16/10` | A |
| Packspänning | 16-17 | `m`,`n` | B19:B20 | `u16/10` | V |
| Effekt | 14-17 | `m,n,K,L` | B19:B20 x B17:B18 | V x A / 1000 | kW |
| Temp högsta | 18 | `O` | B21 | `s8` | °C |
| Temp lägsta | 19 | `P` | B22 | `s8` | °C |
| Temp modul 1-4 | 20, 21, 22, 23 | `Q`,`R`,`S`,`T` | B23, B25, B26, B27 | `s8` | °C |
| Temp inlopp | 26 | `W` | B30 (`HV_T_I`) | `s8` | °C |
| Cellspänning max | 27 | `x` | B31 | `u8/50` | V |
| Cellnummer max | 28 | `y` | B33 | `u8` | - |
| Cellspänning min | 29 | `z` | B34 | `u8/50` | V |
| Cellnummer min | 30 | `aa` | B35 | `u8` | - |
| 12 V-batteri | 33 | `ad` | B38 | `u8/10` | V |
| Laddad energi | 42-45 | `am`..`ap` | B49:B52 | `u32/10` | kWh |

`WiCAN`-kolumnen är med för att README:s tabell använder de numren. Den är
**inte** payload-index: skillnaden mellan WiCAN-numret och payload-bytet är -2
för SOC, -3 för spänning/ström/temperaturer, -4 för cellspänning max och -5 för
cellnummer och 12 V-batteriet. WiCAN:s profil är alltså inte konsekvent, och
därför är det Torque-CSV:n som är källan för varje offset ovan.

Alla värden i tabellen är kontrollerade mot en riktig 62-byte-trace
(`tests/host/isotp_tests.cpp`): 362,2 V packspänning, 0,0 A, 3,76 V som högsta
och lägsta cell (cell 24 respektive 86), 12,4 V på 12 V-batteriet, 12-13 °C i
packen, 52,5 % SOC och 7211,1 kWh laddad energi. Spänningen hänger ihop med
cellerna: 362,2 / 98 = 3,70 V i snitt, med 3,76 V som högsta cell.

**Tecken på strömmen:** positivt = urladdning (bilen drar), negativt = laddning
(energi in i batteriet), enligt Kias konvention. Fältet läses som signerat
16-bitars, så `0x0000` är 0,0 A och `0xFF9C` är -10,0 A. WiCAN:s formel
`(65536-[B17:B18])/10` ger samma tal för negativa värden men 6553,6 A för noll,
vilket är varför den inte används här.

### `22 01 05 07` - batterihälsa (0x7E4 -> 0x7EC)

| Signal | payload | Torque | WiCAN | Formel | Enhet |
|---|---|---|---|---|---|
| SOH | 29-30 | `z`,`aa` | B34:B35 | `u16/10` | % |
| SOC display | 35 | `af` | B41 | `u8/2` | % |
| Sämsta cellens degradering | 32-33 | `ac`,`ad` | B37:B38 | `u16/10` | % |
| Cellnummer mest degraderad | 31 | `ab` | B36 | `u8` | - |
| Cellnummer minst degraderad | 34 | `ae` | B39 | `u8` | - |

Här finns **ingen riktig trace än**, så offsetarna vilar enbart på Torque-CSV:n
(där `bokstavsindex + 3` = payload-byte, samma omräkning som för
batteristatusen, som är verifierad). Två avvikelser från kortet/WiCAN är värda
att veta:

- **SOC display** står som `af` i CSV:n = payload-byte 35. WiCAN:s B41 ger med
  sin egen -5-förskjutning payload-byte 36. Rimlighetskollen vid första riktiga
  läsningen: SOC display ska ligga nära SOC BMS (några procentenheter), annars
  är det en byte fel och `byte: 35` ska bli `36`.
- **`HV_C_D_MIN`** (WiCAN) kallas "Minimum Deterioration" i CSV:n och är i
  procent (0-100), inte i volt. Sensorn publiceras därför som
  `Sämsta cellens degradering` i %. Visar det sig vara en cellspänning på bilen
  (3,6-4,2) byts enheten och skalningen i YAML:n, inget annat.

### `22 B0 02` - mätarställning (0x7C6 -> 0x7CE)

| Signal | payload | WiCAN | Formel | Enhet |
|---|---|---|---|---|
| Odometer | 5-6 | B5:B6 | `u16` | km |

- Svarsadressen är **request-ID + 8** enligt ISO 15765-4, alltså `0x7CE`.
  `0x7EE` som nämns i kortet är svaret till en request på `0x7E6`, inte `0x7C6`.
- Offseten är **inte verifierad**: WiCAN-profilen ger tre olika bud för samma
  bil ([B5:B6], [B12:B14] i `hyundai/kona.json` och [B13:B14] i
  `hyundai/hyundai_ioniq_electric_38kwh_2021.json`). Blir värdet fel mot
  mätarställningen är det `byte:` som ska justeras; payloadens första 16 byte
  loggas när värdet faller utanför min/max.
- Två byte räcker till 65 535 km. Har bilen gått längre syns det som ett orimligt
  värde och fältet måste läsas som fyra byte (`bytes: 4`).

## Polling och cachen

| Grupp | Intervall | Vad som händer |
|---|---|---|
| `22 01 01 09` | 10 s | 17 sensorer, **en** läsning per varv |
| `22 01 05 07` | 60 s | 5 sensorer, en läsning per minut |
| `22 B0 02` | 60 s | 1 sensor, en läsning per minut |

Sensorerna i en grupp delar på en och samma läsning: när den första frågar
BMS:en sparar komponenten svaret, och de övriga läser samma svar ur cachen
(`components/isotp/isotp_component.cpp`). Cachen gäller lika länge som sensorernas
eget `update_interval`, så en grupp på 17 fält kostar en exchange var 10:e sekund
i stället för 17 - vilket hade blockerat huvudloopen i flera sekunder per varv.
Även **uteblivna svar cachas**, annars hade 17 sensorer väntat ut timeouten var
för sig. Varje intervall går att ändra per sensor i `niro-obd.yaml`.

En exchange tar typiskt 10-30 ms (request, first frame, flow control, 8
consecutive frames). Timeouten är 500 ms per försök; under den tiden står
huvudloopen still, så en sovande bil kostar 0,5 s per grupp och varv - det syns
som fördröjning i övriga entiteter men ger inga fel.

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
  ett felaktigt byte-offset syns direkt),
- ett fält som inte får plats i svaret (kortare svar än väntat, t.ex. om bilen
  svarar på `22 B0 02` med fyra byte).

Fel som cachas: när en grupps läsning misslyckas blir *alla* sensorer i gruppen
`unknown` under resten av intervallet, i stället för att var och en försöker
igen och blockerar huvudloopen med varsin timeout. Bara sensorn som faktiskt
väntade ut timeouten loggar på WARN; resten av gruppen loggar samma sak på
DEBUG. En sovande bil ger därför två varningsrader per grupp och varv (en från
transporten, en från sensorn), inte sjutton.

## Entiteter i Home Assistant

Alla rader med `measurement` har `state_class: measurement`, så Home Assistant
sparar långtidsstatistik; räknarna (laddad energi, odometer) har
`total_increasing` i stället, annars blir statistiken ett medelvärde av en
summa. Alla sensorer blir `unavailable` när bilen inte svarar.

| Entitet | Enhet | `device_class` | Intervall | Källa |
|---|---|---|---|---|
| `Batteri SOC` | % | `battery` | 10 s | batteristatus byte 8 |
| `Batterispänning` | V | `voltage` | 10 s | byte 16-17 |
| `Batteriström` | A | `current` | 10 s | byte 14-15 (signerad) |
| `Batterieffekt` | kW | `power` | 10 s | spänning x ström ur samma svar |
| `Cellspänning högsta` / `lägsta` | V | `voltage` | 10 s | byte 27 / 29 |
| `Cellnummer högsta cellspänning` / `lägsta ...` | - | - | 10 s | byte 28 / 30 |
| `Batteritemperatur högsta` / `lägsta` | °C | `temperature` | 10 s | byte 18 / 19 |
| `Batteritemperatur modul 1`-`4` | °C | `temperature` | 10 s | byte 20-23 |
| `Batteritemperatur inlopp` | °C | `temperature` | 10 s | byte 26 |
| `12 V-batterispänning` | V | `voltage` | 10 s | byte 33 |
| `Laddad energi livstid` | kWh | `energy` | 10 s | byte 42-45, `total_increasing` |
| `Batteri SOH` | % | `battery` | 60 s | batterihälsa byte 29-30 |
| `Batteri SOC display` | % | `battery` | 60 s | batterihälsa byte 35 |
| `Sämsta cellens degradering` | % | - | 60 s | batterihälsa byte 32-33 |
| `Cellnummer mest` / `minst degraderad` | - | - | 60 s | batterihälsa byte 31 / 34 |
| `Odometer` | km | `distance` | 60 s | mätarställning byte 5-6, `total_increasing` |
| `CAN frames per sekund` | fps | - | 1 s | trafik just nu |
| `CAN frames totalt` | - | - | 10 s | räknare sedan boot (diagnostic) |
| `CAN TX-felräknare` | - | - | 5 s | ska vara 0 (diagnostic) |
| `CAN RX-felräknare` | - | - | 5 s | stiger vid dålig signal (diagnostic) |
| `CAN bus off` | - | `problem` | 5 s | binary_sensor (diagnostic) |
| `CAN senaste frame` | - | - | 1 s | text_sensor |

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

Alla sviterna kräver bara `g++` och `python3` — ingen ESP32, inget ESPHome.

```sh
sh tests/host/run_isotp_tests.sh     # ISO-TP-transporten mot en simulerad ECU
sh tests/host/run_extract_tests.sh   # byte-utdragen mot den riktiga tracen
sh tests/host/run_cache_tests.sh     # cachen: en läsning per grupp och varv
python3 tests/host/spec_tests.py     # YAML:ens offsetar och metadata
python3 tests/host/lambda_tests.py   # YAML-lambdorna (frame-logg, frames/s)
```

`run_isotp_tests.sh` kompilerar **exakt samma** `isotp_protocol.cpp` som
firmwaren använder (den är fri från ESPHome-beroenden) och kör 121 kontroller:
single frame, den riktiga 62-byte-tracen, sekvensnummer som rullar över F->0
(200 byte), fel sekvensnummer, bägge timeouterna, negativt svar, DID-mismatch,
flow control med BS/STmin, paddning 0xAA, trunkering av sista consecutive
frame, skräptrafik från andra CAN-ID:n och grinden mot skriv-tjänster. Körs även
rent under AddressSanitizer + UBSan.

`run_extract_tests.sh` gör samma sak för `isotp_extract.cpp`: 45 kontroller på
den riktiga 62-byte-tracen (varje fält för sig, effekt som produkt av två fält,
signerade temperaturer och ström, `Extract::TOO_SHORT`/`OUT_OF_RANGE`, 4-byte
räknare), även under ASan+UBSan.

`spec_tests.py` läser `niro-obd.yaml` och kräver två saker av varje
`platform: isotp`: att metadata finns (svenskt namn, enhet, `device_class`,
`state_class`, `accuracy_decimals`, rätt pollingintervall) och att `byte:`/
`bytes:`/`scale:`/`signed:` avkodar tracen till de värden som står i tabellen
ovan. Avkodningen i Python är en egen implementation, så ett fel i antingen
C++:n eller YAML:n syns. För `22 01 05 07` och `22 B0 02`, som saknar trace,
jämförs offseten med sin plats i Torque-CSV:n respektive kortet.

`run_cache_tests.sh` bevisar påståendet om en läsning per varv: det simulerar
hela poll-varv med samma intervall som YAML:n och sensorer utspridda över halva
intervallet (som ESPHome:s scheduler sprider dem). 17 sensorer på 10 s ger 12
exchanger på 120 s i stället för 204; tester täcker också att en grupp inte
lånar en annan grupps svar, att en post åldras ut, att misslyckade läsningar
cachas, `millis()`-wrappen och att en femte request tränger ut den äldsta.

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
Bevisat: `esphome config` validerar, firmware bygger för `esp32-c3`/esp-idf,
transporten klarar single frame-, multi-frame- och felscenarierna på
värddatorn, och alla offsetar i `22 01 01 09` avkodar en riktig trace till
fysikaliskt rimliga värden (362,2 V, 3,76 V-celler, 12,4 V, 52,5 %).

Kvar, i den här ordningen:

1. Bänk: att en frame faktiskt går ut och ACK:as (`CAN TX-felräknare` = 0,
   requesten syns i `candump`).
2. Bil med tändningen på: att BMS:en svarar på `22 01 01 09` och att SOC hamnar
   inom ±2 procentenheter av bilens egen visning. Jämför samtidigt
   `Batterispänning` och `Batteriström` med bilens egen visning: tecknet på
   strömmen (laddning negativ) och storleksordningen är de två sakerna som
   återstår att bekräfta. Gör bilen 40 kW vid 350 V ska `Batterieffekt` visa
   ungefär -40 (laddning) eller +40 (urladdning).
3. Om bilen svarar med negativt svar (t.ex. NRC 0x13) på den fyra byte långa
   requesten: byt `request: "22 01 01 09"` mot `request: "22 01 01"` i
   `niro-obd.yaml`. Den tre-byte-varianten är den som finns i den dokumenterade
   tracen; fyra-byte-varianten kommer från WiCAN-profilen. Bägge är
   0x22-läsningar. Samma sak gäller `22 01 05 07`, som också finns som
   `22 01 05` i Torque-CSV:n.
4. Att SOC-byte 8 och de övriga offsetarna stämmer på just den här bilen. Om ett
   värde hamnar utanför `min_value`/`max_value` loggar komponenten payloadens
   första 16 byte — jämför då med tabellen ovan och justera `byte:`.
5. `22 01 05 07`: att SOH ligger nära 100 % på en frisk bil, att `Batteri SOC
   display` ligger nära `Batteri SOC` (annars är SOC display en byte fel, se
   ovan), och om `Sämsta cellens degradering` visar 3,6-4,2 i stället för
   0-100 är fältet en spänning och enheten ska bytas.
6. `22 B0 02`: att något svarar på `0x7C6` alls, från vilket ID (`0x7CE` är det
   förväntade), och att `Odometer` stämmer med bilens mätarställning. Kommer
   inget svar alls kan det kräva en "tester present" eller att tändningen är på;
   dongeln sänder aldrig något annat än 0x22 och flow control, så någon sådan
   keep-alive finns inte.

