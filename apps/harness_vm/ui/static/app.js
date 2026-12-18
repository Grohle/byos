/* ByOS Bench front-end: drives the local bench.py server and the emulated R3 II. */
const $ = (id) => document.getElementById(id);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const PROFILE_LABELS = {
  own: "OS propio · ~24 MB libres (anon + file)",
  real: "Stock sin reproductor · ~10 MB libres",
  solo: "Solo arnés · ~38 MB libres",
  coexist: "Convivencia con reproductor · ~10 MB (mlock)",
  none: "Sin perfil",
};
const CPU_LABELS = {
  "24Kf": "24Kf · con FPU",
  "24KEc": "24KEc · sin FPU",
};

let S = null;
let lastSerial = "";
let wasReady = false;
let lastKernelSig = "";
let lastFwSig = "";
let lastProgSig = "";
let lastCpuSig = "";
let lastUbootSig = "";
let lastModelSig = "";
let lastActivitySig = "";
let liveStats = null;
let statsOk = false;
let frameUrl = null;
let frameBusy = false;
let frameWanted = false;
let inputChain = Promise.resolve();
let toastTimer = null;
const cmdHistory = [];
let historyPos = -1;

function toast(msg, isError = false) {
  const el = $("toast");
  el.textContent = msg;
  el.classList.toggle("error", isError);
  el.classList.add("show");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove("show"), 2800);
}

async function postJson(path, body) {
  const r = await fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body || {}),
  });
  let j = null;
  try { j = await r.json(); } catch (_) { /* ignore */ }
  if (!r.ok || !j || j.ok === false) {
    throw new Error((j && j.error) || ("HTTP " + r.status));
  }
  return j;
}

function fmtSize(n) {
  if (n == null) return "—";
  if (n >= 1024 * 1024 * 1024) return (n / (1024 * 1024 * 1024)).toFixed(2) + " GB";
  if (n >= 1024 * 1024) return (n / (1024 * 1024)).toFixed(1) + " MB";
  if (n >= 1024) return Math.round(n / 1024) + " kB";
  return n + " B";
}
function fmtKb(kb) {
  if (kb == null) return "—";
  if (kb >= 1024) return (kb / 1024).toFixed(1) + " MB";
  return Math.round(kb) + " kB";
}
function fmtUptime(s) {
  if (s == null) return "";
  s = Math.floor(s);
  const m = Math.floor(s / 60), sec = s % 60;
  return m + ":" + String(sec).padStart(2, "0");
}

function modelInfo() {
  if (!S) return {};
  const running = S.vm && S.vm.running;
  return (running && S.active_model_info) || S.model_info || {};
}

function screenSize() {
  const sc = (modelInfo().screen) || [320, 480];
  return { w: sc[0], h: sc[1] };
}

function isX1600() {
  return (modelInfo().machine || (S && S.state && S.state.machine)) === "x1600";
}

function hasGuestShell() {
  const v = S && S.vm ? S.vm.guest_shell : undefined;
  return v !== undefined ? !!v : !isX1600();
}

