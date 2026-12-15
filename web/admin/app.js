// SPDX-License-Identifier: GPL-3.0-or-later
// Bert admin page. Plain JavaScript, no framework, no build step.
"use strict";

const API = "/api/admin";
const WEEKDAYS = ["Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag", "Sonntag"];
const LOG_REFRESH_MS = 10000;
const PENDING_REFRESH_MS = 5000;

const KIND_LABELS = {
  admin: "Verwaltung",
  auth: "Anmeldung",
  setup: "Einrichtung",
  firmware: "Firmware",
  device: "Gerät",
  system: "System",
};
const LEVEL_LABELS = { info: "Info", warning: "Warnung", error: "Fehler" };

const state = {
  status: null,
  devices: [],
  profile: null,
  firmware: [],
  signing: null,
  schedule: null,
  teachers: [],
  logs: [],
  logNextBefore: null,
  logKind: "",
  logLevel: "",
  logTimer: null,
};

function $(id) { return document.getElementById(id); }

function el(tag, attrs, ...children) {
  const node = document.createElement(tag);
  for (const [key, value] of Object.entries(attrs || {})) {
    if (value === null || value === undefined || value === false) continue;
    if (key === "class") node.className = value;
    else if (key === "text") node.textContent = value;
    else if (key.startsWith("on") && typeof value === "function") node.addEventListener(key.slice(2), value);
    else node.setAttribute(key, value === true ? "" : String(value));
  }
  for (const child of children.flat()) {
    if (child === null || child === undefined || child === false) continue;
    node.append(child instanceof Node ? child : document.createTextNode(String(child)));
  }
  return node;
}

let toastTimer = null;
function toast(text, isError) {
  const box = $("toast");
  box.textContent = text;
  box.className = isError ? "toast error" : "toast";
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { box.textContent = ""; }, 12000);
}

function when(value) {
  if (!value) return "–";
  const date = new Date(value);
  return Number.isNaN(date.getTime()) ? String(value) : date.toLocaleString("de-DE");
}

function bytes(size) {
  if (size < 1024) return size + " B";
  if (size < 1024 * 1024) return (size / 1024).toFixed(1) + " kB";
  return (size / 1024 / 1024).toFixed(2) + " MB";
}

function badge(text, cls) {
  return el("span", { class: "badge " + (cls || ""), text });
}

function statusBadge(device) {
  const map = {
    ok: ["ok", "soft"],
    overdue: ["überfällig", "warn"],
    never_seen: ["nie gesehen", "soft"],
    deactivated: ["deaktiviert", "soft"],
    pending: ["wartet", "strong"],
  };
  const [text, cls] = map[device.status] || [device.status, ""];
  return badge(text, cls);
}

function debounce(fn, ms) {
  let timer = null;
  return (...args) => {
    clearTimeout(timer);
    timer = setTimeout(() => fn(...args), ms);
  };
}

async function api(path, options) {
  const opts = Object.assign({ credentials: "same-origin" }, options || {});
  const method = (opts.method || "GET").toUpperCase();
  opts.headers = Object.assign({}, opts.headers);
  if (!["GET", "HEAD"].includes(method)) opts.headers["X-Requested-With"] = "bert-admin";
  if (opts.body !== undefined && !(opts.body instanceof FormData) && typeof opts.body !== "string") {
    opts.body = JSON.stringify(opts.body);
    opts.headers["Content-Type"] = "application/json";
  }
  const response = await fetch(API + path, opts);
  const text = await response.text();
  let data = null;
  if (text) { try { data = JSON.parse(text); } catch (_) { data = text; } }
  if (!response.ok) {
    if (response.status === 401) {
      throw new Error("Anmeldung fehlgeschlagen. Seite neu laden und Passwort eingeben.");
    }
    const detail = data && typeof data === "object" ? data.detail : data;
    throw new Error(typeof detail === "string" ? detail : (response.status + " " + response.statusText));
  }
  return data;
}

// ---------------------------------------------------------------- dialogs
for (const id of ["dialog-confirm", "dialog-token", "dialog-device", "dialog-image", "dialog-create",
                  "dialog-label"]) {
  const dialog = $(id);
  dialog.addEventListener("click", (event) => {
    if (event.target === dialog) dialog.close();
  });
}

function confirmDialog(title, text, okLabel) {
  const dialog = $("dialog-confirm");
  $("confirm-title").textContent = title;
  $("confirm-text").textContent = text;
  $("confirm-ok").textContent = okLabel || "OK";
  dialog.returnValue = "";
  if (dialog.open) dialog.close();
  dialog.showModal();
  return new Promise((resolve) => {
    dialog.addEventListener("close", () => resolve(dialog.returnValue === "ok"), { once: true });
  });
}

function showToken(title, token, commands, setupCode) {
  $("token-title").textContent = title;
  const lines = [token || "(kein Token)"];
  if (setupCode) lines.push("", "Setup-Code: " + setupCode);
  lines.push("", ...(commands || []));
  $("token-text").textContent = lines.join("\n");
  $("dialog-token").showModal();
}

function showImage(device) {
  $("image-title").textContent = "Bild · Gerät " + device.id + " · Raum " + device.room;
  const image = $("image-preview");
  image.onerror = () => { image.alt = "Kein Bild vorhanden."; };
  image.onload = () => { image.alt = "Vorschau für Raum " + device.room; };
  image.src = API + "/devices/" + encodeURIComponent(device.id) + "/preview.png?t=" + Date.now();
  $("dialog-image").showModal();
}

