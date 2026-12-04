# DFV kijelző — Waveshare ESP32-S3-Zero + ILI9488 + LVGL 9, közvetlen VESC Express + JBD BMS

Háromoldalas LVGL kijelző (Fő / Menet statisztika / Akku). A kijelző közvetlenül csatlakozik:

- a **VESC Express**-hez **Bluetooth LE-n** (Nordic UART, VESC protokoll). Mindkét VESC-et CAN-továbbítással olvassa, és a limitet is így küldi;
- a **JBD / Xiaoxiang BMS**-hez **Bluetooth LE-n**. Innen jönnek a cellafeszültségek, a SoC és a hőmérséklet.

Mindkettőt a **DFV Config Android appban** választod ki (3× kattintás → CONFIG MODE), **Bluetooth kereséssel**.
WiFi nincs: a telefon is Bluetooth-on csatlakozik a kijelzőhöz.

## Állapot

| | |
|---|---|
| Lefordul ESP32-S3-ra | ✅ Arduino-ESP32 **3.3.12**, LVGL **9.5.0**, LovyanGFX **1.2.x/1.3.x**, NimBLE-Arduino **2.5.2** (2.3.0-val is fordul). 1,0 MB / 3 MB flash (WiFi nélkül, eddig 1,46 MB), 41 KB statikus RAM, a projekt kódjában 0 warning |
| Képernyők | ✅ ugyanaz a UI kód, mint eddig |
| Android app | `android/`, Kotlin, külső könyvtár nélkül, Android 8+ |
| VESC protokoll | ✅ parancs ID-k, GET_VALUES offsetek, SET/GET_MCCONF_TEMP mezősorrend a `vedderb/bldc` és `vesc_express` forrásból ellenőrizve |
| JBD protokoll | ✅ keret, checksum, offsetek, UUID-k az `esphome-jbd-bms` alapján ellenőrizve |
| Hardveren fut | ✅ asztali teszt: VESC Express (2 VESC CAN-on), JBD BMS és az Android app csatlakozik. Menetben még óvatosan. |

## Bekötés

| Jel | Régi DevKit (WROOM-32) | → | Új ESP32-S3-Zero |
|---|---|---|---|
| Kijelző SCLK | GPIO26 | → | **GPIO12** |
| Kijelző MOSI (SDI) | GPIO27 | → | **GPIO11** |
| Kijelző CS | GPIO13 | → | **GPIO10** |
| Kijelző DC (RS) | GPIO14 | → | **GPIO9** |
| Kijelző RST | GPIO33 | → | **GPIO8** |
| Kijelző háttérfény (LED/BL) | GPIO25 | → | **GPIO7** |
| Kijelző MISO (SDO) | – (-1) | → | – (nem kell) |
| Gomb (→ GND) | GPIO15 | → | **GPIO4** |
| Féklámpa | GPIO2 | → | **GPIO5** |
| Tartalék gomb | GPIO16 | → | GPIO16 (ugyanaz) |
| Tartalék gomb | GPIO17 | → | GPIO17 (ugyanaz) |
| Táp 3,3 V / GND | 3V3 / GND | → | 3V3 / GND |
| Táp 5 V (ha a kijelző VCC-je 5 V-ról megy) | VIN / 5V | → | 5V |

A kijelző SPI lábai az S3 saját SPI (IO-MUX) lábai: csak ezeken megy 40 MHz fölé. A GPIO21-en a lapka RGB LED-je van, azt ne használd.

A lábakat és az SPI sebességet a `lcd_config.h` tartalmazza. A TFT_eSPI és a `User_Setup.h` már nem kell.

## Telepítés (Arduino IDE)

