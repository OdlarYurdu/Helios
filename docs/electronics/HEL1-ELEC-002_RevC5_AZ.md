# HELIOS 1 — Elektronika

**Kanal siyahısı, pin xəritəsi, çıxışlar, girişlər və watchdog — naqil sxemi Rev B.5 üçün**

| | |
|---|---|
| Sənəd | **HEL1-ELEC-002 Rev C.5** (Azərbaycanca). İngiliscə versiya: HEL1-ELEC-002_RevC5_EN |
| Tarix | 16 dekabr 2026 |
| Hazırlayan | Elektronika komandası (Hacı Aşurov + komanda yoldaşı) |
| Əvəz edir | Rev C.4, C.3 və C.2 (11 dek 2026), Rev C.1 və Rev C (10 dek 2026). Rev C kimi, Rev A-nın (11 noy 2026) §5.2 və §6.2–6.6 bölmələrini əvəz edir və §7.5-ə 7-ci addımı əlavə edir. Rev A-nın qalan bölmələri §0.4-dəki qeydlərlə qüvvədə qalır. |
| Əsas götürülüb | Sensor siyahısı Rev A (11 dek 2026); naqil sxemi Rev B.5 (KiCad, 11 vərəq, 15 dek 2026); PCU proqramı v0.9.21 və 15 dekabrın iki drayver düzəlişi (AD7606 SPI rejimi, ADS1220 reset gözləməsi) |
| Harada saxlanılır | GitHub **OdlarYurdu/Helios**, `docs/electronics/` qovluğu: Markdown mənbəyi, Word və PDF, İngilis və Azərbaycan dillərində. Sxem: `hardware/`. Proqram: `common/`, `firmware/`, `gui/`. |

> **Niyə "Rev C.5".** Rev C 10 dekabrda sxem və proqramla tutuşdurularaq yoxlanıldı; üç yer Rev C.1-də düzəldildi. Rev C.2 live zero qaydasını düzəltdi və IEPE bias oxunuşunu əlavə etdi. Sonra v0.9.4 proqramının yoxlanması testlərin görə bilmədiyi iki aparat xətası tapdı: AD7606-nın çevirmə siqnalı Teensy-nin PWM-i olmayan pinində idi, A20-nin çıxış buferləri isə tərsinə aktivləşirdi; Rev C.3 sxem Rev B.4-dəki düzəlişləri yazır. Ardınca v0.9.5 proqramı kənardan yoxlanıldı. Rev C.4 bundan sonra v0.9.6 proqramında dəyişənləri (kontaktorlar bütün sınaq boyu izlənir, vibrasiya RMS-i daha tez yenilənir, impuls girişləri filtrlənir) və yeni açıq məsələləri yazır (§0.2). Rev C.5 sxem Rev B.5-i yazır: 15 dekabrda sxem kodla şəbəkə-şəbəkə tutuşduruldu, batareya NTC-lərinin qayıdışının heç yerə qoşulmadığı tapıldı, açıq məsələ 17 və 18 bağlandı; eyni yoxlama iki sensor drayverini düzəltdi (§0.2). Hər sənədin öz hərfi var: sensor siyahısı Rev A, naqil sxemi Rev B…B.5, bu sənəd isə Rev C…C.5-dir, ona görə heç kim onları qarışdırmır. (Komandanın 1 dekabr tarixli sensor siyahısının adı Rev B idi; 11 dekabrda sxemə uyğunlaşdırıldı və Rev A adlandırıldı: `docs/sensors/`.)

## 0. Xülasə

Bu sənəd HELIOS 1 sınaq stendinin elektronikasının nəyi ölçdüyünü, hansı pinin nə etdiyini, hansı çıxış və girişlərin olduğunu və sərt naqilli (hard-wired) watchdog-un necə işlədiyini göstərir. Pin xəritəsi, kanal xəritəsi, sxem və PCU proqramı eyni şeyi deyir. Biri dəyişərsə, hamısı birlikdə dəyişir.

### 0.1 Rev A-dan bəri nə dəyişib

| § | Mövzu | Rev A (11 noy) | Rev C … C.5 (10–16 dek) |
|---|---|---|---|
| 5.2 | Kanal siyahısı | 39 ID-li siyahıdan 46 siqnal | Sensor siyahısı Rev A-dən 78 kanal: kritik sensorlar ikiqat, PT-28 + 2 × PT-29 "3-dən 2" səsvermə ilə, LP-06 nöqtəvi səviyyələr, ZT-40 servo əks-əlaqəsi |
| 6.2 | Çeviricilər | 5 × ADS131M08 (biri 32 kSPS) + 6 × MAX31865 | 5 × ADS131M08 4 kSPS + AD7606 20 kSPS + 3 × ADS1220 + 7 × MAX31865 + 8 × MAX31856 |
| 6.3 | Pin xəritəsi | Təklif, 6 boş pin | Son variant. CAN2-dən (ehtiyatda) başqa boş pin qalmayıb. `pins.h` və PCU vərəqi ilə eynidir |
| 6.4 | Çıxışlar | 16 çıxış, hissələr seçilməyib | Eyni 16 çıxış. TCA9555 + 2 × 74HCT541 + 16 × BTT6050-1ERA; cərəyan 2 × ADS7828 ilə geri oxunur, hər IS pinində qoruyucu sıxıcı (clamp) var |
| 6.5 | Girişlər | IN0–IN9, 3 impuls girişi | IN0–IN10 (IN10 = WDT_OK), 6 impuls girişi. TCA9555 + ISO1212 + TLV3201 |
| 6.6 | Watchdog | 10 ms | 57–69 ms (TPS3431, CWD 100 pF). Yeni U9 latch-i: çıxışlar S2 WDT RESET basılana qədər sönülü qalır |
| 7.5 | Yoxlama | — | Yeni 7-ci addım: watchdog-un işə düşmə sınağı |

### 0.2 Rev C-dən sonra nə dəyişib

**Rev C.4 → Rev C.5 (16 dek 2026)**

Naqil sxemi kodla şəbəkə-şəbəkə tutuşduruldu (Rev B.5, 15 dek): `pins.h`-dakı hər Teensy pini, `channels.cpp`-dəki hər DAQ yeri (dekoderlərdən keçməklə) və `io.cpp`-dəki A20 / A21 xəritələri. CI bu yoxlamanı indi hər dəyişiklikdə təkrarlayır (`tools/ci/wiring_check.py`). Heç bir pin və kanal yerini dəyişməyib.

| § | Rev C.4 deyirdi | Rev C.5 deyir | Niyə |
|---|---|---|---|
| 6.2.1, 6.3 | TT-37 batareya NTC-ləri: A5-də 3.3 V-a 10 k pull-up | Eyni, və **NTC qayıdışları A5 AGND-yə (pin 45)** gedir, pull-up-ların yanına | Rev B.4-də dörd qayıdış heç bir lövhəyə getməyən bir etiketdə (NTC_AGND) bitirdi. Bölücülər açıq idi: A0–A3 3.3 V oxuyardı, dörd TT-37 abort kanalının hamısı Broken wire olardı. KiCad ERC bunu görə bilmədi (şəbəkənin dörd pini var idi, hamısı sensor) |
| 6.3, 6.3.1 | U2-nin bus tərəfi VESC 1-dən qidalanır | U2-nin bus tərəfi A5-dəki **PS4**-dən (izolyasiyalı 1 W: B0509S-1WR3 5 V → 9 V + LP2985-50, ISO1050 üçün 5,0 V); VESC-lərin CAN_5V pinləri qoşulmur | 1-ci kanal sönəndə VESC 2-də də CAN olmurdu (açıq məsələ 17, bağlandı) |
| 6.3 | DIO_INT (pin 24), A21 kəsilməsi | Üstəlik A5-də +3V3_PCU-ya **10 k pull-up** | TCA9555-in INT çıxışı open drain-dir (açıq məsələ 18, bağlandı) |
| 6.2 | AD7606 ardıcıl oxunuşu (kod SPI mode 3 işlədirdi) | **SPI mode 2** (CPOL 1, CPHA 0) | AD7606 hər biti SCLK-nin yüksələn kənarında çıxarır; mode 3 biti eyni kənarda oxuyurdu. Dəzgah yoxlaması qalır (§11 bənd 1) |
| 6.2 | ADS1220 RESET-dən sonra qurulur | Drayver registrləri yazmazdan əvvəl **RESET-dən sonra 60 µs gözləyir** | Çip 50 µs + 32 t(CLK) ərzində əmrləri qəbul etmir. Yazı itə bilərdi və hər 1 s-lik təkrar bunu təkrarlayardı: yük hüceyrələri heç işə düşməyə bilərdi |
| 1, 11, Əlavə A | Sxem Rev B.4, proqram v0.9.6 | Sxem Rev B.5, proqram v0.9.21 + iki drayver düzəlişi; bənd 17, 18 bağlandı; yeni hissə PS4 sensor siyahısında (Electronics vərəqi) | — |

**Rev C.3 → Rev C.4 (11 dek 2026)**

Kənar yoxlama v0.9.5 proqramını, sxemi və bu sənədi yoxladı. Hər tapıntı kod, netlist və datasheet-lərlə tutuşduruldu; həqiqi olanlar v0.9.6 proqramında düzəldilib. Sxem dəyişməyib (Rev B.4).