$("image-close").addEventListener("click", () => $("dialog-image").close());
$("device-dialog-close").addEventListener("click", () => $("dialog-device").close());
$("label-close").addEventListener("click", () => $("dialog-label").close());
$("label-print").addEventListener("click", () => {
  const area = $("print-area");
  area.replaceChildren($("label-card").cloneNode(true));
  window.print();
  setTimeout(() => area.replaceChildren(), 500);
});

// ---------------------------------------------------------------- status
function renderStatus() {
  const s = state.status;
  const body = $("status-body");
  if (!s) { body.textContent = "Status nicht geladen."; return; }
  const c = s.devices;

  const cards = [
    ["Geräte", c.total, c.active + " aktiv", false],
    ["Wartet", c.pending || 0, "nicht bestätigt", (c.pending || 0) > 0],
    ["Überfällig", c.overdue, "kein Checkin", c.overdue > 0],
    ["Mit Fehler", c.with_error, "letzte Meldung", c.with_error > 0],
    ["Einrichtung", c.setup_open, "offen", c.setup_open > 0],
    ["Secure Boot", c.secure_boot, "von " + c.total, false],
    ["Akku niedrig", c.battery_low, "unter " + (s.settings.battery_low_mv / 1000).toFixed(2) + " V",
      c.battery_low > 0],
    ["Bild offen", c.image_open, "nicht geladen", false],
  ];
  $("status-cards").replaceChildren(...cards.map(([label, value, note, alert]) =>
    el("div", { class: "card" + (alert ? " alert" : "") },
      el("div", { class: "num", text: String(value) }),
      el("div", { class: "label", text: label }),
      el("div", { class: "small muted", text: note }))));

  body.className = "";
  body.replaceChildren();
  if (c.setup_open > 0) {
    body.append(el("div", { class: "warn" },
      el("strong", { text: c.setup_open + " Gerät(e) haben die Einrichtung benutzt. " }),
      el("button", { type: "button", class: "small", text: "Anzeigen", onclick: () => {
        $("device-filter").value = "setup";
        renderDevices();
        $("sec-devices").scrollIntoView({ behavior: "smooth" });
      } })));
  }
  body.append(el("dl", { class: "kv" },
    el("dt", { text: "Serverzeit" }), el("dd", { text: when(s.server_time) }),
    el("dt", { text: "Anzeigetag" }), el("dd", { text: s.display_day || "–" }),
    el("dt", { text: "Letzter erfolgreicher Abruf" }), el("dd", { text: when(s.scraper.last_success) }),
    el("dt", { text: "Geräte" }), el("dd", {
      text: c.total + " gesamt · " + c.active + " aktiv · " + c.deactivated + " deaktiviert · " +
            c.never_seen + " nie gesehen",
    }),
    el("dt", { text: "Firmware-Signatur" }), el("dd", {
      text: s.settings.firmware_signing.key_configured
        ? "Prüfung aktiv · Schlüssel " + (s.settings.firmware_signing.key_fingerprint || "?").slice(0, 16) + "…"
        : "Kein öffentlicher Schlüssel hinterlegt",
    })));

  const days = s.days || [];
  body.append(el("h3", { text: "Tage im Plan" }));
  if (!days.length) {
    body.append(el("p", { class: "muted", text: "Keine Tagesdaten." }));
  } else {
    body.append(el("div", { class: "table-wrap" },
      el("table", {},
        el("thead", {}, el("tr", {},
          el("th", { text: "Tag" }), el("th", { text: "Quelle" }),
          el("th", { text: "frei" }), el("th", { text: "abgerufen" }))),
        el("tbody", {}, days.map(d => el("tr", {},
          el("td", { text: d.day }), el("td", { text: d.source || "–" }),
          el("td", { text: d.is_free ? "ja" : "nein" }), el("td", { text: when(d.scraped_at) })))))));
  }

  const recent = (s.scraper.recent || [])[0];
  if (recent) {
    body.append(el("p", { class: "small muted", text:
      "Letzter Lauf: " + when(recent.started_at) + " — " + recent.status +
      (recent.message ? " — " + recent.message : "") }));
  }
  if (s.refresh) setRefreshOutput(s.refresh);
}

function setRefreshOutput(refresh) {
  const label = $("refresh-state");
  const button = $("refresh-btn");
  const out = $("refresh-output");
  if (refresh.running) {
    label.textContent = "läuft seit " + when(refresh.started_at) + " …";
    button.disabled = true;
  } else {
    label.textContent = refresh.finished_at
      ? (refresh.ok ? "fertig " + when(refresh.finished_at) : "fehlgeschlagen " + when(refresh.finished_at))
      : "";
    button.disabled = false;
  }
  const lines = refresh.output || [];
  if (lines.length) {
    out.textContent = lines.join("\n");
    out.classList.remove("hidden");
  }
}

async function pollRefresh() {
  try {
    const refresh = await api("/refresh");
    setRefreshOutput(refresh);
    if (refresh.running) { setTimeout(pollRefresh, 2000); return; }
    await Promise.all([loadStatus(), loadDevices(), loadLogs(false)]);
  } catch (error) {
    toast("Aktualisieren: " + error.message, true);
  }
}

