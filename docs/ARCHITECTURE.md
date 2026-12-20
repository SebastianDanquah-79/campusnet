# CampusNet Architecture

## Runtime components

CampusNet consists of two C programs and a browser interface:

1. **Agent:** runs on each monitored host and sends periodic UDP heartbeats.
2. **Server:** receives heartbeats, tracks device state, exposes an HTTP API, and serves the dashboard.
3. **Dashboard:** browser UI that polls the server API and renders network status.

The server is the central point of observation. Agents do not connect to each other and do not inspect a device's user traffic.

## Server threads

- The main thread accepts HTTP connections on TCP port 8080 by default.
- A UDP receiver thread listens for agent heartbeats on UDP port 9000.
- An offline-monitor thread checks for stale heartbeats once per second.
- Each accepted HTTP connection is handled by a short-lived worker thread.
- Device and event arrays are protected by a pthread mutex.

The server serves only three static files from the `web/` directory. API routes are handled directly by the C HTTP server.

## Heartbeat exchange

The agent sends a tab-delimited UDP datagram:

| Field | Meaning |
|---|---|
| `CN1` | Protocol identifier/version |
| `device_id` | Stable identifier supplied to the agent |
| `hostname` | Hostname reported by the operating system |
| `platform` | Operating system and machine architecture |
| `uptime_seconds` | Host uptime where available |
| `sequence` | Agent heartbeat counter |
| `previous_rtt_ms` | RTT measured during the preceding heartbeat exchange; `-1` means unavailable |

The server records the packet's source IPv4 address and replies with `ACK<TAB>sequence`. The agent measures the elapsed time between sending and receiving the acknowledgement. That value is sent with its next heartbeat.

UDP is used because each heartbeat is a small, independent message. A missing acknowledgement is treated as a missed sample; the next heartbeat is sent on the normal interval.

## Device state machine

```text
              first valid heartbeat
       UNKNOWN ------------------------> ONLINE
                                          |
                                          | no heartbeat for > 15 seconds
                                          v
                                        OFFLINE
                                          |
                                          | next valid heartbeat
                                          v
                                       ONLINE
```

The server records `device_online`, `device_offline`, and `device_reconnected` events. The dashboard displays the latest 100 events.

## HTTP API

### `GET /api/health`

Returns server identity, version, and process uptime.

### `GET /api/summary`

Returns total, online, and offline device counts, plus the average of known RTT samples for online devices.

### `GET /api/devices`

Returns device identifiers, hostnames, platforms, source IP addresses, status, last-seen timestamp, reported uptime, sequence number, and most recent known RTT.

### `GET /api/events`

Returns recent status transition events, newest first.

## State and limits

The MVP stores device and event state in process memory. State is lost when the server stops. Capacity is limited to 256 devices and 500 retained events. The event API returns at most 100 events.

The current server supports IPv4. The dashboard is read-only and refreshes every five seconds.

## Security model

The MVP is designed for a trusted, controlled LAN. Heartbeats and dashboard/API responses are not encrypted, and agents are not authenticated. UDP source addresses can be spoofed on some networks. The server should therefore not be exposed to the public internet.

A production release needs authenticated agents, encrypted transport, administrator authentication, persistent storage, configuration management, rate limiting, and deployment hardening.
