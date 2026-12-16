"""Part symbols for the HELIOS 1 board schematics.

Every pin number below was checked against the manufacturer's datasheet
(or KiCad's own library where it agrees with the datasheet). The source is
named next to each symbol; "CHECK" marks a part whose pinout is from a
datasheet table that could not be read here: check it against the part
you buy before the layout.
"""

from kicad_gen import conn, ic, two

# ---- passives and discretes (pin 1 left, pin 2 right; diodes: left = anode) -------
R = two("R", "R", "r", descr="Resistor")
C = two("C", "C", "c", descr="Capacitor")
CP = two("C_Polarized", "C", "cp", "+", "-", descr="Capacitor, polarised (pin 1 = +)")
D = two("D", "D", "d", "A", "K", descr="Diode")
Z = two("D_Zener", "D", "z", "A", "K", descr="Zener diode")
TVS = two("D_TVS", "D", "tvs", "A", "K", descr="TVS diode, unidirectional")
LED = two("LED", "D", "led", "A", "K", descr="LED")
PTC = two("Polyfuse", "F", "ptc", descr="PTC resettable fuse")
FUSE = two("Fuse", "F", "fuse", descr="Fuse")
FB = two("FerriteBead", "FB", "fb", descr="Ferrite bead")
# BAS21 (SOT-23): 1 = anode, 3 = cathode, 2 = not connected (NXP BAS21 datasheet).
BAS21 = two("BAS21", "D", "d", "A", "K", descr="Diode BAS21 250 V (SOT-23, pin 2 n.c.)", nums=("1", "3"))
# BAT54S / BAV99 (SOT-23) series pair: 1 = anode of D1, 2 = cathode of D2,
# 3 = common (cathode D1 = anode D2). As a clamp: 1 -> 0V, 2 -> rail, 3 -> signal.
# (onsemi BAT54S, onsemi/NXP BAV99 datasheets.)
BAT54S = ic("BAT54S", "D", [(3, "COM")], [(2, "K2"), (1, "A1")], "Schottky pair BAT54S (SOT-23)")
BAV99 = ic("BAV99", "D", [(3, "COM")], [(2, "K2"), (1, "A1")], "Switching diode pair BAV99 (SOT-23)")

# ---- logic ---------------------------------------------------------------------
# TCA9555PWR (TSSOP-24): TI TCA9555 datasheet table 4-1 and KiCad Interface_Expansion.
TCA9555 = ic("TCA9555", "U",
             [(24, "VCC"), (23, "SDA"), (22, "SCL"), (1, "~INT"), (21, "A0"), (2, "A1"), (3, "A2"), (12, "GND")],
             [(4, "P00"), (5, "P01"), (6, "P02"), (7, "P03"), (8, "P04"), (9, "P05"), (10, "P06"), (11, "P07"),
              (13, "P10"), (14, "P11"), (15, "P12"), (16, "P13"), (17, "P14"), (18, "P15"), (19, "P16"), (20, "P17")],
             "16-bit I2C I/O expander with interrupt, 100k internal pull-ups")
# SN74HCT541 (SOIC-20 DW / TSSOP-20 PW): TI SN74HCT541 datasheet, pin configuration.
HCT541 = ic("74HCT541", "U",
            [(20, "VCC"), (1, "~OE1"), (19, "~OE2"), (2, "A1"), (3, "A2"), (4, "A3"), (5, "A4"), (6, "A5"), (7, "A6"),
             (8, "A7"), (9, "A8"), (10, "GND")],
            [None, None, None, (18, "Y1"), (17, "Y2"), (16, "Y3"), (15, "Y4"), (14, "Y5"), (13, "Y6"), (12, "Y7"),
             (11, "Y8")],
            "Octal buffer, 3-state, TTL inputs (5 V supply)")
# 74LVC1G04 (SOT-23-5 DBV): 1 NC, 2 A, 3 GND, 4 Y, 5 VCC (TI SN74LVC1G04, KiCad 74xGxx).
LVC1G04 = ic("74LVC1G04", "U", [(5, "VCC"), (2, "A"), (1, "NC"), (3, "GND")], [(4, "Y")], "Single inverter")
# 74LVC1G08 (SOT-23-5 DBV): 1 A, 2 B, 3 GND, 4 Y, 5 VCC.
LVC1G08 = ic("74LVC1G08", "U", [(5, "VCC"), (1, "A"), (2, "B"), (3, "GND")], [(4, "Y")], "Single 2-input AND")
# 74LVC1G74 (VSSOP-8 DCU): 1 CLK, 2 D, 3 ~Q, 4 GND, 5 Q, 6 ~CLR, 7 ~PRE, 8 VCC.
LVC1G74 = ic("74LVC1G74", "U", [(8, "VCC"), (1, "CLK"), (2, "D"), (7, "~PRE"), (6, "~CLR"), (4, "GND")],
             [(5, "Q"), (3, "~Q")], "Single D flip-flop with preset and clear")
