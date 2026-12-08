HELIOS 1 ground station and simulator for Windows 10/11 (64-bit)
=================================================================

Try it on one PC (no hardware needed)
-------------------------------------
1. Unzip the whole folder (do not run the files from inside the zip).
2. Double-click  Start-HELIOS1-simulator.bat
   Two windows open: the simulator (a black text window) and the console.
3. If Windows Defender SmartScreen says "Windows protected your PC":
   click "More info", then "Run anyway". The programs are not signed.
4. If the firewall asks about helios1-sim or helios1-ground: you can click
   Cancel. On one PC they talk over 127.0.0.1, which the firewall does not block.
   For the real PCU, allow "Private networks".

A full test in the console
--------------------------
1. Test stage: pick the burn time and press Set.
2. ARM (click twice to confirm).
3. PRESSURIZE, then wait about 40 s until the state is READY.
4. When every go/no-go lamp is green: FIRE (click twice).
5. When it is over: SAFE.
The Simulator box (bottom right) injects faults, so you can see each abort.

The simulator uses the real 6.6 L tanks, so a 10 s burn stops early on the
LOX level limit. To try bigger tanks, start the simulator from a terminal:
    helios1-sim.exe --tank-litres 9
and then start helios1-ground.exe.

Recordings
----------
Every test is saved as CSV in  %USERPROFILE%\helios1-recordings

The real PCU
------------
Laptop address 10.10.0.2, mask 255.255.255.0, then run:
    helios1-ground.exe --pcu 10.10.0.10

The PCU reads its abort limits, timings and pump speeds from
helios1-limits.txt on its SD card (copy the one in this folder). Without it,
or with any error in it, the PCU refuses ARM and the console says why.
Try a file in the simulator first:
    helios1-sim.exe --limits helios1-limits.txt

SD log decoder:  helios1-logdecode.exe LOG0001.H1L
Source and documents: https://github.com/OdlarYurdu/Helios
