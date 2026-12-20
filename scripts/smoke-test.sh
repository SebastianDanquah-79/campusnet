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
LOG_FILE=/tmp/campusnet-smoke-test.log
AGENT_LOG=/tmp/campusnet-agent-smoke-test.log

./bin/campusnet-server --bind 127.0.0.1 \
  --http-port "$HTTP_PORT" --udp-port "$UDP_PORT" >"$LOG_FILE" 2>&1 &
SERVER_PID=$!
AGENT_PID=

cleanup() {
  if [ -n "$AGENT_PID" ]; then
    kill "$AGENT_PID" 2>/dev/null || true
    wait "$AGENT_PID" 2>/dev/null || true
  fi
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

curl --silent --show-error -i \
  -H 'Origin: https://campusnet-nu.vercel.app' \
  "http://127.0.0.1:$HTTP_PORT/api/health" |
  grep -qi 'Access-Control-Allow-Origin: https://campusnet-nu.vercel.app'

curl --silent --show-error -i -X OPTIONS \
  -H 'Origin: https://campusnet-nu.vercel.app' \
  -H 'Access-Control-Request-Method: GET' \
  "http://127.0.0.1:$HTTP_PORT/api/health" |
  grep -qi 'Access-Control-Allow-Methods: GET, OPTIONS'

if curl --silent --show-error -i \
  -H 'Origin: https://untrusted.example' \
  "http://127.0.0.1:$HTTP_PORT/api/health" |
  grep -qi 'Access-Control-Allow-Origin'; then
  echo "Unexpected CORS permission for an untrusted origin." >&2
  exit 1
fi
curl --silent --fail "http://127.0.0.1:$HTTP_PORT/api/devices" | grep -q '"devices":\[\]'
curl --silent --fail "http://127.0.0.1:$HTTP_PORT/" | grep -q 'CampusNet'
./bin/campusnet-agent --help >/dev/null

./bin/campusnet-agent --server 127.0.0.1 --port "$UDP_PORT" \
  --interval 2 --id campusnet-smoke-test >"$AGENT_LOG" 2>&1 &
AGENT_PID=$!
sleep 1
curl --silent --fail "http://127.0.0.1:$HTTP_PORT/api/devices" | grep -q 'campusnet-smoke-test'
kill "$AGENT_PID" 2>/dev/null || true
wait "$AGENT_PID" 2>/dev/null || true
AGENT_PID=

echo "CampusNet HTTP and UDP smoke tests passed."
