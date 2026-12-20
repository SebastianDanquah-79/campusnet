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

echo Starting CampusNet inside Ubuntu on WSL...
echo The web API will be available to this computer at http://127.0.0.1:8080
echo Keep this window open while using the Vercel dashboard.
echo.

wsl.exe -e bash -lc "set -euo pipefail; if ! command -v gcc >/dev/null 2>&1 || ! command -v make >/dev/null 2>&1 || ! command -v git >/dev/null 2>&1; then sudo apt-get update && sudo apt-get install -y build-essential git; fi; if [ ! -d \"$HOME/campusnet/.git\" ]; then git clone https://github.com/SebastianDanquah-79/campusnet.git \"$HOME/campusnet\"; else git -C \"$HOME/campusnet\" pull --ff-only; fi; cd \"$HOME/campusnet\"; make; ./bin/campusnet-server --http-bind 127.0.0.1 --udp-bind 0.0.0.0 & server_pid=$!; trap 'kill $server_pid 2>/dev/null || true' EXIT INT TERM; sleep 1; ./bin/campusnet-agent --server 127.0.0.1 --id \"$(hostname)-local\" & agent_pid=$!; trap 'kill $agent_pid $server_pid 2>/dev/null || true' EXIT INT TERM; wait $server_pid"

echo.
echo CampusNet has stopped.
pause