1. Alaplapcsomag: **esp32 by Espressif, 3.x**
2. Könyvtárak (Library Manager): **lvgl 9.5.x**, **LovyanGFX**, **NimBLE-Arduino 2.x**
3. A `lv_conf.h`-t másold ide: `Arduino/libraries/lv_conf.h` (az `lvgl` mappa **mellé**, nem bele). Ez **új** fájl, a régit cseréld le.
4. Tools menü:
   ```
   Board:            ESP32S3 Dev Module
   Flash Size:       4MB (32Mb)
   PSRAM:            QSPI PSRAM            <- kötelező, ide kerül az LVGL memóriája
   Partition Scheme: Huge APP (3MB No OTA/1MB SPIFFS)
   USB CDC On Boot:  Enabled               <- különben nem látszik a soros monitor
   ```
5. Nyisd meg a `firmware/dfv-display/dfv-display.ino`-t, és töltsd fel. Ha a feltöltés nem indul el: tartsd lenyomva a **BOOT** gombot, nyomd meg a **RESET**-et, majd engedd el a BOOT-ot.

**Új lap = üres memória**: a km-óra 0-ról indul. Az app *Set odometer* mezőjébe írd be a régi értéket.

## Kijelző sebesség

Az ILI9488 SPI-n pixelenként 3 bájtot kér, ezért a busz a szűk keresztmetszet. Amit a kód kihoz belőle:

- **SPI 40 MHz** az IO-MUX lábakon (eddig 27 MHz): teljes képernyő ~95 ms (eddig ~140 ms).
- **DMA + két rajzpuffer**: amíg az egyik csík a kijelzőre megy, az LVGL már a következőt rajzolja.
- **Az átvitel a 0. magon fut** külön taskban, az LVGL az 1. magon rajzol, így a kettő valóban párhuzamos.
- Az LVGL memóriája (256 KB) a PSRAM-ban van, a belső RAM a WiFi-nek, a Bluetooth-nak és a DMA puffereknek marad.

**80 MHz kipróbálása**: a `lcd_config.h`-ban írd át a `TFT_SPI_HZ` értékét `80000000`-ra. Ha a kép tiszta marad (nincs csík, zaj vagy rossz szín), maradhat: így ~50 ms egy teljes képernyő. Ha nem, menj vissza 40 MHz-re. Az S3 csak 80 MHz osztóit tudja (80, 40, 26,7…), köztes érték nincs. A rövid, árnyékolatlan vezeték segít.

Ha a kép tükrözve jelenik meg, a `lcd_config.h`-ban a `LCD_ROTATION` értékét váltsd `0` ↔ `6` között.

## Beállítás — első indítás (Android app)

Amíg nincs VESC Express kiválasztva, a kijelzőn "SETUP 3X CLICK" felirat látszik.

1. **3× kattintás** a gombon → "CONFIG MODE". A kijelző 2 percig **"DFV Display"** néven látható Bluetooth-on. A VESC és a BMS kapcsolat közben megmarad.
2. Nyisd meg a **DFV Config** appot, nyomd meg a *Find display* gombot, és koppints a kijelzőre. Első indításkor az app Bluetooth engedélyt kér (Android 11 és régebbi rendszeren a Helymeghatározásnak is bekapcsolva kell lennie a kereséshez).
3. **VESC Express**: VESC Toolban az Expressen a BLE legyen bekapcsolva, **PIN nélkül**. Az appban nyomd meg a *Scan Bluetooth* gombot (5 s), és válaszd a `[VESC]` jelölésű eszközt (vagy írd be a címét).
4. **BMS**: *Scan Bluetooth*, és válaszd a `[JBD]` jelölésű eszközt. A címet kézzel is beírhatod.
5. Nézd át a **Limit** és a **Scooter** részt, majd nyomd meg a *Save* gombot. A beállítás azonnal él: a kijelző az új címre csatlakozik, a limitet újraküldi.
6. Az app 2 másodpercenként frissíti a *Status* sorokat (CAN eszközök, VESC 1 / VESC 2 ID, BMS cellaszám).
7. Kilépés: *Disconnect* az appban, vagy újabb **3× kattintás** ("NORMAL MODE"). Ha nincs telefon csatlakozva, a config mód 2 perc után magától kikapcsol; amíg a telefon csatlakozva van, nem.

