# HELIOS 1: müstəqil yoxlama üçün tapşırıq

Bu faylı başqa bir AI-a (və ya insana) repo ilə birlikdə ver. Bura nəyin
yoxlanmalı olduğu, nəyin artıq yoxlandığı və nəyin bilərəkdən açıq
qaldığı yazılıb. Məqsəd yeni, real səhvləri tapmaqdır. Bildiyimiz şeyləri
yenidən saymaq lazım deyil.

## 1. Layihə nədir

HELIOS 1 maye yanacaqlı (LOX + kerosin), elektrik nasoslu raket mühərriki
üçün sınaq stendidir. Bu repoda üç əsas hissə var:

1. **PCU proqramı.** Teensy 4.1 üzərində işləyir. Sensorları oxuyur,
   klapanları, nasosları və alovlandırıcını idarə edir. Hədd aşılanda
   **abort** edir, yəni stendi təhlükəsiz vəziyyətə gətirir.
2. **Yer stansiyası.** Qt 6 ilə yazılıb. Operator ondan əmr verir və
   məlumatı izləyir.
3. **Naqil sxemi** (KiCad) və elektronika sənədi **HEL1-ELEC-002**.

Bu, həqiqi mühərriki idarə edəcək proqramdır. Səhv olarsa nəticəsi
partlayış və ya yanğın ola bilər.

**Hazırkı versiyalar (15 dek 2026):**

| Hissə | Versiya |
|---|---|
| Proqram | v0.10.1 |
| Sxem | Rev B.5 |
| Sənəd | HEL1-ELEC-002 Rev C.5 |
| Protokol | v12 |
| SD log formatı | 4 |

**Hardware hələ yığılmayıb.** Firmware real Teensy-də heç vaxt işləməyib.
Testlər PC-də, saxta (fake) çiplərlə və sadə stend modeli ilə işləyir.

## 2. Fayllar harada

| Nə | Harada |
|---|---|
| Başlanğıc nöqtəsi (bütün kontekst) | `docs/HANDOFF.md` |
| **Bütün ayarlar bir faylda** (abort hədləri, nominal zolaqlar, vaxtlar, kalibrləmə; PCU onu açılışda SD kartdan oxuyur) | `config/helios1-limits.txt` (format: `docs/LIMITS.md`) |
| Sınaq ardıcıllığı və abort məntiqi | `docs/SEQUENCE.md`, `common/src/sequencer.cpp`, `common/src/redlines.cpp` |
| Ayar faylının oxunması və yoxlanması | `common/src/limits.cpp` |
| Kanal siyahısı (78 kanal) | `common/src/channels.cpp` |
| Sensor siyahısı Rev A (hissələr, təchizatçılar, qiymətlər, büdcə) | `docs/sensors/` (`HELIOS1_SensorList_RevA.xlsx`, `SENSOR_LIST.md`; orijinallar `original/`-da) |
| Link protokolu, SD log | `common/src/protocol.cpp`, `common/src/sdlog.cpp`, `docs/PROTOCOL.md`, `docs/SDLOG.md` |
| Firmware giriş nöqtəsi, pin xəritəsi | `firmware/src/main.cpp`, `firmware/src/pins.h` |
| Çip drayverləri (ADS131M08, AD7606, ADS1220, MAX31865/31856, TCA9555, ADS7828, VESC) | `firmware/drivers/` |
| Sensor və aktuator qeydləri | `firmware/SENSORS.md`, `firmware/ACTUATORS.md`, `firmware/BENCH.md` |
| Testlər | `tests/`, `firmware/test/` (371 test, 13 proqram); nəyi yoxlayır, nəyi yoxlaya bilmir: `docs/TESTS.md`; hər təhlükəsizlik tələbi → mənbə → kod → test → bench: `docs/TRACEABILITY.md` |
| Naqil sxemi (KiCad, 11 vərəq) | `hardware/wiring/*.kicad_sch`, PDF: `hardware/HELIOS1_wiring_schematic_RevB5.pdf` |
| ERC hesabatı | `hardware/wiring/erc/erc_B5.rpt`; sxem ↔ kod: `tools/ci/wiring_check.py` (CI) |
| Elektronika sənədi (EN + AZ) | `docs/electronics/HEL1-ELEC-002_RevC5_EN.md` / `_AZ.md` (+ .docx, .pdf) |
| Dəyişikliklərin tarixçəsi | `CHANGELOG.md` |

