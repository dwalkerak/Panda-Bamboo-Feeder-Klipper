const tabs = document.querySelector("#feeder-tabs");
const feederOrderStatus = document.querySelector("#feeder-order-status");
const panel = document.querySelector("#feeder-panel");
const scan = document.querySelector("#scan");
const scanStatus = document.querySelector("#scan-status");
const savingRunout = new Set();
const template = document.querySelector("#feeder-template");
const language = document.querySelector("#language");
const languageNotice = document.querySelector("#language-notice");
const softwareVersion = document.querySelector("#feeder-software-version");
const helpTooltip = document.querySelector("#setting-help-tooltip");
let helpAnchor = null;
const savingLanguage = new Set();
let printerSensors = [];
const deviceSettings = new Map();
const openSections = new Map();
const openFeederLogs = new Map();
const logSettingsDrafts = new Map();
const handoffDrafts = new Map();
const nameDrafts = new Map();
const saving = new Set();
const pendingActions = new Set();
let printerIdle = false;
let printerPaused = false;
let printerPrinting = false;
let feederPathBusy = false;
let feederFault = null;
let simulationSource = null;
const runoutDialog = document.querySelector("#simulate-runout-dialog");
let hold = null;
const setupTests = [
  ["fulltest", "full", "Full Test", "Runs the buffer travel test, then the pressure test with the new parking amount. About 4–8 minutes. Heats the nozzle and uses about 30 cm of filament."],
  ["btest", "buffer", "Buffer Travel Test", "Measures carriage travel and sets the parking amount, leaving 5 mm for retractions. About 20 seconds. Uses no filament or heat."],
  ["ptest", "pressure", "Pressure Test", "Finds the lowest currents that push the carriage and hold filament. Adds one level of margin to push current and two steps to holding current. About 4–8 minutes. Heats the nozzle and uses about 30 cm of filament."],
];
let feeders = new Map();
let selected = null;
let tabSignature = "";
let tabDrag = null;
let suppressTabClick = false;
let savingTabOrder = false;
let scanning = false;
let usbEnabled = false;
let catalogRequest;

async function request(path, method = "GET", payload) {
  const options = {method, cache: "no-store"};
  if (payload !== undefined) {
    options.headers = {"Content-Type": "application/json"};
    options.body = JSON.stringify(payload);
  }
  const response = await fetch(path, options);
  const body = await response.json();
  if (!response.ok) {
    const detail = Array.isArray(body.detail) ? body.detail[0]?.msg : body.detail;
    throw new Error(detail || "The host could not complete the request.");
  }
  return body;
}

function feederPath(id, resource) {
  return `/api/feeders/${encodeURIComponent(id)}/${resource}`;
}

function labelFor(feeder) {
  return feeder.name || "USB " + feeder.hardware_id.slice(-6);
}

function selectFeeder(id, focus = false) {
  if (selected !== id) {
    endHold();
    languageNotice.textContent = "";
  }
  selected = id;
  for (const tab of tabs.children) {
    const active = tab.dataset.id === id;
    tab.setAttribute("aria-selected", String(active));
    tab.tabIndex = active ? 0 : -1;
    if (active) {
      panel.setAttribute("aria-labelledby", tab.id);
      if (focus) tab.focus();
    }
  }
  renderPanel();
}

async function moveFeederTab(source, target) {
  if (savingTabOrder || source === target) return;
  const ids = [...feeders.values()].filter(feeder => feeder.name).map(feeder => feeder.hardware_id);
  const from = ids.indexOf(source);
  const to = ids.indexOf(target);
  if (from < 0 || to < 0) return;
  ids.splice(from, 1);
  ids.splice(to, 0, source);
  savingTabOrder = true;
  feederOrderStatus.hidden = true;
  try {
    await request("/api/feeders/order", "PUT", {hardware_ids: ids});
    await refresh();
    feederOrderStatus.textContent = "Feeder tab order saved.";
  } catch (error) {
    feederOrderStatus.textContent = error.message;
  } finally {
    feederOrderStatus.hidden = false;
    savingTabOrder = false;
  }
}

function clearTabDrag() {
  if (!tabDrag) return;
  tabDrag.source.classList.remove("dragging");
  tabDrag.target?.classList.remove("drop-target");
  tabDrag = null;
}

tabs.addEventListener("pointerdown", event => {
  if (!event.isPrimary || event.button !== 0) return;
  suppressTabClick = false;
  const source = event.target.closest(".reorderable");
  if (!source || savingTabOrder) return;
  tabDrag = {source, target: null, pointerId: event.pointerId, x: event.clientX, y: event.clientY, started: false};
});

tabs.addEventListener("pointermove", event => {
  const drag = tabDrag;
  if (!drag || event.pointerId !== drag.pointerId) return;
  if (!drag.started) {
    if (Math.hypot(event.clientX - drag.x, event.clientY - drag.y) < 8) return;
    drag.started = true;
    suppressTabClick = true;
    drag.source.setPointerCapture(event.pointerId);
    drag.source.classList.add("dragging");
  }
  const hit = document.elementFromPoint(event.clientX, event.clientY)?.closest(".reorderable");
  const target = hit && hit !== drag.source ? hit : null;
  if (target === drag.target) return;
  drag.target?.classList.remove("drop-target");
  drag.target = target;
  target?.classList.add("drop-target");
});

window.addEventListener("pointerup", event => {
  if (!tabDrag || event.pointerId !== tabDrag.pointerId) return;
  const {source, target} = tabDrag;
  clearTabDrag();
  if (target) void moveFeederTab(source.dataset.id, target.dataset.id);
});

for (const eventName of ["pointercancel", "lostpointercapture"]) {
  tabs.addEventListener(eventName, event => {
    if (event.pointerId === tabDrag?.pointerId) clearTabDrag();
  });
}

function renderTabs() {
  const signature = JSON.stringify(Array.from(feeders.values(), f => [f.hardware_id, f.name]));
  if (signature === tabSignature) return;
  tabSignature = signature;
  const entries = [...feeders.keys()];
  const focus = tabs.contains(document.activeElement);
  const canReorder = entries.filter(id => feeders.get(id).name).length > 1;
  clearTabDrag();
  tabs.replaceChildren();
  tabs.hidden = entries.length === 0;
  panel.hidden = entries.length === 0;
  const empty = document.querySelector("#empty");
  empty.hidden = entries.length > 0;
  empty.textContent = "No feeders found. Connect a feeder and select Scan USB.";

  entries.forEach((id, index) => {
    const tab = document.createElement("button");
    tab.type = "button";
    tab.id = `feeder-tab-${index}`;
    tab.dataset.id = id;
    tab.setAttribute("role", "tab");
    tab.setAttribute("aria-controls", panel.id);
    tab.textContent = labelFor(feeders.get(id));
    if (canReorder && feeders.get(id).name) {
      tab.classList.add("reorderable");
      tab.title = "Drag to reorder";
      tab.setAttribute("aria-keyshortcuts", "Shift+ArrowLeft Shift+ArrowRight");
    }
    tab.addEventListener("click", event => {
      if (event.detail && suppressTabClick) {
        suppressTabClick = false;
        return;
      }
      selectFeeder(id);
    });
    tab.addEventListener("keydown", event => {
      if (event.shiftKey && (event.key === "ArrowLeft" || event.key === "ArrowRight")) {
        event.preventDefault();
        const neighbor = entries[index + (event.key === "ArrowLeft" ? -1 : 1)];
        if (neighbor) void moveFeederTab(id, neighbor);
        return;
      }
      const positions = {
        ArrowLeft: (index + entries.length - 1) % entries.length,
        ArrowRight: (index + 1) % entries.length,
        Home: 0,
        End: entries.length - 1,
      };
      if (positions[event.key] !== undefined) {
        event.preventDefault();
        selectFeeder(entries[positions[event.key]], true);
      }
    });
    tabs.append(tab);
  });
  selectFeeder(feeders.has(selected) ? selected : entries[0] ?? null, focus);
}