/* ---- rendering ------------------------------------------------------------------- */
function renderState() {
  if (!S) return;
  const vm = S.vm, st = S.state, running = vm.running, ready = vm.ready;
  const model = st.model || "r3ii_2025";
  const minfo = S.model_info || (S.models || []).find((m) => m.id === model) || {};
  const machine = minfo.machine || st.machine || "malta";

  // Model selector / conditional panels
  const mSig = (S.models || []).map((m) => m.id + "|" + m.label).join(",");
  if (mSig !== lastModelSig) {
    lastModelSig = mSig;
    const ms = $("model-select");
    ms.innerHTML = "";
    for (const m of (S.models || [])) {
      const o = document.createElement("option");
      o.value = m.id; o.textContent = m.label || m.name || m.id;
      ms.appendChild(o);
    }
  }
  $("model-select").value = model;
  $("model-select").disabled = running;
  document.querySelectorAll(".malta-only").forEach((el) => { el.hidden = machine !== "malta"; });
  document.querySelectorAll(".x1600-only").forEach((el) => { el.hidden = machine !== "x1600"; });
  $("machine-tag").textContent = machine === "x1600" ? "QEMU x1600" : "QEMU malta";
  $("device").classList.remove("model-r3ii_2025", "model-r1", "model-malta_l1");
  $("device").classList.add("model-" + model);
  $("device").classList.remove("input-off");
  // Physical keys the model really has (bench.py MODELS[..].keys) and how its volume is driven.
  const KEY_NAMES = { VOLUMEUP: "VOLUP", VOLUMEDOWN: "VOLDOWN", PREVIOUSSONG: "PREV",
                      NEXTSONG: "NEXT", PLAYPAUSE: "PLAY", POWER: "POWER" };
  const haveKeys = Array.isArray(minfo.keys) ? minfo.keys : null;
  document.querySelectorAll(".side-btn").forEach((btn) => {
    const name = KEY_NAMES[btn.dataset.key] || btn.dataset.key;
    btn.classList.toggle("key-absent", !!haveKeys && !haveKeys.includes(name));
  });
  const wheel = minfo.volume === "wheel";
  const vu = document.querySelector('.side-btn[data-key="VOLUMEUP"]');
  const vd = document.querySelector('.side-btn[data-key="VOLUMEDOWN"]');
  if (vu) { vu.dataset.label = wheel ? "Rueda +" : "Vol +"; vu.title = wheel ? "Rueda de volumen +" : "Volumen +"; }
  if (vd) { vd.dataset.label = wheel ? "Rueda −" : "Vol −"; vd.title = wheel ? "Rueda de volumen −" : "Volumen −"; }
  // Stock screen-off: the panel is dark and the touch driver is suspended until POWER.
  $("panel-sleep").classList.toggle("hidden", !(running && ready && vm.display_on === false));
  $("x1600-note").textContent = minfo.note || "Arranca el firmware real desde la NAND emulada.";
  $("brand-sub").textContent = (minfo.name || "Banco de pruebas") + " · banco de pruebas";
  document.title = "ByOS Bench · " + (minfo.name || "ByOS");
  $("model-mark").textContent = model === "r1" ? "R1" :
    (model === "r3ii_2025" ? "R3 II · 2025" : "L1 · Malta");
  $("screen-img").alt = "Pantalla del " + (minfo.name || "dispositivo");
  $("uboot-label").textContent = "Cargar " + (minfo.uboot_hint || "mtd0_uboot.bin") + "…";

  // VM pill
  const pill = $("vm-pill");
  pill.classList.remove("off", "on", "booting");
  if (running && ready) {
    pill.classList.add("on"); $("vm-pill-text").textContent = "VM en marcha";
  } else if (running) {
    pill.classList.add("booting"); $("vm-pill-text").textContent = "Arrancando…";
  } else {
    pill.classList.add("off"); $("vm-pill-text").textContent = "Apagado";
  }
  const missingFw = machine === "x1600" && !st.firmware;
  const missingUb = machine === "x1600" && !!st.firmware && !st.uboot;
  $("btn-boot").disabled = running || missingFw || missingUb;
  $("btn-stop").disabled = !running;
  let bootLabel = running ? (ready ? "En marcha" : "Arrancando…") : "Arrancar";
  if (!running && machine === "x1600") {
    bootLabel = missingFw ? "Carga firmware .upt" : missingUb ? "Carga mtd0 SPL" : "Arrancar";
  }
  $("btn-boot").querySelector("span").textContent = bootLabel;
  $("port-label").textContent = vm.port;
  const sc = screenSize();
  $("hint").textContent = machine === "x1600"
    ? (minfo.name || "X1600") + " · pantalla real DPU " + sc.w + "×" + sc.h +
      " · toca/arrastra la pantalla (botón POWER: pulsar o mantener)"
    : "Toca o arrastra sobre la pantalla · mantén POWER para pulsación larga";
  $("battery-panel").hidden = machine !== "x1600";
  $("battery-value").textContent = (st.battery_percent != null ? st.battery_percent : 76) + "%";
  $("battery-range").value = st.battery_percent != null ? st.battery_percent : 76;
  $("battery-charging").checked = !!st.battery_charging;
  $("battery-charging-label").textContent = st.battery_charging ? "Cargando (USB)" : "Descargando";
  $("led").className = "led " + (running ? (ready ? "on" : "booting") : "");
  $("ready-dot").className = "ready-dot " + (running ? (ready ? "on" : "booting") : "");

  // Kernel options
  const kSig = S.kernels.map((k) => k.id + "|" + k.label + "|" + k.size).join(",");
  if (kSig !== lastKernelSig) {
    lastKernelSig = kSig;
    const ks = $("kernel-select");
    ks.innerHTML = "";
    if (!S.kernels.length) {
      const o = document.createElement("option");
      o.value = ""; o.textContent = "No hay kernels en out/";
      ks.appendChild(o);
    }
    for (const k of S.kernels) {
      const o = document.createElement("option");
      o.value = k.id; o.textContent = k.label + (k.kind === "uploaded" ? " (subido)" : "");
      ks.appendChild(o);
    }
  }
  $("kernel-select").value = st.kernel || "";
  $("kernel-select").disabled = running || !S.kernels.length;

  // U-Boot mtd0 choices (X1600), filtered by model plus uploaded dumps;
  // R1 may reuse the R3 II X1600 SPL dump (same boot path/partition table).
  const ubVisible = (S.uboots || []).filter((u) => !u.model || u.model === model ||
    (model === "r1" && u.model === "r3ii_2025"));
  const uSig = ubVisible.map((u) => u.id + "|" + u.label + "|" + u.size).join(",") + "|" + model;
  if (uSig !== lastUbootSig) {
    lastUbootSig = uSig;
    const us = $("uboot-select");
    us.innerHTML = "";
    if (!ubVisible.length) {
      const o = document.createElement("option");
      o.value = ""; o.textContent = "Carga " + (minfo.uboot_hint || "mtd0_uboot.bin");
      us.appendChild(o);
    }
    for (const u of ubVisible) {
      const o = document.createElement("option");
      o.value = u.id;
      o.textContent = u.label + (u.model && u.model !== model ? " · SPL X1600 compatible" : "");
      us.appendChild(o);
    }
  }
  $("uboot-select").value = st.uboot || "";
  $("uboot-select").disabled = running || !ubVisible.length;

  // Firmware card
  const fw = S.firmwares.find((f) => f.id === st.firmware) || null;
  const fSig = fw ? fw.id + "|" + fw.size + "|" + fw.sha256 + "|" + fw.kind + "|" + model
                  : "none|" + model;
  if (fSig !== lastFwSig) {
    lastFwSig = fSig;
    const drop = $("fw-drop");
    if (fw) {
      drop.classList.add("loaded");
      $("fw-title").textContent = fw.name;
      const src = fw.kind === "builtin" ? "archivo local" :
        "SHA-256 " + (fw.sha256 ? fw.sha256.slice(0, 12) + "…" : "—");
      $("fw-sub").textContent = fmtSize(fw.size) + " · " + src + " · pulsar para cambiar";
    } else {
      drop.classList.remove("loaded");
      const hint = minfo.firmware_hint || "un firmware (.upt)";
      $("fw-title").textContent = "Arrastra " + hint + " o pulsa aquí";
      $("fw-sub").textContent = "Se queda en tu equipo. No se flashea nada.";
    }
  }

  // Profile select
  const pSig = S.profiles.join(",");
  if (pSig !== lastProgSig) {
    lastProgSig = pSig;
    const ps = $("profile-select");
    ps.innerHTML = "";
    for (const p of S.profiles) {
      const o = document.createElement("option");
      o.value = p; o.textContent = PROFILE_LABELS[p] || p;
      ps.appendChild(o);
    }
  }
  $("profile-select").value = st.profile;
  $("profile-select").disabled = running;

  // CPU select
  const cSig = S.cpus.join(",");
  if (cSig !== lastCpuSig) {
    lastCpuSig = cSig;
    const cs = $("cpu-select");
    cs.innerHTML = "";
    for (const c of S.cpus) {
      const o = document.createElement("option");
      o.value = c; o.textContent = CPU_LABELS[c] || c;
      cs.appendChild(o);
    }
  }
  $("cpu-select").value = st.cpu;
  $("cpu-select").disabled = running;

  // zram controls
  $("zram-toggle").checked = !!st.zram_on;
  $("zram-toggle").disabled = running;
  $("zram-size").value = st.zram_size;
  $("zram-size").disabled = running || !st.zram_on;

  // Activity list
  const aSig = JSON.stringify(S.activity || []);
  if (aSig !== lastActivitySig) {
    lastActivitySig = aSig;
    const list = $("activity-list");
    list.innerHTML = "";
    for (const ev of (S.activity || [])) {
      const d = document.createElement("div");
      d.className = "ev";
      const t = document.createElement("span"); t.className = "t"; t.textContent = ev.t;
      const x = document.createElement("span"); x.textContent = ev.text;
      d.appendChild(t); d.appendChild(x);
      list.appendChild(d);
    }
    if (!(S.activity || []).length) {
      const d = document.createElement("div"); d.className = "ev";
      d.textContent = "Sin actividad todavía.";
      list.appendChild(d);
    }
  }

  // Guest shell availability
  const shellOk = hasGuestShell();
  $("guest-input").disabled = !shellOk;
  $("guest-form").querySelector('button[type="submit"]').disabled = !shellOk;
  $("guest-input").placeholder = shellOk
    ? "Comando en el invitado…"
    : "Sin shell de invitado con este firmware (usa la consola serie)";

  // Active kernel in stats when running
  if (!running) {
    statsOk = false;
    liveStats = null;
    $("st-kernel").textContent = "—";
    $("st-mem").textContent = "—";
    $("st-swap").textContent = "—";
    $("bar-mem").style.width = "0%";
    $("stat-hw").hidden = true;
  } else {
    $("st-kernel").textContent = liveStats || vm.active_kernel || "—";
    if ((S.active_machine || machine) === "x1600") {
      const activeInfo = modelInfo();
      const asc = activeInfo.screen || [320, 480];
      $("st-hw").textContent = (activeInfo.soc || "X1600") + " · SPI NAND · DPU " +
        asc[0] + "×" + asc[1];
      $("stat-hw").hidden = false;
      if (!statsOk) {
        $("st-mem").textContent = "Sin telemetría";
        $("st-swap").textContent = "Sin telemetría";
        $("bar-mem").style.width = "0%";
      }
    } else {
      $("stat-hw").hidden = true;
    }
  }

  // Screen state transitions
  if (!running || !ready) {
    if (wasReady) clearScreen();
    $("screen-off").classList.remove("hidden");
    $("screen-off").querySelector("#off-text").textContent =
      running ? "Arrancando el invitado…" : "Arranca la VM para ver la pantalla";
  } else if (!wasReady) {
    frameWanted = true;
  }
  wasReady = running && ready;
  if (S.pendingFrame) { /* no-op */ }
}

