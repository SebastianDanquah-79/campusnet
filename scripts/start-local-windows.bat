@echo off
setlocal
title CampusNet Local Server

where wsl.exe >nul 2>nul
if errorlevel 1 (
  echo Windows Subsystem for Linux is not installed.
  echo Open PowerShell as Administrator and run:
  echo   wsl --install -d Ubuntu
  echo Restart Windows, finish Ubuntu setup, then run this file again.
  pause
  exit /b 1
)

echo Installing required Linux build tools if needed, then starting CampusNet...
echo Keep this window open while using the dashboard.
echo.

wsl.exe -e bash -lc "if ! command -v git >/dev/null 2>&1 || ! command -v make >/dev/null 2>&1 || ! command -v gcc >/dev/null 2>&1; then sudo apt-get update && sudo apt-get install -y git build-essential; fi; if [ ! -d ~/campusnet/.git ]; then git clone https://github.com/SebastianDanquah-79/campusnet.git ~/campusnet; fi; cd ~/campusnet && bash scripts/start-local-wsl.sh"

echo.
echo CampusNet has stopped.
pause