function updateFeeders(assignments, discovered) {
  const previous = feeders;
  feeders = new Map(assignments.map(feeder => [feeder.hardware_id, feeder]));
  for (const probe of discovered) {
    const entry = feeders.get(probe.hardware_id) ?? {name: null, connected: false};
    feeders.set(probe.hardware_id, {...probe, ...entry, discovered: true});
  }
  for (const [id, entry] of feeders) {
    if (!entry.connected && previous.get(id)?.connected) deviceSettings.delete(id);
  }
  for (const id of previous.keys()) {
    if (!feeders.has(id) || !feeders.get(id).name) {
      deviceSettings.delete(id);
      logSettingsDrafts.delete(id);
      handoffDrafts.delete(id);
    }
  }
  renderTabs();
  renderLiveStatus();
  const feeder = feeders.get(selected);
  if (feeder?.connected && !deviceSettings.has(selected)) loadSettings(selected);
}

function renderLiveStatus() {
  renderLanguage();
  const feeder = feeders.get(selected);
  if (!feeder || panel.hidden) return;
  const status = feeder.telemetry;
  const connection = panel.querySelector(".connection-status");
  const fields = panel.querySelector(".editable-settings");
  fields.hidden = !feeder.connected || !deviceSettings.get(selected)?.saved;
  if (fields.hidden) placeRunoutSetting();

  connection.textContent = !feeder.name ? "Discovered \u00b7 Unassigned"
    : !feeder.enabled ? "Disabled"
    : feeder.connected ? ["USB Connected", status?.state].filter(Boolean).join(" \u00b7 ") : "Offline";
  connection.classList.toggle("online", feeder.connected);
  const enabled = panel.querySelector('input[name="enabled"]');
  if (!enabled.dataset.saving) {
    enabled.checked = Boolean(feeder.enabled);
    enabled.disabled = !feeder.name;
  }
  const runout = panel.querySelector('input[name="pause_on_runout"]');
  if (!savingRunout.has(feeder.hardware_id)) {
    runout.checked = Boolean(feeder.pause_on_runout);
    runout.disabled = !feeder.name;
  }

  const sensors = [];
  for (const [name, sensed] of [
    ["Inlet", status?.in1], ["Gear", status?.in2],
    ["Hub", status?.hub?.main], ["Ext", status?.hub?.ext],
  ]) {
    if (sensed != null) sensors.push([name, sensed ? "Inserted" : "Removed", Boolean(sensed)]);
  }
  if (status?.buf_full != null) sensors.push(["Buffer", status.buf_full ? "Full" : "Empty", Boolean(status.buf_full)]);
  renderPills(".sensor-pills", sensors);

  const devices = [];
  if (status?.driver != null) {
    devices.push(["Motor", status.driver ? "Powered" : "Not Powered", Boolean(status.driver)]);
  }
  if (feeder.name) {
    const active = feeder.connected && status?.macro_link_motion_locked === false;
    devices.push(["Feeder", active ? "Active" : "Inactive", active]);
  }
  const wifiMode = status?.wifi_mode;
  const onRemoteNetwork = wifiMode === "sta+ap" || (wifiMode === "sta" && Boolean(status.ip));
  const usb = Boolean(feeder.connected);
  devices.push(
    ["USB", usb ? "Connected" : "Disconnected", usb],
    onRemoteNetwork ? ["WIFI", "Remote", true]
      : wifiMode === "ap" ? ["WIFI", "Local", "info"] : ["WIFI", "Offline", false],
  );
  renderPills(".device-pills", devices);
  refreshSaveButton(panel.querySelector(".device-settings"), selected);
  renderActionState(feeder);
  renderDiagnostics(feeder);
  renderUsbHubSource(feeder);
  renderHandoffFeeder(feeder);
}

function renderPills(selector, values) {
  panel.querySelector(selector).replaceChildren(...values.map(([name, value, tone]) => {
    const item = document.createElement("li");
    item.textContent = name + ": " + value;
    item.classList.add(typeof tone === "string" ? tone : tone ? "positive" : "warning");
    return item;
  }));
}

async function toggleEnabled(event, id) {
  const input = event.currentTarget;
  const enabled = input.checked;
  input.dataset.saving = "true";
  input.disabled = true;
  try {
    await request(feederPath(id, "assignment"), "PATCH", {enabled});
    await refresh();
    if (selected === id) {
      renderPanel();
      panel.querySelector(".assignment-notice").textContent = enabled ? "Feeder enabled." : "Feeder disabled.";
    }
  } catch (error) {
    if (selected === id) panel.querySelector(".assignment-notice").textContent = error.message;
  } finally {
    delete input.dataset.saving;
    if (selected === id) renderLiveStatus();
  }
}

function closeSettingHelp() {
  if (!helpAnchor) return;
  helpAnchor.setAttribute("aria-expanded", "false");
  helpAnchor.removeAttribute("aria-describedby");
  helpAnchor = null;
  helpTooltip.hidden = true;
}

function positionSettingHelp() {
  if (!helpAnchor) return;
  if (!helpAnchor.isConnected || !helpAnchor.getClientRects().length) {
    closeSettingHelp();
    return;
  }
  const anchor = helpAnchor.getBoundingClientRect();
  const {offsetWidth, offsetHeight} = helpTooltip;
  const left = Math.max(12, Math.min(anchor.right - offsetWidth, innerWidth - offsetWidth - 12));
  const below = anchor.bottom + 8;
  const top = below + offsetHeight <= innerHeight - 12 ? below : Math.max(12, anchor.top - offsetHeight - 8);
  helpTooltip.style.left = left + "px";
  helpTooltip.style.top = top + "px";
}

function wrapSettingHelp(label, title, description) {
  const field = document.createElement("div");
  field.className = "setting-help-field";
  for (const layoutClass of ["enabled-field", "feeder-name", "runout-setting"]) {
    if (label.classList.contains(layoutClass)) {
      label.classList.remove(layoutClass);
      field.classList.add(layoutClass);
    }
  }
  label.replaceWith(field);
  const button = actionButton("?");
  button.className = "setting-help-button";
  button.setAttribute("aria-label", "Help for " + title);
  button.setAttribute("aria-controls", helpTooltip.id);
  button.setAttribute("aria-expanded", "false");
  button.addEventListener("click", () => {
    if (helpAnchor === button) {
      closeSettingHelp();
      return;
    }
    closeSettingHelp();
    helpAnchor = button;
    helpTooltip.textContent = description;
    helpTooltip.hidden = false;
    button.setAttribute("aria-expanded", "true");
    button.setAttribute("aria-describedby", helpTooltip.id);
    positionSettingHelp();
  });
  field.append(label, button);
  return field;
}

document.addEventListener("pointerdown", event => {
  if (helpAnchor && !helpAnchor.contains(event.target) && !helpTooltip.contains(event.target)) closeSettingHelp();
});
document.addEventListener("keydown", event => {
  if (event.key === "Escape") closeSettingHelp();
});
window.addEventListener("resize", positionSettingHelp);
window.addEventListener("scroll", positionSettingHelp, true);

function placeRunoutSetting(alarms = null) {
  const home = panel.querySelector(".host-runout-settings");
  const label = panel.querySelector(".runout-setting");
  const status = panel.querySelector(".runout-status");
  if (alarms) {
    const notify = alarms.querySelector("[name=notify_runout]")?.closest(".setting-help-field") ?? null;
    alarms.insertBefore(label, notify);
    alarms.append(status);
  } else if (!home.contains(label)) {
    home.append(label, status);
  }
}

function rememberExpandedSections(container) {
  for (const section of container.querySelectorAll(".settings-accordion")) {
    openSections.set(section.dataset.sectionKey, section.open);
  }
}