function clearScreen() {
  const img = $("screen-img");
  img.classList.remove("on");
  img.removeAttribute("src");
  if (frameUrl) { URL.revokeObjectURL(frameUrl); frameUrl = null; }
}

function renderStats(j) {
  if (!j || !j.ok) return;
  statsOk = true;
  if (j.mem_available != null && j.mem_total) {
    $("st-mem").textContent = fmtKb(j.mem_available) + " / " + fmtKb(j.mem_total);
    const pct = Math.max(0, Math.min(100, (j.mem_available / j.mem_total) * 100));
    $("bar-mem").style.width = pct.toFixed(1) + "%";
  }
  if (j.swap_total != null) {
    const used = Math.max(0, (j.swap_total || 0) - (j.swap_free || 0));
    if (j.swap_total > 0) {
      $("st-swap").textContent = fmtKb(used) + " usados · " + fmtKb(j.swap_total) +
        (j.zram ? " (zram)" : "");
    } else {
      $("st-swap").textContent = "Sin swap";
    }
  }
  if (j.kernel) {
    liveStats = j.kernel + (j.uptime ? " · " + fmtUptime(j.uptime) : "");
    $("st-kernel").textContent = liveStats;
  }
}

/* ---- polling --------------------------------------------------------------------- */
async function refreshState() {
  try {
    S = await (await fetch("/api/state", { cache: "no-store" })).json();
    renderState();
  } catch (e) {
    // Server not reachable: keep the last view.
  }
}