$("refresh-btn").addEventListener("click", async () => {
  try {
    const refresh = await api("/refresh", { method: "POST" });
    setRefreshOutput(refresh);
    pollRefresh();
  } catch (error) {
    toast("Aktualisieren: " + error.message, true);
  }
});

// ---------------------------------------------------------------- devices
function deviceMatches(device) {
  const query = ($("device-search").value || "").toLowerCase();
  const filter = $("device-filter").value;
  const text = (device.id + " " + device.room + " " + (device.name || "")).toLowerCase();
  if (query && !text.includes(query)) return false;
  if (!filter) return true;
  if (filter === "error") return Boolean(device.last_error);
  if (filter === "setup") return Boolean(device.setup_used_at);
  return device.status === filter;
}

function securityBadges(device) {
  const security = device.security || {};
  const nodes = [];
  if (security.secure_boot === true) nodes.push(badge("SB", "strong"));
  else if (security.secure_boot === false) nodes.push(badge("ohne SB", "warn"));
  else nodes.push(badge("SB ?", "soft"));
  if (security.flash_encryption === true) nodes.push(badge("FE", "soft"));
  return nodes;
}

function pendingDevices() {
  return state.devices.filter(device => device.state && device.state !== "active");
}

let pendingTimer = null;
// A new device sends its code a few seconds after the setup. While a device waits for its
// confirmation, ask the server again, so "Bestätigen" appears without a manual reload.
function schedulePendingRefresh() {
  clearTimeout(pendingTimer);
  if (!pendingDevices().length) return;
  pendingTimer = setTimeout(async () => {
    if (!document.hidden) await Promise.all([loadDevices(), loadStatus()]);
    schedulePendingRefresh();
  }, PENDING_REFRESH_MS);
}

let pendingSignature = "";
function renderPending() {
  const list = pendingDevices();
  $("pending-box").classList.toggle("hidden", !list.length);
  $("pending-count").textContent = String(list.length);
  // Only rebuild the cards when something changed: a click must not hit a replaced button.
  const signature = JSON.stringify(list.map(device => [device.id, device.state, device.pair_code,
    device.room, device.enrolled_at]));
  if (signature === pendingSignature) return;
  pendingSignature = signature;
  $("pending-list").replaceChildren(...list.map(device => el("div", { class: "pending-card" },
    el("div", { class: "who" },
      el("div", {}, el("strong", { text: "Gerät " + device.id }), " · Raum " + device.room),
      el("div", { class: "small muted", text: device.state === "enrolled"
        ? "Hat sich gemeldet. Der Code muss zum Etikett passen."
        : "Noch nicht gemeldet. Gerät einschalten und Etikett scannen." })),
    el("div", { class: "pair", text: device.pair_code || "------", title: "Bestätigungscode" }),
    el("div", { class: "actions" },
      device.state === "enrolled"
        ? el("button", { type: "button", class: "primary", text: "Bestätigen",
            onclick: () => confirmPendingDevice(device) })
        : el("span", { class: "small muted", text: "Meldet sich noch nicht" }),
      el("button", { type: "button", text: "Etikett", onclick: () => showLabel(device) }),
      el("button", { type: "button", text: "Ablehnen",
        onclick: () => rejectPendingDevice(device) })))));
}

async function confirmPendingDevice(device) {
  const text = "Gerät " + device.id + " für Raum " + device.room + " bestätigen?\n\n" +
    "Der Code auf dem Etikett muss " + (device.pair_code || "?") + " sein.";
  if (!await confirmDialog("Gerät bestätigen", text, "Bestätigen")) return;
  try {
    await api("/devices/" + encodeURIComponent(device.id) + "/confirm", { method: "POST" });
    toast("Gerät " + device.id + " bestätigt.");
    await loadDevices();
  } catch (error) { toast("Bestätigen: " + error.message, true); }
}

async function rejectPendingDevice(device) {
  if (!await confirmDialog("Gerät ablehnen",
    "Eintrag für Gerät " + device.id + " löschen? Das Gerät muss dann neu angelegt werden.", "Löschen")) return;
  try {
    await api("/devices/" + encodeURIComponent(device.id), { method: "DELETE" });
    toast("Eintrag " + device.id + " gelöscht.");
    await loadDevices();
  } catch (error) { toast("Löschen: " + error.message, true); }
}

function labelUrl(deviceId) {
  return API + "/devices/" + encodeURIComponent(deviceId) + "/label.svg";
}

function showLabel(device, setup) {
  const info = setup || {};
  const profileReady = info.profile_ready !== undefined
    ? info.profile_ready : Boolean(state.profile && state.profile.ssid);
  $("label-title").textContent = "Etikett · Gerät " + device.id;
  $("label-room").textContent = device.room || "";
  $("label-id").textContent = device.id;
  // Without settings the device has no id yet and opens "bert-setup".
  $("label-ap").textContent = info.ap_ssid
    || (device.state === "pending" ? "bert-setup" : "bert-" + device.id);
  // The first start is open. After the first save this code protects the setup WLAN, so the
  // label always shows it.
  $("label-ap-pass").textContent = info.setup_code || device.setup_code || "offen";
  $("label-pair").textContent = info.pair_code || device.pair_code || "–";
  $("label-qr").src = (info.label_url || labelUrl(device.id)) + "?t=" + Date.now();
  const warning = $("label-warning");
  warning.classList.toggle("hidden", profileReady);
  warning.textContent = profileReady ? "" :
    "Kein Schul-WLAN gespeichert. Trage es oben unter „Einrichtung“ ein, sonst fehlt es im QR-Code.";
  $("dialog-label").showModal();
}