**Megjegyzések:**

- Amíg a telefon csatlakozva van, a kijelző nem hirdeti magát, így más nem tud közben rácsatlakozni. Config módon kívül a kijelzőt nem lehet megtalálni, és a beírásokat elutasítja.
- Szkenneléskor a VESC és a BMS kapcsolat nem bomlik. Egy már csatlakoztatott VESC Express vagy BMS **nem jelenik meg** a listában (csatlakozás alatt nem hirdeti magát), de a címe ott van a mezőben.
- **A Xiaoxiang appot zárd be**, mert a BMS egyszerre csak egy Bluetooth kapcsolatot enged.

**Automatikus CAN felderítés**: a kijelző pingeli a CAN buszt az Expressen keresztül, lekéri minden eszköz firmware-infóját, és a motorvezérlőket veszi (nem az Expresst, nem a BMS-t). A kisebb CAN ID lesz a *VESC 1* (bal oszlop / felső sor). Ha fordítva van, írd be kézzel a két ID-t.

- Elég az egyiket beírni: a másik helyre a keresés a megmaradt motorvezérlőt teszi. Az üresen hagyott CAN mező automatát (-1) jelent.
- **Egy ismert VESC nem vész el**: ha csatlakozáskor az egyik még nem válaszol (bootol), a helye megmarad, és amint él, a kijelző olvassa és limitálja. A *Status* sorban ilyenkor `no answer yet` / `kept from the last scan` látszik.
- Ha egy VESC-et tényleg kiszereltél vagy megváltozott a CAN ID-ja: módosítsd a VESC mezők valamelyikét az appban, és nyomj *Save*-et. Ettől a megjegyzett ID-k törlődnek, és a következő csatlakozás újra végigkeresi a buszt.

## Akku képernyő (VESC kikapcsolva / töltés)

Ha a VESC-ektől **3 másodpercig** nem jön adat, de a BMS csatlakozva van (kulcs elfordítva, VESC nincs bekapcsolva, vagy töltés), a menetoldalak helyett az akku képernyő jelenik meg:

- nagy akku ikon, a kitöltés színe a töltöttség szerint folyamatosan vált (0 % piros → 50 % sárga → 100 % zöld), alatta a %;
- **nem tölt**: "VESC OFF", a feszültség és a BMS hőmérséklete középen;
- **tölt** (BMS áram > 0,3 A): "CHARGING", villám és felfutó animáció az akkuban, feszültség, töltőáram és a **teljes töltésig hátralévő idő** (BMS: (névleges − maradék kapacitás) / töltőáram — a töltés végén, ahogy az áram csökken, kicsit hosszabbat mutat).

Rövid nyomás: akku képernyő ↔ BMS (cellás) oldal. Amint a VESC újra küld adatot, visszaáll a menetoldalra, amelyiken voltál. Ha BMS kapcsolat sincs, minden marad a régiben.

Állítható a `dfv-display.ino` elején: `STANDBY_AFTER_MS` (3000 ms), `CHARGE_MIN_A` (0,3 A).

## Limit — hogyan működik

A hosszú nyomás (5 s) továbbra is váltja. Mindkét módnak saját **max sebessége** és **max teljesítménye** van, az app *Limit* részében:

| Mező | Alapérték |
|---|---|
| LIMIT: max speed / max power | 25 km/h / 1000 W |
| NO LIMIT: max speed / max power | 200 km/h / 100000 W (a tartomány teteje = nincs külön korlát) |

A kijelző `COMM_SET_MCCONF_TEMP`-et küld **mindkét VESC-nek külön**, csak RAM-ba (nem menti el, VESC újraindulás után a saját konfigja él):