| § | Rev C.3-də | Rev C.4-də | Səbəb |
|---|---|---|---|
| 6.5 | IN4 / IN5 = "K1 / K2 kontaktoru qapalıdır", ön doldurmadan sonra bir dəfə yoxlanılırdı | Aux kontaktları **ön doldurmadan SAFING-ə qədər izlənir**. 200 ms açıq qalsa (`precharge.contactor_confirm_ms`) → "contactor failed" abortu (START / MAINSTAGE-də hot abort), həmin kontaktor bir daha idarə olunmur | Ön doldurmadan sonra açılan kontaktor görünmürdü: ön doldurma yoxlaması yaşıl qalırdı və FIRE-a icazə verilirdi. Yenidən qapansaydı, boş ESC kondensatorlarına qapanardı |
| 6.2.1 | AD7606: 50 ms üzrə rms | 50 ms üzrə rms, **hər 10 ms-də yeni dəyər** (10 ms-lik 5 blok) | Sabit 50 ms-lik bloklarda VT-33 həddi (20 ms) ani artımı 50 ms-ə qədər gec görürdü |
| 6.5 | İmpuls girişləri ~433 Hz | Sürət = **son 5 periodun medianı** | İki həqiqi kənar arasında bir küy kənarı iki qısa period verir; bu overspeed kimi görünə bilərdi |
| 6.4, 6.4.1 | OUT15 24V_AUX-da boşdur; open load = yanılı, amma < 20 mA | OUT15-i **E-stop kəsmir: ona klapan qoşulmamalıdır**. Open load yalnız cərəyan çəkə bilən çıxışlar üçün bildirilir (DO_EN saxlanmayıb, qida açarı açıqdır) | OUT15-ə purge klapanı planlaşdırılırdı. VALVES açarı sönülü klapan "open" kimi göstərilirdi |
| 6.6.1 | TPS3431, SET1 = DO_EN | Eyni; bu çipdə **SET0 pini yoxdur** (8 pin: VDD, CWD, EN, GND, SET1, WDI, WDO, ENOUT) | Yoxlama SET0-ın yerə bağlanmasını istəyirdi. O pin TPS3430-dadır (window watchdog) |
| 1, 11, Əlavə A | Proqram v0.9.5; sensor siyahısı "Rev B" (1 dek) | Proqram v0.9.6; **sensor siyahısı Rev A** (11 dek, `docs/sensors/`); açıq məsələlər 4 (filtr) və 16–18 | Komandanın 1 dekabr siyahısı sxemə uyğunlaşdırıldı və Rev A adlandırıldı: hər sənədin öz hərfi var (sensorlar A, sxem B, bu sənəd C) |

**Rev C.2 → Rev C.3 (11 dek 2026)**

| § | Rev C.2-də | Rev C.3-də | Səbəb |
|---|---|---|---|
| 6.3 | Pin 30 = FAST_CONVST, pin 28 = CS_A0 | **Pin 28 = FAST_CONVST** (FlexPWM3_1_B), **pin 30 = CS_A0** | Teensy 4.1-də 30–32-ci pinlərdə PWM yoxdur. `analogWrite(30, …)` heç nə etmirdi, AD7606 heç vaxt çevirmə etməzdi: VT-33, PT-28D, VT-12/19 və IEPE bias hamısı "Stale" göstərərdi |
| 6.3 | Pin 0 / 1 = CAN2 TX / RX | Pin 0 = CAN2 **RX** (CRX2), pin 1 = CAN2 **TX** (CTX2) | Teensy 4.1 pinout-u; sxem onsuz da düz idi |
| 6.4.1 | U2, U3 74HCT541 "DO_EN_HW ilə aktivləşir" | **/OE = NOT DO_EN_HW**, U4 74LVC1G04 ilə, /OE-də 10 k pull-up | 74HCT541-in /OE-si aktiv-LOW-dur. Birbaşa qoşulsaydı, çıxışlar normal işdə sönülü, watchdog trip-dən sonra isə canlı olardı |
| 5.2, 6.2.1 | PT-28D 0 … 69 bar rms, VT-33 0 … 350 g rms | Diapazonlar eynidir; adlarda indi yazılıb ki, AD7606-nın full-scale-i **pik**-dir: 69 bar pk, 500 g pk | ADC pikdə doyur. Hansı rms-ə qədər sığdığı crest factor-dan asılıdır (yeni açıq məsələ 14) |
| 1, 11, Əlavə A | Sxem Rev B.3, proqram v0.9.4 | Sxem Rev B.4, proqram v0.9.5; açıq məsələlər 13, 14 | v0.9.5-də pin düzəlişi və CONVST-un PWM pinində olduğunu build zamanı yoxlayan şərt var |

**Rev C.1 → Rev C.2 (11 dek 2026)**

| § | Rev C.1-də | Rev C.2-də | Səbəb |
|---|---|---|---|
| 0.3 bənd 10, 6.2.1 | Sınağı dayandıra bilən hər analoq kanalın live zero-su var | 4–20 mA, 0.5–4.5 V, ET-36, ZT-40 və NTC-lər üçün doğrudur. VT-33 / PT-28D üçün (indi bias oxunuşu ilə yoxlanılır) və IT-36 üçün (açıq məsələ 12) **doğru deyil** | IEPE çıxışı AC-coupled-dir: kəsik kabel sakit sensor kimi 0 g rms göstərir. IT-36 həm 0 A-da, həm də qidası itəndə 0 A göstərir |
| 5.2.1, 6.2, 6.2.1 | AD7606-nın 7-ci və 8-ci girişləri boşdur | **D.6 / D.7 = PT-28D / VT-33-ün IEPE bias oxunuşu**, R70 / R71 ilə (sxem Rev B.3). Bias < 3 V = qısa qapanma, > 20 V = qırıq tel (PLACEHOLDER) | IEPE kanallarına real nasazlıq yoxlaması verir. AD7606 indi 8/8 doludur |
| 6.2.1 | AD7606 diapazonu yazılmamışdı | AD7606 diapazonu **±5 V** (RANGE pini aşağı) | Təhvil qeydlərində ±10 V yazılmışdı; sxem və kod ±5 V işlədir |
| 1, 11, Əlavə A | Sxem Rev B.2, proqram v0.9.3 | Sxem Rev B.3, proqram v0.9.4; yeni açıq məsələlər 12, 13 | v0.9.4-də bias yoxlaması və `dyn.iepe_*` parametrləri var |

**Rev C → Rev C.1 (10 dek 2026)**


| § | Rev C-də | Rev C.1-də | Səbəb |
|---|---|---|---|
| 6.2.1 | ET-36: −0.02 V-dan aşağı = qırıq tel | **30 V-dan aşağı = qırıq tel, batareya çıxarılıb və ya qoruyucu yanıb** (live zero). −0.02 V-dan aşağı = AMC1311B-nin qidası itib. Yeni parametr: `batt.broken_below_v` | Bölücünün teli qırılanda ADC mənfi yox, 0 V göstərir. Rev C-də bu, sağlam 0 V kimi görünürdü |
| 6.6.1 | /PRE üzərində açılış RC-si | Əlavə: qida verilən kimi WDT_OK yüksək (high) oxunmalıdır | U3 açılışda WDO-nu RC-dən uzun müddət aşağıda saxlasa, latch elə əvvəldən işə düşmüş halda başlayır |
| 7.5 | "Kick-i bench firmware ilə dayandır", "konsol göstərir…" | Bench əmri **`wdt trip`**, DO_EN_HW-yə osilloqraf, keçdi/keçmədi şərtləri ayrıca yazılıb | Bench firmware-də belə əmr yox idi, konsolla əlaqəsi də yoxdur; 57–69 ms-i gözlə görmək olmur |
| 1, 11 | Proqram v0.9.2 | Proqram v0.9.3; yeni açıq məsələ 11 | v0.9.3-də `wdt trip` və ET-36 live zero var |

### 0.3 Burada qeydə alınan qərarlar

Bunlar 10–15 dekabr sxem yoxlamalarından (Rev B → B.1 → B.2 → B.3 → B.4 → B.5), Rev C ilə C.1-in, v0.9.4 proqramının yoxlanmasından və v0.9.5-in kənar yoxlamasından çıxıb. Artıq sxemdə və proqramdadır.