function renderPanel() {
  const feeder = feeders.get(selected);
  rememberExpandedSections(panel);
  if (panel.contains(helpAnchor)) closeSettingHelp();
  panel.replaceChildren();
  if (!feeder) return;
  const id = feeder.hardware_id;
  panel.append(template.content.cloneNode(true));
  wrapSettingHelp(panel.querySelector(".enabled-field"), "Enabled",
    "Assigns this feeder to the printer host and lets the host open a USB session for its MAC. Turning it off releases the USB connection while keeping the feeder name and host preferences.");
  wrapSettingHelp(panel.querySelector(".feeder-name"), "Feeder Name",
    "The logical name the USB host and Klipper use to identify and select this feeder. It is stored on the host and associated with the feeder’s MAC. Deselect an active feeder before renaming it.");
  wrapSettingHelp(panel.querySelector(".runout-setting"), "Pause on Runout",
    "When this feeder is active and its Inlet sensor changes from inserted to empty during a print, Panda-BFF calls the Klipper PBF_PAUSE macro. This preference saves immediately on the host for this feeder.");
  const form = panel.querySelector(".device-settings");
  const nameInput = form.elements.namedItem("name");
  nameInput.value = nameDrafts.get(id) ?? feeder.name ?? "";
  nameInput.disabled = saving.has(id);
  nameInput.addEventListener("input", () => {
    nameDrafts.set(id, nameInput.value);
    refreshSaveButton(form, id);
  });
  form.addEventListener("submit", event => saveSettings(event, id));
  form.addEventListener("invalid", event => {
    const section = event.target.closest(".settings-accordion");
    if (section) section.open = true;
  }, true);
  form.querySelector(".settings-restart").addEventListener("click", () => restartOnly(id));
  refreshSaveButton(form, id);
  const mac = /^[0-9a-f]{12}$/i.test(id) ? id.match(/../g).join(":") : id;
  panel.querySelector(".hardware-id").textContent = "MAC: " + mac;
  panel.querySelector('input[name="enabled"]').addEventListener("change", event => toggleEnabled(event, id));
  panel.querySelector('input[name="pause_on_runout"]').addEventListener("change", event => togglePauseOnRunout(event, id));
  panel.querySelector(".simulate-runout").addEventListener("click", () => {
    const live = feeders.get(id);
    const target = feeders.get(live.handoff_hardware_id);
    const stop = runoutDialog.querySelector('select[name="stop"]');
    const hasHub = typeof live.telemetry?.hub?.main === "boolean";
    stop.options[0].disabled = !hasHub;
    stop.value = hasHub ? "HUB" : "IN2";
    runoutDialog.querySelector(".runout-test-route").textContent = target
      ? `From ${live.name} to ${target.name}.`
      : `No standby is assigned to ${live.name}. The print will pause for inspection.`;
    simulationSource = id;
    runoutDialog.returnValue = "cancel";
    runoutDialog.showModal();
  });
  if (feeder.name) renderDiagnosticsSection(id);
  renderLiveStatus();
  if (!feeder.connected) {
    panel.querySelector(".settings-notice").textContent = !feeder.name
      ? "Name this feeder before enabling it."
      : feeder.enabled ? "Connect this feeder over USB to edit its settings."
      : "Enable this feeder to connect and edit its settings.";
  } else if (deviceSettings.get(id)?.saved) {
    renderSettings(id);
  } else if (deviceSettings.has(id)) {
    panel.querySelector(".settings-notice").textContent =
      deviceSettings.get(id).error || "Loading feeder settings\u2026";
  } else {
    loadSettings(id);
  }
}

function settingsCatalog() {
  catalogRequest ??= request("/api/feeder-settings?view=alt").catch(error => {
    catalogRequest = undefined;
    throw error;
  });
  return catalogRequest;
}

async function loadSettings(id) {
  if (deviceSettings.has(id)) return;
  const record = {};
  deviceSettings.set(id, record);
  if (selected === id) panel.querySelector(".settings-notice").textContent = "Loading feeder settings\u2026";
  try {
    const [groups, settings] = await Promise.all([
      settingsCatalog(), request(feederPath(id, "settings")),
    ]);
    if (deviceSettings.get(id) !== record) return;
    Object.assign(record, {groups, saved: settings, draft: {...settings}});
    renderLanguage();
    if (selected === id) renderSettings(id);
  } catch (error) {
    if (deviceSettings.get(id) !== record) return;
    record.error = error.message;
    if (selected === id) panel.querySelector(".settings-notice").textContent = error.message;
  }
}

function renderSettings(id) {
  const record = deviceSettings.get(id);
  const form = panel.querySelector(".device-settings");
  const container = form.querySelector(".editable-settings");
  container.hidden = !feeders.get(id)?.connected;
  rememberExpandedSections(container);
  if (container.contains(helpAnchor)) closeSettingHelp();
  placeRunoutSetting();
  container.replaceChildren();
  panel.querySelector(".settings-notice").textContent = "";

  for (const group of record.groups) {
    if (group.name === "Diagnostics") continue;
    const content = group.groups ? document.createElement("div") : document.createDocumentFragment();
    if (group.groups) content.className = "settings-subgroups";
    for (const fieldset of group.groups ?? [group]) {
      const fields = renderSettingsFieldset(id, form, record, fieldset);
      if (fieldset.name === "Alarms and Notifications") placeRunoutSetting(fields);
      if (fields.querySelector("input, select, button")) content.append(fields);
    }
    if (!content.childElementCount) continue;

    const section = document.createElement("details");
    section.className = "settings-accordion";
    const summary = document.createElement("summary");
    summary.textContent = group.name;
    section.dataset.sectionKey = id + ":" + group.name;
    section.open = openSections.get(section.dataset.sectionKey) ?? false;
    if (group.name === "Feeder Movement") {
      section.addEventListener("toggle", () => {
        if (!section.open && hold?.id === id && section.contains(hold.button)) endHold();
      });
    }
    section.append(summary, content);
    container.append(section);
  }
  refreshSaveButton(form, id);
  renderActionState(feeders.get(id));
  renderDiagnostics(feeders.get(id));
}