# SN74AHCT125 (SOIC-14): 1 1~OE 2 1A 3 1Y 4 2~OE 5 2A 6 2Y 7 GND 8 3Y 9 3A 10 3~OE 11 4Y 12 4A 13 4~OE 14 VCC.
AHCT125 = ic("74AHCT125", "U",
             [(14, "VCC"), (1, "1~OE"), (2, "1A"), (4, "2~OE"), (5, "2A"), (10, "3~OE"), (9, "3A"), (13, "4~OE"),
              (12, "4A"), (7, "GND")],
             [None, None, (3, "1Y"), None, (6, "2Y"), None, (8, "3Y"), None, (11, "4Y")],
             "Quad buffer, 3-state, TTL inputs (5 V supply)")
# CD74HC154 (SOIC-24): 1-11 Y0-Y10, 12 GND, 13-17 Y11-Y15, 18 ~E1, 19 ~E2, 20 A3, 21 A2, 22 A1, 23 A0, 24 VCC.
HC154 = ic("74HC154", "U",
           [(24, "VCC"), (23, "A0"), (22, "A1"), (21, "A2"), (20, "A3"), (18, "~E1"), (19, "~E2"), (12, "GND")],
           [(1, "Y0"), (2, "Y1"), (3, "Y2"), (4, "Y3"), (5, "Y4"), (6, "Y5"), (7, "Y6"), (8, "Y7"), (9, "Y8"),
            (10, "Y9"), (11, "Y10"), (13, "Y11"), (14, "Y12"), (15, "Y13"), (16, "Y14"), (17, "Y15")],
           "4-to-16 line decoder, outputs active low")

# ---- analog / mixed ------------------------------------------------------------------
# ADS7828 (TSSOP-16): 1-8 CH0-CH7, 9 GND, 10 REFIN/REFOUT, 11 COM, 12 A0, 13 A1, 14 SCL, 15 SDA, 16 VDD.
ADS7828 = ic("ADS7828", "U",
             [(16, "VDD"), (15, "SDA"), (14, "SCL"), (12, "A0"), (13, "A1"), (10, "REF"), (11, "COM"), (9, "GND")],
             [(1, "CH0"), (2, "CH1"), (3, "CH2"), (4, "CH3"), (5, "CH4"), (6, "CH5"), (7, "CH6"), (8, "CH7")],
             "12-bit 8-ch I2C ADC, internal 2.5 V reference")
# ADS131M08 (TQFP-32 PBS): TI ADS131M08 datasheet table 5-1.
ADS131M08 = ic("ADS131M08", "U",
               [(15, "AVDD"), (26, "DVDD"), (24, "CAP"), (14, "REFIN"), (23, "CLKIN"), (22, "XTAL2"),
                (16, "~SYNC/~RESET"), (17, "~CS"), (19, "SCLK"), (21, "DIN"), (20, "DOUT"), (18, "~DRDY"),
                (13, "AGND"), (28, "AGND_2"), (27, "NC"), (25, "DGND")],
               [(29, "AIN0P"), (30, "AIN0N"), (32, "AIN1P"), (31, "AIN1N"), (1, "AIN2P"), (2, "AIN2N"), (4, "AIN3P"),
                (3, "AIN3N"), (5, "AIN4P"), (6, "AIN4N"), (8, "AIN5P"), (7, "AIN5N"), (9, "AIN6P"), (10, "AIN6N"),
                (12, "AIN7P"), (11, "AIN7N")],
               "8-ch 24-bit simultaneous delta-sigma ADC")
# TLV3201 (SOT-23-5 DBV): 1 OUT, 2 GND (V-), 3 IN+, 4 IN-, 5 VCC (TI TLV3201 datasheet).
TLV3201 = ic("TLV3201", "U", [(5, "VCC"), (3, "IN+"), (4, "IN-"), (2, "GND")], [(1, "OUT")],
             "Comparator, push-pull output, 40 ns")
# OPA197 (SOIC-8 D): 1 NC, 2 -IN, 3 +IN, 4 V-, 5 NC, 6 OUT, 7 V+, 8 NC (TI OPA197 pin functions).
OPA197 = ic("OPA197", "U", [(7, "V+"), (3, "+IN"), (2, "-IN"), (4, "V-")], [(6, "OUT"), (1, "NC1"), (5, "NC5"), (8, "NC8")],
            "Precision op-amp 36 V, rail-to-rail")