**Qurma və test:**
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build
```
- GUI üçün Qt 6 lazımdır.
- Teensy build-i PlatformIO ilə edilir (`firmware/`, mühitlər `teensy41` və `bench`). GitHub Actions hər push-da hamısını qurur.

## 3. Artıq yoxlanılıb (12 dek 2026), təkrar lazım deyil

| Yoxlama | Nəticə |
|---|---|
| Təmiz build: `-Wall -Wextra -Wpedantic -Wshadow -Wconversion` | 0 xəbərdarlıq |
| 13 test proqramı (371 test), adi rejimdə və AddressSanitizer + UBSan ilə | hamısı keçdi |
| clang-tidy 18 (`clang-analyzer-*`, `bugprone-*`) | real problem yoxdur (aşağıya bax) |
| Fuzz: link, ayar faylı və SD log dekoderləri (ctest-də mutasiya testləri, CI-də libFuzzer hər biri 60 s, ASan + UBSan ilə) | bir səhv tapıldı və v0.9.14-də düzəldildi (`redline.states` açarı), indi təmizdir |
| KiCad 10 ERC, `--severity-all` | 0 xəta, 0 xəbərdarlıq |
| Sxem netlist-i ↔ `pins.h` ↔ sənəd §6.3 | 42 pinin hamısı uyğundur |
| Markdown fayllarındakı daxili linklər | hamısı işləyir |

**clang-tidy-nin qalan xəbərdarlıqları bilərəkdən saxlanılıb:**
- `EnumCastOutOfRange` (`protocol.cpp`, `sdlog.cpp`): enum-ların tipi `uint8_t`-dir, ona görə cast müəyyən davranışdır. Naməlum dəyər cavablandırılır və ya "Event N" kimi göstərilir.
- `misplaced-widening-cast` (`ads131m08.cpp`): dəyərlər 30-dan kiçikdir.
- `strcat` (`limits.cpp`): yazmadan əvvəl uzunluq yoxlanılır.

**Sxemdə bir məhdudiyyət var.** Bütün simvol pinləri `passive` tipindədir,
ona görə ERC yalnız bağlantıları yoxlayır. Driver toqquşmasını (çıxış-çıxış)
ERC tutmur. Belə səhvləri gözlə yoxlamaq lazımdır.

## 4. Bilinən açıq məsələlər (yeni tapıntı kimi yazma)

- **PLACEHOLDER dəyərlər.** Ayar faylında 34 dəyər "PLACEHOLDER" işarəlidir: tank MEOP, NPSH, nasos sürəti, səviyyə, vibrasiya, divar temperaturu, IEPE həddləri və s. Onları datasheet və digər komandalar təyin edəcək. Amma bir PLACEHOLDER **təhlükəli istiqamətdədirsə** (abort-u tamamilə söndürürsə və ya fiziki cəhətdən mənasızdırsa), bunu yaz.
- **10 s yanma 6.6 L tanklara sığmır.** LOX səviyyəsi abort-u təxminən 7.5 s-də olur.
- **Nasos çıxış təzyiqləri** 26 krpm-də təsdiqlənməyib.
- **VT-33 crest factor.** AD7606-nın tam şkalası 500 g pikdir. Geniş zolaqlı vibrasiya 100–165 g rms-də kəsilə bilər, redline isə 150 g rms-dir.
- **IT-36 qidası kəsiləndə** sensor 0 A oxuyur, bu ayrıca aşkarlanmır.
- **Kalibrləmə hələ edilməyib:** LT-06/09, WT-34, Hall sıfırları, ZT-40, `io.is_amps_per_volt`, IEPE bölücüsü 0.162.
- **Digər komandalardan gözlənilən məlumat:** klapan tipləri, spark unit, nasos əyrisi, TVC.
- **Bench-də yoxlanacaq:** AD7606 SPI rejimi, pin 28-də CONVST 20 kHz, +5V_REF.

* **Birinci xarici yoxlamanın nəticəsi (v0.9.6-da düzəldilib, CHANGELOG):** kontaktor aux izlənməsi, sürüşən RMS, impuls medianı, təkrar əmr paketi, open-load, ambient yoxlaması. Rədd edilənlər: TPS3431-də SET0 pini yoxdur; CAN_GND-dən cərəyan axmır (ikinci yol yoxdur).
* **Komanda qərarı gözləyir:** `start.pc_check2_bar` 16 bar və Pc döşəməsi 18.2 bar(a) (P1/P2); U2-nin CAN bus tərəfi yalnız VESC 1-dən qidalanır (EL); DIO_INT pull-up, uzaq WDT RESET filtri, OUT15 E-stop-dan kənardadır (EL). HANDOFF §5, 16–18.

* **İkinci xarici yoxlamanın nəticəsi (v0.9.14-də düzəldilib, CHANGELOG):** tank limiti PURGE-də də işləyir; START Pc yoxlaması sensor xarabdırsa *no healthy sensor* deyir; ölü taxometr qrupdan çıxarılır (komanda qərarı, D5); hadisə növbəsi 128; ayar faylında hex rədd edilir; konsol "PCU HEARS NO HEARTBEAT" göstərir.
* **Bilərəkdən belədir:** linkdə autentifikasiya yoxdur (qapalı, nöqtədən-nöqtəyə fiber, tək konsol; `docs/PROTOCOL.md` "Security model"). `ambient.bar_a` sabitdir (1.013); test günü havanın təzyiqi fayla yazıla bilər, PT-28 isə absolute sensordur. Konsol ACK-ları göstərir ("… accepted", cavabsız komanda üçün xəbərdarlıq).

Tam siyahı `docs/HANDOFF.md` §5-də və sənəd Rev C.5 §11-dədir.

## 5. Nəyi yoxlamalı (vacibliyə görə)

1. **Təhlükəsizlik zənciri.**
   - Hər abort yolu çıxışları həqiqətən söndürürmü? Klapanlar düzgün vəziyyətə keçirmi (vent açıq, əsas klapanlar bağlı)?
   - Link itəndə nə baş verir?
   - Watchdog (U3 TPS3431, U9 latch, DO_EN_HW) necə işləyir?
   - Hansı vəziyyətdə hansı redline aktivdir?
   - Fayllar: `sequencer.cpp`, `redlines.cpp`, `pcu_runtime.cpp`, `firmware/src/main.cpp`, `actuators_teensy.cpp`, `io_stage.cpp`.
2. **Sensor çevirmələri.** Hər drayverin raw → fiziki vahid çevirməsini çipin datasheet-i ilə yoxla: bit uzunluğu, işarə, LSB, SPI rejimi, register ünvanları. Fayllar: `firmware/drivers/`.
3. **Sxem ↔ firmware.**
   - Hər çipin pinləri, qidası, aktiv-LOW/HIGH məntiqi və pull-up/down-ları.
   - Çıxış mərhələsi A20 və giriş mərhələsi A21.
   - Hər sensorun front-end-i (bölücülər, 4–20 mA şunt).
4. **Ayar faylı.** Səhv və ya natamam fayl ARM-ı həqiqətən bloklayırmı? Sərhəd yoxlamaları və hədlərin bir-biri ilə uyğunluğu (crossCheck) düzgündürmü?
5. **Protokol və log.** CRC, ardıcıllıq nömrəsi, köhnə paketlərin atılması, buffer sərhədləri.
6. **Sənəd ↔ kod.** Rev C.5-dəki rəqəmlər (həddlər, pinlər, kanal siyahısı) kodla eynidirmi?

## 6. Cavab formatı

Azərbaycan dilində, cədvəl şəklində yaz:

| # | Ciddilik | Fayl:sətir | Problem | Sübut | Təklif olunan düzəliş |
|---|---|---|---|---|---|

- **Ciddilik:** **Kritik** (abort işləməyə bilər, hardware zədələnər), **Orta** (səhv ölçü, səhv sənəd), **Kiçik** (üslub, şərh).
- **Sübut:** kod sətri, datasheet səhifəsi və ya hesablama.
- **Təsdiqlənmiş səhvləri** təkliflərdən ayrı yaz. Əmin deyilsənsə, "ehtimal" de.
- Yalnız bu repoda olan fayllara istinad et. Faylda olmayan bir şey uydurma.
