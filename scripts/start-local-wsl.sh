#!/usr/bin/env bash
set -euo pipefail

cd "$HOME/campusnet"
git pull --ff-only
make

./bin/campusnet-server --http-bind 127.0.0.1 --udp-bind 0.0.0.0 &
server_pid=$!

cleanup() {
  if [[ -n "${agent_pid:-}" ]]; then
    kill "$agent_pid" 2>/dev/null || true
    wait "$agent_pid" 2>/dev/null || true
  fi
  kill "$server_pid" 2>/dev/null || true
  wait "$server_pid" 2>/dev/null || true
}
trap cleanup EXIT INT TERM

sleep 1
./bin/campusnet-agent --server 127.0.0.1 --id "$(hostname)-local" &
agent_pid=$!

echo
echo "CampusNet is running."
echo "Open the Vercel dashboard and click Connect my server."
echo "Use http://127.0.0.1:8080 when prompted."
echo "Keep this WSL terminal open. Press Ctrl+C to stop."
wait "$server_pid"
