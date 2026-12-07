# Home Assistant-integration (milstolpe 5)

Dongeln dyker upp i Home Assistant som en ESPHome-enhet och publicerar sensorentiteterna nedan. Det här dokumentet är referensen för entitets-ID:n, långtidsstatistik, bilvyn och 12 V-larmet — det här dokumentet är källan för namnen.

> Entitets-ID:na är **härledda** ur enhetsnamnet (`Niro OBD` → `niro_obd`) och sensorernas `name:` i `niro-obd.yaml`, enligt samma regel som HA använt för de fem ESPHome-enheter som redan finns i huset (t.ex. enhet `Sovrumssensorn` → `sensor.multisensor_sovrummet_iaq`). HA fryser ID:t vid parkopplingen, så den slutgiltiga listan ska läsas ur entitetsregistret första gången enheten ansluts; avviker något är det namnbytet i registret som gäller, inte den här tabellen.

## Entiteter

| Sensor (`name:`) | HA entity_id | Enhet | state_class | Kategori | Uppdatering | Källa |
|---|---|---|---|---|---|---|
| Batteri SOC | `sensor.niro_obd_batteri_soc` | % | measurement | mätvärde | 10s | 22 01 01 09 |
| Batterispänning | `sensor.niro_obd_batterispanning` | V | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteriström | `sensor.niro_obd_batteristrom` | A | measurement | mätvärde | 10s | 22 01 01 09 |
| Batterieffekt | `sensor.niro_obd_batterieffekt` | kW | measurement | mätvärde | 10s | 22 01 01 09 |
| Cellspänning högsta | `sensor.niro_obd_cellspanning_hogsta` | V | measurement | mätvärde | 10s | 22 01 01 09 |
| Cellspänning lägsta | `sensor.niro_obd_cellspanning_lagsta` | V | measurement | mätvärde | 10s | 22 01 01 09 |
| Cellnummer högsta cellspänning | `sensor.niro_obd_cellnummer_hogsta_cellspanning` | – | measurement | mätvärde | 10s | 22 01 01 09 |
| Cellnummer lägsta cellspänning | `sensor.niro_obd_cellnummer_lagsta_cellspanning` | – | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteritemperatur högsta | `sensor.niro_obd_batteritemperatur_hogsta` | °C | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteritemperatur lägsta | `sensor.niro_obd_batteritemperatur_lagsta` | °C | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteritemperatur modul 1 | `sensor.niro_obd_batteritemperatur_modul_1` | °C | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteritemperatur modul 2 | `sensor.niro_obd_batteritemperatur_modul_2` | °C | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteritemperatur modul 3 | `sensor.niro_obd_batteritemperatur_modul_3` | °C | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteritemperatur modul 4 | `sensor.niro_obd_batteritemperatur_modul_4` | °C | measurement | mätvärde | 10s | 22 01 01 09 |
| Batteritemperatur inlopp | `sensor.niro_obd_batteritemperatur_inlopp` | °C | measurement | mätvärde | 10s | 22 01 01 09 |
| 12 V-batterispänning | `sensor.niro_obd_12_v_batterispanning` | V | measurement | mätvärde | 10s | 22 01 01 09 |
| Laddad energi livstid | `sensor.niro_obd_laddad_energi_livstid` | kWh | total_increasing | mätvärde | 10s | 22 01 01 09 |
| Batteri SOH | `sensor.niro_obd_batteri_soh` | % | measurement | mätvärde | 60s | 22 01 05 07 |
| Batteri SOC display | `sensor.niro_obd_batteri_soc_display` | % | measurement | mätvärde | 60s | 22 01 05 07 |
| Sämsta cellens degradering | `sensor.niro_obd_samsta_cellens_degradering` | % | measurement | mätvärde | 60s | 22 01 05 07 |
| Cellnummer mest degraderad | `sensor.niro_obd_cellnummer_mest_degraderad` | – | measurement | mätvärde | 60s | 22 01 05 07 |
| Cellnummer minst degraderad | `sensor.niro_obd_cellnummer_minst_degraderad` | – | measurement | mätvärde | 60s | 22 01 05 07 |
| Odometer | `sensor.niro_obd_odometer` | km | total_increasing | mätvärde | 60s | 22 B0 02 |
| CAN frames per sekund | `sensor.niro_obd_can_frames_per_sekund` | fps | measurement | diagnostic | 1s | – |
| CAN frames totalt | `sensor.niro_obd_can_frames_totalt` | – | – | diagnostic | 10s | – |
| CAN TX-felräknare | `sensor.niro_obd_can_tx_felraknare` | – | – | diagnostic | 5s | – |
| CAN RX-felräknare | `sensor.niro_obd_can_rx_felraknare` | – | – | diagnostic | 5s | – |
| CAN bus off | `binary_sensor.niro_obd_can_bus_off` | – | – | diagnostic | händelsestyrd | – |
| CAN senaste frame | `sensor.niro_obd_can_senaste_frame` | – | – | mätvärde | 1s | – |

## Långtidsstatistik (LTS)