async function refreshSerial() {
  if (!S || !S.vm.running) return;
  try {
    const r = await fetch("/api/serial?tail=20000", { cache: "no-store" });
    const j = await r.json();
    if (j.text !== lastSerial) {
      lastSerial = j.text;
      const clean = j.text.replace(/\x1b\[[0-9;?]*[A-Za-z]/g, "").replace(/\x1b/g, "");
      const log = $("serial-log");
      const stick = log.scrollHeight - log.scrollTop - log.clientHeight < 48;
      log.textContent = clean || "— Sin salida todavía —";
      if (stick) log.scrollTop = log.scrollHeight;
    }
  } catch (e) { /* ignore */ }
}

async function refreshStats() {
  if (!S || !S.vm.running || !S.vm.ready) return;
  try {
    const j = await (await fetch("/api/stats", { cache: "no-store" })).json();
    renderStats(j);
  } catch (e) { /* ignore */ }
}

async function fetchFrame() {
  if (frameBusy || !S || !S.vm.running || !S.vm.ready) return;
  frameBusy = true;
  try {
    const r = await fetch("/api/frame?t=" + Date.now(), { cache: "no-store" });
    if (r.ok) {
      const blob = await r.blob();
      const url = URL.createObjectURL(blob);
      const img = $("screen-img");
      const old = frameUrl;
      img.onload = () => {
        img.classList.add("on");
        $("screen-off").classList.add("hidden");
        if (old) URL.revokeObjectURL(old);
      };
      img.onerror = () => URL.revokeObjectURL(url);
      frameUrl = url;
      img.src = url;
    } else if (r.status === 503) {
      $("screen-off").querySelector("#off-text").textContent = "Esperando framebuffer…";
    }
  } catch (e) { /* ignore */ }
  frameBusy = false;
}

function frameTick() {
  if (!document.hidden && S && S.vm.running && S.vm.ready) fetchFrame();
  setTimeout(frameTick, 420);
}

function pokeFrame() {
  if (document.hidden) return;
  fetchFrame();
}

function pollLoop() {
  if (!document.hidden) {
    refreshState();
    refreshSerial();
    refreshStats();
  }
  setTimeout(pollLoop, 1000);
}

/* ---- actions --------------------------------------------------------------------- */
async function select(change) {
  try {
    const j = await postJson("/api/select", change);
    S = j.state;
    renderState();
  } catch (e) {
    toast(e.message, true);
    refreshState();
  }
}

async function startVm() {
  const btn = $("btn-boot");
  btn.disabled = true;
  try {
    const j = await postJson("/api/start", {});
    S = j.state;
    lastSerial = "";
    $("serial-log").textContent = "Arrancando QEMU…";
    renderState();
    toast("Arrancando la VM…");
    setTimeout(pokeFrame, 600);
  } catch (e) {
    toast(e.message, true);
    btn.disabled = false;
  }
  refreshState();
}

async function stopVm() {
  const btn = $("btn-stop");
  btn.disabled = true;
  try {
    const j = await postJson("/api/stop", {});
    S = j.state;
    clearScreen();
    renderState();
    toast("VM detenida");
  } catch (e) {
    toast(e.message, true);
  }
  refreshState();
}

function queueInput(payload, delayMs = 0) {
  inputChain = inputChain.then(async () => {
    if (!S || !S.vm.running || !S.vm.ready) return;
    if (delayMs > 0) await sleep(delayMs);
    try {
      await postJson("/api/input", payload);
    } catch (e) {
      if (!/conectar|marcha|cerrada/i.test(e.message)) toast(e.message, true);
    }
  }).catch(() => {});
  return inputChain;
}

function needReady() {
  if (!S || !S.vm.running) { toast("Arranca la VM primero", true); return false; }
  if (!S.vm.ready) { toast("El invitado todavía está arrancando", true); return false; }
  return true;
}

/* touchscreen -> guest coordinates */
function mapPoint(e) {
  const wrap = $("screen-wrap");
  const r = wrap.getBoundingClientRect();
  const sc = screenSize();
  let x = Math.round(((e.clientX - r.left) / r.width) * sc.w);
  let y = Math.round(((e.clientY - r.top) / r.height) * sc.h);
  x = Math.max(0, Math.min(sc.w - 1, x));
  y = Math.max(0, Math.min(sc.h - 1, y));
  return { x, y };
}

function flashScreen() {
  const f = $("screen-flash");
  f.classList.remove("go");
  void f.offsetWidth;
  f.classList.add("go");
}

let touch = null;
function initTouch() {
  const wrap = $("screen-wrap");
  wrap.addEventListener("pointerdown", (e) => {
    if (e.button !== undefined && e.button !== 0) return;
    if (!needReady()) return;
    if (e.isTrusted === false && touch) return;
    e.preventDefault();
    try { wrap.setPointerCapture(e.pointerId); } catch (_) { /* synthetic events */ }
    const p = mapPoint(e);
    touch = { id: e.pointerId, start: p, last: p, t0: performance.now(), lastSend: 0, moved: false };
    queueInput({ type: "down", x: p.x, y: p.y });
    flashScreen();
    pokeFrame();
  });
  wrap.addEventListener("pointermove", (e) => {
    if (!touch || touch.id !== e.pointerId) return;
    const p = mapPoint(e);
    const dx = p.x - touch.start.x, dy = p.y - touch.start.y;
    if (!touch.moved && (dx * dx + dy * dy) > 36) touch.moved = true;
    if (!touch.moved) return;
    const now = performance.now();
    const ddx = p.x - touch.last.x, ddy = p.y - touch.last.y;
    if (now - touch.lastSend < 24 && (ddx * ddx + ddy * ddy) < 36) return;
    touch.last = p; touch.lastSend = now;
    queueInput({ type: "move", x: p.x, y: p.y });
    if (Math.random() < 0.25) pokeFrame();
  });
  const finish = (e) => {
    if (!touch || (e.pointerId !== undefined && touch.id !== e.pointerId)) return;
    const t = touch; touch = null;
    const elapsed = performance.now() - t.t0;
    const wait = Math.max(0, 60 - elapsed);
    queueInput({ type: "up" }, wait);
    pokeFrame();
  };
  wrap.addEventListener("pointerup", finish);
  wrap.addEventListener("pointercancel", finish);
  wrap.addEventListener("lostpointercapture", finish);
}

/* physical side buttons (real down/up timing, allows long-press power) */
function initButtons() {
  document.querySelectorAll(".side-btn").forEach((btn) => {
    const key = btn.dataset.key;
    let downAt = 0;
    const press = (e) => {
      if (e.button !== undefined && e.button !== 0) return;
      if (!needReady()) return;
      e.preventDefault();
      btn.classList.add("pressed");
      try { btn.setPointerCapture(e.pointerId); } catch (_) { /* ignore */ }
      downAt = performance.now();
      queueInput({ type: "key", key, mode: "down" });
      setTimeout(pokeFrame, 60);
    };
    const release = (e) => {
      if (!btn.classList.contains("pressed")) return;
      btn.classList.remove("pressed");
      const elapsed = performance.now() - downAt;
      const wait = Math.max(0, 80 - elapsed);
      queueInput({ type: "key", key, mode: "up" }, wait);
      setTimeout(pokeFrame, 120);
    };
    btn.addEventListener("pointerdown", press);
    btn.addEventListener("pointerup", release);
    btn.addEventListener("pointercancel", release);
    btn.addEventListener("lostpointercapture", release);
    btn.addEventListener("click", (e) => {
      if (e.detail === 0) { // keyboard activation
        if (!needReady()) return;
        queueInput({ type: "key", key, mode: "click" });
      }
    });
    btn.addEventListener("contextmenu", (e) => e.preventDefault());
  });
}

/* kerneldragon / upload */
function uploadFile(file, kind) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/api/upload?kind=" + encodeURIComponent(kind) + "&name=" + encodeURIComponent(file.name));
    xhr.upload.onprogress = (ev) => {
      if (!ev.lengthComputable) return;
      const pct = Math.round((ev.loaded / ev.total) * 100);
      if (kind === "firmware") $("fw-sub").textContent = "Subiendo… " + pct + "%";
      else if (kind === "uboot") $("hint").textContent = "Subiendo mtd0… " + pct + "%";
      else $("hint").textContent = "Subiendo kernel… " + pct + "%";
    };
    xhr.onload = () => {
      let j = null;
      try { j = JSON.parse(xhr.responseText); } catch (_) { /* ignore */ }
      if (xhr.status >= 200 && xhr.status < 300 && j && j.ok) resolve(j);
      else reject(new Error((j && j.error) || ("HTTP " + xhr.status)));
    };
    xhr.onerror = () => reject(new Error("Error de red al subir el archivo"));
    xhr.send(file);
  });
}