function renderDevices() {
  const body = $("device-rows");
  renderPending();
  schedulePendingRefresh();
  const devices = state.devices.filter(device => device.state === "active").filter(deviceMatches);
  $("device-count").textContent = devices.length + " von " + state.devices.length;
  if (!devices.length) {
    const text = pendingDevices().length
      ? "Keine aktiven Geräte. Wartende Geräte stehen oben." : "Keine Geräte.";
    body.replaceChildren(el("tr", {}, el("td", { colspan: "8", class: "muted", text })));
    return;
  }
  body.replaceChildren(...devices.map(device => {
    const firmware = (device.firmware.running || "–") +
      (device.firmware.update_pending ? " → " + device.firmware.wanted : "");
    return el("tr", {},
      el("td", {}, el("div", { class: "mono", text: device.id }),
        device.board ? el("div", { class: "small muted", text: device.board }) : null),
      el("td", { text: device.room }),
      el("td", {}, device.name || "–",
        device.setup_used_at ? el("div", {}, badge("Einrichtung offen", "warn")) : null),
      el("td", {}, statusBadge(device),
        device.last_error ? el("div", {}, badge("Fehler", "warn")) : null),
      el("td", { text: when(device.last_seen),
        title: device.rssi === null || device.rssi === undefined ? "" : "RSSI " + device.rssi + " dBm" }),
      el("td", { text: firmware }),
      el("td", {}, securityBadges(device)),
      el("td", {}, el("div", { class: "actions" },
        el("button", { type: "button", class: "small", text: "Details",
          onclick: () => openDeviceDialog(device) }))));
  }));
}

function detailRow(label, value, mono) {
  return [el("dt", { text: label }),
    el("dd", { class: mono ? "mono" : "", text: value === null || value === undefined || value === "" ? "–" : String(value) })];
}

