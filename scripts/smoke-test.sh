#!/usr/bin/env sh
set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT_DIR"

if ! command -v curl >/dev/null 2>&1; then
  echo "curl is required for the smoke test." >&2
  exit 1
fi

HTTP_PORT=18080
UDP_PORT=19000
LOG_FILE=\${TMPDIR:-/tmp}/campusnet-smoke-test.log

./bin/campusnet-server --bind 127.0.0.1 \
  --http-port "$HTTP_PORT" --udp-port "$UDP_PORT" >"$LOG_FILE" 2>&1 &
SERVER_PID=$!

cleanup() {
  kill "$SERVER_PID" 2>/dev/null || true
  wait "$SERVER_PID" 2>/dev/null || true
}
trap cleanup EXIT INT TERM

attempt=0
until curl --silent --fail "http://127.0.0.1:$HTTP_PORT/api/health" >/dev/null; do
  attempt=$((attempt + 1))
  if [ "$attempt" -ge 10 ]; then
    cat "$LOG_FILE" >&2
    echo "CampusNet server did not become ready." >&2
    exit 1
  fi
  sleep 1
done

curl --silent --fail "http://127.0.0.1:$HTTP_PORT/api/health" | grep -q '"ok":true'
curl --silent --fail "http://127.0.0.1:$HTTP_PORT/api/devices" | grep -q '"devices":\[\]'
curl --silent --fail "http://127.0.0.1:$HTTP_PORT/" | grep -q 'CampusNet'
./bin/campusnet-agent --help >/dev/null

echo "CampusNet smoke test passed."
