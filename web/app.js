const REFRESH_INTERVAL_MS = 5000;

const elements = {
  serverDot: document.getElementById("server-dot"),
  serverStatus: document.getElementById("server-status"),
  notice: document.getElementById("connection-notice"),
  lastUpdated: document.getElementById("last-updated"),
  total: document.getElementById("total-devices"),
  online: document.getElementById("online-devices"),
  offline: document.getElementById("offline-devices"),
  averageRtt: document.getElementById("average-rtt"),
  tableBody: document.getElementById("device-table-body"),
  deviceCount: document.getElementById("device-count"),
  eventList: document.getElementById("activity-list"),
  eventCount: document.getElementById("event-count"),
  search: document.getElementById("device-search"),
  refresh: document.getElementById("refresh-button")
};

let cachedDevices = [];

function formatDuration(totalSeconds) {
  const seconds = Math.max(0, Number(totalSeconds) || 0);
  const days = Math.floor(seconds / 86400);
  const hours = Math.floor((seconds % 86400) / 3600);
  const minutes = Math.floor((seconds % 3600) / 60);
  if (days) return days + "d " + hours + "h";
  if (hours) return hours + "h " + minutes + "m";
  return minutes + "m";
}

function relativeTime(timestamp) {
  const seconds = Math.max(0, Math.floor(Date.now() / 1000 - Number(timestamp)));
  if (seconds < 5) return "Just now";
  if (seconds < 60) return seconds + "s ago";
  if (seconds < 3600) return Math.floor(seconds / 60) + "m ago";
  if (seconds < 86400) return Math.floor(seconds / 3600) + "h ago";
  return Math.floor(seconds / 86400) + "d ago";
}

function setConnectionState(online) {
  elements.serverDot.classList.toggle("online", online);
  elements.serverDot.classList.toggle("offline", !online);
  elements.serverStatus.textContent = online ? "Server connected" : "Server unreachable";
  elements.notice.hidden = online;
}

function makeCell(text, className = "") {
  const cell = document.createElement("td");
  if (className) cell.className = className;
  cell.textContent = text;
  return cell;
}

function renderDevices() {
  const query = elements.search.value.trim().toLowerCase();
  const filtered = cachedDevices.filter((device) => {
    const searchable = [
      device.hostname, device.device_id, device.ip, device.platform, device.status
    ].join(" ").toLowerCase();
    return searchable.includes(query);
  });

  elements.deviceCount.textContent =
    filtered.length + " device" + (filtered.length === 1 ? "" : "s");
  elements.tableBody.replaceChildren();

  if (filtered.length === 0) {
    const row = document.createElement("tr");
    const cell = makeCell(
      cachedDevices.length ? "No devices match this search." : "Waiting for devices to send heartbeats…",
      "empty-cell"
    );
    cell.colSpan = 7;
    row.append(cell);
    elements.tableBody.append(row);
    return;
  }

  for (const device of filtered) {
    const row = document.createElement("tr");

    const nameCell = document.createElement("td");
    const name = document.createElement("div");
    name.className = "device-name";
    name.textContent = device.hostname || "Unknown host";
    const id = document.createElement("div");
    id.className = "device-id";
    id.textContent = device.device_id || "No device ID";
    nameCell.append(name, id);

    const statusCell = document.createElement("td");
    const pill = document.createElement("span");
    pill.className = "status-pill " + (device.status === "online" ? "online" : "offline");
    pill.textContent = device.status || "unknown";
    statusCell.append(pill);

    row.append(
      nameCell,
      makeCell(device.ip || "—"),
      makeCell(device.platform || "—"),
      statusCell,
      makeCell(relativeTime(device.last_seen_at)),
      makeCell(device.rtt_ms == null ? "—" : Number(device.rtt_ms).toFixed(1) + " ms", "rtt-value"),
      makeCell(formatDuration(device.uptime_seconds))
    );
    elements.tableBody.append(row);
  }
}

function renderEvents(events) {
  elements.eventCount.textContent =
    events.length + " event" + (events.length === 1 ? "" : "s");
  elements.eventList.replaceChildren();

  if (events.length === 0) {
    const empty = document.createElement("div");
    empty.className = "empty-activity";
    empty.textContent = "No activity recorded yet.";
    elements.eventList.append(empty);
    return;
  }

  for (const event of events) {
    const item = document.createElement("div");
    item.className = "activity-item";
    const marker = document.createElement("div");
    marker.className = "event-marker";
    const kind = String(event.type || "").replace("device_", "");
    marker.classList.add(kind === "offline" ? "offline" : kind === "reconnected" ? "reconnected" : "online");
    marker.textContent = kind === "offline" ? "!" : kind === "reconnected" ? "↻" : "+";

    const copy = document.createElement("div");
    copy.className = "event-copy";
    const title = document.createElement("div");
    title.className = "event-title";
    const label = kind === "offline" ? "Device went offline" :
      kind === "reconnected" ? "Device reconnected" : "Device came online";
    title.textContent = label + ": " + (event.hostname || event.device_id || "Unknown device");
    const detail = document.createElement("div");
    detail.className = "event-detail";
    detail.textContent = (event.ip || "IP unavailable") + " · ID " + (event.device_id || "unknown");
    copy.append(title, detail);

    const time = document.createElement("div");
    time.className = "event-time";
    time.textContent = relativeTime(event.timestamp);
    item.append(marker, copy, time);
    elements.eventList.append(item);
  }
}

async function getJson(path) {
  const response = await fetch(path, {
    headers: { Accept: "application/json" },
    cache: "no-store"
  });
  if (!response.ok) throw new Error("Request failed: " + path + " (" + response.status + ")");
  return response.json();
}

async function refreshDashboard() {
  try {
    const results = await Promise.all([
      getJson("/api/summary"),
      getJson("/api/devices"),
      getJson("/api/events")
    ]);
    const summary = results[0];
    const devices = results[1];
    const events = results[2];

    elements.total.textContent = summary.total_devices;
    elements.online.textContent = summary.online_devices;
    elements.offline.textContent = summary.offline_devices;
    elements.averageRtt.textContent = summary.average_rtt_ms == null
      ? "—" : Number(summary.average_rtt_ms).toFixed(1) + " ms";
    cachedDevices = Array.isArray(devices.devices) ? devices.devices : [];
    renderDevices();
    renderEvents(Array.isArray(events.events) ? events.events : []);
    setConnectionState(true);
    elements.lastUpdated.textContent = "Updated " + new Date().toLocaleTimeString();
  } catch (error) {
    console.error("CampusNet refresh failed:", error);
    setConnectionState(false);
    elements.lastUpdated.textContent = "Update failed";
  }
}

elements.refresh.addEventListener("click", refreshDashboard);
elements.search.addEventListener("input", renderDevices);
refreshDashboard();
window.setInterval(refreshDashboard, REFRESH_INTERVAL_MS);