22 sensorer har `state_class: measurement` och 2 har `total_increasing`; HA sparar då automatiskt långtidsstatistik i ett år, oberoende av `purge_keep_days` (30 dagars råhistorik). SOC, LV_V och SOH — de tre som bilvyn visar som mätare — ligger alla i `measurement`-gruppen:

- `sensor.niro_obd_batteri_soc`
- `sensor.niro_obd_12_v_batterispanning`
- `sensor.niro_obd_batteri_soh`

Räknarna (`total_increasing`) får summa-statistik i stället för medelvärde, vilket är det enda rättvisande för en monoton mätare:

- `sensor.niro_obd_laddad_energi_livstid` (kWh)
- `sensor.niro_obd_odometer` (km)

Utan `state_class` med flit: `sensor.niro_obd_can_frames_totalt`, `sensor.niro_obd_can_tx_felraknare`, `sensor.niro_obd_can_rx_felraknare`, `binary_sensor.niro_obd_can_bus_off`, `sensor.niro_obd_can_senaste_frame` — diagnostikvärden (frames, feltellare, bus off, senaste frame) där en statistikserie bara skulle skräpa. De syns i HA men sparas bara i råhistoriken.

Uteblivet svar från bilen ger `unknown`, aldrig `0`: dongeln publicerar inget värde när BMS:en inte svarar, så ett `0` i LTS betyder alltid en verklig nolla.

## Bilvyn

- Dashboard: **Bilen**, `url_path: dashboard-bilen` (egen dashboard i sidomenyn).
- Vy: `bil` → sökväg **`/dashboard-bilen/bil`**.
- Sektionen läggs sist i vyn av `ha/apply_bilvy.py` (idempotent, med markören "Batteriet direkt från BMS:en"; `ha/bilvy_section.json` är innehållet). Skriptet vägrar lägga sektionen om någon av de 25 entiteterna saknas i HA, eftersom dashboarden annars fylls av "Entity not available".

- tre mätare (gauge): SOC, 12 V-batteriet och SOH
- graf 6 h: packspänning, ström och effekt
- graf 24 h: batteritemperatur högsta/lägsta/inlopp
- tabell: cellspänning högsta/lägsta med cellnummer, SOC display, SOH, degradering
- räknare: odometer och laddad energi livstid
- diagnostik: frames/s, frames totalt, TX/RX-felräknare, bus off, senaste frame

**Två odometrar.** `sensor.e_niro_odometer` (Kias moln, via `kia_uvo`) driver dag-/månads-/årsmätarna i vyn och är den som gäller för körsträckestatistiken. `sensor.niro_obd_odometer` är dongelns egen avläsning och ska stämma med molnets värde inom några km. Byt inte källa i mätarna förrän de två är jämförda sida vid sida — annars får körsträckestatistiken ett hack utan förklaring.

## 12 V-larmet

- Automation: `automation.bilen_12_v_batteriet_lagt_medan_bilen_sover` (id `niro_obd_lv_batteri_lagt`)
- Trigger: `sensor.niro_obd_12_v_batterispanning` under **12,0 V** i **5 minuter**.
- Villkor: bilen är inte igång (`binary_sensor.e_niro_engine` ≠ `on`) och laddar inte (`switch.e_niro_ev_charging` ≠ `on`). Ett `unavailable` från Kias moln räknas som "sover" — larmet ska hellre komma än tystna för att molnet sover.
- Åtgärd: Telegram-notis till mobilappen (`notify.mobile_app_fredriks_lur`).
- Varför 5 minuter: dongeln pollar var 10:e sekund, så en enstaka dipp under 12,0 V (t.ex. när bilen väcker bussen) ska inte väcka någon; fem minuter i rad betyder att blybatteriet faktiskt laddas ur.

Testat: schemat validerat med WS `validate_config`, villkoret mätt skarpt med `test_condition` (sant med bilen avstängd, falskt med motorn på), och triggern provad genom att injicera 12,6 V → 11,4 V på entiteten och läsa körningen i traceen (se kortets slutrapport).

## Vad som inte är verifierat

- Enheten har aldrig varit ansluten till HA: ingen ESPHome-post finns för `niro-obd` och ingen av de 29 entiteterna finns i registret. Allt ovan är byggt och provat mot rätt entity_id, men de riktiga värdena (och därmed LTS-raderna) kommer först när LilyGO-kortet är flashad och bilen svarar.

- LTS-takten (10 s / 60 s) är enhetens `update_interval`; HA:s statistikmotor sammanställer per timme oavsett.

- `entity_category: diagnostic` gäller frames/s, frames totalt, TX/RX-felräknare och bus off — det är dongelns hälsa, inte bilens mätvärden.

- Så länge entiteten inte finns loggar HA en varning vid varje omladdning av automationer: `Error initializing 'Bilen: 12 V-batteriet lågt medan bilen sover' trigger: In 'numeric_state' condition: unknown entity sensor.niro_obd_12_v_batterispanning` (nivå WARNING i systemloggen). Den försvinner när dongeln ansluts. Provkörningen visar att triggern ändå fäster och löser ut när entiteten dyker upp: 12,6 V → 11,4 V gav `last_step: action/0` efter exakt 300 sekunder, med villkoret `true` och notisen renderad till "…11,4 V…".