1. Watchdog vaxtı 10 ms yox, 57–69 ms. TPS3431 daha qısa ola bilmir: onun ən kiçik CWD-si 100 pF-dir. Bunu qəbul edirik (səbəblər §6.6.2-də).
2. Watchdog latch-i U9 (74LVC1G74 + 74LVC1G08) və PCU qutusunda S2 WDT RESET düyməsi. İşə düşmədən sonra çıxışlar S2 basılana və ya qida kəsilənə qədər sönülü qalır.
3. SET1 = DO_EN: U3 yalnız firmware çıxışlara icazə verdiyi müddətdə izləyir, ona görə yavaş yüklənmə (boot) onu heç vaxt işə salmır.
4. A20-də hər IS pinində cərəyan ölçmə sıxıcısı: BZT52C5V6 zener (SOD-123), 10 kΩ, BAT54S, 100 nF; A20 3.3 V xəttində 680 Ω yükləmə rezistoru (bleeder).
5. A20 / A21 hissələri §6.4 / §6.5-dəki kimidir. BTT6050-1ERA kILIS = 1500, yəni 1.2 kΩ ölçmə rezistorunda volt başına 1.25 A.
6. SPI, I2C və DRDY-də bütün məntiq 3.3 V-dur (Teensy 4.1 5 V-a dözümlü deyil).
7. +5V_REF AFE-S3-ün 6-cı girişində 5:1 bölücü ilə geri oxunur (4:1 olsaydı 1.25 V alınırdı, bu isə ±1.2 V ADC diapazonundan yuxarıdır).
8. AFE-S2 DRDY 38-ci pində ehtiyat kimi, ki bir ADC lövhəsi sıradan çıxsa digərləri dayanmasın.
9. Açılış vəziyyətləri rezistorlarla təyin olunur: CS_EN_S / CS_EN_T-də pull-up; DO_EN, FAST_CONVST, FAST_RST və hər iki servo PWM pinində pull-down.
10. **Live zero (C.1-də gəldi, C.2-də düzəldildi):** sınağı dayandıra bilən analoq kanal heç vaxt sağlam 0 göstərməməlidir ki, 0 həmişə nasazlıq desin (§6.2.1). Bu, 4–20 mA və 0.5–4.5 V sensorlar, ET-36, ZT-40 və NTC-lər üçün doğrudur. İki istisna var: (a) IEPE sensorlar VT-33 və PT-28D AC-coupled-dir; onlar əvəzinə DC bias ilə yoxlanılır (bənd 11). (b) IT-36 (HASS 400-S, OUT − REF diferensial oxunur) həm 0 A-da, həm də qidası itəndə 0 A göstərir. Bu **hələ aşkarlanmır** (§11 məsələ 12).
11. **C.2-də yeni:** IEPE bias oxunuşu (sxem Rev B.3). R70 / R71 (470 kΩ / 100 kΩ 1 % + 100 nF) A18 terminalındakı PT-28D / VT-33 DC bias-ını AD7606-nın 7 / 8-ci girişlərinə (D.6 / D.7) verir. Bias < 3 V = qısa qapanma, > 20 V = qırıq tel. Hər iki hədd sensor datasheet-ləri gələnə qədər placeholder-dir; bölücü nisbəti stenddə ölçülür.
12. **C.3-də yeni:** FAST_CONVST pin 28-də (FlexPWM3_1_B), CS_A0 pin 30-da. Saat (clock) siqnalı verən pin yalnız pinout şəklinə görə yox, Teensy core-un PWM cədvəlinə görə yoxlanmalıdır: firmware indi CONVST PWM pinində deyilsə build olunmur. Pin 29 (CS_A1) pin 28 ilə eyni FlexPWM3 submodule-dadır və adi GPIO kimi qalır.
13. **C.3-də yeni:** A20 bufer icazəsi = NOT DO_EN_HW (U4 74LVC1G04), /OE-də 10 k pull-up. Bu yolda istənilən nasazlıq (DO_EN aşağı, watchdog trip, U4 yoxdur) buferləri və bütün çıxışları söndürür.
14. **C.4-də yeni:** aux kontaktı kontaktorun qapandığını bir dəfə təsdiqlədisə, kontaktor qapalı qalmalıdır. Ön doldurmadan SAFING-ə qədər aux kontaktı `precharge.contactor_confirm_ms` (200 ms; vibrasiyadan gələn daha qısa titrəmə nəzərə alınmır) müddətində açıq qalsa, sınaq abort olunur və PCU həmin kontaktoru daha idarə etmir.
15. **C.4-də yeni:** 24V_AUX-da yalnız HL1, HA1 və boş OUT15 var; bu şini E-stop kəsmir. AUX çıxışına klapan qoşula bilməz. Purge klapanına 24V_VALVE-dakı çıxış lazımdır (A20 lövhəsi və `io.cpp`).
16. **C.4-də yeni (dəyişməyib):** iki motor kanalı CAN_GND vasitəsilə ortaq istinad nöqtəsinə malikdir: hər VESC-in CAN yeri onun batareya mənfisidir. Ortaq CAN şinində VESC-lər belə qoşulur. CAN_GND-dən cərəyan axmır, çünki iki kanalın ikinci bir əlaqəsi yoxdur. İki batareya zənciri siqnal 0 V-a qarşı üzəndir (floating), bir-birinə qarşı yox.

### 0.4 Bu sənədin dəyişmədiyi şeylər

- §1–§4 (nasos gücü, mühərrik, kontroller, batareya) burada yenilənmir. Orada hələ 55 krpm və Lehner mühərriki yazılıb; nasos indi 26 krpm-də işləyir, mühərriki və kontrolleri isə nasos komandası seçir. Nasos komandası mühərriki, kontrolleri və nasos əyrisini göndərəndə bu bölmələr yenilənəcək.
- §5.3–5.5 qüvvədə qalır, Sensor siyahısı Rev A başqa hissə göstərən yerlər istisna olmaqla. Hissə nömrələri və qiymətlər Sensor siyahısı Rev A-dədir.
- §6.7: abort hədləri indi `config/helios1-limits.txt` parametr faylındadır; çoxu hələ müvəqqəti dəyərlərdir. Rev A-dakı 62 krpm həddi indi 30 krpm yuxarı / 22 krpm aşağı həddidir (nasos komandası təsdiqləməlidir).
- §6.6: ES1, SW1–SW3 açarları və KS1, KA1, KV1, KI1 releləri dəyişməyib. §7: W1–W16 kabelləri qalır; W13-ün 7-ci damarı uzaqdan watchdog sıfırlaması üçün təklif olunur (§6.6.3).

## 1. Mənbələr

| Mənbə | Ondan nə götürdük |
|---|---|
| Sensor siyahısı Rev A (11 dek 2026) | Sensor ID-ləri, diapazonlar, hissələr, hansı sensorların ikiqat olduğu. Ən son sensor siyahısıdır və Rev A §5.2-dən üstündür. |
| Naqil sxemi Rev B.5 (15 dek 2026). Pinlər və kanallar Rev B.4-dəki kimidir; B.5 TT-37 NTC qayıdışlarını A5 AGND-yə bağlayır, U2-nin bus tərəfini PS4-dən qidalandırır və DIO_INT pull-up-ını əlavə edir (§0.2). CI netlist-i `channels.cpp`, `pins.h` və `io.cpp` ilə tutuşdurur (`tools/ci/wiring_check.py`, 1351 yoxlama). | Lövhələr, mikrosxemlər, şəbəkələr (net), pin xəritəsi. 11 vərəq. KiCad ERC: Rev B.5-də 0 xəta, 0 xəbərdarlıq (KiCad 10.0.9, 15 dek; hesabat `hardware/wiring/erc/`-dədir). Bütün simvol pinləri passive-dir, ona görə ERC yalnız bağlantıları yoxlayır; pin xəritəsini netlist müqayisəsi (B.4 B.3 ilə: yalnız FAST_CONVST və CS_A0 yerini dəyişib) və `pins.h` yoxlayır. KiCad 7/8/9-da açılır, EasyEDA Pro-ya import olunur. |
| PCU proqramı v0.9.21 (+ 15 dekabrın drayver düzəlişləri) | `firmware/src/pins.h` (pinlər), `common/src/channels.cpp` (kanal siyahısı və DAQ xəritəsi; §5.2-dəki cədvəl ondan `tools/docgen/channel_table.py` ilə yaradılır), `common/include/helios/io.h` (çıxışlar, girişlər), `config/helios1-limits.txt` (parametrlər və hədlər). |
| Datasheet-lər | TI TPS3431 (watchdog vaxtı), Infineon BTT6050-1ERA (kILIS), TI ADS131M08, ADI AD7606, TI ADS1220, ADI MAX31865 və MAX31856, TI AMC1311B. |

## 5.2 Kanal siyahısı (78 kanal)

-1 / -2 və ya A / B ilə bitən teqlər ikiqat sensorun iki ədədidir. İki ədəd müxtəlif ADC lövhələrindədir; yalnız batareya dəsti bütövlükdə AFE-S4-dədir.

**Rol:** İzləmə = yazılır və göstərilir. İdarə = ardıcıllıq (sequence) istifadə edir. Abort = sınağı dayandıra bilər.

**DAQ kodu:** S1–S5 = ADS131M08 lövhəsi və girişi; D = AD7606; L = ADS1220; R = MAX31865; T = MAX31856; HS = impuls girişi; A = Teensy ADC; CAN1 · ESC = VESC-dən; CALC = PCU hesablayır.