async function handleFile(file, forcedKind) {
  if (!file) return;
  let kind = forcedKind;
  if (!kind) {
    const low = file.name.toLowerCase();
    const machine = S && S.model_info ? S.model_info.machine : "malta";
    kind = low.endsWith(".upt") ? "firmware" : (machine === "x1600" ? "uboot" : "kernel");
  }
  try {
    const j = await uploadFile(file, kind);
    S = j.state;
    lastKernelSig = ""; lastFwSig = ""; lastUbootSig = "";
    renderState();
    if (kind === "firmware") {
      toast("Firmware cargado: " + file.name + " (" + fmtSize(file.size) + ")");
    } else if (kind === "uboot") {
      toast("U-Boot/mtd0 cargado: " + file.name + " (" + fmtSize(file.size) + ")");
    } else {
      toast("Kernel cargado: " + file.name + " (" + fmtSize(file.size) + ")");
    }
  } catch (e) {
    toast(e.message, true);
    lastFwSig = ""; lastUbootSig = "";
    refreshState();
  }
}

function initFiles() {
  $("fw-drop").addEventListener("click", (e) => {
    if (e.target.tagName !== "INPUT") $("fw-input").click();
  });
  $("fw-drop").addEventListener("dragover", (e) => { e.preventDefault(); $("fw-drop").classList.add("drag"); });
  $("fw-drop").addEventListener("dragleave", () => $("fw-drop").classList.remove("drag"));
  $("fw-drop").addEventListener("drop", (e) => {
    e.preventDefault(); e.stopPropagation();
    $("fw-drop").classList.remove("drag");
    $("drop-overlay").classList.remove("show");
    const f = e.dataTransfer.files && e.dataTransfer.files[0];
    if (f) handleFile(f, "firmware");
  });
  $("fw-input").addEventListener("change", (e) => {
    handleFile(e.target.files[0], "firmware");
    e.target.value = "";
  });
  $("kernel-input").addEventListener("change", (e) => {
    handleFile(e.target.files[0], "kernel");
    e.target.value = "";
  });
  $("uboot-input").addEventListener("change", (e) => {
    handleFile(e.target.files[0], "uboot");
    e.target.value = "";
  });

  let dragDepth = 0;
  window.addEventListener("dragenter", (e) => {
    if (!e.dataTransfer || !Array.from(e.dataTransfer.types || []).includes("Files")) return;
    dragDepth++;
    $("drop-overlay").classList.add("show");
  });
  window.addEventListener("dragover", (e) => { e.preventDefault(); });
  window.addEventListener("dragleave", () => {
    dragDepth = Math.max(0, dragDepth - 1);
    if (dragDepth === 0) $("drop-overlay").classList.remove("show");
  });
  window.addEventListener("drop", (e) => {
    e.preventDefault();
    dragDepth = 0;
    $("drop-overlay").classList.remove("show");
    const f = e.dataTransfer.files && e.dataTransfer.files[0];
    if (f) handleFile(f);
  });
}

