HELIOS 1 - System wiring schematic, Rev B (10 Dec 2026)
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
- A20/A21 hissələri seçildi (TCA9555, 74HC541, BTT6030-2ERA, ADS7828, ISO1212).
- ET-36: 49.0k/1.00k bölücü (x0.02) + AMC1311B. TT-37 NTC izolyasiyalı.
- LT-06B -> LP-06-25/50/75/100 (Sensor list Rev B adları).
- 4-20 mA girişlərinə 30 mA PTC və BAV99 qoruması (qeyd).
PDF: ../HELIOS1_wiring_schematic_RevB1.pdf