<!-- CHANNEL-TABLE:BEGIN AZ -->
| Teq | Ad | Diapazon | Siqnal | DAQ | Rol |
|---|---|---|---|---|---|
| PT-01 | He balonunun təzyiqi | 0 … 400 bar | 4–20 mA | S1.0 | İzləmə |
| TT-02 | He balonunun temperaturu | -50 … 150 °C | PT100 | R.0 | İzləmə |
| PT-03-1 | Tənzimləyici çıxışında təzyiq (1) | 0 … 10 bar | 0.5–4.5 V | S1.6 | İdarə + abort |
| PT-03-2 | Tənzimləyici çıxışında təzyiq (2) | 0 … 10 bar | 0.5–4.5 V | S2.0 | İdarə + abort |
| PT-04 | LOX çəninin təzyiqi | 0 … 10 bar | 4–20 mA | S1.1 | Abort |
| TT-05 | LOX çəninin temperaturu | -200 … 50 °C | PT100 | R.1 | İzləmə |
| LT-06 | LOX çənində səviyyə | 0 … 100 % | Yük hücrəsi | L.0 | Abort |
| LP-06-25 | LOX səviyyəsi, 25 % nöqtəsi | quru / yaş | Nöqtəvi səviyyə | S5.3 | İzləmə |
| LP-06-50 | LOX səviyyəsi, 50 % nöqtəsi | quru / yaş | Nöqtəvi səviyyə | S5.4 | İzləmə |
| LP-06-75 | LOX səviyyəsi, 75 % nöqtəsi | quru / yaş | Nöqtəvi səviyyə | S5.5 | İzləmə |
| LP-06-100 | LOX səviyyəsi, 100 % nöqtəsi | quru / yaş | Nöqtəvi səviyyə | S5.6 | İzləmə |
| PT-07-1 | Yanacaq çəninin təzyiqi (1) | 0 … 10 bar | 0.5–4.5 V | S1.7 | Abort |
| PT-07-2 | Yanacaq çəninin təzyiqi (2) | 0 … 10 bar | 0.5–4.5 V | S2.1 | Abort |
| TT-08 | Yanacaq çəninin temperaturu | -20 … 80 °C | PT100 | R.2 | İzləmə |
| LT-09 | Yanacaq çənində səviyyə | 0 … 100 % | Yük hücrəsi | L.1 | Abort |
| TT-10-1 | LOX nasosu girişində temperatur (1) | -200 … 30 °C | PT100 | R.3 | Abort |
| TT-10-2 | LOX nasosu girişində temperatur (2) | -200 … 30 °C | PT100 | R.4 | Abort |
| PT-11 | LOX nasosu girişində təzyiq | 0 … 10 bar(a) | 4–20 mA | S1.2 | Abort |
| ST-12-1 | LOX nasosunun sürəti (1) | 0 … 40 krpm | İmpuls | HS0 | İdarə + abort |
| ST-12-2 | LOX nasosunun sürəti (2) | 0 … 40 krpm | İmpuls | HS3 | İdarə + abort |
| VT-12-1 | LOX nasosunun vibrasiyası (1) | 0 … 70 g rms | ADXL1001 | D.2 | İdarə + abort |
| VT-12-2 | LOX nasosunun vibrasiyası (2) | 0 … 70 g rms | ADXL1001 | D.3 | İdarə + abort |
| PT-13 | LOX nasosu çıxışında təzyiq | 0 … 60 bar | 4–20 mA | S1.3 | İdarə + abort |
| FT-14 | LOX sərfi (injektor dP-dən) | 0 … 1 L/s | Hesablanır | CALC | İdarə |
| PT-15 | LOX injektoru girişində təzyiq | 0 … 40 bar | 4–20 mA | S1.4 | İzləmə |
| TT-16 | LOX injektoru girişində temperatur | -200 … 30 °C | PT100 | R.5 | İzləmə |
| TT-17 | Yanacaq nasosu girişində temperatur | -20 … 80 °C | PT100 | R.6 | İzləmə |
| PT-18-1 | Yanacaq nasosu girişində təzyiq (1) | 0 … 10 bar(a) | 0.5–4.5 V | S2.2 | Abort |
| PT-18-2 | Yanacaq nasosu girişində təzyiq (2) | 0 … 10 bar(a) | 0.5–4.5 V | S3.0 | Abort |
| ST-19-1 | Yanacaq nasosunun sürəti (1) | 0 … 40 krpm | İmpuls | HS1 | İdarə + abort |
| ST-19-2 | Yanacaq nasosunun sürəti (2) | 0 … 40 krpm | İmpuls | HS4 | İdarə + abort |
| VT-19-1 | Yanacaq nasosunun vibrasiyası (1) | 0 … 70 g rms | ADXL1001 | D.4 | İdarə + abort |
| VT-19-2 | Yanacaq nasosunun vibrasiyası (2) | 0 … 70 g rms | ADXL1001 | D.5 | İdarə + abort |
| PT-20-1 | Yanacaq nasosu çıxışında təzyiq (1) | 0 … 60 bar | 0.5–4.5 V | S2.3 | İdarə + abort |
| PT-20-2 | Yanacaq nasosu çıxışında təzyiq (2) | 0 … 60 bar | 0.5–4.5 V | S3.1 | İdarə + abort |
| FT-21-1 | Yanacaq sərfi (1) | 0 … 1.67 L/s | İmpuls | HS2 | İdarə |
| FT-21-2 | Yanacaq sərfi (2) | 0 … 1.67 L/s | İmpuls | HS5 | İdarə |
| PT-22 | Soyutma köynəyi girişində təzyiq | 0 … 60 bar | 0.5–4.5 V | S2.5 | İzləmə |
| TT-23 | Soyutma köynəyi girişində temperatur | 0 … 300 °C | K tipli termocüt | T.0 | İzləmə |
| TT-24 | Soyutma köynəyinin ortasında temperatur | 0 … 300 °C | K tipli termocüt | T.1 | İzləmə |
| PT-25 | Soyutma köynəyi çıxışında təzyiq | 0 … 40 bar | 0.5–4.5 V | S2.6 | İzləmə |
| TT-26-1 | Soyutma köynəyi çıxışında temperatur (1) | 0 … 300 °C | K tipli termocüt | T.2 | Abort |
| TT-26-2 | Soyutma köynəyi çıxışında temperatur (2) | 0 … 300 °C | K tipli termocüt | T.3 | Abort |
| PT-27 | Yanacaq injektor kollektorunda təzyiq | 0 … 40 bar | 0.5–4.5 V | S2.7 | İzləmə |
| PT-28 | Kamera təzyiqi (statik) | 0 … 40 bar(a) | 4–20 mA | S1.5 | İdarə + abort |
| PT-28D | Kamera təzyiqi, dinamik (rms, FS 69 bar pk) | 0 … 69 bar rms | IEPE | D.0 | İzləmə |
| PT-29-1 | Kamera təzyiqi, ehtiyat (1) | 0 … 40 bar(a) | 0.5–4.5 V | S2.4 | İdarə + abort |
| PT-29-2 | Kamera təzyiqi, ehtiyat (2) | 0 … 40 bar(a) | 0.5–4.5 V | S3.2 | İdarə + abort |
| TT-30 | Kamera divarının temperaturu | 0 … 600 °C | K tipli termocüt | T.4 | İzləmə |
| TT-31-1 | Boğaz divarının temperaturu (1) | 0 … 900 °C | K tipli termocüt | T.5 | Abort |
| TT-31-2 | Boğaz divarının temperaturu (2) | 0 … 900 °C | K tipli termocüt | T.6 | Abort |
| TT-32 | Ucluq (nozzle) divarının temperaturu | 0 … 900 °C | K tipli termocüt | T.7 | İzləmə |
| VT-33 | İnjektor başlığının vibrasiyası (rms, FS 500 g pk) | 0 … 350 g rms | IEPE | D.1 | Abort |
| WT-34 | Dartı qüvvəsi | 0 … 4.9 kN | Yük hücrəsi | L.2 | İzləmə |
| IT-35-1 | Alışdırıcı cərəyanı (1) | 0 … 20 A | Hall ACS724 | S3.3 | İdarə |
| IT-35-2 | Alışdırıcı cərəyanı (2) | 0 … 20 A | Hall ACS724 | S5.2 | İdarə |
| IT-36-1A | Batareya 1 cərəyanı A (LOX nasosu) | 0 … 400 A | Hall HASS 400-S | S4.0 | İdarə + abort |
| IT-36-1B | Batareya 1 cərəyanı B (LOX nasosu) | 0 … 400 A | Hall HASS 400-S | S4.4 | İdarə + abort |
| IT-36-2A | Batareya 2 cərəyanı A (yanacaq nasosu) | 0 … 400 A | Hall HASS 400-S | S4.2 | İdarə + abort |
| IT-36-2B | Batareya 2 cərəyanı B (yanacaq nasosu) | 0 … 400 A | Hall HASS 400-S | S4.6 | İdarə + abort |
| ET-36-1A | Batareya 1 gərginliyi A (LOX nasosu) | 0 … 50.4 V | Bölücü + AMC1311B | S4.1 | İdarə + abort |
| ET-36-1B | Batareya 1 gərginliyi B (LOX nasosu) | 0 … 50.4 V | Bölücü + AMC1311B | S4.5 | İdarə + abort |
| ET-36-2A | Batareya 2 gərginliyi A (yanacaq nasosu) | 0 … 50.4 V | Bölücü + AMC1311B | S4.3 | İdarə + abort |
| ET-36-2B | Batareya 2 gərginliyi B (yanacaq nasosu) | 0 … 50.4 V | Bölücü + AMC1311B | S4.7 | İdarə + abort |
| TT-37-1 | Batareya bloku 1 temperaturu | -20 … 80 °C | NTC 10 k | A0 | Abort |
| TT-37-2 | Batareya bloku 2 temperaturu | -20 … 80 °C | NTC 10 k | A1 | Abort |
| TT-37-3 | Batareya bloku 3 temperaturu | -20 … 80 °C | NTC 10 k | A2 | Abort |
| TT-37-4 | Batareya bloku 4 temperaturu | -20 … 80 °C | NTC 10 k | A3 | Abort |
| TT-38-1 | LOX mühərrik kontrollerinin temperaturu (1) | -20 … 120 °C | NTC 10 k | S5.0 | Abort |
| TT-38-2 | LOX mühərrik kontrollerinin temperaturu (2) | -20 … 120 °C | NTC 10 k | S3.4 | Abort |
| TT-38-CAN | LOX kontrollerinin temperaturu (VESC) | -20 … 120 °C | VESC CAN | CAN1 · ESC 1 | İzləmə |
| TT-39-1 | Yanacaq mühərrik kontrollerinin temperaturu (1) | -20 … 120 °C | NTC 10 k | S5.1 | Abort |
| TT-39-2 | Yanacaq mühərrik kontrollerinin temperaturu (2) | -20 … 120 °C | NTC 10 k | S3.5 | Abort |
| TT-39-CAN | Yanacaq kontrollerinin temperaturu (VESC) | -20 … 120 °C | VESC CAN | CAN1 · ESC 2 | İzləmə |
| BUS-1 | Kontroller 1 şin gərginliyi | 0 … 60 V | VESC CAN | CAN1 · ESC 1 | İdarə |
| BUS-2 | Kontroller 2 şin gərginliyi | 0 … 60 V | VESC CAN | CAN1 · ESC 2 | İdarə |
| ZT-40-1 | TVC servo 1 mövqeyi | -10 … 10 ° | Potensiometr | S3.7 | İdarə |
| ZT-40-2 | TVC servo 2 mövqeyi | -10 … 10 ° | Potensiometr | S5.7 | İdarə |
<!-- CHANNEL-TABLE:END -->

- FT-14-ün sərfölçəni yoxdur: PCU onu LOX injektorundakı təzyiq düşküsündən hesablayır.
- PT-28D kamera təzyiqinin sürətli (AC) hissəsinin rms-idir, yanma qeyri-sabitliyi üçün. Statik təzyiq deyil.
- Kamera təzyiqi: PT-28, PT-29-1 və PT-29-2 üç müxtəlif ADC-dədir (S1, S2, S3) və "3-dən 2" səsvermə (median) ilə seçilir. PT-28 mütləq (absolute) sensor olmalıdır (Keller PAA-21Y).
- Vibrasiya kanalları bir telemetriya pəncərəsi üzrə g rms göstərir, ona görə diapazonları 0-dan başlayır.
- ST diapazonu 26 krpm iş nöqtəsi ətrafında 0–40 krpm-dir.

### 5.2.1 DAQ xəritəsi (lövhə × giriş)

