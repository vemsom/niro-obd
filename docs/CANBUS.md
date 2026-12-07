# Passiv CAN-lyssning (milstolpe 2)

Dongeln lyssnar på e-Nirons diagnosbuss: **500 kbit/s**, ISO 15765-4 på OBD2
pinne 6/14. Den tar emot frames, loggar dem taktat och publicerar ett par
hälsomätare till Home Assistant. Ingenting sänds.

## Varför det inte kan sändas

Tre oberoende barriärer, i ordning utifrån och in:

1. **D-pinnen på SN65HVD230 är inte inkopplad.** Transceiverns sändaringång
   hänger i luft (intern pull-up mot 3,3 V i kretsen), så C3:an kan inte ens
   påverka bussen elektriskt. Kopplas in först i milstolpe 3.
2. **TWAI körs i `LISTENONLY`.** `mode: LISTENONLY` i `niro-obd.yaml` ger
   `TWAI_MODE_LISTEN_ONLY` i esp-idf: inga ACK-bitar, ingen felram, ingen
   arbitration. Dessutom kortsluter `esp32_can::send_message()`
   (`esphome/components/esp32_can/esp32_can.cpp`) all sändning i det läget:

   ```cpp
   // In listen-only mode, we cannot transmit
   if (this->mode_ == CAN_MODE_LISTEN_ONLY) {
     ESP_LOGW(TAG, "Cannot send messages in LISTEN_ONLY mode");
     return canbus::ERROR_FAIL;
   }
   ```

3. **Ingen `canbus.send` finns i konfigurationen.** Sök i `niro-obd.yaml`:
   noll träffar. Skulle någon lägga in en sådan ändå stoppas den av punkt 2.

`Rs` sitter kvar på jord via 10 kΩ (high-speed-läge). Skälet är att
SN65HVD230:s standby-läge (`Rs` hög) enligt TI är avsett för aktivitetsdetektering
i låg effekt — att det klarar 500 kbit/s felfri avkodning är inte specificerat.
Punkt 1 och 2 ovan ger samma skydd utan att offra mottagningen. Se
[HARDWARE.md](HARDWARE.md#sn65hvd230).

## Vad som loggas

Varje mottagen standard-frame (11-bit) går genom `on_frame`. Triggern är
`can_id: 0x000` med `can_id_mask: 0x000`: `canbus` jämför
`can_id == (mottaget_id & can_id_mask)`, så masken 0 gör triggern till ett
jokertecken för samtliga ID:n. (Med mask `0x7FF` hade bara ID 0 matchat —
inget annat.) Extended-ID-frame matchas inte, men diagnosbussen på pinne 6/14
använder 11-bitars ID:n.

Loggraden skrivs högst fyra gånger i sekunden (250 ms takt) oavsett busstrafik:

```
[I][can:123]: 0x1A0 dlc=8 [F1 00 00 00 00 00 00 3C] t=48213 ms
```

`t` är uptime i ms. Räknaren `CAN frames totalt` räknar *alla* frames, inte bara
de som loggas — takten påverkar bara utskriften.

`canbus`-komponentens egen logg är nedstängd till WARN i `logger.logs`, annars
skulle varje frame skrivas på DEBUG (hundratals rader/s om nivån höjs).

## Entiteter i Home Assistant

| Entitet | Typ | Betydelse |
|---|---|---|
| `CAN frames per sekund` | sensor, 1 s | Trafik just nu. Hundratals när bilen är vaken, 0 när den sover. |
| `CAN frames totalt` | sensor, 10 s, diagnostic | Räknare sedan boot. |
| `CAN TX-felräknare` | sensor, 5 s, diagnostic | **Ska vara 0.** Stiger den har något sänts eller ack:ats. |
| `CAN RX-felräknare` | sensor, 5 s, diagnostic | Stiger vid dålig signal/terminering, inte vid normal trafik. |
| `CAN bus off` | binary_sensor, 5 s, diagnostic | `problem` om styrenheten gått i bus-off. |
| `CAN senaste frame` | text_sensor, 1 s | Senaste taktade frame, samma format som loggen. |

## Förväntat resultat

Med tändningen på och bilen vaken:

- `CAN frames per sekund` i spannet ~100–800 (e-Niro har en livlig diagnosbuss).
  Exakt siffra mäts första gången och skrivs in här.
- `CAN TX-felräknare` = 0, `CAN bus off` = av.
- Loggen visar frames med ID:n som återkommer med jämna intervall.

Med bilen avstängd och sovande: 0 frames/s inom någon minut. Det är den signal
som deep sleep-logiken (milstolpe 6) ska använda.

## Logiktest på värddatorn

Lambdakoden går att köra utan hårdvara:

```sh
python3 tests/host/lambda_tests.py
```

Skriptet hämtar den faktiska lambda-texten ur `niro-obd.yaml` (kopierar den
alltså inte), kompilerar den mot små stubbade `id()`/`millis()`/`ESP_LOGI` och
kontrollerar frame-format, DLC 0, taktbegränsningen 4 rader/s, `millis()`-wrap,
buffertlängd, att triggerns mask 0x000 matchar alla ID:n samt frames/s-deltat.
Det bevisar logiken — inte att bussen nås.

## Verifiering på bänken (utan bil)

Två sätt, båda kräver 500 kbit/s och **120 Ω i vardera änden** av den korta
busslingan (mät ~60 Ω mellan CAN-H och CAN-L med allt avstängt) samt gemensam
jord mellan noderna.

**A. Andra ESP32 med `bench/can-sender.example.yaml`.** En C3/S3 med
SN65HVD230 sänder testframes var 50 ms. Kopiera filen till
`can-sender.yaml`, fyll i WiFi/`!secret`, flasha den på bänk-ESP32:an och
kör lyssnaren parallellt (`esphome logs niro-obd.yaml`). Förväntat: 20
frames/s hos lyssnaren, ingen felräkning på någon av noderna.

**B. USB-CAN-adapter (CANable/candleLight) + can-utils.**

```sh
sudo ip link set can0 up type can bitrate 500000
cansend can0 123#DEADBEEF          # engångsframe
cangen can0 -g 50 -I 1A0 -L 8      # 20 frames/s med varierande data
```

Lyssnaren ska visa `0x123 dlc=8 [...]` respektive `0x1A0`, och `CAN frames per
sekund` ska följa sändningen. För att kontrollera att dongeln *inte* ack:ar:
sätt adaptern i `listen-only on` och skicka — då ska adaptern rapportera
ACK-fel medan dongeln räknar frames normalt. I `LISTENONLY` läge ack:ar
dongeln aldrig.

## Ännu inte verifierat

Ingen ESP32-C3 och ingen bil fanns tillgängliga när den här milstolpen byggdes.
Det som är bevisat är att konfigurationen validerar och att firmware bygger för
`esp32-c3`/esp-idf. Kvar att göra, i den här ordningen:

1. Bänktest enligt A eller B ovan — bevisar mottagning och att TX är dött.
2. Provkörning i bilen med tändningen på — bevisar att diagnosbussen faktiskt
   näs via OBD2 pinne 6/14 (vissa e-Niro-utföranden har bussen på andra pinnar).
3. Kontroll av att `CAN TX-felräknare` står kvar på 0 under en hel körning.
