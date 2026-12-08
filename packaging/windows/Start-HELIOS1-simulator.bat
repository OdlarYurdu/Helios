@echo off
rem HELIOS 1: start the PCU simulator and the operator console on this PC.
rem Double-click this file. Close both windows to stop.
cd /d "%~dp0"
start "HELIOS 1 simulator (close this window to stop it)" helios1-sim.exe %*
timeout /t 1 /nobreak >nul
start "" helios1-ground.exe