| Lövhə | .0 | .1 | .2 | .3 | .4 | .5 | .6 | .7 |
|---|---|---|---|---|---|---|---|---|
| AFE-S1 (A11) | PT-01 | PT-04 | PT-11 | PT-13 | PT-15 | PT-28 | PT-03-1 | PT-07-1 |
| AFE-S2 (A12) | PT-03-2 | PT-07-2 | PT-18-1 | PT-20-1 | PT-29-1 | PT-22 | PT-25 | PT-27 |
| AFE-S3 (A13) | PT-18-2 | PT-20-2 | PT-29-2 | IT-35-1 | TT-38-2 | TT-39-2 | +5V_REF | ZT-40-1 |
| AFE-S4 (A16), diferensial | IT-36-1A | ET-36-1A | IT-36-2A | ET-36-2A | IT-36-1B | ET-36-1B | IT-36-2B | ET-36-2B |
| AFE-S5 (A17) | TT-38-1 | TT-39-1 | IT-35-2 | LP-06-25 | LP-06-50 | LP-06-75 | LP-06-100 | ZT-40-2 |
| AD7606 (A10) | PT-28D | VT-33 | VT-12-1 | VT-12-2 | VT-19-1 | VT-19-2 | PT-28D bias | VT-33 bias |
| ADS1220 LC1–3 | LT-06 | LT-09 | WT-34 | — | — | — | — | — |
| MAX31865 × 7 | TT-02 | TT-05 | TT-08 | TT-10-1 | TT-10-2 | TT-16 | TT-17 | — |
| MAX31856 × 8 | TT-23 | TT-24 | TT-26-1 | TT-26-2 | TT-30 | TT-31-1 | TT-31-2 | TT-32 |

- S3.6 kanal deyil: o, +5V_REF-i oxuyur ki, ratiometrik sensorlar, potensiometrlər və NTC-lər düzəldilə bilsin.
- İmpuls girişləri: HS0 ST-12-1, HS1 ST-19-1, HS2 FT-21-1, HS3 ST-12-2, HS4 ST-19-2, HS5 FT-21-2. Teensy A0–A3: TT-37-1…4.
- 3 naqilli RTD-lər: R.0, R.2, R.6; qalanları 4 naqillidir.

## 6.2 Kanal balansı

| Blok | Qurğu | Sürət | İstifadə | Siqnallar |
|---|---|---|---|---|
| AFE-S1 (A11) | ADS131M08 | 4 kSPS | 8/8 | 8 təzyiq |
| AFE-S2 (A12) | ADS131M08 | 4 kSPS | 8/8 | 8 təzyiq |
| AFE-S3 (A13) | ADS131M08 | 4 kSPS | 8/8 | 3 təzyiq, IT-35-1, TT-38-2, TT-39-2, +5V_REF geri oxunması, ZT-40-1 |
| AFE-S4 (A16) | ADS131M08, diferensial | 4 kSPS | 8/8 | Batareya cərəyanları və gərginlikləri, hər zəncirdə A və B |
| AFE-S5 (A17) | ADS131M08 | 4 kSPS | 8/8 | TT-38-1, TT-39-1, IT-35-2, LP-06 × 4, ZT-40-2 |
| A10 | AD7606 | 20 kSPS | 8/8 | PT-28D, VT-33, VT-12 × 2, VT-19 × 2, IEPE bias × 2 |
| LC1–LC3 | 3 × ADS1220 | 20 SPS | 3/3 | LT-06, LT-09, WT-34 |
| RTD | 7 × MAX31865 | ≈ hər 72 ms | 7/7 | 7 × PT100 |
| TC | 8 × MAX31856 | ≈ hər 72 ms | 8/8 | 8 × K tipli |
| İmpuls | Teensy taymerləri, A21 komparatorları | hər impulsda | 6/6 | ST-12 × 2, ST-19 × 2, FT-21 × 2 |
| Teensy ADC | A0–A3, A6, A7 | — | 6 | TT-37-1…4; 24 V və 5 V monitorları (bölücülər A5-dədir) |
| CAN1 | 2 × VESC | — | — | Şin gərginliyi, kontroller temperaturu, sürət |
| A20 | 16 × 24 V high-side | — | 15/16 | §6.4 |
| A21 | 24 V girişlər | — | 11/16 | §6.5 |

- Beş ADS131M08 bir 8.192 MHz takt generatorunu (Y1) və bir SYNC xəttini (pin 8) bölüşür, ona görə 40 girişin hamısı eyni anda ölçülür.
- 18 yavaş mikrosxem (ADS1220, MAX31865, MAX31856) SPI1-i bölüşür. Hər 4 ms-də bir mikrosxem oxunur, yəni hər biri təxminən 72 ms-də bir oxunur.
- ADS131M08 və AD7606-nın boş girişi yoxdur. Boş qalanlar: 1 çıxış (OUT15), A21-də 5 giriş.

### 6.2.1 Giriş pillələri (dəyərlər sensor tərəfindədir)

| Siqnal | Giriş dövrəsi | Nasazlığın aşkarlanması |
|---|---|---|
| 4–20 mA | 56 Ω şunt (21 mA = 1.18 V), 30 mA PTC + BAV99 | < 3.6 mA qırıq tel, > 21 mA qısa qapanma |
| 0.5–4.5 V ratiometrik | 4:1 bölücü (30.0k / 10.0k, 0.1 %), 1 k / 100 nF filtr | Ölçülmüş +5V_REF-ə bölünür; < 0.25 V və ya > 4.75 V = nasazlıq |
| +5V_REF geri oxunması (S3.6) | 5:1 bölücü (40.0k / 10.0k) → 1.0 V | 5 V-un ±5 %-i daxilində etibarlıdır |
| IT-36 HASS 400-S | Diferensial giriş, bölücü 0.5 | ADC hər iki tərəfə doyubsa = qırıq tel. **Qida itəndə 0 A göstərir: aşkarlanmır** (§11 məsələ 12) |
| IT-35 ACS724 | 4:1 bölücü | < 0.1 V və ya > 4.9 V = nasazlıq |
| ET-36 batareya gərginliyi | 49.0k / 1.00k (× 0.02) + AMC1311B izolyasiya gücləndiricisi. Batareyanı **qoruyucudan sonra, K1-dən əvvəl** ölçür | **< 30 V = qırıq tel, batareya çıxarılıb və ya qoruyucu yanıb** (live zero, `batt.broken_below_v`); ADC-də < −0.02 V = AMC1311B-nin qidası itib; doyma = qısa qapanma |
| TT-38 / TT-39 NTC | +5V_REF-ə 10 k pull-up, 4:1 bölücü | Açıq dövrə aşkarlanır |
| ZT-40 potensiometr | 0.5 V = −10°, 4.5 V = +10° | < 0.1 V və ya > 4.9 V = nasazlıq |
| LP-06 nöqtəvi səviyyə | 100 µA-də 1N4148 diodu | ≥ 0.80 V-da yaş |
| AD7606 | ±5 V diapazon. IEPE (PT-28D, VT-33) A18 vasitəsilə (4 mA, 24 V, AC-coupled çıxış), ADXL1001 (VT-12, VT-19), 20 kSPS | 50 ms üzrə rms, hər 10 ms-də yeni dəyər; ADXL DC səviyyəsi 0.5–4.5 V-dan kənardırsa = nasazlıq; istənilən giriş tam şkalada = qısa qapanma. Full-scale **pik**-dir: PT-28D 69 bar pk, VT-33 500 g pk (§11 məsələ 14) |
| IEPE bias oxunuşu (D.6, D.7) | R70 / R71: A18 terminalından 470 kΩ / 100 kΩ 1 % + 100 nF. AD7606-nın 1 MΩ girişi ilə nisbət ≈ 0.162 olur (24 V → 3.9 V); parametr `dyn.iepe_bias_divider`, **stenddə ölç**. 4 mA mənbəyə yük < 20 µA | Bias < 3 V = qısa qapanma, > 20 V = qırıq tel (açıq giriş 24 V compliance-də, ≈ 22–23 V-da durur). Sensor datasheet-ləri gələnə qədər **PLACEHOLDER** (`dyn.iepe_short_below_v`, `dyn.iepe_open_above_v`); tipik bias 8–12 V |
| ADS1220 | Körpü, gücləndirmə 128, ratiometrik | Səviyyə boş / dolu mV/V-dən; dartı sıfırdan |
| TT-37 NTC | A5-də 3.3 V-a 10 k pull-up, qayıdış A5 AGND-yə | Açıq dövrə və qısa qapanma aşkarlanır |

> **Live zero — niyə sağlam ölçü heç vaxt 0 olmamalıdır.** Sağlam sensor 0 göstərə bilirsə, qırıq tel də 0 göstərir və heç kim fərqinə varmır. Təzyiq ötürücülərində 4–20 mA-nı məhz buna görə seçmişik: 4 mA = 0 bar, 0 mA = qırıq tel. 0.5–4.5 V sensorlarda da eyni fikirdir: 0.25 V-dan aşağı = nasazlıq. ET-36 öz "live zero"-sunu batareyanın özündən alır. Bölücü qoruyucudan sonra və K1-dən əvvəl qoşulub, ona görə həmişə batareyanı görür; sağlam 12S batareya 36–50.4 V olur. 30 V-dan aşağı ölçü nasazlıqdır: bölücünün teli qırılıb, batareya çıxarılıb və ya qoruyucu yanıb. PCU kanalı "Broken wire" (qırıq tel) kimi işarələyir və kanal yenidən sağlam oxunana qədər FIRE əmrini qəbul etmir. Rev C-də ET-36-nın qırıq teli sağlam 0 V kimi görünürdü.

> **Live zero olmayan yerlər.** IEPE sensor AD7606-ya yalnız AC siqnal göndərir, ona görə kəsik kabel sakit mühərrik kimi 0 g rms göstərir. Sxem Rev B.3-dən bəri PCU sensorun DC bias-ını da oxuyur: sağlam olanda təxminən 8–12 V, kabel qısa qapananda 0 V-a yaxın, açıq olanda təxminən 22–23 V. 3–20 V-dan kənarda kanal "Short" və ya "Broken wire" kimi işarələnir, VT-33 (abort kanalı) isə FIRE-ı bloklayır. IT-36 hələ istisnadır: onun çıxışı OUT − REF fərqidir, bu da həm 0 A-da, həm də sensorun qidası olmayanda 0 olur (§11 məsələ 12).

