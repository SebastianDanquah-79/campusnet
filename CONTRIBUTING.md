# Contributing to CampusNet

CampusNet is a learning-oriented networking project. Contributions should improve correctness, observability, reliability, and clarity.

## Suggested pair-work split

### C networking contributor
- Own the UDP heartbeat protocol and agent behavior.
- Review socket lifecycle, timeouts, malformed datagrams, and reconnection behavior.
- Add tests for packet parsing and agent/server communication.
- Document protocol changes before implementing them.

### Dashboard and integration contributor
- Own the browser dashboard and its use of the HTTP/JSON API.
- Improve API response consistency and user-facing error states.
- Add tests for dashboard rendering and filtering.
- Keep the interface usable on small screens and low-bandwidth connections.

### Shared responsibilities
- Agree on protocol/API changes before merging.
- Review each other's pull requests.
- Test on a private LAN with devices you are authorized to monitor.
- Keep the README and architecture documentation accurate.

## Development workflow

1. Create a branch from `main`, for example `feat/udp-retry` or `feat/device-filters`.
2. Make one focused change per pull request.
3. Build with `make` and run `make test`.
4. Explain the change, the reason for it, and how it was tested.
5. Request a review from the other contributor before merging.

## Code conventions

- Compile with the project's C11 warning flags.
- Check return values from system calls and allocations.
- Keep network input bounded and validate it before using it.
- Protect shared state with the existing mutex or document a safer alternative.
- Avoid shelling out to external commands from the server or agent.
- Do not commit database files, logs, binaries, credentials, or machine-specific data.

## Safety and deployment

Only run CampusNet on devices and networks you own or are explicitly authorized to administer. The current MVP uses unauthenticated UDP heartbeats and an unauthenticated HTTP dashboard. Keep it on a trusted lab LAN and do not expose its ports to the public internet.