- **Max sebesség** → max ERPM (a kerékátmérőből és a póluspárokból számolva). A VESC a határ előtt fokozatosan veszi vissza az áramot (VESC Tool: *ERPM Limit Start*), nem hirtelen vág.
- **Max teljesítmény** → az akkuból felvett teljesítmény (`l_watt_max`). Az érték az **egész rollerre** vonatkozik: két VESC-nél mindkettő a felét kapja.
- Mindkét mód csak *szigorúbb* lehet a VESC Toolban beállítottnál: a kijelző a saját értéke és a VESC értéke közül a kisebbet küldi. A fékezés (regen áram és teljesítmény), a max áram és a duty nem változik.
- **Csatlakozáskor beolvassa** minden VESC saját limitjeit (`COMM_GET_MCCONF_TEMP`), ezekhez viszonyít. Ha egy VESC a kereséskor még nem élt, az első profil küldése előtt olvassa be. Miután egy VESC nyugtázta a kijelző profilját, többé nem olvassa újra (akkor már a mi ideiglenes limitünk lenne benne).
- Ha egy régebbi VESC firmware (5.3 előtti) nem válaszol a lekérdezésre, a VESC gyári alapértékeihez viszonyít (100000 ERPM, 95 % duty, 1,5 MW).
- Bekapcsoláskor mindig limit BE, ACK-ig újraküldi, és 5 s-enként megerősíti, mint eddig.
- **Ismert korlát**: ha a kijelző úgy indul újra (reset, firmware égetés), hogy a VESC közben bekapcsolva marad, a VESC-ben még az előző ideiglenes limit él, és a kijelző ezt olvassa be sajátjaként. Ilyenkor a NO LIMIT csak a VESC ki-be kapcsolása után old fel.
- A régi *Limit current scale*, *Max ERPM* és *Max duty* mező megszűnt. Frissítés után a LIMIT teljesítmény 1000 W-ról indul: állítsd be a sajátodat.

**Féklámpa teszt**: az app *Scooter* részében a *Brake light test* gomb 3 másodpercig villogtatja a féklámpát a mentett frekvenciával, utána visszaáll az alap fényerőre.

## Fontos tudnivalók

- **A VESC Express Bluetooth-ja egyszerre egy klienst enged.** Amíg a kijelző csatlakozik, a telefonos VESC Tool **WiFi-n** csatlakozzon az Expresshez (ehhez az Expressen a WiFi legyen bekapcsolva), vagy töröld a VESC Express címét az appban.
- A JBD BMS Bluetooth-ja is egyklienses: amíg a kijelző rajta van, a Xiaoxiang app nem éri el. Ha kell, töröld a BMS címét az appban, és a kijelző elengedi.
- A kijelző egyszerre 3 Bluetooth kapcsolatot tart: VESC Express, BMS, telefon (ez a NimBLE alapértelmezett maximuma).
- A sebesség, az odométer és a teljesítmény a **VESC 1** ERPM-jéből / tachométeréből jön; az áram a két VESC összege.
- **BMS elsőbbség**: ha a BMS csatlakozva van (5 s-nél frissebb adat), a **feszültség, az akkuáram, az akku %** és a **max teljesítmény** (BMS V × I) a BMS-ből jön. Ha nincs, a VESC-ekből (a % ilyenkor a feszültségből, 63,0–88,2 V). Az élő teljesítmény, a villám és a féklámpa a VESC 10 Hz-es adatából megy.
- **Gyors újracsatlakozás** (VESC ki-be kapcsolás után): a kijelző megjegyzi, melyik címtípussal (public/random) sikerült a kapcsolat, így nem vész el 3 s egy rossz próbálkozással; megjegyzi a két VESC CAN ID-ját is, így a ~2,5 s-os teljes CAN keresés elmarad. A kapcsolat elvesztését 2 s alatt észleli. Ezeket magától tanulja meg az első sikeres csatlakozáskor.

## Első bekapcsolás — ellenőrzőlista