function openDeviceDialog(device) {
  $("device-title").textContent = "Gerät " + device.id + " · Raum " + device.room;
  const body = $("device-dialog-body");
  body.replaceChildren();

  const name = el("input", { value: device.name || "", maxlength: "60", size: "20" });
  const room = el("input", { value: device.room || "", maxlength: "40", size: "10" });
  const mode = el("select", {},
    el("option", { value: "active", text: "aktiv", selected: device.mode === "active" }),
    el("option", { value: "deactivated", text: "deaktiviert", selected: device.mode !== "active" }));
  const sleep = el("input", { type: "number", min: "30", max: "604800", value: device.sleep_seconds, size: "8" });

  body.append(el("div", { class: "row" },
    el("div", {}, el("label", { text: "Name" }), name),
    el("div", {}, el("label", { text: "Raum" }), room),
    el("div", {}, el("label", { text: "Modus" }), mode),
    el("div", {}, el("label", { text: "Schlafzeit (s)" }), sleep),
    el("button", { type: "button", class: "primary", text: "Speichern", onclick: async () => {
      try {
        await api("/devices/" + encodeURIComponent(device.id), { method: "PATCH", body: {
          name: name.value.trim(), room: room.value.trim(),
          mode: mode.value, sleep_seconds: Number(sleep.value) } });
        $("dialog-device").close();
        toast("Gerät " + device.id + " gespeichert.");
        await loadDevices();
      } catch (error) { toast("Speichern: " + error.message, true); }
    } })));

  const security = device.security || {};
  const rows = [
    ...detailRow("Board", device.board),
    ...detailRow("Status", device.status),
    ...detailRow("Letzter Kontakt", when(device.last_seen)),
    ...detailRow("WLAN-Pegel", device.rssi === null || device.rssi === undefined ? null : device.rssi + " dBm"),
    ...detailRow("Akku", device.batt_mv ? (device.batt_mv / 1000).toFixed(2) + " V" + (device.battery_low ? " (niedrig)" : "") : null),
    ...detailRow("Bild", device.image.synced ? "aktuell" : "offen"),
    ...detailRow("Firmware", (device.firmware.running || "–") + (device.firmware.update_pending ? " → " + device.firmware.wanted : "")),
    ...detailRow("Secure Boot", security.secure_boot === null || security.secure_boot === undefined ? "nicht gemeldet" : (security.secure_boot ? "aktiv" : "aus")),
    ...detailRow("Flash Encryption", security.flash_encryption === null || security.flash_encryption === undefined ? "nicht gemeldet" : (security.flash_encryption ? "aktiv" : "aus")),
    ...detailRow("Setup-Code", device.setup_code || null),
    ...detailRow("Einrichtung", device.setup_used_at ? when(device.setup_used_at) : null),
    ...detailRow("Angelegt", when(device.created_at), false),
    ...detailRow("Letzter Fehler", device.last_error ? when(device.last_error_at) + " · " + device.last_error : null),
  ];
  body.append(el("dl", { class: "detail-grid" }, rows));

  const signedOnly = Boolean(state.signing && state.signing.key_configured);
  const versions = [...new Set(state.firmware
    .filter(f => !signedOnly || (f.signature && f.signature.state === "valid"))
    .map(f => f.version))];
  const version = el("select", {},
    el("option", { value: "", text: versions.length ? "Version wählen" : "keine signierte Firmware" }),
    versions.map(v => el("option", { value: v, text: v, selected: device.firmware.wanted === v })));
  const force = el("input", { type: "checkbox", checked: device.firmware.force });

  body.append(el("h3", { text: "Firmware-Update" }));
  body.append(el("div", { class: "row" },
    el("div", {}, el("label", { text: "Version" }), version),
    el("label", { class: "check" }, force, "sofort beim nächsten Aufwachen"),
    el("button", { type: "button", text: "Update anfordern", onclick: async () => {
      if (!version.value) { toast("Bitte eine Version wählen.", true); return; }
      try {
        const result = await api("/firmware/assign", { method: "POST",
          body: { device_ids: [device.id], version: version.value, force: force.checked } });
        const first = result.results && result.results[0];
        if (!first) { toast("Update: keine Antwort vom Server.", true); return; }
        toast(first.ok ? "Update " + version.value + " für " + device.id + " angefordert."
                       : "Update: " + first.message, !first.ok);
        await loadDevices();
      } catch (error) { toast("Update: " + error.message, true); }
    } }),
    el("button", { type: "button", text: "Update abbrechen", onclick: async () => {
      try {
        await api("/firmware/assign", { method: "POST", body: { device_ids: [device.id], clear: true } });
        toast("Update für " + device.id + " abgebrochen.");
        await loadDevices();
      } catch (error) { toast("Abbrechen: " + error.message, true); }
    } })));

  body.append(el("p", { class: "small muted", text: device.setup_code
    ? "Einrichtungs-WLAN: dreimal kurz BOOT drücken (oder in der Konsole 'setup-wlan' eingeben). " +
      "Netz 'bert-" + device.id + "', Passwort " + device.setup_code + ". Es endet nach 10 Minuten."
    : "Kein Setup-Passwort hinterlegt. Das Gerät öffnet sein Netz dann offen für 10 Minuten." }));

  body.append(el("h3", { text: "Aktionen" }));
  body.append(el("div", { class: "actions" },
    device.enroll_code
      ? el("button", { type: "button", text: "Etikett mit QR", onclick: () => showLabel(device) })
      : null,
    el("button", { type: "button", text: "Bild ansehen", onclick: () => showImage(device) }),
    el("button", { type: "button", text: "Token erneuern", onclick: async () => {
      if (!await confirmDialog("Token erneuern", "Neuen Token für Gerät " + device.id + " erzeugen? Der alte wird ungültig.", "Erneuern")) return;
      try {
        const result = await api("/devices/" + encodeURIComponent(device.id) + "/rotate-token", { method: "POST" });
        $("dialog-device").close();
        showToken("Neuer Token · Gerät " + device.id, result.token, result.console_commands);
        await loadDevices();
      } catch (error) { toast("Token: " + error.message, true); }
    } }),
    device.last_error ? el("button", { type: "button", text: "Fehler löschen", onclick: async () => {
      try {
        await api("/devices/" + encodeURIComponent(device.id) + "/clear-error", { method: "POST" });
        $("dialog-device").close();
        toast("Fehler von " + device.id + " gelöscht.");
        await loadDevices();
      } catch (error) { toast("Fehler löschen: " + error.message, true); }
    } }) : null,
    device.setup_used_at ? el("button", { type: "button", text: "Einrichtung bestätigen", onclick: async () => {
      try {
        await api("/devices/" + encodeURIComponent(device.id) + "/ack-setup", { method: "POST" });
        $("dialog-device").close();
        toast("Einrichtung von " + device.id + " bestätigt.");
        await loadDevices();
      } catch (error) { toast("Bestätigen: " + error.message, true); }
    } }) : null,
    el("button", { type: "button", text: "Gerät löschen", onclick: async () => {
      if (!await confirmDialog("Gerät löschen",
        "Gerät " + device.id + " (Raum " + device.room + ") wirklich löschen? Bilder und Zuordnung werden entfernt.", "Löschen")) return;
      try {
        await api("/devices/" + encodeURIComponent(device.id), { method: "DELETE" });
        $("dialog-device").close();
        toast("Gerät " + device.id + " gelöscht.");
        await loadDevices();
      } catch (error) { toast("Löschen: " + error.message, true); }
    } })));

  $("dialog-device").showModal();
}

$("device-search").addEventListener("input", debounce(renderDevices, 150));
$("device-filter").addEventListener("change", renderDevices);

function openCreateDialog() {
  $("new-room").value = "";
  $("new-name").value = "";
  $("dialog-create").showModal();
  $("new-room").focus();
}

$("device-create-open").addEventListener("click", openCreateDialog);
$("setup-create-open").addEventListener("click", openCreateDialog);
$("create-cancel").addEventListener("click", () => $("dialog-create").close());

$("device-create").addEventListener("submit", async (event) => {
  event.preventDefault();
  const room = $("new-room").value.trim();
  const name = $("new-name").value.trim();
  try {
    const result = await api("/devices", { method: "POST", body: { room, name: name || null } });
    $("dialog-create").close();
    toast("Gerät " + result.device.id + " für Raum " + room + " angelegt.");
    await loadDevices();
    showLabel(result.device, result.setup);
  } catch (error) {
    toast("Anlegen: " + error.message, true);
  }
});