# REF5050 (SOIC-8 D): 1 DNC, 2 VIN, 3 TEMP, 4 GND, 5 TRIM/NR, 6 VOUT, 7 DNC, 8 DNC (KiCad Reference_Voltage).
REF5050 = ic("REF5050", "U", [(2, "VIN"), (5, "TRIM/NR"), (3, "TEMP"), (4, "GND")],
             [(6, "VOUT"), (1, "DNC1"), (7, "DNC7"), (8, "DNC8")], "Precision reference 5.000 V, 0.05 %, 3 ppm/K")
# LM334M (SOIC-8 D, figure 1): 1 R, 2/3/6/7 V-, 4 V+, 5/8 NC (TI LM134/LM234/LM334 datasheet).
LM334 = ic("LM334M", "U", [(4, "V+"), (1, "R")], [(2, "V-"), (3, "V-_3"), (6, "V-_6"), (7, "V-_7"), (5, "NC5"), (8, "NC8")],
           "Adjustable current source 1 uA-10 mA, 40 V")
# AMC1311B (SOIC-8 DWV): 1 VDD1, 2 IN, 3 SHTDN, 4 GND1, 5 GND2, 6 OUTN, 7 OUTP, 8 VDD2 (TI AMC1311 datasheet).
AMC1311 = ic("AMC1311B", "U", [(1, "VDD1"), (2, "IN"), (3, "SHTDN"), (4, "GND1")],
             [(8, "VDD2"), (7, "OUTP"), (6, "OUTN"), (5, "GND2")], "Isolated amplifier 2 V input, gain 1")

# ---- interface / isolation -----------------------------------------------------------
# ISO1212 (SSOP-16 DBQ): TI ISO1212 datasheet figure 4-2.
ISO1212 = ic("ISO1212", "U",
             [(2, "VCC1"), (3, "EN"), (4, "OUT1"), (5, "OUT2"), (1, "GND1"), (8, "GND1_8"), (6, "NC6"), (7, "NC7")],
             [(15, "IN1"), (16, "SENSE1"), (14, "FGND1"), (13, "SUB1"), (10, "IN2"), (11, "SENSE2"), (9, "FGND2"),
              (12, "SUB2")],
             "Dual 24 V digital input receiver, IEC 61131-2 type 1/2/3, isolated")
# ISO1050DUB (SOP-8): 1 VCC1, 2 RXD, 3 TXD, 4 GND1, 5 GND2, 6 CANL, 7 CANH, 8 VCC2 (TI ISO1050 datasheet).
ISO1050 = ic("ISO1050DUB", "U", [(1, "VCC1"), (3, "TXD"), (2, "RXD"), (4, "GND1")],
             [(8, "VCC2"), (7, "CANH"), (6, "CANL"), (5, "GND2")], "Isolated CAN transceiver, 5 V bus side")
# TPS3431 (SON-8 DRB): 1 VDD, 2 CWD, 3 EN, 4 GND, 5 SET1, 6 WDI, 7 WDO, 8 ENOUT (TI TPS3431 datasheet).
TPS3431 = ic("TPS3431", "U", [(1, "VDD"), (6, "WDI"), (5, "SET1"), (3, "EN"), (2, "CWD"), (4, "GND")],
             [(7, "~WDO"), (8, "ENOUT")], "Watchdog timer, programmable, open-drain output")

# ---- power ---------------------------------------------------------------------------
# AP2112K-3.3 (SOT-23-5): 1 VIN, 2 GND, 3 EN, 4 NC, 5 VOUT (Diodes AP2112 datasheet).
AP2112 = ic("AP2112K-3.3", "U", [(1, "VIN"), (3, "EN"), (2, "GND")], [(5, "VOUT"), (4, "NC")], "LDO 3.3 V 600 mA")
# LP2985-xx (SOT-23-5 DBV): 1 VIN, 2 GND, 3 ON/~OFF, 4 BYPASS, 5 VOUT (TI LP2985 datasheet).
LP2985_33 = ic("LP2985-33", "U", [(1, "VIN"), (3, "ON"), (2, "GND")], [(5, "VOUT"), (4, "BP")], "LDO 3.3 V 150 mA, low noise")
LP2985_50 = ic("LP2985-50", "U", [(1, "VIN"), (3, "ON"), (2, "GND")], [(5, "VOUT"), (4, "BP")], "LDO 5.0 V 150 mA, low noise")
# Mornsun B05xxS-1WR3 (SIP-4): 1 GND (-Vin), 2 Vin, 3 0V (-Vo), 4 +Vo. CHECK against the datasheet of the part bought.
B0509S = ic("B0509S-1WR3", "PS", [(2, "Vin"), (1, "GND")], [(4, "+Vo"), (3, "0V")],
            "Isolated DC-DC 5 V -> 9 V 1 W, 1.5 kV (SIP-4)")