function renderSettingsFieldset(id, form, record, group) {
  const fields = document.createElement("fieldset");
  const legend = document.createElement("legend");
  legend.textContent = group.name;
  fields.append(legend);
  const movement = group.name === "Loading" ? "load" : group.name === "Unloading" ? "unload" : null;
  if (movement) fields.classList.add("movement-" + movement);
  if (group.name === "Calibration") fields.classList.add("setup-tests", "calibration-settings");
  if (group.name === "Wi-Fi") fields.classList.add("wifi-settings");
  if (group.name === "Alarms and Notifications") fields.classList.add("alarm-settings");
  if (group.name === "Remote Hub") fields.classList.add("remote-hub-settings");
  if (group.name === "Klipper/Moonraker") fields.classList.add("klipper-moonraker-settings");
  let movementButtons;
  for (const [key, title, min, max, description, config = {}] of group.fields) {
    const {options, step = 1, minLength, maxLength, placeholder, type} = config;
    const secret = type === "password";
    const networkRestricted = (["api_key", "wifi_pass", "wifi_ssid"].includes(key) && !record.saved.network_settings);
    const reported = secret ? key + "_set" : key;
    const unavailable = networkRestricted || (key !== "wifi_pass" && !Object.hasOwn(record.saved, reported));
    const label = document.createElement("label");
    const input = document.createElement(options || type === "sensor" ? "select" : "input");
    const caption = document.createElement("span");
    caption.className = "setting-caption";
    input.name = key;
    input.disabled = saving.has(id) || unavailable;
    if (unavailable) {
      input.dataset.unavailable = "true";
      input.title = "Update the feeder firmware to edit this setting over USB.";
    }
    caption.textContent = title;
    if (type === "sensor") {
      const choices = new Map([["", "Auto"], ["none", "No Sensor"]]);
      for (const sensor of printerSensors) choices.set(sensor, sensor.split(" ").at(-1));
      const current = record.draft[key] ?? "";
      if (!choices.has(current)) choices.set(current, current);
      for (const [value, text] of choices) input.add(new Option(text, value));
      input.value = current;
      label.append(caption, input);
    } else if (type) {
      input.type = type;
      input.maxLength = maxLength;
      if (minLength) input.minLength = minLength;
      if (placeholder) input.placeholder = placeholder;
      input.value = record.draft[key] ?? "";
      input.spellcheck = false;
      if (secret) {
        label.classList.add("secret-field");
        input.autocomplete = "new-password";
        const stored = record.saved[key + "_set"];
        const hotspot = key === "hotspot_password";
        const empty = hotspot ? "Using Default" : "Not Set";
        const pendingClear = hotspot ? "Default on Save" : "Will Clear on Save";
        input.placeholder = Object.hasOwn(record.draft, key) && !input.value ? pendingClear
          : stored ? "Stored" : empty;
        const controls = document.createElement("span");
        controls.className = "secret-controls";
        controls.append(input);
        if (stored || hotspot) {
          const clear = actionButton("Clear");
          clear.disabled = input.disabled;
          if (unavailable) clear.dataset.unavailable = "true";
          clear.setAttribute("aria-label", "Clear " + title);
          clear.addEventListener("click", () => {
            record.draft[key] = "";
            input.value = "";
            input.placeholder = pendingClear;
            refreshSaveButton(form, id);
          });
          controls.append(clear);
        }
        label.append(caption, controls);
      } else {
        label.append(caption, input);
      }
    } else if (options) {
      for (const [value, text] of options) {
        const option = document.createElement("option");
        option.value = value;
        option.textContent = text;
        input.append(option);
      }
      input.value = record.draft[key];
      label.append(caption, input);
    } else if (min === null) {
      input.type = "checkbox";
      input.checked = record.draft[key];
      label.classList.add("toggle-field");
      label.append(input, caption);
    } else {
      input.type = "number";
      input.min = min;
      input.max = max;
      input.step = step;
      input.required = true;
      input.value = record.draft[key] ?? "";
      label.append(caption, input);
    }
    input.addEventListener("input", () => {
      if (secret && !input.value) {
        delete record.draft[key];
        input.placeholder = record.saved[key + "_set"] ? "Stored"
          : key === "hotspot_password" ? "Using Default" : "Not Set";
      } else if (type) record.draft[key] = input.value;
      else if (options) record.draft[key] = Number(input.value);
      else record.draft[key] = min === null ? input.checked : input.valueAsNumber;
      refreshSaveButton(form, id);
    });
    const setting = wrapSettingHelp(label, title, description);
    fields.append(setting);
    if (movement && key === movement + "_mm") {
      movementButtons = document.createElement("div");
      movementButtons.className = "movement-actions";
      movementButtons.append(...manualButtons(id, input, movement === "load", "." + movement + "-notice"));
    }
  }
  if (movement) {
    if (movementButtons) {
      const nextField = movement + "_speed";
      const nextSetting = fields.querySelector("[name=" + nextField + "]")?.closest(".setting-help-field") ?? null;
      fields.insertBefore(movementButtons, nextSetting);
    }
    const notice = document.createElement("p");
    notice.className = movement + "-notice group-notice notice";
    notice.setAttribute("role", "status");
    fields.append(notice);
  }
  if (fields.classList.contains("setup-tests")) addSetupTests(fields, id);
  if (group.name === "Print and Standby") {
    addFeederControl(fields, id, "free", "Release Gear");
    addFeederControl(fields, id, "stage", "Stage Feeder");
  } else if (group.name === "Alarms and Notifications") {
    addFeederControl(fields, id, "notify_test", "Test Notification");
  } else if (group.name === "Display and Sound") {
    addFeederControl(fields, id, "beep", "Test Buzzer");
    addFeederControl(fields, id, "stop", "Stop / Clear Alarm");
  }
  let groupNotice = "";
  if (group.fields.some(([key]) => key === "notify_on_stuck")
      && !Object.hasOwn(record.saved, "notify_on_stuck")) {
    groupNotice = "This feeder's current firmware pauses and notifies together. Update its firmware to control them separately.";
  }
  if (group.name === "Wi-Fi") {
    groupNotice = "Router credentials apply on the next Wi-Fi start. To restore the default hotspot password, select Clear, then Save Settings. Hotspot credentials apply the next time the hotspot starts.";
    if (!Object.hasOwn(record.saved, "hotspot_password_set")) {
      groupNotice += " Update the feeder firmware to edit hotspot and Wi-Fi controls.";
    }
  } else if (group.name === "Remote Hub") {
    addUsbHubSource(fields, id);
    groupNotice = "In USB mode, choose a USB Hub Source or leave it on Auto to use the remote IP address. With no address set, Auto looks for a single physical hub on USB.";
    if (!Object.hasOwn(record.saved, "remote_hub_enabled")) {
      groupNotice += " Update the feeder firmware to change Connect to Remote Hub.";
    }
  } else if (group.name === "Klipper/Moonraker") {
    addHandoffFeeder(fields, id);
  }
  if ((group.name === "Wi-Fi" || group.name === "Klipper/Moonraker") && !record.saved.network_settings) {
    groupNotice = [groupNotice, "Update the feeder firmware to edit network credentials over USB."].filter(Boolean).join(" ");
  }
  if (groupNotice) {
    const notice = document.createElement("p");
    notice.className = "group-notice notice";
    notice.textContent = groupNotice;
    fields.append(notice);
  }
  return fields;
}

function addUsbHubSource(fields, id) {
  const label = document.createElement("label");
  const caption = document.createElement("span");
  caption.className = "setting-caption";
  caption.textContent = "USB Hub Source";
  const input = document.createElement("select");
  input.className = "usb-hub-source";
  const notice = document.createElement("p");
  notice.className = "group-notice notice";
  notice.setAttribute("role", "status");
  label.append(caption, input);
  fields.append(wrapSettingHelp(label, "USB Hub Source",
    "Chooses another USB feeder’s physical hub. Auto uses Remote Hub IP Address when configured, otherwise it shares a hub when exactly one other USB feeder has a physical hub. A local physical hub always takes priority."), notice);
  renderUsbHubSource(feeders.get(id), input);
  input.addEventListener("change", async () => {
    input.disabled = true;
    input.dataset.saving = "true";
    try {
      const result = await request(feederPath(id, "usb-hub"), "PATCH", {source: input.value || null});
      if (feeders.has(id)) feeders.get(id).usb_hub_source = result.source;
      notice.textContent = "USB hub source saved.";
    } catch (error) {
      notice.textContent = error.message;
    } finally {
      delete input.dataset.saving;
      renderUsbHubSource(feeders.get(id), input);
    }
  });
}

function renderUsbHubSource(feeder, input = panel.querySelector(".usb-hub-source")) {
  if (!input || !feeder || input.dataset.saving) return;
  const choices = [["", "Auto"], ...Array.from(feeders.values())
    .filter(entry => entry.name && entry.hardware_id !== feeder.hardware_id)
    .map(entry => [entry.hardware_id, entry.name])];
  const signature = JSON.stringify(choices);
  if (input.dataset.choices !== signature) {
    input.replaceChildren(...choices.map(([value, name]) => new Option(name, value)));
    input.dataset.choices = signature;
  }
  input.value = feeder.usb_hub_source ?? "";
  input.disabled = !feeder.connected;
}

function addHandoffFeeder(fields, id) {
  const label = document.createElement("label");
  const caption = document.createElement("span");
  caption.className = "setting-caption";
  caption.textContent = "Handoff Feeder";
  const input = document.createElement("select");
  input.className = "handoff-feeder";
  input.dataset.hostSetting = "";
  label.append(caption, input);
  fields.append(wrapSettingHelp(label, "Handoff Feeder",
    "Choose the feeder that Klipper macros can use after this feeder runs out. Panda-BFF publishes its assigned name with feeder status. None sends an empty string. Save Settings stores your choice on this host. A Klipper macro must perform the handoff."));
  renderHandoffFeeder(feeders.get(id), input);
  input.addEventListener("change", () => {
    if (input.value === (feeders.get(id)?.handoff_hardware_id ?? "")) handoffDrafts.delete(id);
    else handoffDrafts.set(id, input.value);
    refreshSaveButton(input.closest("form"), id);
  });
}

