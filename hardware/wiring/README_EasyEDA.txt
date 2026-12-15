HELIOS 1 - System wiring schematic, Rev B.5 (15 Dec 2026)
KiCad 7 layihəsi (11 səhifə). EasyEDA Pro-da açmaq üçün:

1. EasyEDA Pro-nu aç (pro.easyeda.com və ya desktop).
2. File -> Import -> KiCad seç (və ya Start səhifəsində "Import").
3. Bu ZIP faylını (HELIOS1_wiring_RevB.zip) seç, import et.
4. Simvollar "helios.kicad_sym" kitabxanasından gəlir; ZIP-in içindədir.

KiCad 7/8/9-da da birbaşa açılır: HELIOS1_wiring.kicad_pro.

Səhifələr: 1 overview, 2-3 motor power ch1/ch2, 4 24 V + safety chain,
5 PCU (Teensy 4.1 pin map), 6 pressures (AFE-S1/S2), 7 mixed (AFE-S3/S4/S5),
8 AD7606 + load cells, 9 temperatures, 10 outputs, 11 inputs + pulse.
"*" ilə işarələnən Teensy pinləri Rev B üçün təklifdir (ELEC-002 Rev B-də təsdiq).

Rev B.1 (10 Dec 2026, proqram komandasının yoxlaması) — dəyişikliklər:
- ZT-40-1/-2 (TVC servo mövqeyi) AFE-S3 CH7 və AFE-S5 CH7-yə əlavə edildi (yox idi).
- DRDY_S2: AFE-S2-nin DRDY xətti Teensy pin 38-ə (ehtiyat). Bir lövhə ölsə 5 ADC dayanmır.
- U3 watchdog 3.3 V ilə qidalanır; Teensy 5 V-a dözümlü deyil: bütün məntiq 3.3 V (PCU qeyd 11).
- Açılış vəziyyətləri: CS_EN_T/CS_EN_S pull-up, DO_EN/CONVST/RST/servo pull-down.
- A20/A21 hissələri seçildi (TCA9555, 74HC541, 16x BTT6050-1ERA, ADS7828, ISO1212).
  BTT6050-1ERA tək kanallıdır: hər çıxışın öz IS pini var, DEN +5V-a bağlı
  (ikikanallı BTT6030-2ERA-da IS paylaşılırdı və DSEL lazım idi).
- +5V_REF geri oxuması (AFE-S3 CH6) 5:1 bölücü ilə (40.0k/10.0k): 1.0 V.
  4:1 ilə 1.25 V olurdu, ADS131M08-in ±1.2 V diapazonundan kənar.
- PT-28: mütləq (absolute) sensor, Keller PAA-21Y; proqramda default absolute.
- ET-36: 49.0k/1.00k bölücü (x0.02) + AMC1311B. TT-37 NTC izolyasiyalı.
- LT-06B -> LP-06-25/50/75/100 (Sensor list Rev A adları).
- 4-20 mA girişlərinə 30 mA PTC və BAV99 qoruması (qeyd).
Rev B.2 (10 Dec 2026, Rev B.1-in ikinci yoxlaması) — dəyişikliklər:
- U3 TPS3431, CWD = 100 pF C0G: timeout 57-69 ms. Bu çiplə 10 ms mümkün
  deyil (100 pF minimumdur): ELEC-002 §6.6 dəyişməlidir. SET1 = DO_EN:
  watchdog yalnız DO_EN high olanda işləyir (yavaş boot trip etmir).
- U9 watchdog latch (74LVC1G74 + 74LVC1G08): WDO onu sıfırlayır,
  DO_EN_HW = DO_EN AND Q. WDO ~200 ms sonra buraxır, latch buraxmır:
  çıxışlar S2 WDT RESET və ya power-off-a qədər sönülü qalır.
  Q = WDT_OK -> A21 IN10 (3.3 V məntiq, 10k pull-down).
- A20 IS: hər kanalda 1.2k, BZT52C5V6 zener (SOD-123, SOT-23 yox: fault-da
  ~35 mA x 5.6 V = 0.20 W), 10k ardıcıl, BAT54S clamp
  (+3V3 / 0V), 100 nF; A20 +3V3-də 680R bleeder. k_ILIS 1500:
  io.is_amps_per_volt = 1.25 A/V.
- -15V_A, MON_5V, MON_24V, SPI0_MOSI: tək pinli label idi, indi no-connect.
- KiCad 7 "annotation errors" xəbərdarlığı: sonu hərflə bitən 9 sensor
  teqi (PT-28D, IT-36-1A/1B/2A/2B, ET-36-1A/1B/2A/2B). Qəsdən saxlanılıb;
  KiCad 9 ERC bunları xəta saymır.
- KiCad 9 ERC (10 Dec): 0 xəta. PCU sheet-dəki 16 xəbərdarlıq (eyni adlı
  local və global label) düzəldildi: hamısı global label oldu, bağlantılar
  dəyişmədi.
