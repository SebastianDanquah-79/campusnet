# CampusNet

CampusNet is a lightweight LAN monitoring system built around a networking engine written in C. It is intended for computer laboratories, schools, small offices, and other networks whose administrators need a simple view of device availability and heartbeat health.

> **Status:** Working MVP foundation. The C server, UDP agent, browser dashboard, and build instructions are included. This is not yet a production-grade network-management platform.

## What it does

- Receives periodic device heartbeats over UDP.
- Records device ID, hostname, operating system, source IP, reported uptime, and heartbeat sequence.
- Measures agent-to-server round-trip time using heartbeat acknowledgements.
- Marks devices offline when heartbeats stop arriving.
- Records online, offline, and reconnection events.
- Exposes a small HTTP/JSON API.
- Serves a responsive dashboard from the C server.

CampusNet does not inspect user traffic, capture packets, read files, or execute commands on monitored computers. Agents send only the monitoring fields documented below.

## Architecture

```text
 Linux/macOS host                         Monitoring host
+---------------------+      UDP       +------------------------+
| campusnet-agent     |  heartbeat +   | CampusNet C server      |
| written in C        |  acknowledgement|                        |
+---------------------+                | UDP receiver :9000      |
                                       | Device state + events   |
                                       | HTTP API + static UI    |
                                       | HTTP server :8080       |
                                       +-----------+------------+
                                                   |
                                                 HTTP
                                                   |
                                       +-----------v------------+
                                       | Browser dashboard      |
                                       +------------------------+
```

The UDP listener and HTTP server run in separate threads. HTTP clients are handled concurrently. Shared device and event state is protected by a pthread mutex.

## Deploy the dashboard on Vercel

The repository's Vercel project is configured to publish the static frontend from the `web/` directory. Pushes to `main` trigger a new deployment.

The Vercel deployment hosts the browser interface only. The C monitoring server is a separate long-running process and must run on a machine or hosting service that can receive agent UDP heartbeats. The dashboard's API calls must be routed to a reachable CampusNet server before live device data can appear. Until that server is connected, the interface will display a server-unreachable notice rather than fabricated device data.

For a local LAN installation, run the C server as described below and access its own dashboard at `http://SERVER_LAN_IP:8080`. This same-origin deployment is the currently supported end-to-end setup.

Do not expose the unauthenticated MVP server to the public internet.

## Requirements

- Linux or macOS
- GCC or Clang
- POSIX threads and sockets
- Make
- A browser on the same network

## Build

From the repository root:

```sh
make
```

This creates:

- `bin/campusnet-server`
- `bin/campusnet-agent`

## Run the server

On the computer that will act as the monitoring host:

```sh
./bin/campusnet-server
```

By default, the server listens on:

- HTTP dashboard/API: TCP port `8080`
- Heartbeat receiver: UDP port `9000`

Open `http://localhost:8080` on the server, or `http://SERVER_LAN_IP:8080` from another computer on the same LAN.

Optional settings:

```sh
./bin/campusnet-server --bind 0.0.0.0 --http-port 8080 --udp-port 9000
```

Use `--bind 127.0.0.1` to restrict access to the local machine during development.

## Run an agent

Find the server's LAN IP address, then run the agent on a monitored computer:

```sh
./bin/campusnet-agent --server 192.168.1.10
```

Optional settings:

```sh
./bin/campusnet-agent --server 192.168.1.10 --port 9000 --interval 5 --id lab-pc-01
```

The default heartbeat interval is five seconds. The default offline threshold is fifteen seconds. Use a unique device ID for each agent.

Stop either process with Ctrl+C.

## API

| Method | Endpoint | Purpose |
|---|---|---|
| GET | `/api/health` | Server health and uptime |
| GET | `/api/summary` | Device totals and average reported RTT |
| GET | `/api/devices` | Current device inventory and status |
| GET | `/api/events` | Recent online/offline/reconnection events |

The dashboard refreshes the API automatically. API responses are JSON.

## Heartbeat protocol

The agent sends a tab-delimited UDP datagram:

```text
CN1 <tab> device_id <tab> hostname <tab> platform <tab> uptime_seconds <tab> sequence <tab> previous_rtt_ms
```

The server replies to the sending address with:

```text
ACK <tab> sequence
```

The agent measures the time between sending a heartbeat and receiving the acknowledgement. That measurement is included in the next heartbeat. The first RTT value is unavailable and is represented as `-1`.

## Network and firewall

Allow TCP `8080` from administrator devices and UDP `9000` from the monitored LAN. You may choose different ports using the server flags. Do not expose these ports to the public internet.

## Security and privacy

This MVP is designed for a trusted, controlled LAN. It does not yet implement agent authentication, encryption, user accounts, or role-based access. Do not deploy it on an untrusted network or expose it directly to the internet. Use it only on networks and devices you own or are explicitly authorized to administer. Avoid collecting personal information in device IDs.

## Current limitations

- Device and event data are held in memory and are lost when the server restarts.
- There is no agent authentication or encrypted transport in this MVP.
- The server currently supports IPv4 binding.
- The dashboard is read-only.
- This is availability monitoring, not deep packet inspection or a full network-management suite.

## Roadmap

1. Persistent SQLite storage and restart recovery.
2. Authenticated agents and administrator login.
3. TLS for the dashboard/API and authenticated heartbeat messages.
4. Configuration file and structured logging.
5. Subnet inventory and explicitly authorized reachability checks.
6. Exportable uptime reports and alert integrations.
7. Packaging, service installation, and deployment documentation.

## Development

```sh
make clean
make
make test
```

The test target runs the project's lightweight local smoke test.

## License

MIT. See [LICENSE](LICENSE).