## 6.3 PCU-nun pin xəritəsi (son variant)

Bu xəritə son variantdır. `firmware/src/pins.h` və sxemin PCU vərəqi ilə eynidir. Pin yalnız hər üç yerdə birlikdə dəyişə bilər. Son sütunda **qalın** = Rev A-dan bəri dəyişib.

| Teensy pini | Siqnal | Hara gedir | Rev A-da |
|---|---|---|---|
| 0 / 1 | CAN2 RX / TX (CRX2 / CTX2) | S1 üçün ehtiyatda (TVC aktuatorları). İstifadə olunmur | eyni |
| 2, 3, 4 | HS0, HS1, HS2 | İmpuls: ST-12-1, ST-19-1, FT-21-1 | eyni |
| 5 | WDT_KICK | U3 watchdog girişi | eyni |
| 6 | DO_EN | U9 Q ilə AND qapısı → DO_EN_HW; U3 SET1. 10 k pull-down | **eyni pin, indi həm də SET1** |
| 7 | SERVO1_PWM | TVC servo 1, 50 Hz. 10 k pull-down | **boş** |
| 8 | ADC_SYNC | AFE-S1…S5-in SYNC/RESET-i | eyni |
| 9 | DRDY_F | AD7606 BUSY | **DRDY AFE-F** |
| 10 | CS_F | AD7606 chip select | **CS AFE-F** |
| 11 / 12 / 13 | SPI0 MOSI / MISO / SCK | Yalnız AD7606 (MOSI qoşulmayıb) | **AFE-F idi** |
| 14–17 | A0–A3 | Batareya NTC-ləri TT-37-1…4, 3.3 V-a 10 k pull-up, qayıdış A5 AGND-yə (pin 45) | eyni |
| 18 / 19 | I2C SDA / SCL | A20 və A21, 400 kHz, 2.2 k pull-up | eyni |
| 20 / 21 | A6 / A7 | MON_24V / MON_5V (diaqnostika, bölücülər A5-dədir) | eyni |
| 22 / 23 | CAN1 TX / RX | İzolyasiyalı transiver U2 (bus tərəfi PS4-dən) → VESC 1 (id 1), VESC 2 (id 2) | eyni |
| 24 | DIO_INT | A21 TCA9555 kəsilməsi (interrupt), aktiv aşağı, 10 k pull-up | eyni |
| 25 | SERVO2_PWM | TVC servo 2, 50 Hz. 10 k pull-down | **boş** |
| 26 / 27 / 39 | SPI1 MOSI / SCK / MISO | Bütün yavaş və orta mikrosxemlər, U5, U6 vasitəsilə | eyni |
| 28 | FAST_CONVST | AD7606 çevirmə, hardware PWM 20 kHz (FlexPWM3_1_B). 10 k pull-down | **RTD_A0** |
| 29 | CS_A1 | U5, U6 dekoderlərinin ünvanı. Adi GPIO (pin 28 ilə eyni FlexPWM3_1-dədir) | **RTD_A1** |
| 30 | CS_A0 | U5, U6 dekoderlərinin ünvanı. Bu pində PWM yoxdur | **boş** |
| 31 | FAST_RST | AD7606 sıfırlama, aktiv yüksək. 10 k pull-down | **boş** |
| 32 | CS_A2 | U5, U6 dekoderlərinin ünvanı | **RTD_A2** |
| 33 | HS5 | İmpuls: FT-21-2 | **DRDY AFE-T** |
| 34 | DRDY_S | AFE-S1 məlumat hazırdır | DRDY AFE-S (ümumi) |
| 35 | CS_EN_T | U5-in enable-i (RTD, TC). 10 k pull-up | **CS AFE-T** |
| 36, 37 | HS3, HS4 | İmpuls: ST-12-2, ST-19-2 | **CS AFE-S3, AFE-S2** |
| 38 | DRDY_S2 | AFE-S2 məlumat hazırdır (ehtiyat) | **CS AFE-S1** |
| 40 | CS_A3 | U5, U6 dekoderlərinin ünvanı | **boş** |
| 41 | CS_EN_S | U6-nın enable-i (AFE-S, ADS1220). 10 k pull-up | **boş** |
| Ethernet | 100BASE-TX | Magjack → media çevirici → optik kabel | eyni |
| SDIO | microSD | Yerli jurnal (log) | eyni |

### 6.3.1 Chip select, I2C və CAN

- SPI1 chip select: 4 bitlik ünvanı CS_A0…A3-ə yaz, sonra CS_EN_S (U6) və ya CS_EN_T (U5) xəttini aşağı çək. U5 və U6 74HC154 4-dən-16-ya dekoderlərdir. Eyni anda yalnız bir qurğu seçilir.
- U6: Y0–Y4 AFE-S1…S5, Y5–Y7 ADS1220 LC1…LC3. U5: Y0–Y6 MAX31865 R.0…R.6, Y7–Y14 MAX31856 T.0…T.7.
- I2C ünvanları: A20 TCA9555 0x20, ADS7828 0x48 və 0x49; A21 TCA9555 0x21.
- CAN1, 500 kbit/s: hər iki VESC bir şindədir, VESC 1 (LOX) id 1, VESC 2 (yanacaq) id 2. U2-nin bus tərəfini VESC yox, A5-dəki PS4 (izolyasiyalı 5 V → 5 V) qidalandırır: hər VESC tək başına cavab verir. CAN2 S1 üçün boş qalır.

## 6.4 Çıxışlar (A20 lövhəsi)

Çıxış xəritəsi Rev A ilə eynidir. Yeni olan onun arxasındakı aparat hissəsidir.

| Kanal | Yük | Nədir | Qida qrupu | Qidasız halda |
|---|---|---|---|---|
| OUT0 | V10 | LOX əsas klapanı | 24V_VALVE | bağlı |
| OUT1 | V15 | Yanacaq əsas klapanı | 24V_VALVE | bağlı |
| OUT2 | V8 | LOX çəni çıxış klapanı | 24V_VALVE | bağlı |
| OUT3 | V13 | Yanacaq çəni çıxış klapanı | 24V_VALVE | bağlı |
| OUT4 | V11 | LOX soyutma (chill-down) klapanı | 24V_VALVE | bağlı |
| OUT5 | V1 | He təcrid klapanı | 24V_VALVE | bağlı |
| OUT6 | V4 | LOX çəni ventilyasiyası (qida var = bağlı) | 24V_VALVE | açıq |
| OUT7 | V6 | Yanacaq çəni ventilyasiyası (qida var = bağlı) | 24V_VALVE | açıq |
| OUT8 | E1 | Alışdırıcı qığılcım bloku | 24V_IGN | sönülü |
| OUT9 | K1 | Əsas kontaktor, PU1 kanalı | 24V_ARM | açıq |
| OUT10 | K2 | Əsas kontaktor, PU2 kanalı | 24V_ARM | açıq |
| OUT11 | KP1 | İlkin yükləmə (pre-charge) relesi, PU1 kanalı | 24V_ARM | açıq |
| OUT12 | KP2 | İlkin yükləmə (pre-charge) relesi, PU2 kanalı | 24V_ARM | açıq |
| OUT13 | HL1 | İşıq siqnalı (mayak) | 24V_AUX | sönülü |
| OUT14 | HA1 | Sirena | 24V_AUX | sönülü |
| OUT15 | — | Boş. **E-stop kəsmir: ona klapan qoşulmamalıdır** | 24V_AUX | — |

### 6.4.1 Aparat hissəsi

- Zəncir: U1 TCA9555 (I2C 0x20) → U2, U3 74HCT541 buferləri → 16 × BTT6050-1ERA (Infineon PROFET+ 24 V, hər mikrosxemdə bir kanal, öz IS pini). Hər IN-də 10 k pull-down; DEN 10 k ilə yüksəyə bağlanıb.
- Bufer icazəsi (sxem Rev B.4): 74HCT541-in /OE-si aktiv-LOW-dur, ona görə onu U4 74LVC1G04 vasitəsilə **NOT DO_EN_HW** idarə edir, /OE-də 10 k pull-up var. DO_EN_HW yüksək → /OE aşağı → buferlər TCA9555-in səviyyələrini ötürür. DO_EN_HW aşağı (DO_EN aşağı, watchdog trip, U9 latch, PCU sönülü) → /OE yüksək → buferlər Hi-Z → 10 k pull-down-lar hər BTT6050 IN-i aşağıda saxlayır → bütün çıxışlar sönür. U4 yoxdursa və ya çıxışı açıqdırsa → pull-up /OE-ni yüksəkdə saxlayır → hamısı sönülü.
- Cərəyanın geri oxunması: IS → 0 V-a 1.2 kΩ 0.1 % → 2 × ADS7828 (Vref 2.5 V). kILIS = 1500 tipik, yəni volt başına 1.25 A (`io.is_amps_per_volt` parametri). Səpələnmə böyükdür (50 mA ətrafında təxminən ±50 %), ona görə geri oxunma dəqiq cərəyanı yox, "yük var / qırıqdır / nasazlıq" vəziyyətini göstərir. "Open load" (200 ms yanılı, 20 mA-dan az) yalnız cərəyan çəkə bilən çıxış üçün bildirilir: DO_EN watchdog latch-i tərəfindən saxlanmayıb və onun qida açarı açıqdır (E-stop zənciri və VALVES / IGNITER / ARM, A21-də oxunur).
- Sıxıcı niyə lazımdır: açarın nasazlığında IS pini 6–40 mA verir. 1.2 kΩ-da bu 7–48 V edir və ADS7828-i yandırar.
- Hər kanalda sıxıcı: 0 V-a BZT52C5V6 zener (SOD-123, 370–500 mW; alternativ MMSZ5232B), sonra ardıcıl 10 kΩ, 3.3 V / 0 V-a BAT54S və ADC girişində 100 nF. Nasazlıqda zener davamlı olaraq təxminən 35 mA × 5.6 V ≈ 0.20 W daşıyır; SOT-23 korpuslu hissə (250 mW) öz həddinə çox yaxın idi.
- A20 3.3 V xəttində 680 Ω yükləmə rezistoru: sıxıcıların xəttə vurduğu 3.7 mA-a qədər cərəyanı LDO özü uda bilmir.
- Klapan tipləri S3 klapan siyahısını göndərənə qədər fərziyyədir: əsas klapanlar qidasız bağlı, ventilyasiyalar qidasız açıq, hər sarğı ən çox 15 W.