# ---- transistors -----------------------------------------------------------------------
# BCP56 (SOT-223): 1 B, 2 C, 3 E, 4 (tab) C (Nexperia BCP56 datasheet).
BCP56 = ic("BCP56", "Q", [(1, "B")], [(2, "C"), (4, "C_TAB"), (3, "E")], "NPN 80 V 1 A, SOT-223")
# BC847 (SOT-23): 1 B, 2 E, 3 C.
BC847 = ic("BC847", "Q", [(1, "B")], [(3, "C"), (2, "E")], "NPN 45 V 100 mA, SOT-23")

# ---- clock -------------------------------------------------------------------------------
# 3.2 x 2.5 mm CMOS oscillator, 4 pads: 1 OE, 2 GND, 3 OUT, 4 VDD (Abracon ASE / ECS-2520MV family).
OSC = ic("OSC_3225", "Y", [(4, "VDD"), (1, "OE"), (2, "GND")], [(3, "OUT")], "CMOS oscillator 3.3 V, 3.2 x 2.5 mm")

# ---- high-side switch ----------------------------------------------------------------------
# BTT6050-1ERA (PG-TSDSO-14): 3 GND, 4 IN, 5 DEN, 6 IS, 10/11/12 OUT, exposed pad = VS,
# 1/2/7/8/9/13/14 not connected (Infineon BTT6050-1ERA datasheet rev 1.00, pin configuration).
BTT6050 = ic("BTT6050-1ERA", "U",
             [(15, "VS(EP)"), (4, "IN"), (5, "DEN"), (6, "IS"), (3, "GND")],
             [(10, "OUT"), (11, "OUT_11"), (12, "OUT_12"), (1, "NC1"), (2, "NC2"), (7, "NC7"), (8, "NC8"), (9, "NC9"),
              (13, "NC13"), (14, "NC14")],
             "PROFET+ 24 V high-side switch 50 mOhm, current sense")

# ---- headers ---------------------------------------------------------------------------------
JP3 = ic("Jumper_3", "JP", [(1, "1")], [(2, "2"), (3, "3")], "Jumper header 3 pins 2.54 mm (centre = common)", kind="conn")
JP2 = ic("SolderJumper_2", "JP", [(1, "1")], [(2, "2")], "Solder jumper 2 pads, open", kind="conn")
TP = conn("TestPoint", ["TP"], prefix="TP", descr="Test point")

# ---- PCU module ------------------------------------------------------------------------------
# Teensy 4.1 (PJRC card, top view, USB at the top). Edge pins: left column 1-24 top to bottom
# = GND, 0..12, 3.3V, 24..32; right column 25-48 = VIN, GND, 3.3V, 23..13, GND, 41..33.
# Pins 0..41 carry the pin names of system block A5 (checked against the system netlist).
# 49-54: the 6-pin Ethernet header (to the PJRC Ethernet kit, 1:1 cable, order as printed
# on the card); 55-57: bottom pads VBAT, PROGRAM, ON/OFF.
TEENSY_IO = ["0_CAN2_RX_(rsvd)", "1_CAN2_TX_(rsvd)", "2_HS0", "3_HS1", "4_HS2", "5_WDT_KICK", "6_DO_EN",
             "7_SERVO1_PWM", "8_ADC_SYNC", "9_DRDY_F_(BUSY)", "10_CS_F", "11_MOSI", "12_MISO", "13_SCK",
             "14_A0_NTC1", "15_A1_NTC2", "16_A2_NTC3", "17_A3_NTC4", "18_SDA", "19_SCL", "20_A6_24V_MON",
             "21_A7_5V_MON", "22_CAN1_TX", "23_CAN1_RX", "24_DIO_INT", "25_SERVO2_PWM", "26_MOSI1", "27_SCK1",
             "28_FAST_CONVST", "29_CS_A1", "30_CS_A0", "31_FAST_RST", "32_CS_A2", "33_HS5", "34_DRDY_S",
             "35_CS_EN_T", "36_HS3", "37_HS4", "38_DRDY_S2", "39_MISO1", "40_CS_A3", "41_CS_EN_S"]
