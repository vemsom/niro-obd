# Hårdvara, inkoppling och säkerhet

Dongeln sitter permanent i bilens OBD2-uttag (Kia e-Niro DE, SHP26G). Den läser
CAN-bussen passivt och får **aldrig** skriva på den. Utöver det ska den inte
kunna dra ur bilens 12 V-batteri när bilen står stilla.

## OBD2-uttaget

| Pinne | Namn | Används här |
|-------|------|-------------|
| 4 | Chassi-jord | GND |
| 5 | Signal-jord | GND (gemensam med pinne 4 i dongeln) |
| 6 | CAN-H | Till SN65HVD230 CANH |
| 14 | CAN-L | Till SN65HVD230 CANL |
| 16 | +12 V (batteri) | Matning, **alltid strömförande** även med tändning av |
| 7, 15 | K-line / L-line | Används inte |

e-Niro har 500 kbit/s ISO 15765-4 CAN på pinnarna 6/14. Pinne 16 är fast
batteriplus — det finns ingen tändningssignal att luta sig mot, så dongeln
måste själv avgöra när bilen sover.

## Kopplingsschema

```
OBD 16 (+12 V) ──[ F1 500 mA ]──[ TVS D1 ]── buck 12→5 V ── 5V på SuperMini
                                  │                              │
OBD 4/5 (GND) ────────────────────┴──────────────────────────────┴── gemensam jord

SuperMini 3V3 ── SN65HVD230 VCC (3,3 V)
SuperMini GND ── SN65HVD230 GND
SuperMini GPIO5 (TX) ── SN65HVD230 D  (kopplas in i milstolpe 3; krävs för flow control)
SN65HVD230 R ── SuperMini GPIO4 (RX)   (GPIO4 kan väcka ur deep sleep)
SN65HVD230 CANH ── OBD 6
SN65HVD230 CANL ── OBD 14
SN65HVD230 Rs ── GND via 10 kΩ (high-speed-läge)
```

Matningsvägen, i ordning från OBD-kontakten:

1. **Säkring F1, ~500 mA trög** på +12 V så nära kontakten som möjligt. Skyddar
   bara kabeln och dongeln, inte bilen — men hindrar att ett fel i dongeln
   bränner kablage eller drar tung ström från ett alltid påslaget uttag.
2. **TVS-diod D1, SMBJ24A** (ensidig, 24 V standoff, klämmer vid ~38,9 V) mellan
   +12 V och jord, före bucken. Tar lastdumpar och induktiva spikar från
   bilsystemet. Vänd rätt: katod mot +12 V.
3. **Buck 12→5 V** (minst 1 A, gärna med låg tomgångsström) matar SuperMinins
   `5V`-pinne. **Mata aldrig 5 V direkt på `3V3`-pinnen** — SuperMinins
   AMS1117-regulator sitter då i baklänges och kortsluter.
4. SuperMinins egen 3,3 V-regulator matar C3:an; `3V3`-pinnen används för att
   mata SN65HVD230 (transceivern är 3,3 V — mata den aldrig med 5 V).
5. **Gemensam jord** mellan OBD 4/5, buck, SuperMini och transceiver. En enda
   jordpunkt nära bucken, stjärnkopplat — inte kedja av jordar.

## ESP32-C3 SuperMini

- USB-C:n går direkt till C3:ans inbyggda USB-JTAG på GPIO18/19; det finns
  ingen USB-seriechip. Logg via USB kräver `hardware_uart: USB_SERIAL_JTAG`
  (redan satt i `niro-obd.yaml`).
- GPIO8/9 är strapping-pinnar (GPIO9 = BOOT-knappen) och GPIO8 driver den
  inbyggda LED:en — undvik dem för CAN.
- **GPIO0–GPIO5 är de enda som kan väcka ur deep sleep.** RX väljs därför till
  GPIO4; TX på GPIO5 i denna design.
- 4 MB flash, ingen PSRAM. `board: esp32-c3-devkitm-1` används eftersom
  SuperMini saknar egen board-definition men har samma flash-layout.

## SN65HVD230

- 3,3 V matning, 3,3 V-logik — passar C3 direkt, ingen nivåkonverterare.
- `Rs` till jord via 10 kΩ ger high-speed-läge (max slew rate).
- `Rs` till 3,3 V ger enligt TI ett lågströms **standby-läge som TI själv kallar
  "listen only"**: drivaren stängs av, mottagaren är kvar aktiv för att
  controllern ska kunna se aktivitet på bussen. Det skiljer sig från TJA1051T/3
  genom att mottagaren går i lågeffektläge — att den då avkodar 500 kbit/s
  felfritt är inte specificerat i databladet.