## 6.5 Girişlər (A21 lövhəsi)

24 V girişlər ISO1212 izolyasiyalı giriş mikrosxemlərindən keçib TCA9555-ə (I2C 0x21) gedir; onun INT xətti 24-cü pinə gedir. Altı impuls sensoru TLV3201 komparatorlarından keçir, onlar Teensy taymer pinlərinə təmiz 3.3 V cəbhələr verir.

| Kanal | Siqnal | Aktiv olanda mənası |
|---|---|---|
| IN0 | ZSO-10 | LOX əsas klapanı açıqdır |
| IN1 | ZSC-10 | LOX əsas klapanı bağlıdır |
| IN2 | ZSO-15 | Yanacaq əsas klapanı açıqdır |
| IN3 | ZSC-15 | Yanacaq əsas klapanı bağlıdır |
| IN4 | K1 aux | K1 kontaktoru qapalıdır |
| IN5 | K2 aux | K2 kontaktoru qapalıdır |
| IN6 | 24V_SAFE | Qəza dayanması (E-stop) zənciri sağlamdır |
| IN7 | 24V_ARM | ARM açarı yanılıdır |
| IN8 | 24V_VALVE | VALVES açarı yanılıdır |
| IN9 | 24V_IGN | IGNITER açarı yanılıdır |
| IN10 | WDT_OK | Yeni. U9 latch-inin Q çıxışı. Yüksək = watchdog qaydasındadır, aşağı = işə düşüb. 3.3 V məntiq (optosuz), 10 k pull-down, yəni kəsilmiş tel "işə düşüb" kimi oxunur |
| HS0 · pin 2 | ST-12-1 | LOX nasosunun sürəti (1) |
| HS1 · pin 3 | ST-19-1 | Yanacaq nasosunun sürəti (1) |
| HS2 · pin 4 | FT-21-1 | Yanacaq sərfi (1) |
| HS3 · pin 36 | ST-12-2 | LOX nasosunun sürəti (2), yeni |
| HS4 · pin 37 | ST-19-2 | Yanacaq nasosunun sürəti (2), yeni |
| HS5 · pin 33 | FT-21-2 | Yanacaq sərfi (2), yeni |

26 krpm-də və hər dövrdə bir impulsla sürət sensoru təxminən 433 Hz verir; bu, komparatorlar və taymerlər üçün çox rahat bir tezlikdir. Sürət son 5 periodun medianıdır: iki həqiqi kənar arasındakı bir küy kənarı (iki qısa period) onu dəyişmir; həqiqi dəyişiklik 3 perioddan sonra görünür (26 krpm-də təxminən 7 ms).

**K1 / K2 aux (IN4, IN5).** Ön doldurma zamanı hər kontaktor yandırıldıqdan sonra 200 ms ərzində qapandığını bildirməlidir. Bundan sonra PCU izləməyə davam edir: aux kontaktı 200 ms (`precharge.contactor_confirm_ms`) açıq qalsa, sınaq abort olunur (START / MAINSTAGE-də hot abort) və həmin kontaktor daha idarə olunmur, yəni boş ESC kondensatorlarına yenidən qapana bilməz. Daha qısa açılmalar (vibrasiyadan titrəmə) nəzərə alınmır.

## 6.6 Sərt naqilli təhlükəsizlik zənciri və watchdog

| Operator açarı | Rele | Şin | Açılanda nə qidasız qalır |
|---|---|---|---|
| ES1 qəza dayanması (NC, W13 ilə) | KS1 | 24V_SAFE | Aşağıdakıların hamısı: kontaktorlar, klapanlar, alışdırıcı |
| SW1 ARM açarı | KA1 | 24V_ARM | K1, K2, KP1, KP2 sarğıları: mühərrikə güc getmir |
| SW2 VALVES | KV1 | 24V_VALVE | 8 klapanın hamısı: əsas klapanlar bağlanır, ventilyasiyalar açılır |
| SW3 IGNITER | KI1 | 24V_IGN | Qığılcım bloku |
| Watchdog U3 + latch U9 | — | DO_EN_HW | 1 kHz dövrü 57–69 ms dayanarsa, bütün 16 çıxış. S2 WDT RESET və ya qidanın kəsilməsinə qədər sönülü qalır |

- Proqram əmri yalnız uyğun açar yanılı olanda işləyir: A20 V_ARM, V_VALVE və V_IGN-i bu relelərdən alır.
- Kəsilmiş kabel təhlükəsizdir: W13 kəsilsə və ya çıxarılsa, KS1 düşür və stend təhlükəsiz vəziyyətə keçir.
- Əmr və abort yolunun heç bir yerində simsiz əlaqə yoxdur.

### 6.6.1 Watchdog necə işləyir

![Şəkil 1 — Watchdog yolu (PCU vərəqi). Qırmızı: proqram olmadan çıxışları söndürən yol.](fig_watchdog_AZ.png)

1. Firmware hər 1 ms dövrünün sonunda WDT_KICK-i (pin 5) bir dəfə dəyişdirir, heç vaxt taymer kəsilməsindən yox (dövr donanda kəsilmə işləməyə davam edir).
2. U3 CWD = 100 pF C0G olan TPS3431-dir: gözləmə vaxtı 57–69 ms (tipik 63 ms). SET1 = DO_EN, yəni U3 yalnız firmware çıxışlara icazə verdiyi müddətdə izləyir. SET1 çipin yeganə rejim pinidir (SET0 yoxdur; EN +3V3_PCU-ya bağlıdır, ENOUT istifadə olunmur).
3. 57–69 ms ərzində cəbhə yoxdursa → WDO aşağı düşür → U9 latch-ini sıfırlayır (74LVC1G74, D və CLK 0 V-a bağlıdır): Q = 0.
4. DO_EN_HW = DO_EN AND Q (74LVC1G08) aşağı düşür → A20 bütün çıxışları söndürür: əsas klapanlar bağlanır, ventilyasiyalar açılır, kontaktorlar açılır, alışdırıcı sönür.
5. WDO təxminən 200 ms sonra özü buraxır; U9 isə buraxmır. Latch olmasaydı, donmuş dövr klapanları hər bir neçə yüz ms-dən bir açıb-bağlayardı.
6. Q həm də A21 IN10-a (WDT_OK) gedir. Firmware bunu görür, DO_EN-i aşağıda saxlayır, gedən sınağı dayandırır (abort) və ARM-ı qəbul etmir. Konsol "Watchdog latched" göstərir.
7. Qida veriləndə /PRE üzərindəki RC (100 kΩ / 1 µF) Q = 1 edir, yəni stend latch buraxılmış halda başlayır. Çıxışlar yenə də firmware DO_EN-i qaldırana qədər sönülü qalır. **Bench-də yoxla (§7.5 addım 7):** qida verilən kimi WDT_OK yüksək oxunmalıdır. Aşağı oxunursa, U3 açılışda WDO-nu RC-dən uzun müddət aşağıda saxlayır və RC uzadılmalıdır.

### 6.6.2 Niyə 10 ms yox, 57–69 ms

- TPS3431-in gözləmə vaxtı tWD ≈ 77.4 × CCWD[nF] + 55 ms-dir. 100 pF bu hissənin icazə verdiyi ən kiçik kondensatordur, ona görə ən qısası təxminən 57 ms-dir. Bu hissə ilə 10 ms mümkün deyil.
- Watchdog donmuş prosessor üçün ehtiyat qatdır (L4). Sürətli qatlar olduğu kimi qalır: 1 kHz-də yoxlanan abort hədləri (L1), operatorun ABORT-u (L2), 250 ms-dən sonra heartbeat itkisi (L3) və heç bir proqrama ehtiyacı olmayan sərt naqilli E-stop zənciri (L5).
- Solenoid klapanların özləri bağlanmaq üçün bir neçə on millisaniyə tələb edir, yəni donmuş prosessorda əlavə 60 ms eyni tərtibdədir. 57–69 ms-i qəbul edirik. Daha sürətli watchdog başqa hissə və yeni yoxlama tələb edərdi; buna ehtiyac görmürük.

### 6.6.3 S2 WDT RESET-dən istifadə

- S2 PCU qutusunda qorunan (qapaqlı) düymədir. U9-un /PRE-ni aşağı çəkir və Q-nu yenidən 1 edir.
- S2-ni yalnız konsol canlı telemetriya və "Watchdog latched" xəbərdarlığını göstərəndə bas. Dövr hələ də donubsa, watchdog 57–69 ms ərzində yenə işə düşəcək.
- S2-dən sonra çıxışlar yalnız ardıcıllıq (sequencer) əmr etdikdə qayıdır. Gedən sınaq artıq dayandırılıb.
- Təklif, qərar verilməyib: W13-ün 7-ci (boş) damarı ilə operator qutusunda ikinci sıfırlama düyməsi. O, 24 V göndərər; stend tərəfində optocüt /PRE-ni ardıcıl rezistor və RC filtr vasitəsilə idarə edər ki, uzun kabeldəki küy latch-i buraxmasın. Onda işə düşmədən sonra stendin yanına getmək lazım olmaz. Komanda qərar verir (§11 məsələ 4).

## 7.5 İlk qida verilməzdən əvvəl yoxlama — 7-ci addım

Rev A-nın 6-cı addımından sonra əlavə et. Burada **bench firmware** istifadə olunur (`firmware/BENCH.md`, `pio run -e bench -t upload`); onda ardıcıllıq (sequencer) və əlaqə yoxdur: ARM edə və ya FIRE verə bilməz.