// ---------------------------------------------------------------- firmware
const SIGNATURE_LABELS = {
  valid: ["signiert", "strong"],
  unchecked: ["nicht geprüft", "warn"],
  unsigned: ["unsigniert", "warn"],
  invalid: ["ungültig", "warn"],
  error: ["Fehler", "warn"],
};

function renderFirmware() {
  const signing = state.signing || {};
  $("firmware-signing").textContent = signing.key_configured
    ? "Signaturprüfung aktiv · Schlüssel " + (signing.key_fingerprint || "?").slice(0, 16) + "…"
    : "Kein öffentlicher Schlüssel hinterlegt · Uploads werden nicht geprüft";

  const body = $("firmware-rows");
  if (!state.firmware.length) {
    body.replaceChildren(el("tr", {}, el("td", { colspan: "8", class: "muted", text: "Keine Firmware auf dem Server." })));
    return;
  }
  body.replaceChildren(...state.firmware.map(f => {
    const signature = f.signature || { state: "error", detail: "" };
    const [label, cls] = SIGNATURE_LABELS[signature.state] || [signature.state, ""];
    return el("tr", {},
      el("td", { text: f.board }),
      el("td", { text: f.version }),
      el("td", { text: bytes(f.size) }),
      el("td", {}, badge(label, cls), el("div", { class: "small muted", text: signature.detail || "" })),
      el("td", { class: "mono small", text: f.sha256.slice(0, 16) + "…", title: f.sha256 }),
      el("td", { text: when(f.modified) }),
      el("td", { class: "small", text: (f.devices_running || []).length + " läuft, " +
        (f.devices_wanted || []).length + " angefordert" }),
      el("td", {}, el("button", { type: "button", class: "small", text: "Löschen", onclick: async () => {
        if (!await confirmDialog("Firmware löschen",
          "Firmware " + f.board + " " + f.version + " löschen?", "Löschen")) return;
        try {
          await api("/firmware/" + encodeURIComponent(f.board) + "/" + encodeURIComponent(f.version), { method: "DELETE" });
          toast("Firmware " + f.board + " " + f.version + " gelöscht.");
          await Promise.all([loadFirmware(), loadDevices()]);
        } catch (error) { toast("Löschen: " + error.message, true); }
      } })));
  }));
}

$("firmware-upload").addEventListener("submit", async (event) => {
  event.preventDefault();
  const form = event.target;
  if (!form.file.files.length) { toast("Bitte eine Datei wählen.", true); return; }
  const data = new FormData();
  data.append("board", form.board.value.trim());
  data.append("version", form.version.value.trim());
  if ($("fw-overwrite").checked) data.append("overwrite", "true");
  data.append("file", form.file.files[0]);
  try {
    const result = await api("/firmware", { method: "POST", body: data });
    const signature = result.signature ? (SIGNATURE_LABELS[result.signature.state] || [result.signature.state])[0] : "?";
    toast("Firmware " + result.board + " " + result.version + " hochgeladen (" +
      bytes(result.size) + ", " + signature + ").");
    form.reset();
    await Promise.all([loadFirmware(), loadLogs(false)]);
  } catch (error) {
    toast("Hochladen: " + error.message, true);
  }
});

// ---------------------------------------------------------------- logs
function renderLogs() {
  const body = $("log-rows");
  $("log-meta").textContent = "Aufbewahrung " + (state.logRetention || 30) + " Tage · " +
    state.logs.length + " Einträge geladen";
  if (!state.logs.length) {
    body.replaceChildren(el("tr", {}, el("td", { colspan: "5", class: "muted", text: "Keine Einträge." })));
  } else {
    body.replaceChildren(...state.logs.map(entry => el("tr", {},
      el("td", { class: "small", text: when(entry.at) }),
      el("td", {}, badge(KIND_LABELS[entry.kind] || entry.kind, entry.kind === "admin" ? "soft" : "")),
      el("td", { class: "mono small", text: entry.device_id || "–" }),
      el("td", {}, entry.level !== "info" ? badge(LEVEL_LABELS[entry.level] || entry.level, "warn") : null,
        entry.message),
      el("td", { class: "small", text: entry.user || "–" }))));
  }
  $("log-more").classList.toggle("hidden", !state.logNextBefore);
}

async function loadLogs(append) {
  const params = new URLSearchParams({ limit: "100" });
  if (state.logKind) params.set("kind", state.logKind);
  if (state.logLevel) params.set("level", state.logLevel);
  if (append && state.logNextBefore) params.set("before_id", String(state.logNextBefore));
  try {
    const result = await api("/logs?" + params.toString());
    state.logs = append ? state.logs.concat(result.entries || []) : (result.entries || []);
    state.logNextBefore = result.next_before_id;
    state.logRetention = result.retention_days;
    renderLogs();
  } catch (error) {
    $("log-rows").replaceChildren(el("tr", {},
      el("td", { colspan: "5", class: "muted", text: "Nicht geladen: " + error.message })));
  }
}

function stopLogTimer() {
  if (state.logTimer) { clearInterval(state.logTimer); state.logTimer = null; }
}

