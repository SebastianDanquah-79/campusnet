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
  refresh: document.getElementById("refresh-button"),
  connect: document.getElementById("connect-button"),
  dialog: document.getElementById("connect-dialog"),
  connectForm: document.getElementById("connect-form"),
  serverUrl: document.getElementById("server-url"),
  connectMessage: document.getElementById("connect-message"),
  connectSubmit: document.getElementById("connect-submit"),
  cancelConnect: document.getElementById("cancel-connect")
};

let cachedDevices = [];
let apiBase = "";
const savedServerUrl = localStorage.getItem("campusnet.serverUrl");
if (savedServerUrl) elements.serverUrl.value = savedServerUrl;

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
  elements.serverStatus.textContent = online ? "Server connected" : "Not connected";
  elements.notice.hidden = online;
  elements.connect.classList.toggle("connected", online);
  elements.connect.textContent = online ? "Server connected" : "Connect my server";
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
  const response = await fetch(apiBase + path, {
    mode: "cors",
    credentials: "omit",
    headers: { Accept: "application/json" },
    cache: "no-store"
  });
  if (!response.ok) throw new Error("Request failed: " + path + " (" + response.status + ")");
  return response.json();
}

async function refreshDashboard() {
  if (!apiBase) {
    setConnectionState(false);
    elements.lastUpdated.textContent = "Not connected";
    return;
  }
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

function setConnectMessage(message, type = "") {
  elements.connectMessage.textContent = message;
  elements.connectMessage.className = "connect-message" + (type ? " " + type : "");
}

function normalizeServerUrl(value) {
  const url = new URL(value.trim());
  if (url.protocol !== "http:" && url.protocol !== "https:") {
    throw new Error("Use an http:// or https:// server address.");
  }
  if (url.username || url.password || url.search || url.hash || (url.pathname !== "/" && url.pathname !== "")) {
    throw new Error("Enter only the server address, without a path, login, or query string.");
  }
  const localHosts = ["localhost", "127.0.0.1", "[::1]"];
  if (window.location.protocol === "https:" && url.protocol === "http:" &&
      !localHosts.includes(url.hostname)) {
    throw new Error("From this secure website, use localhost over HTTP or an HTTPS server address.");
  }
  return url.origin;
}

async function connectToServer(event) {
  event.preventDefault();
  let target;
  try {
    target = normalizeServerUrl(elements.serverUrl.value);
  } catch (error) {
    setConnectMessage(error.message, "error");
    return;
  }

  elements.connectSubmit.disabled = true;
  elements.connectSubmit.textContent = "Connecting…";
  setConnectMessage("Checking the CampusNet server. Your browser may ask permission to access this computer.");
  const controller = new AbortController();
  const timeout = window.setTimeout(() => controller.abort(), 6000);

  try {
    const response = await fetch(target + "/api/health", {
      method: "GET",
      mode: "cors",
      credentials: "omit",
      cache: "no-store",
      headers: { Accept: "application/json" },
      signal: controller.signal
    });
    if (!response.ok) throw new Error("The server returned HTTP " + response.status + ".");
    const health = await response.json();
    if (!health.ok || health.name !== "CampusNet") {
      throw new Error("That address responded, but it is not a CampusNet server.");
    }

    apiBase = target;
    localStorage.setItem("campusnet.serverUrl", target);
    setConnectionState(true);
    setConnectMessage("Connected successfully.", "success");
    elements.lastUpdated.textContent = "Connected to " + target;
    elements.dialog.close();
    await refreshDashboard();
  } catch (error) {
    console.error("CampusNet connection failed:", error);
    apiBase = "";
    setConnectionState(false);
    if (error.name === "AbortError") {
      setConnectMessage("Connection timed out. Check that the C server is running at " + target + ".", "error");
    } else {
      setConnectMessage("Could not connect. Start the C server, allow local-network access if prompted, and try again. Details: " + error.message, "error");
    }
    elements.lastUpdated.textContent = "Connection failed";
  } finally {
    window.clearTimeout(timeout);
    elements.connectSubmit.disabled = false;
    elements.connectSubmit.textContent = "Connect";
  }
}

elements.connect.addEventListener("click", () => {
  if (savedServerUrl) elements.serverUrl.value = savedServerUrl;
  setConnectMessage("Default: this computer's local CampusNet server.");
  elements.dialog.showModal();
});

elements.cancelConnect.addEventListener("click", () => elements.dialog.close());
elements.connectForm.addEventListener("submit", connectToServer);
elements.refresh.addEventListener("click", () => {
  if (!apiBase) {
    elements.dialog.showModal();
    return;
  }
  refreshDashboard();
});
elements.search.addEventListener("input", renderDevices);
setConnectionState(false);
elements.lastUpdated.textContent = "Not connected";
window.setInterval(() => {
  if (apiBase) refreshDashboard();
}, REFRESH_INTERVAL_MS);