function renderHandoffFeeder(feeder, input = panel.querySelector(".handoff-feeder")) {
  if (!input || !feeder) return;
  const id = feeder.hardware_id;
  const target = handoffDrafts.get(id) ?? feeder.handoff_hardware_id ?? "";
  const choices = [["", "None"], ...Array.from(feeders.values())
    .filter(entry => entry.hardware_id !== id && (entry.discovered || entry.hardware_id === target))
    .map(entry => [entry.hardware_id, entry.name || entry.hardware_id])];
  if (target && !choices.some(([key]) => key === target)) choices.push([target, target]);
  const signature = JSON.stringify(choices);
  if (input.dataset.choices !== signature) {
    input.replaceChildren(...choices.map(([value, name]) => new Option(name, value)));
    input.dataset.choices = signature;
  }
  input.value = target;
  input.disabled = saving.has(id);
}

function dirtySettings(record, fields = null) {
  return record?.saved
    ? Object.fromEntries(Object.entries(record.draft).filter(([key, value]) =>
        value !== record.saved[key] && (!fields || fields.has(key))))
    : {};
}

function editableFormFields(form) {
  return new Set(Array.from(form.querySelectorAll(".settings-groups [name]:not([data-unavailable], [data-host-setting])"), input => input.name));
}

function refreshSaveButton(form, id) {
  const feeder = feeders.get(id);
  const name = form.elements.namedItem("name").value.trim().toLowerCase();
  const logDraft = logSettingsDrafts.get(id);
  const logBusy = form.querySelector('.diagnostics-log[aria-busy="true"]') !== null;
  const busy = saving.has(id) || savingLanguage.has(id) || logBusy;
  const changed = Boolean(logDraft) || handoffDrafts.has(id) || name !== (feeder?.name ?? "") ||
    Object.keys(dirtySettings(deviceSettings.get(id), editableFormFields(form))).length > 0;
  const validLogSettings = !logDraft || Array.from(form.querySelectorAll("[data-log-setting]")).every(input => {
    const value = logDraft[input.dataset.logSetting];
    const number = Number(value);
    return value !== "" && Number.isSafeInteger(number) && number >= Number(input.min)
      && (!input.max || number <= Number(input.max));
  });
  const faultRecovery = printerPaused && feeder?.runout_control_supported
    && feederFault?.code && feederFault.source === feeder.name;
  const canRestart = !busy && feeder?.connected && feeder.restart_supported
    && (printerIdle || faultRecovery) && feeder.telemetry?.moving === 0 && !feeder.telemetry?.test;
  form.querySelector(".settings-save").disabled = busy || !changed || !validLogSettings;
  form.querySelector(".settings-save-restart").disabled = !changed || !canRestart || !printerIdle || !validLogSettings;
  const restart = form.querySelector(".settings-restart");
  restart.disabled = !canRestart;
  const reason = !feeder?.connected ? "Connect this feeder over USB to restart it."
    : !feeder.restart_supported ? "Restart requires a feeder firmware update over USB."
    : !printerIdle && !faultRecovery ? "Restart is available when idle or recovering this feeder's fault."
    : feeder.telemetry?.moving || feeder.telemetry?.test ? "Wait for feeder motion or testing to finish before restarting."
    : "";
  const notice = form.querySelector(".restart-notice");
  if (notice.textContent !== reason) notice.textContent = reason;
}

async function requestRestart(id, waitForSession = false) {
  if (selected === id) panel.querySelector(".settings-notice").textContent = "Requesting feeder restart\u2026";
  await request(feederPath(id, "restart"), "POST", {wait_for_session: waitForSession});
}

async function restartOnly(id) {
  const name = nameDrafts.get(id)?.trim().toLowerCase();
  const hasUnsaved = Boolean(Object.keys(dirtySettings(deviceSettings.get(id))).length)
    || logSettingsDrafts.has(id)
    || handoffDrafts.has(id)
    || (name !== undefined && name !== (feeders.get(id)?.name ?? ""));
  if (hasUnsaved && !window.confirm("Restart this feeder without saving your edits?")) return;
  saving.add(id);
  renderLiveStatus();
  let notice;
  try {
    await requestRestart(id);
    notice = "Restart requested. The feeder will reconnect over USB.";
  } catch (error) {
    notice = error.message;
  } finally {
    saving.delete(id);
    if (selected === id) {
      renderLiveStatus();
      panel.querySelector(".settings-notice").textContent = notice;
    }
  }
}

async function saveSettings(event, id) {
  event.preventDefault();
  const form = event.currentTarget;
  const restartAfterSave = event.submitter?.classList.contains("settings-save-restart");
  const record = deviceSettings.get(id);
  const changes = dirtySettings(record, editableFormFields(form));
  const log = form.querySelector(".diagnostics-log");
  const logDraft = logSettingsDrafts.get(id);
  const handoffDraft = handoffDrafts.get(id);
  const name = form.elements.namedItem("name").value.trim().toLowerCase();
  const rename = name !== (feeders.get(id)?.name ?? "");
  let settingsSaved = false;
  let nameSaved = false;
  let logSaved = false;
  let handoffSaved = false;
  let notice;
  saving.add(id);
  form.querySelectorAll("input:not([data-host-setting]), select, .secret-controls button").forEach(input => { input.disabled = true; });
  renderLanguage();
  refreshSaveButton(form, id);
  renderActionState(feeders.get(id));
  try {
    if (handoffDraft !== undefined) {
      const saved = await request(feederPath(id, "handoff"), "PATCH", {target: handoffDraft || null});
      if (feeders.has(id)) feeders.get(id).handoff_hardware_id = saved.target;
      handoffDrafts.delete(id);
      handoffSaved = true;
    }
    if (logDraft) {
      const values = Object.fromEntries(Object.entries(logDraft).map(([key, value]) => [key, Number(value)]));
      await log.savePreferences(values);
      logSaved = true;
    }
    if (Object.keys(changes).length) {
      const saved = await request(feederPath(id, "settings"), "PATCH", changes);
      const unsaved = dirtySettings(record);
      for (const key of Object.keys(changes)) delete unsaved[key];
      record.saved = saved;
      record.draft = {...saved, ...unsaved};
      settingsSaved = true;
    }
    if (rename) {
      await request(feederPath(id, "assignment"), "PUT", {name});
      nameDrafts.delete(id);
      nameSaved = true;
      await refresh();
    }
    const savedMessages = [];
    if (nameSaved) savedMessages.push("Feeder name saved.");
    if (settingsSaved) savedMessages.push("Settings saved on the feeder.");
    if (logSaved) savedMessages.push("Log settings saved on the host.");
    if (handoffSaved) savedMessages.push("Handoff feeder saved.");
    notice = savedMessages.join(" ");
    if (restartAfterSave) {
      await requestRestart(id, rename);
      notice += " Restart requested. The feeder will reconnect over USB.";
    }
  } catch (error) {
    const savedMessage = settingsSaved && nameSaved ? "Feeder name and settings saved. "
      : settingsSaved ? "Feeder settings saved. " : nameSaved ? "Feeder name saved. " : "";
    notice = savedMessage + (logSaved ? "Log settings saved on the host. " : "")
      + (handoffSaved ? "Handoff feeder saved. " : "") + error.message;
  } finally {
    saving.delete(id);
    renderLanguage();
    if (selected === id) {
      const activeForm = panel.querySelector(".device-settings");
      if (settingsSaved && deviceSettings.get(id) === record && feeders.get(id)?.connected) renderSettings(id);
      activeForm.querySelectorAll("input:not([data-host-setting]), select, .secret-controls button").forEach(input => {
        input.disabled = input.dataset.unavailable === "true";
      });
      refreshSaveButton(activeForm, id);
      renderActionState(feeders.get(id));
      renderHandoffFeeder(feeders.get(id));
      panel.querySelector(".settings-notice").textContent = notice;
    }
  }
}

function renderLanguage() {
  const record = deviceSettings.get(selected);
  const value = record?.saved?.english;
  language.value = typeof value === "boolean" ? (value ? "en" : "zh") : "";
  language.disabled = typeof value !== "boolean" || !feeders.get(selected)?.connected
    || saving.has(selected) || savingLanguage.has(selected);
}