$("log-kind").addEventListener("change", () => {
  state.logKind = $("log-kind").value;
  loadLogs(false);
});
$("log-level").addEventListener("change", () => {
  state.logLevel = $("log-level").value;
  loadLogs(false);
});
$("log-refresh").addEventListener("click", () => loadLogs(false));
$("log-more").addEventListener("click", () => loadLogs(true));
$("log-auto").addEventListener("change", () => {
  stopLogTimer();
  if ($("log-auto").checked) {
    state.logTimer = setInterval(() => {
      if (!document.hidden) loadLogs(false);
    }, LOG_REFRESH_MS);
  }
});

// ---------------------------------------------------------------- schedule
function scheduleRow(entry) {
  const day = el("select", {}, WEEKDAYS.map((label, index) =>
    el("option", { value: index, text: label, selected: entry.weekday === index })));
  const time = el("input", { type: "time", value: entry.time });
  const row = el("tr", {},
    el("td", {}, day),
    el("td", {}, time),
    el("td", {}, el("button", { type: "button", class: "small", text: "Entfernen", onclick: () => row.remove() })));
  row.read = () => ({ weekday: Number(day.value), time: time.value });
  return row;
}

function renderSchedule() {
  const schedule = state.schedule;
  if (!schedule) return;
  $("schedule-rows").replaceChildren(...(schedule.entries || []).map(scheduleRow));
  const settings = schedule.settings || {};
  $("schedule-settings").textContent =
    "Mindestabstand " + Math.round((settings.min_gap_seconds || 0) / 60) + " min" +
    (settings.jitter_seconds ? " · Streuung ±" + settings.jitter_seconds + " s" : "") +
    (settings.ota_window ? " · Updates " + settings.ota_window : "");
  $("schedule-warnings").replaceChildren(...(schedule.warnings || []).map(text =>
    el("div", { class: "warn small", text })));
}

$("schedule-add").addEventListener("click", () => {
  $("schedule-rows").append(scheduleRow({ weekday: 0, time: "07:30" }));
});

$("schedule-save").addEventListener("click", async () => {
  const entries = [...document.querySelectorAll("#schedule-rows tr")]
    .map(row => row.read()).filter(entry => entry.time);
  try {
    state.schedule = await api("/schedule", { method: "PUT", body: { entries } });
    renderSchedule();
    toast("Aufwachzeiten gespeichert (" + entries.length + " Einträge).");
    loadLogs(false);
  } catch (error) {
    toast("Zeitplan: " + error.message, true);
  }
});

$("schedule-preview").addEventListener("submit", async (event) => {
  event.preventDefault();
  const device = $("preview-device").value.trim() || "0";
  const count = $("preview-count").value || "10";
  const out = $("preview-output");
  try {
    const result = await api("/schedule/preview?count=" + encodeURIComponent(count) +
      "&device_id=" + encodeURIComponent(device));
    out.textContent = (result.next_wakes || []).map(when).join("\n") || "Keine Aufwachzeiten.";
    out.classList.remove("hidden");
  } catch (error) {
    toast("Vorschau: " + error.message, true);
  }
});

// ---------------------------------------------------------------- teachers
function renderTeachers() {
  const body = $("teacher-rows");
  if (!state.teachers.length) {
    body.replaceChildren(el("tr", {}, el("td", { colspan: "3", class: "muted", text: "Keine Einträge." })));
    return;
  }
  body.replaceChildren(...state.teachers.map(teacher => el("tr", {},
    el("td", { class: "mono", text: teacher.abbreviation }),
    el("td", { text: teacher.name }),
    el("td", {}, el("div", { class: "actions" },
      el("button", { type: "button", class: "small", text: "Ändern", onclick: () => {
        $("teacher-abbr").value = teacher.abbreviation;
        $("teacher-name").value = teacher.name;
        $("teacher-name").focus();
      } }),
      el("button", { type: "button", class: "small", text: "Löschen", onclick: async () => {
        if (!await confirmDialog("Eintrag löschen", "Eintrag " + teacher.abbreviation + " löschen?", "Löschen")) return;
        try {
          await api("/teachers/" + encodeURIComponent(teacher.abbreviation), { method: "DELETE" });
          toast("Eintrag " + teacher.abbreviation + " gelöscht.");
          await Promise.all([loadTeachers(), loadMissingTeachers()]);
        } catch (error) { toast("Löschen: " + error.message, true); }
      } }))))));
}

async function loadMissingTeachers() {
  const box = $("teacher-missing");
  try {
    const missing = await api("/teachers/missing");
    if (!missing.length) { box.replaceChildren(); return; }
    box.replaceChildren(
      el("p", { class: "muted", text: "Im Plan, aber ohne Namen (" + missing.length + "):" }),
      el("div", { class: "actions" }, missing.map(abbreviation =>
        el("button", { type: "button", class: "small", text: abbreviation, onclick: () => {
          $("teacher-abbr").value = abbreviation;
          $("teacher-name").focus();
        } }))));
  } catch (error) {
    box.replaceChildren(el("p", { class: "small", text: "Nicht verfügbar: " + error.message }));
  }
}

$("teacher-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  const abbreviation = $("teacher-abbr").value.trim();
  const name = $("teacher-name").value.trim();
  try {
    const result = await api("/teachers/" + encodeURIComponent(abbreviation), { method: "PUT", body: { name } });
    toast("Eintrag " + result.abbreviation + " gespeichert (" + result.result + ").");
    $("teacher-abbr").value = "";
    $("teacher-name").value = "";
    await Promise.all([loadTeachers(), loadMissingTeachers()]);
  } catch (error) {
    toast("Lehrkraft: " + error.message, true);
  }
});

