const form = document.querySelector("#assignments");
const rows = document.querySelector("#rows");
const template = document.querySelector("#row");
const notice = document.querySelector("#notice");
const add = document.querySelector("#add");
const save = document.querySelector("#save");
let initialized = false;
let saving = false;

function updateControls() {
  document.querySelector("#empty").hidden = rows.children.length > 0;
  add.disabled = !initialized || saving || rows.children.length >= 20;
  save.disabled = !initialized || saving;
}

function appendFeeder(feeder = {}) {
  const row = template.content.firstElementChild.cloneNode(true);
  row.querySelector("legend").textContent = feeder.name ?? "New feeder";
  row.elements.namedItem("name").value = feeder.name ?? "";
  row.elements.namedItem("hardware_id").value = feeder.hardware_id ?? "";
  row.querySelector(".remove").addEventListener("click", () => {
    row.remove();
    updateControls();
  });
  rows.append(row);
  return row;
}

function renderStatus(feeders) {
  const live = new Map(feeders.map(feeder => [feeder.hardware_id, feeder.connected]));
  for (const row of rows.children) {
    const id = row.elements.namedItem("hardware_id").value.trim();
    row.querySelector(".usb-status").textContent =
      !live.has(id) ? "Unassigned" : live.get(id) ? "USB connected" : "Offline";
  }
}

add.addEventListener("click", () => {
  appendFeeder().elements.namedItem("name").focus();
  updateControls();
});

form.addEventListener("submit", async event => {
  event.preventDefault();
  const feeders = Array.from(rows.children, row => ({
    name: row.elements.namedItem("name").value.trim().toLowerCase(),
    hardware_id: row.elements.namedItem("hardware_id").value.trim(),
  }));
  saving = true;
  updateControls();
  for (const row of rows.children) row.disabled = true;
  try {
    const response = await fetch("/api/feeders", {
      method: "PUT",
      headers: {"Content-Type": "application/json"},
      body: JSON.stringify({feeders}),
    });
    const result = await response.json();
    if (!response.ok) {
      const message = Array.isArray(result.detail) ? result.detail[0].msg : result.detail;
      throw new Error(message || "Could not save assignments.");
    }
    for (const [index, row] of Array.from(rows.children).entries()) {
      row.querySelector("legend").textContent = result[index].name;
      row.elements.namedItem("name").value = result[index].name;
    }
    renderStatus(result);
    notice.textContent = "Feeder assignments saved.";
  } catch (error) {
    notice.textContent = error.message;
  } finally {
    for (const row of rows.children) row.disabled = false;
    saving = false;
    updateControls();
  }
});

async function poll() {
  const connection = document.querySelector("#connection");
  try {
    const response = await fetch("/api/state", {cache: "no-store"});
    if (!response.ok) throw new Error("Host unavailable");
    const {printer, feeders} = await response.json();
    connection.textContent = {
      unconfigured: "Unconfigured", connecting: "Connecting",
      connected: "Connected", disconnected: "Disconnected",
    }[printer.connection] ?? "Unknown";
    document.querySelector("#klipper").textContent = printer.objects.webhooks?.state || "—";
    document.querySelector("#print-state").textContent = printer.objects.print_stats?.state || "—";
    document.querySelector("#filename").textContent = printer.objects.print_stats?.filename || "—";
    if (!initialized) {
      for (const feeder of feeders) appendFeeder(feeder);
      initialized = true;
      updateControls();
    }
    renderStatus(feeders);
  } catch {
    connection.textContent = "Host unavailable";
    for (const id of ["klipper", "print-state", "filename"]) {
      document.getElementById(id).textContent = "—";
    }
    for (const row of rows.children) row.querySelector(".usb-status").textContent = "Unknown";
  } finally {
    setTimeout(poll, 1000);
  }
}

poll();