function initControls() {
  $("model-select").addEventListener("change", (e) => select({ model: e.target.value }));
  $("uboot-select").addEventListener("change", (e) => select({ uboot: e.target.value || null }));
  $("kernel-select").addEventListener("change", (e) => select({ kernel: e.target.value }));
  $("profile-select").addEventListener("change", (e) => select({ profile: e.target.value }));
  $("cpu-select").addEventListener("change", (e) => select({ cpu: e.target.value }));
  $("zram-toggle").addEventListener("change", (e) => select({ zram_on: e.target.checked }));
  $("zram-size").addEventListener("change", (e) => {
    const v = Math.max(4, Math.min(256, parseInt(e.target.value, 10) || 32));
    e.target.value = v;
    select({ zram_size: v });
  });
  $("btn-boot").addEventListener("click", startVm);
  $("btn-stop").addEventListener("click", stopVm);

  $("battery-range").addEventListener("input", (e) => {
    $("battery-value").textContent = e.target.value + "%";
  });
  const sendBattery = async () => {
    const pct = Math.max(0, Math.min(100, parseInt($("battery-range").value, 10) || 0));
    const charging = $("battery-charging").checked;
    try {
      const j = await postJson("/api/battery", { percent: pct, charging });
      S = j.state;
      renderState();
    } catch (e) {
      toast(e.message, true);
    }
  };
  $("battery-range").addEventListener("change", sendBattery);
  $("battery-charging").addEventListener("change", sendBattery);

  $("btn-snap").addEventListener("click", async () => {
    if (!S || !S.vm.running || !S.vm.ready) { toast("La pantalla no está disponible", true); return; }
    try {
      const j = await postJson("/api/snapshot", {});
      toast("Captura guardada: " + j.name);
      const r = await fetch("/api/frame?t=" + Date.now(), { cache: "no-store" });
      if (r.ok) {
        const blob = await r.blob();
        const a = document.createElement("a");
        a.href = URL.createObjectURL(blob);
        a.download = j.name;
        document.body.appendChild(a);
        a.click();
        a.remove();
        setTimeout(() => URL.revokeObjectURL(a.href), 4000);
      }
    } catch (e) {
      toast(e.message, true);
    }
  });

  // tabs
  document.querySelectorAll(".tab").forEach((tab) => {
    tab.addEventListener("click", () => {
      document.querySelectorAll(".tab").forEach((t) => t.classList.toggle("active", t === tab));
      const serial = tab.dataset.tab === "serial";
      $("serial-log").hidden = !serial;
      $("activity-list").hidden = serial;
    });
  });

  // guest shell
  $("guest-form").addEventListener("submit", async (e) => {
    e.preventDefault();
    if (!hasGuestShell()) return;
    const inp = $("guest-input");
    const cmd = inp.value.trim();
    if (!cmd) return;
    if (!S || !S.vm.running || !S.vm.ready) { toast("El invitado no está listo", true); return; }
    cmdHistory.push(cmd); historyPos = cmdHistory.length;
    inp.value = "";
    const out = $("guest-out");
    out.classList.add("show");
    out.textContent = "$ " + cmd + "\n…";
    try {
      const j = await postJson("/api/sh", { cmd });
      out.textContent = "$ " + cmd + "\n" + (j.out || "") + (j.code ? "\n[exit " + j.code + "]" : "");
      out.scrollTop = out.scrollHeight;
      refreshState();
    } catch (err) {
      out.textContent = "$ " + cmd + "\n" + err.message;
    }
  });
  $("guest-input").addEventListener("keydown", (e) => {
    if (e.key === "ArrowUp" && cmdHistory.length) {
      e.preventDefault();
      historyPos = Math.max(0, historyPos - 1);
      e.target.value = cmdHistory[historyPos] || "";
    } else if (e.key === "ArrowDown" && cmdHistory.length) {
      e.preventDefault();
      historyPos = Math.min(cmdHistory.length, historyPos + 1);
      e.target.value = cmdHistory[historyPos] || "";
    }
  });

  // keyboard shortcuts when not typing
  window.addEventListener("keydown", (e) => {
    const tag = (e.target && e.target.tagName) || "";
    if (tag === "INPUT" || tag === "SELECT" || tag === "TEXTAREA") return;
    const map = {
      " ": "PLAYPAUSE", ArrowUp: "VOLUMEUP", ArrowDown: "VOLUMEDOWN",
      ArrowLeft: "PREVIOUSSONG", ArrowRight: "NEXTSONG", p: "POWER", P: "POWER",
    };
    const key = map[e.key];
    if (key && S && S.vm.ready) {
      e.preventDefault();
      const btn = document.querySelector('.side-btn[data-key="' + key + '"]');
      if (btn) {
        btn.classList.add("pressed");
        setTimeout(() => btn.classList.remove("pressed"), 140);
      }
      queueInput({ type: "key", key, mode: "click" });
    }
  });
}

document.addEventListener("visibilitychange", () => {
  if (!document.hidden) { refreshState(); refreshSerial(); refreshStats(); }
});

initTouch();
initButtons();
initFiles();
initControls();
refreshState().then(() => {
  if (S && S.vm.running && S.vm.ready) pokeFrame();
  refreshSerial();
  refreshStats();
});
pollLoop();
frameTick();