$("teacher-search")?.addEventListener("input", debounce((event) => loadTeachers(event.target.value.trim()), 200));

$("teacher-bulk-send").addEventListener("click", async () => {
  const text = $("teacher-bulk").value;
  const items = text.split("\n").map(line => {
    const index = line.indexOf("=");
    if (index < 1) return null;
    const abbreviation = line.slice(0, index).trim();
    const name = line.slice(index + 1).trim();
    return abbreviation && name ? { abbreviation, name } : null;
  }).filter(Boolean);
  if (!items.length) { toast("Keine gültigen Zeilen (KÜRZEL=Name).", true); return; }
  try {
    const counts = await api("/teachers/bulk", { method: "POST", body: items });
    toast("Import: " + counts.created + " neu, " + counts.updated + " geändert.");
    $("teacher-bulk").value = "";
    await Promise.all([loadTeachers(), loadMissingTeachers()]);
  } catch (error) {
    toast("Import: " + error.message, true);
  }
});

// ---------------------------------------------------------------- load
async function loadSetupProfile() {
  try {
    const result = await api("/setup-profile");
    state.profile = result.profile || {};
    $("wifi-ssid").value = state.profile.ssid || "";
    $("wifi-pass").value = state.profile.password || "";
    $("wifi-ssid2").value = state.profile.ssid2 || "";
    $("wifi-pass2").value = state.profile.password2 || "";
    const caRows = [
      ["Fingerabdruck", result.ca_pin || "keine CA"],
      ["Server", result.public_url || "–"],
      ["CA auf dem Server", result.has_ca ? "vorhanden" : "fehlt"],
    ];
    $("setup-ca").replaceChildren(...caRows.flatMap(([label, value]) => [
      el("dt", { text: label }),
      el("dd", { class: label === "Fingerabdruck" ? "mono" : "", text: value }),
    ]));
    const warnings = [];
    if (!state.profile.ssid) {
      warnings.push(el("p", { class: "warn small", text:
        "Noch kein Schul-WLAN gespeichert. Neue Etiketten haben dann keinen WLAN-Namen und kein Passwort." }));
    }
    if (!result.has_ca) {
      warnings.push(el("p", { class: "warn small", text:
        "Auf dem Server liegt keine CA. Erst installieren, sonst kann kein Gerät HTTPS prüfen." }));
    }
    $("setup-warning").replaceChildren(...warnings);
  } catch (error) {
    $("setup-ca").replaceChildren(el("dt", { text: "Nicht geladen" }), el("dd", { text: error.message }));
  }
}

$("setup-profile").addEventListener("submit", async (event) => {
  event.preventDefault();
  const body = {
    ssid: $("wifi-ssid").value.trim(),
    password: $("wifi-pass").value,
    ssid2: $("wifi-ssid2").value.trim(),
    password2: $("wifi-pass2").value,
  };
  try {
    const result = await api("/setup-profile", { method: "PUT", body });
    state.profile = result.profile || {};
    toast("Schul-WLAN gespeichert.");
    await loadSetupProfile();
  } catch (error) {
    toast("WLAN: " + error.message, true);
  }
});

async function loadStatus() {
  try {
    state.status = await api("/status");
    renderStatus();
  } catch (error) {
    $("status-body").textContent = "Nicht geladen: " + error.message;
  }
}

async function loadDevices() {
  try {
    state.devices = await api("/devices");
    renderDevices();
  } catch (error) {
    $("device-rows").replaceChildren(el("tr", {},
      el("td", { colspan: "8", class: "muted", text: "Nicht geladen: " + error.message })));
  }
}

async function loadFirmware() {
  try {
    const result = await api("/firmware");
    state.firmware = result.files || [];
    state.signing = result.signing || {};
    renderFirmware();
  } catch (error) {
    $("firmware-rows").replaceChildren(el("tr", {},
      el("td", { colspan: "8", class: "muted", text: "Nicht geladen: " + error.message })));
  }
}

async function loadSchedule() {
  try {
    state.schedule = await api("/schedule");
    renderSchedule();
  } catch (error) {
    $("schedule-rows").replaceChildren(el("tr", {},
      el("td", { colspan: "3", class: "muted", text: "Nicht geladen: " + error.message })));
  }
}

async function loadTeachers(query) {
  try {
    state.teachers = await api("/teachers" + (query ? "?q=" + encodeURIComponent(query) : ""));
    renderTeachers();
  } catch (error) {
    $("teacher-rows").replaceChildren(el("tr", {},
      el("td", { colspan: "3", class: "muted", text: "Nicht geladen: " + error.message })));
  }
}

function loadAll() {
  $("stamp").textContent = new Date().toLocaleString("de-DE");
  return Promise.allSettled([
    loadStatus(), loadDevices(), loadFirmware(), loadSchedule(), loadSetupProfile(),
    loadTeachers(), loadMissingTeachers(), loadLogs(false),
  ]);
}

$("reload-btn").addEventListener("click", async () => {
  await loadAll();
  toast("Daten neu geladen.");
});

loadAll();