_tl = ["GND"] + TEENSY_IO[0:13] + ["3V3"] + TEENSY_IO[24:33]
_tr = ["VIN", "GND", "3V3"] + TEENSY_IO[23:12:-1] + ["GND"] + TEENSY_IO[41:32:-1]
TEENSY41 = ic("Teensy_4.1", "U",
              [(i + 1, n) for i, n in enumerate(_tl)] + [None] +
              [(49, "ETH_T+"), (50, "ETH_T-"), (51, "ETH_R+"), (52, "ETH_R-"), (53, "ETH_LED"), (54, "ETH_GND"),
               None, (55, "VBAT"), (56, "PROGRAM"), (57, "ON/OFF")],
              [(i + 25, n) for i, n in enumerate(_tr)],
              "PJRC Teensy 4.1 (IMXRT1062, 600 MHz), on 2 x 24 sockets")
# PJRC Ethernet kit for Teensy 4.1: 6-pin header side (to the Teensy) and RJ45 MagJack side.
ETHKIT = ic("Teensy41_Ethernet_Kit", "U", [(1, "T+"), (2, "T-"), (3, "R+"), (4, "R-"), (5, "LED"), (6, "GND")],
            [(7, "ETH_TX+"), (8, "ETH_TX-"), (9, "ETH_RX+"), (10, "ETH_RX-"), None, (11, "SHIELD")],
            "PJRC Ethernet kit: RJ45 MagJack with magnetics, 6-pin cable to Teensy 4.1")

# ---- SPI sensor chips ---------------------------------------------------------------------------
# MAX31856 (TSSOP-14): 1 AGND, 2 BIAS, 3 T-, 4 T+, 5 AVDD, 6 DNC, 7 ~DRDY, 8 DVDD, 9 ~CS, 10 SCK,
# 11 SDO, 12 SDI, 13 ~FAULT, 14 DGND (KiCad Sensor_Temperature; Adafruit MAX31856 breakout).
MAX31856 = ic("MAX31856", "U", [(5, "AVDD"), (8, "DVDD"), (4, "T+"), (3, "T-"), (2, "BIAS"), (1, "AGND"), (14, "DGND")],
              [(9, "~CS"), (10, "SCK"), (12, "SDI"), (11, "SDO"), (7, "~DRDY"), (13, "~FAULT"), (6, "DNC")],
              "Thermocouple-to-digital converter, cold-junction sensor inside")
# MAX31865AAP (SSOP-20): 1 ~DRDY, 2 DVDD, 3 VDD, 4 BIAS, 5 REFIN+, 6 REFIN-, 7 ISENSOR, 8 FORCE+,
# 9 FORCE2, 10 RTDIN+, 11 RTDIN-, 12 FORCE-, 13 GND, 14 SDI, 15 SCLK, 16 ~CS, 17 SDO, 18 DGND,
# 19 GND, 20 NC (KiCad Sensor_Temperature MAX31865xAP; Adafruit MAX31865 breakout).
MAX31865 = ic("MAX31865AAP", "U",
              [(3, "VDD"), (2, "DVDD"), (4, "BIAS"), (5, "REFIN+"), (6, "REFIN-"), (7, "ISENSOR"), (8, "FORCE+"),
               (9, "FORCE2"), (10, "RTDIN+"), (11, "RTDIN-"), (12, "FORCE-")],
              [(16, "~CS"), (15, "SCLK"), (14, "SDI"), (17, "SDO"), (1, "~DRDY"), (20, "NC"), None, (13, "GND"),
               (19, "GND_19"), (18, "DGND")],
              "RTD-to-digital converter (PT100/PT1000)")
# ADS1220IPW (TSSOP-16): 1 SCLK, 2 ~CS, 3 CLK, 4 DGND, 5 AVSS, 6 AIN3/REFN1, 7 AIN2, 8 REFN0,
# 9 REFP0, 10 AIN1, 11 AIN0/REFP1, 12 AVDD, 13 DVDD, 14 ~DRDY, 15 DOUT/~DRDY, 16 DIN
# (TI ADS1220 datasheet SBAS501D table 5-1, PW column).
ADS1220 = ic("ADS1220IPW", "U",
             [(12, "AVDD"), (13, "DVDD"), (11, "AIN0/REFP1"), (10, "AIN1"), (7, "AIN2"), (6, "AIN3/REFN1"),
              (9, "REFP0"), (8, "REFN0"), (5, "AVSS"), (4, "DGND")],
             [(2, "~CS"), (1, "SCLK"), (16, "DIN"), (15, "DOUT/~DRDY"), (14, "~DRDY"), (3, "CLK")],
             "24-bit delta-sigma ADC, PGA up to 128")