language.addEventListener("change", async () => {
  const id = selected;
  const record = deviceSettings.get(id);
  if (!record?.saved || !language.value) return;
  const english = language.value === "en";
  savingLanguage.add(id);
  language.disabled = true;
  languageNotice.textContent = "";
  refreshSaveButton(panel.querySelector(".device-settings"), id);
  try {
    const settings = await request(feederPath(id, "settings"), "PATCH", {english});
    record.saved.english = settings.english;
    record.draft.english = settings.english;
    if (selected === id) languageNotice.textContent = "Feeder language saved.";
  } catch (error) {
    if (selected === id) languageNotice.textContent = error.message;
  } finally {
    savingLanguage.delete(id);
    renderLanguage();
    if (selected === id) refreshSaveButton(panel.querySelector(".device-settings"), id);
  }
});

function actionButton(text) {
  const button = document.createElement("button");
  button.type = "button";
  button.textContent = text;
  return button;
}

function manualButtons(id, input, load, noticeSelector) {
  const verb = load ? "Load" : "Unload";
  const run = actionButton(verb);
  const press = actionButton("Hold to " + verb);
  run.disabled = press.disabled = true;
  press.className = "hold-action";
  run.addEventListener("click", () => {
    if (input.reportValidity()) {
      performAction(id, load ? "feed_dist" : "unload_dist", input.valueAsNumber, noticeSelector);
    }
  });
  const action = load ? "hold_feed" : "hold_retract";
  press.addEventListener("pointerdown", event => {
    if (event.button !== 0 || hold) return;
    press.setPointerCapture(event.pointerId);
    beginHold(id, action, press, noticeSelector);
  });
  for (const type of ["pointerup", "pointercancel", "lostpointercapture", "blur"]) {
    press.addEventListener(type, () => {
      if (hold?.button === press) endHold();
    });
  }
  press.addEventListener("keydown", event => {
    if (event.key !== " " && event.key !== "Enter") return;
    event.preventDefault();
    if (!event.repeat) beginHold(id, action, press, noticeSelector);
  });
  press.addEventListener("keyup", event => {
    if ((event.key === " " || event.key === "Enter") && hold?.button === press) {
      event.preventDefault();
      endHold();
    }
  });
  return [run, press];
}

async function sendAction(id, action, mm) {
  const receipt = await request(feederPath(id, "action"), "POST", {action, mm});
  if (!receipt.accepted) throw new Error(receipt.reason);
  return receipt.reason;
}

function actionNotice(id, selector, message) {
  const notice = selected === id ? panel.querySelector(selector) : null;
  if (notice) notice.textContent = message;
}

function addFeederControl(fields, id, action, title) {
  const button = actionButton(title);
  button.classList.add("feeder-control");
  button.dataset.feederControl = action;
  const notice = document.createElement("p");
  notice.className = "group-notice notice control-" + action;
  notice.setAttribute("role", "status");
  button.addEventListener("click", () => {
    if (action === "stats_clear" && !window.confirm("Clear all statistics for this feeder?")) return;
    const status = feeders.get(id)?.telemetry;
    let command = action;
    if (action === "free" && status?.state === "FREE") command = "grip";
    if (action === "stage") command = feederStateAction(status);
    performAction(id, command, undefined, ".control-" + action);
  });
  fields.append(button, notice);
}

function feederStateAction(status) {
  if (status?.state === "STAGED") return "ready";
  if (status?.state === "PUSH IN") return "preload";
  if (status?.state === "ERROR" || status?.state === "STUCK!") return "recover";
  return "stage";
}

function renderDiagnosticsSection(id) {
  const section = document.createElement("details");
  section.className = "settings-accordion";
  section.dataset.sectionKey = id + ":Diagnostics";
  section.open = openSections.get(section.dataset.sectionKey) ?? true;
  const heading = document.createElement("summary");
  heading.textContent = "Diagnostics";
  const fields = document.createElement("fieldset");
  const legend = document.createElement("legend");
  legend.textContent = "Diagnostics";
  fields.append(legend);
  section.append(heading, fields);
  panel.querySelector(".feeder-diagnostics").append(section);

  const metadata = document.createElement("div");
  metadata.className = "diagnostics-meta";
  const uptime = document.createElement("span");
  uptime.className = "diagnostics-uptime";
  const version = document.createElement("span");
  version.className = "diagnostics-version";
  metadata.append(uptime, version);
  const status = document.createElement("p");
  status.className = "group-notice notice diagnostics-status";
  const stats = document.createElement("dl");
  stats.className = "diagnostics-stats";
  const log = document.querySelector("#feeder-log-template").content.firstElementChild.cloneNode(true);
  log.open = openFeederLogs.get(id) ?? true;
  const controls = log.querySelectorAll(".log-controls button, .log-controls input");
  const inputs = log.querySelectorAll("[data-log-setting]");
  const clear = log.querySelector(".clear-log");
  const notice = log.querySelector(".log-notice");
  wrapSettingHelp(log.querySelector('[data-log-setting="display_lines"]').closest("label"), "Display Lines",
    "The number of recent feeder log lines to show here. Enter 50 to 500, then click Save Settings. This only changes the live display.");
  wrapSettingHelp(log.querySelector('[data-log-setting="retention_days"]').closest("label"), "Retention Days",
    "The number of daily feeder logs to keep on the host. Enter 0 to stop writing new entries to disk. Clear Log only clears the live display. Click Save Settings to apply.");
  const endpoint = feederPath(id, "log");
  for (const input of inputs) {
    const draft = logSettingsDrafts.get(id);
    if (draft) input.value = draft[input.dataset.logSetting];
  }
  let pending = false;
  let updating = false;
  let revision = 0;

  async function refreshLog() {
    if (pending || updating || !section.open || !log.open || !panel.contains(log)) return;
    pending = true;
    const requestedRevision = revision;
    try {
      const result = await request(endpoint);
      if (revision === requestedRevision) showFeederLog(log, result, logSettingsDrafts.get(id));
    } catch (error) {
      if (revision === requestedRevision) notice.textContent = error.message;
    } finally {
      pending = false;
    }
  }

  async function updateLog(method, values) {
    updating = true;
    log.setAttribute("aria-busy", "true");
    revision++;
    for (const control of controls) control.disabled = true;
    refreshSaveButton(log.closest("form"), id);
    try {
      const result = await request(endpoint, method, values);
      if (method === "PATCH") logSettingsDrafts.delete(id);
      showFeederLog(log, result, logSettingsDrafts.get(id));
    } finally {
      updating = false;
      log.removeAttribute("aria-busy");
      for (const control of controls) control.disabled = false;
      if (panel.contains(log)) refreshSaveButton(log.closest("form"), id);
    }
  }

  log.savePreferences = values => updateLog("PATCH", values);
  clear.addEventListener("click", async () => {
    try {
      await updateLog("DELETE");
    } catch (error) {
      notice.textContent = error.message;
    }
  });
  for (const input of inputs) {
    input.addEventListener("input", () => {
      if (Array.from(inputs).some(field => field.value !== field.defaultValue)) {
        logSettingsDrafts.set(id, Object.fromEntries(Array.from(inputs, field => [field.dataset.logSetting, field.value])));
      } else {
        logSettingsDrafts.delete(id);
      }
      refreshSaveButton(log.closest("form"), id);
    });
  }
  section.addEventListener("toggle", refreshLog);
  log.addEventListener("toggle", () => {
    if (selected !== id || !panel.contains(log)) return;
    openFeederLogs.set(id, log.open);
    void refreshLog();
  });
  log.refresh = refreshLog;
  fields.append(metadata, status, stats);
  addFeederControl(fields, id, "stats_clear", "Clear Statistics");
  fields.append(log);
}

const diagnosticStats = [
  ["Fed (m)", "fed_m"], ["Retracted (m)", "pulled_m"], ["Refills", "top_ups"],
  ["Jam Alarms", "stuck_alarms"], ["Unload Jams", "unload_jams"], ["Driver UART Errors", "uart_hiccups"],
  ["Powered Time (h)", "powered_h"], ["Saved to Flash", "stored"],
];