- [ ] Soros monitor (115200): `[UI] SPI 40 MHz, PSRAM 2048 KB …`. Ha `PSRAM NOT FOUND` jelenik meg, a Tools > PSRAM nincs QSPI-re állítva.
- [ ] `[BOOT] after UI` / `after radio`, utána 3 másodpercenként `[MEM]`, `vesc:` és `bms:`. Ha az `internal … lowest ever` érték 40 KB alá menne, szólj.
- [ ] Kép jó irányban, jó színekkel. Ha nem: `LCD_ROTATION` / `cfg.invert` / `cfg.rgb_order` a `lcd_config.h`-ban.
- [ ] Kerék levegőben: sebesség, teljesítmény, féklámpa villog regenre; mindkét VESC hőmérséklete a jó oldalon van.
- [ ] Limit: hosszú nyomás → VESC Toolban a motor konfig temp értékei változnak; újraindítás után limit BE.
- [ ] **Hatótáv**: az ESP32-S3-Zero kerámia antennája kicsi. Figyeld a `LINK LOST`-ot, ha az Express a roller másik végén van.

## Fájlok

| Fájl | |
|---|---|
| `dfv-display.ino` | backend (odométer, limit, féklámpa, gomb, app parancsok) + UI etetés |
| `ble_config.cpp/.h` | Bluetooth GATT szerver az Android apphoz (csak config módban hirdet) |
| `lcd_config.h` | **kijelző lábak, SPI sebesség, forgatás** (LovyanGFX) |
| `ui_port.cpp` | LovyanGFX ↔ LVGL: két DMA puffer, átvitel a 0. magon |
| `vesc_link.cpp/.h` | VESC Express Bluetooth kapcsolat, CAN felderítés, lekérdezés, limit — saját taskban |
| `bms_jbd.cpp/.h` | JBD BMS Bluetooth kapcsolat + keresés (NimBLE) — saját taskban |
| `telemetry.h` | telemetria rekord |
| `ui_page_standby.cpp` | akku képernyő (VESC kikapcsolva / töltés) |
| `ui*.cpp/.h`, `assets.h`, `src/fonts/` | kijelző oldalak |
| `tools/genfonts.sh` | fontok újragenerálása |

## Alapértékek (egysoros változtatások)

| | Alapérték |
|---|---|
| SPI sebesség | 40 MHz (`TFT_SPI_HZ`, `lcd_config.h`) |
| Villám növekedés | 20 % (`BOLT_GROWTH_PCT`) |
| Sebesség ≥ 100 | font 118 → 84 px |
| Menetidő | 2 km/h felett számol, minden indításkor nullázódik |
| Oldalváltás | azonnali (teljes újrarajzolás ~95 ms 40 MHz-en) |
| Config mód | 3 gyors nyomás; 2 perc telefon nélkül → magától kikapcsol (`CONFIG_IDLE_MS`) |
| Gombablak | 600 ms |

## Bluetooth protokoll (app ↔ kijelző)

Saját szolgáltatás: `d1f0a000-5b3e-4c8a-9e21-7a4f00d5f0e1`

| Karakterisztika | UUID vége | | Tartalom |
|---|---|---|---|
| CONFIG | `a001` | read | JSON, minden beállítás (a kulcsok ugyanazok, mint a SET-ben) + `limit_on` |
| STATUS | `a002` | read | `{"vesc":{...},"bms":{...},"scan":0/1}`, másodpercenként frissül |
| SET | `a003` | write / notify | `wheel=280&pole=15&...` (a régi weboldal űrlapja) → válasz: `Saved!` vagy a hiba |
| CMD | `a004` | write / notify | `scan`, `brake_test`, `reset_odo` → eszközönként egy JSON, végén `{"scan_end":N}`; egyébként `{"ok":..}` / `{"err":..}` |

A telefonnak nagy MTU-t kell kérnie (az app 247-et kér), mert az értesítések MTU − 3 bájtra vágódnak.
Az Android app forrása: `android/`.
