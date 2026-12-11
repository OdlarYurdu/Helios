HELIOS 1 ground station for Windows 10/11 (64-bit)
===================================================

Start
-----
1. Unzip the whole folder (do not run the files from inside the zip).
2. Laptop network card on the stand fiber link: address 10.10.0.2,
   mask 255.255.255.0.
3. Double-click  helios1-ground.exe  (it talks to the PCU at 10.10.0.10).
   Another address:  helios1-ground.exe --pcu 10.10.0.20
4. If Windows Defender SmartScreen says "Windows protected your PC":
   click "More info", then "Run anyway". The programs are not signed.
5. If the firewall asks about helios1-ground: allow "Private networks".

Try it without the stand
------------------------
helios1-pcu-sim.exe runs the PCU's own code with a model of the stand, on
this PC only (127.0.0.1). Double-click it (a text window opens), then start
the console against it from a command prompt in this folder:
    helios1-ground.exe --pcu 127.0.0.1
Run a whole test (ARM, PRESSURIZE, FIRE, SAFE). In the simulator window type
help for its commands: switches (switch estop off) and faults (fault
overspeed on). It is a PC tool only, never part of the PCU firmware.
More: docs/PCU_SIM.md on GitHub.

Limits file
-----------
The PCU reads its abort limits, timings, pump speeds and hardware settings
from helios1-limits.txt on its SD card (copy the one in this folder and edit
it for the stand). Without it, or with any error in it, the PCU refuses ARM
and the console says why. To see the file's values in the console:
    helios1-ground.exe --limits helios1-limits.txt
A fresh file with the built-in values:
    helios1-logdecode.exe --write-limits helios1-limits.txt

A test
------
1. Test stage: pick the burn time and press Set.
2. ARM (click twice to confirm).
3. PRESSURIZE, then wait until the state is READY.
4. When every go/no-go lamp is green: FIRE (click twice).
5. When it is over: SAFE.
ABORT works in every state.

Recordings
----------
Every test is saved as CSV in  %USERPROFILE%\helios1-recordings

SD log decoder:  helios1-logdecode.exe LOG0001.H1L
Source and documents: https://github.com/OdlarYurdu/Helios