**7. Watchdog-un işə düşmə sınağı**

1. Qida verilən kimi `wdt` yaz. `OK` göstərməlidir. `TRIPPED` göstərirsə, U9 /PRE üzərindəki açılış RC-si çox qısadır (§6.6.1 bənd 7).
2. Osilloqraf: CH1 WDT_KICK-ə (pin 5), CH2 DO_EN_HW-yə.
3. A20-də klapan sınaq yükü (məsələn OUT0-da), E-stop qapalı, VALVES açarı (SW2) yanılı.
4. `out V10 on` yaz. 5 s ərzində (bench hər çıxışı 5 s sonra özü söndürür) `wdt trip` yaz. Bench U3-ə kick verməyi dayandırır.
5. **Keçdi:** DO_EN_HW son kick cəbhəsindən 57–69 ms sonra aşağı düşür və aşağıda qalır; yük sönür; terminal `WATCHDOG TRIPPED` yazır; `wdt` `TRIPPED` göstərir. Bundan sonra bench yenə kick verir, amma latch çıxışları sönülü saxlayır.
6. S2 WDT RESET-i bas: `wdt` `OK` göstərir. Yük yeni `out V10 on` əmrinə qədər sönülü qalır.
7. **Keçmədi:** terminal `FAIL` yazır (500 ms ərzində işə düşmədi), və ya DO_EN_HW 57–69 ms-dən kənarda düşür, və ya yük özü yenidən yanır. Düzəldilənə qədər PCU firmware-ni yükləmə.

## 11. Rev C.5-dən sonra açıq məsələlər

| # | Məsələ | Kim |
|---|---|---|
| 1 | Aparat hələ yığılmayıb və firmware heç vaxt real Teensy-də işləməyib. Bench firmware ilə şin-şin işə sal (`firmware/BENCH.md`): AD7606 SPI rejimi, CONVST 20 kHz, +5V_REF = 5.00 V ± 5 %. | EL |
| 2 | AFE-S1…S5, A10, A20, A21 və A5 daşıyıcı lövhəsinin lövhə səviyyəsində sxemləri və PCB-ləri. Bu sənəd yalnız onların kanallarını və interfeyslərini təyin edir. | EL |
| 3 | 6 × ADS131M08IPBS (5 + 1 ehtiyat) digər uzun müddətə gələn hissələrlə birlikdə tez sifariş et. B planı: ADS131M04. | EL |
| 4 | W13-ün 7-ci damarı ilə uzaqdan watchdog sıfırlaması (§6.6.3): bəli, yoxsa xeyr. Bəli olarsa: U9 /PRE-də optocüt, ardıcıl rezistor və RC filtr (küy latch-i buraxmamalıdır). | EL |
| 5 | IT-36 start cərəyanı 250 A-dan yuxarıdır: qoruyucunu (200 → 300 A?), 6 AWG naqili və 300 A / 300 ms START pəncərəsini yoxla. | EL + nasos komandası |
| 6 | PT-11 və PT-18: NPSH üçün mütləq (bar(a)) sensorlar sifariş et və ya barometr əlavə et. Hər ötürücü üçün manometrik / mütləq olduğunu yoxla. | EL |
| 7 | TT-37 NTC hissəsi (10 k, β 3950 fərz edilib). | EL |
| 8 | Stenddə kalibrləmə: LT-06 / LT-09 boş və dolu, WT-34 sıfırı, Hall sıfırları, ZT-40 son gərginlikləri, A20 cərəyanının geri oxunması. | EL |
| 9 | Digər komandalardan gözlənilənlər: klapan tipləri və sarğı gücü (S3), qığılcım bloku interfeysi (Deputy CE), mühərrik / ESC / nasos əyrisi (nasos komandası), TVC (S1). | digərləri |
| 10 | 9-cu məsələ gələn kimi §1–§4-ü (mühərrik, kontroller, batareya) 26 krpm üçün yenilə. | EL |
| 11 | **Yeni:** bench-də hər qida verilmədən sonra WDT_OK-un yüksək oxunduğunu təsdiqlə (açılışda TPS3431 WDO-su ilə /PRE-dəki 100 ms RC müqayisəsi). Batareyanın 12S olduğunu (36–50.4 V) təsdiqlə; deyilsə, `batt.broken_below_v`-ni dəyiş. | EL |
| 12 | **Yeni:** IT-36-nın live zero-su yoxdur: qidası itəndə 0 A göstərir. Yoxlama üsulu seç: HASS REF çıxışını (2.5 V) tək uclu (single-ended) oxu, HASS qidasını izlə, və ya nasos işləyəndə VESC-in giriş cərəyanı ilə müqayisə et. O vaxta qədər IT-36 qida nasazlığı görünmür. | EL |
| 13 | **Yeni:** IEPE bias. PT-28D və VT-33 datasheet-lərini al (bias gərginliyi, A18 compliance) və `dyn.iepe_short_below_v` / `dyn.iepe_open_above_v`-ni təyin et. `dyn.iepe_bias_divider`-i ölç: A18 terminalına məlum gərginlik ver, D.6 / D.7-ni bench `status` əmri ilə oxu. (Rev B.4 üçün KiCad ERC: edildi, 0 pozuntu.) | EL |
| 14 | **Yeni:** VT-33 crest factor. AD7606 500 g pk-də doyur (10 mV/g, ±5 V). Sinus buna 350 g rms-də çatır, amma geniş zolaqlı vibrasiyanın crest factor-u 3–5 olur, ona görə VT-33 100–165 g rms-də, 150 g rms redline-ın yaxınlığında doya bilər. Doymuş pəncərə "Short" göstərir və bu da abort edir: təhlükəsizdir, amma bəlkə vaxtından tez. İnjektor komandasından gözlənilən spektri soruş; lazım olsa, daha az həssas sensor götür və ya A18-də zəiflət. PT-28D (69 bar pk) yalnız ekranda göstərilir. | EL + injektor komandası |
| 15 | **Yeni:** FAST_CONVST-u bench-də yoxla: osilloqrafla pin 28-də 20 kHz, bench `status`-da AD7606 çevirmə sayı saniyədə təxminən 20 000 artmalıdır. | EL |
| 16 | **C.4-də yeni:** T+1.0 s-də Pc yoxlaması (`start.pc_check2_bar` 16 bar(a), ELEC-001-dən) və MAINSTAGE döşəməsi (PT-28 qrupu, 18.2 bar(a), 20 ms). Pc 16 ilə 18.2 bar arasında olarsa, stend MAINSTAGE-ə keçir və 20 ms ərzində 18.2-ni keçməlidir, yoxsa abort olur. Stend modelində Pc T+1.0 s-də hələ yüksəlir: nominal 19.3 bar(a), yanacaq nasosu 24 krpm-də olanda 18.1 bar(a), 18.2-ni təxminən 15 ms sonra keçir. Yəni 20 ms-lik gözləmə qısa möhlət rolunu oynayır; yoxlamanı 18.2-yə qaldırmaq həmin yanmanı abort edərdi. Olduğu kimi saxlanılıb. P1 / P2: Pc-nin yüksəlmə vaxtını təsdiqləsin və yoxlamanın dəyişib-dəyişməyəcəyinə qərar versin (məsələn, T+1.1 s-də 18.2 bar). | P1 / P2 |
| 17 | **Naqil sxemi Rev B.5-də bağlandı (15 dek).** CAN qidası: U2-nin bus tərəfi 5 V-u yalnız VESC 1-dən alırdı, 1-ci kanal sönəndə VESC 2-də də CAN olmurdu. İndi onu A5-dəki PS4 (izolyasiyalı 1 W: B0509S-1WR3 5 V → 9 V + LP2985-50, ISO1050 üçün 5,0 V) +5V-dan qidalandırır; hər iki VESC-in CAN_5V pini qoşulmayıb. Hər VESC tək başına cavab verir. | EL (bağlandı) |
| 18 | **Naqil sxemi Rev B.5-də bağlandı (15 dek).** DIO_INT (pin 24): A5-də +3V3_PCU-ya 10 kΩ pull-up (PCU vərəqi, qeyd 8). Proqram INPUT_PULLUP-ı da saxlayır. Təhlükəsizlik heç vaxt bundan asılı olmayıb: A21 həm də hər 10 ms-də oxunur. | EL (bağlandı) |

## Əlavə A. Repoda nə haradadır

| Nə | GitHub OdlarYurdu/Helios-da fayl |
|---|---|
| Bu sənəd (EN / AZ; Markdown, Word, PDF) | `docs/electronics/` |
| Komandadan gəldiyi kimi Rev C | `docs/electronics/original/HEL1-ELEC-002_RevC_EN.pdf` |
| Naqil sxemi Rev B.5 (KiCad) və onun PDF-i | `hardware/wiring/`, `hardware/HELIOS1_wiring_schematic_RevB5.pdf` |
| Pin xəritəsi (build zamanı PWM yoxlaması ilə) | `firmware/src/pins.h` |
| Kanal siyahısı və DAQ xəritəsi | `common/src/channels.cpp` |
| Çıxışlar və girişlər | `common/include/helios/io.h`, `common/src/io.cpp` |
| Hədlər və parametrlər (abort hədləri, bölücülər, `batt.broken_below_v`, `dyn.iepe_*`) | `config/helios1-limits.txt`, izahı `docs/LIMITS.md`-də |
| Bench firmware və onun əmrləri (`wdt trip`, IEPE bias göstərən `status`) | `firmware/BENCH.md` |
| Yeni komanda üzvü üçün ümumi baxış | `docs/HANDOFF.md` |
| Sensor siyahısı Rev A (Excel, Markdown, orijinallar) | `docs/sensors/` |
| Kənar yoxlama: tapşırıq və v0.9.6-da nə dəyişdi | `docs/REVIEW_REQUEST_AZ.md`, `CHANGELOG.md` (v0.9.6) |
| Bu sənədləri yenidən yaratmaq | `tools/docgen/build_docs.sh` |