function renderDiagnostics(feeder) {
  const status = panel.querySelector(".diagnostics-status");
  if (!status || !feeder) return;
  void panel.querySelector(".diagnostics-log").refresh();
  const telemetry = feeder.telemetry;
  const uptime = panel.querySelector(".diagnostics-uptime");
  const elapsed = telemetry?.uptime;
  uptime.hidden = !Number.isFinite(elapsed) || elapsed <= 0;
  if (!uptime.hidden) {
    const seconds = Math.floor(elapsed);
    uptime.textContent = `Uptime: ${Math.floor(seconds / 86400)}d ${Math.floor(seconds / 3600) % 24}h ${Math.floor(seconds / 60) % 60}m ${seconds % 60}s`;
  }
  const firmware = telemetry?.fw ?? feeder.firmware ?? "";
  const [upstream, bff] = firmware.split(/\+bff[.:]/, 2);
  panel.querySelector(".diagnostics-version").textContent =
    `Feeder Firmware: ${upstream || "unknown"}${bff ? "+" + bff : ""}`;
  status.textContent = [
    telemetry?.ip, telemetry?.rssi ? telemetry.rssi + " dBm" : "",
    feeder.connected && !feeder.diagnostics_supported && "Update feeder firmware to read logs and clear statistics over USB.",
  ].filter(Boolean).join(" · ");
  const stats = panel.querySelector(".diagnostics-stats");
  for (const [index, [label, key]] of diagnosticStats.entries()) {
    let entry = stats.children[index];
    if (!entry) {
      entry = document.createElement("div");
      const term = document.createElement("dt");
      term.textContent = label;
      entry.append(term, document.createElement("dd"));
      stats.append(entry);
    }
    const value = telemetry?.stats?.[key];
    entry.lastElementChild.textContent = typeof value === "boolean" ? (value ? "Yes" : "No") : (value ?? "—");
  }
}

function showFeederLog(log, result, draft) {
  for (const input of log.querySelectorAll("[data-log-setting]")) {
    const value = String(result[input.dataset.logSetting]);
    input.defaultValue = value;
    const displayed = draft?.[input.dataset.logSetting] ?? value;
    if (input.value !== displayed) input.value = displayed;
    input.disabled = false;
  }
  log.querySelector(".clear-log").disabled = false;
  log.querySelector(".log-notice").textContent = result.storage_error || "";
  const output = log.querySelector("textarea");
  const message = result.lines.join("\n") || "No log entries.";
  if (output.value !== message) {
    const atEnd = output.scrollHeight - output.scrollTop - output.clientHeight < 20;
    const scrollTop = output.scrollTop;
    output.value = message;
    output.scrollTop = atEnd ? output.scrollHeight : scrollTop;
  }
}

async function performAction(id, action, mm, selector) {
  if (pendingActions.has(id) || hold) return;
  pendingActions.add(id);
  renderActionState(feeders.get(id));
  try {
    actionNotice(id, selector, await sendAction(id, action, mm));
    await refresh();
  } catch (error) {
    actionNotice(id, selector, error.message);
  } finally {
    pendingActions.delete(id);
    if (selected === id) renderActionState(feeders.get(id));
  }
}

function beginHold(id, action, button, noticeSelector) {
  if (hold || pendingActions.has(id)) return;
  const press = {id, action, button, noticeSelector, active: true};
  hold = press;
  button.classList.add("holding");
  actionNotice(id, noticeSelector, "");
  renderActionState(feeders.get(id));
  pulseHold(press);
}

async function pulseHold(press) {
  press.inFlight = true;
  const started = performance.now();
  try {
    await sendAction(press.id, press.action);
  } catch (error) {
    actionNotice(press.id, press.noticeSelector, error.message);
    endHold();
  } finally {
    press.inFlight = false;
    if (press.active) {
      press.timer = setTimeout(() => pulseHold(press), Math.max(0, 250 - (performance.now() - started)));
    } else {
      releaseHold(press);
    }
  }
}

function endHold() {
  if (!hold?.active) return;
  hold.active = false;
  clearTimeout(hold.timer);
  hold.button.classList.remove("holding");
  if (!hold.inFlight) releaseHold(hold);
}

async function releaseHold(press) {
  try {
    await sendAction(press.id, "hold_stop");
  } catch (error) {
    actionNotice(press.id, press.noticeSelector, error.message);
  } finally {
    hold = null;
    if (selected === press.id) renderActionState(feeders.get(press.id));
  }
}

window.addEventListener("blur", endHold);
document.addEventListener("visibilitychange", () => {
  if (document.hidden) endHold();
});

function addSetupTests(fields, id) {
  const descriptions = document.createElement("div");
  descriptions.className = "test-actions";
  for (const [action, kind, title, description] of setupTests) {
    const button = actionButton("");
    button.className = "test-button";
    button.dataset.kind = kind;
    const name = document.createElement("strong");
    name.textContent = title;
    const text = document.createElement("span");
    text.textContent = description;
    button.append(name, text);
    button.addEventListener("click", () => {
      const running = feeders.get(id)?.telemetry?.test === kind;
      if (!running && !window.confirm("Start the " + title + "? Load filament to the extruder first. The printer must be idle.")) return;
      performAction(id, running ? "test_stop" : action, undefined, ".test-notice");
    });
    descriptions.append(button);
  }
  const note = document.createElement("p");
  note.className = "notice";
  note.textContent = "Load filament to the printer extruder before testing. The feeder saves calibration results automatically. Click the running test again or press a feeder button to stop it.";
  fields.append(note, descriptions);
  for (const name of ["test-notice", "test-progress", "test-result"]) {
    const element = document.createElement("div");
    element.className = name + " notice";
    element.setAttribute("role", "status");
    fields.append(element);
  }
}

function refillWording(message) {
  return message.replace(/\btop-up/gi, word => word.startsWith("T") ? "Refill" : "refill");
}