- **Därför sitter Rs kvar på jord.** Skyddet mot oavsiktlig sändning sitter i
  koden i stället: `components/isotp` vägrar allt annat än 0x22-läsningar och
  ISO-TP flow control, och requesten får vara högst 7 byte (se
  [CANBUS.md](CANBUS.md#vad-som-får-sändas)). Vill du ha även den chipinterna
  drivaren avstängd går det att koppla `Rs` till 3,3 V — mät då först att
  frames/s-mätaren orkar följa trafiken innan det blir permanent.
- **Milestone 1 och 2: koppla inte in D (TX) alls.** Utan TX kan dongeln
  fysiskt inte sända en enda frame, vilket är det starkaste read-only-skyddet
  som finns. Från milstolpe 3 måste D in: ISO-TP kräver flow control-frames.
  Har du byggt för milstolpe 2 kan du alltså låta D vara okopplad — då stiger
  bara TX-felräknaren och SOC blir `unknown`.
- **120 Ω-terminering: montera normalt ingen.** Bilen har redan 120 Ω i båda
  ändar av bussen. Mät mellan pinne 6 och 14 med tändningen av: ~60 Ω betyder
  att bussen är korrekt terminerad, ~120 Ω betyder att ena änden saknas. Sätt
  då en 120 Ω i dongeln — aldrig annars. Waveshare-modulens inbyggda 120 Ω
  måste vara bortkopplad (jumper öppen).

## Strömbudget

| Läge | Ström vid 12 V | Not |
|------|----------------|-----|
| Vaken, WiFi anslutet, ingen CAN | ~40 mA | C3 ~90 mA vid 3,3 V i snitt, buck ~85 % |
| Vaken, CAN-trafik | ~45 mA | transceivern tillkommer ~10 mA |
| WiFi-toppar | ~150 mA momentant | ryms inom 500 mA-säkringen |
| Deep sleep | mål < 1 mA | kravet är buckens tomgångsström, inte C3:an |

C3:an drar ~5 µA i deep sleep, men billiga buckar (MP1584-klass) drar 0,1–1 mA
även utan last och SuperMinins AMS1117 läcker ~1 mA. **Mät sömnen** innan
dongeln lämnas i bilen; välj buck med låg quiescent-ström (t.ex. TPS62840,
eller en 12→5 V-modul specad < 0,1 mA) om mätningen hamnar över 1–2 mA.
1 mA kontinuerligt ≈ 0,7 Ah/månad ≈ 1 % av ett 60 Ah-batteri per månad.

## Deep sleep när bilen sover

1. Räknare i firmware: antal mottagna frames per sekund. Noll frames i
   `IDLE_TIMEOUT` (förslag 5 min) ⇒ bilen sover.
2. Före sömn: sätt transceivern i standby (Rs → 3,3 V via GPIO om den kopplas
   så), stäng av WiFi, `deep_sleep.enter`.
3. Väckning: **ext1 på GPIO4, nivå låg** (CAN-H/L-trafik drar RXD låg) som
   primär väckning, plus `run_duration`/timer som sekundär så att enheten
   vaknar och rapporterar även utan busstrafik. C3 kan bara väckas på GPIO0–5,
   därav RX-valet ovan.
4. Efter väckning: WiFi + en mätning, sedan tillbaka till sömn om bussen är
   tyst igen. Undvik `wifi`-timeout på 60 s som håller radion vid liv i onödan.

## Säkerhet på bussen

- Endast `0x22`-läsningar (UDS ReadDataByIdentifier) och ISO-TP flow control.
- **Förbjudet:** `0x2E` (WriteDataByIdentifier), `0x31` (RoutineControl),
  `0x10` (DiagnosticSessionControl) och allt annat som ändrar tillstånd.
- Koppla inte in TX förrän kod som kan sända finns medvetet granskad.
- Ingen 12 V-logik nära C3:ans pinnar; allt Logiknivå-arbete sker på 3,3 V.

Milstolpe 2 (passiv lyssning, entiteter i HA, bänkverifiering) beskrivs i
[CANBUS.md](CANBUS.md).