Rev B.3 (10 Dec 2026, HEL1-ELEC-002 Rev C.1 yoxlaması) — dəyişikliklər:
- IEPE bias oxunuşu: A18-in IEPE çıxışı AC-coupled-dir, kəsik və ya qısa
  qapanmış PT-28D / VT-33 kabeli 0 g rms göstərirdi və "OK" görünürdü.
  R70 / R71 (470k / 100k 1 % + 100 nF, ~1/6) A18 terminalındakı DC bias-ı
  (W17-PT-28D, W17-VT-33) AD7606-nın boş V7 / V8 girişlərinə (D.6 / D.7)
  verir. AD7606-nın ~1 MOhm girişi ilə nisbət ~0.162 olur (24 V -> 3.9 V,
  +/-5 V daxilində); real nisbət stenddə ölçülür: dyn.iepe_bias_divider.
- Hədlər (PLACEHOLDER, sensor datasheet-ləri gələnə qədər): bias < 3 V =
  qısa qapanma, > 20 V = açıq dövrə (24 V compliance, açıq ~22-23 V).
  Tipik bias 8-12 V. AD7606-da boş giriş qalmadı (8/8).
- AD7606 RANGE = +/-5 V (HANDOFF-dakı "+/-10 V" səhv idi, düzəldildi).
Rev B.4 (11 Dec 2026, v0.9.4 yoxlaması) — dəyişikliklər:
- FAST_CONVST pin 30 -> 28, CS_A0 pin 28 -> 30. Teensy 4.1-də pin 30-31-32-də
  PWM yoxdur: analogWrite(30) heç nə etmirdi, AD7606 heç vaxt çevirmə
  etməzdi. Pin 28 = FlexPWM3_1_B. Pin 29 (CS_A1) eyni FlexPWM3 submodule-dadır:
  onu adi GPIO saxla.
- A20: 74HC541 /OE aktiv-LOW-dur. /OE = NOT DO_EN_HW (U4 74LVC1G04), /OE-də
  10k pull-up. Əvvəl DO_EN_HW birbaşa /OE-yə gedirdi: normal işdə çıxışlar
  sönülü, watchdog trip-dən sonra isə proqrama tabe olardı.
- "PROPOSED" qeydləri və pin adlarındakı "*" silindi: pin xəritəsi sondur.
- ERC (KiCad 10.0.8, --severity-all, 11 Dec): 11 vərəqdə 0 xəta,
  0 xəbərdarlıq. (B.4 hesabatı B.5-in hesabatı ilə əvəz olundu: erc/erc_B5.*). Diqqət: bütün
  simvol pinləri passive-dir, ona görə ERC yalnız bağlantıları yoxlayır
  (açıq pin, boş naqil/label, ad toqquşması), çıxış-çıxış toqquşmasını yox.
Rev B.5 (15 Dec 2026, sxemin kodla tam tutuşdurulması) — dəyişikliklər:
- XƏTA DÜZƏLDİLDİ: TT-37-1..4 (batareya NTC-ləri) qayıdış xətti NTC_AGND heç
  bir lövhəyə getmirdi (yalnız 4 NTC bir-birinə bağlı idi). Teensy A0..A3
  həmişə 3.3 V (açıq dövrə) oxuyardı: paket temperaturu yox, TT-37 abort
  kanalları "broken wire". İndi NTC_AGND = A5 AGND (pin 45), pull-up-ların
  yanında. KiCad ERC bunu tutmur (4 pinli net); wiring_check.py tutur.
- U2 CAN bus tərəfi PS4-dən (izolə 5 V -> 5 V, 1 W, B0505S-1WR3, A5-də)
  qidalanır, VESC 1-in CAN_5V-sindən yox. İndi hər VESC tək başına cavab
  verir (ELEC-002 §11 bənd 17 bağlandı). A1/A2 CAN_5V pinləri no-connect.
- DIO_INT-ə 10k pull-up +3V3_PCU-ya (TCA9555 INT open-drain; bənd 18).
- Yazılar böyüdüldü: pin adları, komponent adları/dəyərləri 1.5 mm, qeydlər
  1.6-1.75 mm, başlıqlar 3 mm. Label-lər 1.27 qaldı (2.54 mm addımda
  1.5 mm-lik label qutuları üst-üstə düşür). Sığmayan pin adları qısaldıldı:
  "0 CAN2_RX (rsvd)", U9 "/CLR", "/PRE", termopar "+", "-".
- tools/ci/wiring_check.py: netlist-i (HELIOS1_wiring.netlist.xml) kodla
  tutuşdurur: channels.cpp DAQ yerləri, pins.h, dekoder Y çıxışları, A20/A21,
  üzən (floating) qayıdışlar, bir relsdə iki qida mənbəyi. CI-da işləyir.
  Sxemi dəyişəndən sonra: python3 tools/ci/wiring_check.py --update
- ERC (KiCad 10.0.9, --severity-all, 15 Dec): 0 xəta, 0 xəbərdarlıq.
  Hesabat: erc/erc_B5.json, erc/erc_B5.rpt.
PDF: ../HELIOS1_wiring_schematic_RevB5.pdf