function renderActionState(feeder) {
  if (!feeder || feeder.hardware_id !== selected) return;
  const buttons = panel.querySelectorAll(".movement-actions button");
  const tests = panel.querySelector(".setup-tests");
  const status = feeder.telemetry;
  const active = feeder.connected && status?.macro_link_motion_locked === false;
  const ready = feeder.manual_controls && active && printerIdle;
  const blocked = saving.has(selected) || pendingActions.has(selected);
  const simulate = panel.querySelector(".simulate-runout");
  simulate.hidden = !feeder.runout_control_supported;
  simulate.disabled = !active || !printerPrinting || feederPathBusy || Boolean(feederFault?.code) || blocked;
  for (const button of panel.querySelectorAll("[data-feeder-control]")) {
    const action = button.dataset.feederControl;
    if (action === "stage") {
      const command = feederStateAction(status);
      button.textContent = {stage: "Stage Feeder", ready: "Resume Buffer", recover: "Recover Feeder",
        preload: "Retry Preload"}[command];
      const supported = command === "preload" ? feeder.preload_retry_supported : feeder.state_controls_supported;
      const validState = command === "recover" || (command === "stage"
        ? ["READY", "FREE", "FOLLOW"].includes(status?.state) : command === "preload"
          ? Boolean(status?.in1 || status?.in2) : status?.can_resume_buffer === true);
      const printerAllows = printerIdle || (printerPaused && command === "recover");
      button.disabled = !feeder.connected || !supported || blocked || Boolean(hold)
        || !status?.driver || (status?.moving && status.state !== "FOLLOW")
        || Boolean(status?.test || status?.menu) || !validState
        || !printerAllows || (command !== "recover" && !active);
      button.title = !supported ? "A feeder firmware update is required for state controls."
        : command === "ready" && !validState ? "Resume requires filament still in place after leaving READY."
        : !printerAllows ? "Wait until the printer is idle, or paused to recover an alarm." : "";
      continue;
    }
    const supported = ["beep", "stats_clear", "notify_test"].includes(action)
      ? feeder.diagnostics_supported : feeder.manual_controls;
    if (action === "free") button.textContent = status?.state === "FREE" ? "Engage Gear" : "Release Gear";
    const selectionRequired = action === "free" || action === "notify_test";
    button.disabled = !feeder.connected || !supported || blocked || (selectionRequired && !active);
    button.title = !supported ? "A feeder firmware update is required for this USB control."
      : selectionRequired && !active ? "Select this feeder in Klipper to use this control." : "";
  }
  const unavailable = !feeder.manual_controls ? "A feeder firmware update is required for these USB controls."
    : !active ? "Select this feeder in Klipper to use these controls."
    : !printerIdle ? "Wait for the printer to become idle." : "";
  if (hold?.id === selected && (!ready || status?.test || !panel.contains(hold.button))) endHold();
  for (const button of buttons) {
    button.disabled = !ready || blocked || Boolean(status?.test) || (hold !== null && hold.button !== button);
    button.title = unavailable;
  }
  if (!tests) return;
  for (const button of tests.querySelectorAll(".test-button")) {
    const running = status?.test === button.dataset.kind;
    const title = setupTests.find(test => test[1] === button.dataset.kind)[2];
    button.firstElementChild.textContent = running ? "Stop " + title : title;
    button.classList.toggle("running", running);
    button.disabled = blocked || Boolean(hold) || (running ? !feeder.connected : !ready || Boolean(status?.test));
  }
  const progress = tests.querySelector(".test-progress");
  const name = setupTests.find(test => test[1] === status?.test)?.[2];
  const message = name ? name + " Running: " + refillWording(status.msg ?? "") : unavailable;
  if (progress.textContent !== message) progress.textContent = message;

  const result = status?.result;
  const resultBox = tests.querySelector(".test-result");
  const signature = JSON.stringify([status?.test, result]);
  if (resultBox.dataset.signature === signature) return;
  resultBox.dataset.signature = signature;
  resultBox.replaceChildren();
  if (!result?.seq || status?.test) return;
  const title = setupTests.find(test => test[1] === result.kind)?.[2] ?? "Setup Test";
  const lines = [title + (result.ok ? " Passed" : result.code === "cancelled" ? " Stopped" : " Failed")];
  if (result.detail) lines.push(refillWording(result.detail));
  if (result.travel_mm > 0) {
    lines.push("Carriage Travel: " + result.travel_mm + " mm (" + result.home_mm + " mm before leaving home)");
    lines.push("Buffer Parking: " + result.overfeed_old + " → " + result.overfeed + " mm");
    lines.push("Retraction Reserve: " + (result.travel_mm - result.overfeed).toFixed(1) + " mm · Refill: " + Math.round(result.home_mm + result.overfeed) + " mm");
  }
  if (result.pressure) lines.push("Buffer Feed Grip Level: L" + result.pressure + " (" + result.pressure_ma + " mA)");
  if (result.hold_ma) lines.push("Holding Current: " + result.hold_ma + " mA");
  if (result.idle_release_fixed) lines.push("Release Motor when Idle was turned off for the buffer.");
  for (const line of lines) {
    const item = document.createElement("p");
    item.textContent = line;
    resultBox.append(item);
  }
  const record = deviceSettings.get(selected);
  if (record?.saved && record.resultSeq !== result.seq) {
    record.resultSeq = result.seq;
    refreshCalibratedSettings(feeder.hardware_id, record);
  }
}

async function refreshCalibratedSettings(id, record) {
  try {
    const settings = await request(feederPath(id, "settings"));
    if (deviceSettings.get(id) !== record || saving.has(id)) return;
    const changes = dirtySettings(record);
    record.saved = settings;
    record.draft = {...settings, ...changes};
    if (selected === id) renderSettings(id);
  } catch (error) {
    actionNotice(id, ".test-notice", error.message);
  }
}

async function refresh() {
  const {printer, feeders: assignments, usb, host_version} = await request("/api/state");
  softwareVersion.textContent = host_version && host_version !== "unknown" ? ` v${host_version}` : "";
  printerSensors = Object.keys(printer.objects).filter(name => name.startsWith("filament_switch_sensor "));
  document.querySelector("#connection").textContent = {
    unconfigured: "Unconfigured", connecting: "Connecting",
    connected: "Connected", disconnected: "Disconnected",
  }[printer.connection] ?? "Unknown";
  document.querySelector("#klipper").textContent = printer.objects.webhooks?.state || "—";
  const printState = printer.objects.print_stats?.state;
  document.querySelector("#print-state").textContent = printState || "\u2014";
  printerIdle = ["standby", "complete", "cancelled", "error"].includes(printState);
  printerPaused = printState === "paused";
  printerPrinting = printState === "printing";
  feederPathBusy = Boolean(printer.objects["gcode_macro _PBF_PATH"]?.kind);
  feederFault = printer.objects["gcode_macro _PBF_FAULT"];
  document.querySelector("#filename").textContent = printer.objects.print_stats?.filename || "None";
  usbEnabled = usb.enabled;
  scan.disabled = scanning || !usbEnabled;
  updateFeeders(assignments, usb.discovered);
}

runoutDialog.addEventListener("close", async () => {
  const id = simulationSource;
  simulationSource = null;
  if (runoutDialog.returnValue !== "start" || !id) return;
  const stop = runoutDialog.querySelector('select[name="stop"]').value;
  pendingActions.add(id);
  renderActionState(feeders.get(id));
  try {
    await request(feederPath(id, "simulate-runout"), "POST", {stop});
    actionNotice(id, ".simulate-runout-status", "Runout test requested. Watch the Klipper console for the result.");
  } catch (error) {
    actionNotice(id, ".simulate-runout-status", error.message);
  } finally {
    pendingActions.delete(id);
    renderActionState(feeders.get(id));
  }
});

async function togglePauseOnRunout(event, id) {
  const input = event.currentTarget;
  const enabled = input.checked;
  savingRunout.add(id);
  input.disabled = true;
  let message;
  try {
    const saved = await request(feederPath(id, "runout"), "PATCH", {pause_on_runout: enabled});
    const feeder = feeders.get(id);
    if (feeder) feeder.pause_on_runout = saved.pause_on_runout;
    message = enabled
      ? "PBF_PAUSE will run if this feeder is active and its Inlet clears during a print."
      : "Pause on Runout disabled for this feeder.";
  } catch (error) {
    message = error.message;
  } finally {
    savingRunout.delete(id);
    if (selected === id) {
      renderLiveStatus();
      panel.querySelector(".runout-status").textContent = message;
    }
  }
}

scan.addEventListener("click", async () => {
  scanning = true;
  scan.disabled = true;
  scanStatus.textContent = "Scanning USBâ€¦";
  try {
    const {discovered} = await request("/api/usb/scan", "POST");
    for (const [id, record] of deviceSettings) {
      if (record.error) deviceSettings.delete(id);
    }
    await refresh();
    const count = discovered.length;
    scanStatus.textContent = count === 0 ? "No USB feeders found."
      : `Found ${count} USB feeder${count === 1 ? "" : "s"}.`;
  } catch (error) {
    scanStatus.textContent = error.message;
  } finally {
    scanning = false;
    scan.disabled = !usbEnabled;
  }
});

async function poll() {
  try {
    await refresh();
  } catch {
    printerIdle = false;
    printerPaused = false;
    printerPrinting = false;
    const runout = panel.querySelector('input[name="pause_on_runout"]');
    if (runout) runout.disabled = true;
    endHold();
    document.querySelector("#connection").textContent = "Host Unavailable";
    for (const id of ["klipper", "print-state", "filename"]) {
      document.getElementById(id).textContent = id === "filename" ? "None" : "—";
    }
    const connection = panel.querySelector(".connection-status");
    if (connection) connection.textContent = "Status Unavailable";
    const form = panel.querySelector(".device-settings");
    if (form) refreshSaveButton(form, selected);
    const feeder = feeders.get(selected);
    if (feeder) {
      const offline = {...feeder, connected: false, telemetry: null};
      renderActionState(offline);
      renderUsbHubSource(offline);
    }
  } finally {
    setTimeout(poll, 1000);
  }
}

wrapSettingHelp(language.closest("label"), "Language",
  "Sets English or Traditional Chinese for the selected feeder’s built-in Wi-Fi page, firmware error messages, and notifications. This setting saves immediately.")
  .classList.add("language-setting");
poll();
