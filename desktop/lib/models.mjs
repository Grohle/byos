// Which player is there, as plain data (no DOM): shared by the runner, its tests and the page
// (served as /models.js). The table of players comes from byos-cli build-info ("models", copied
// from tools/models.json into the ByOS files); the rules are core ModelDetect's
// (android/hibyos-install/core/.../Models.kt): never guess, the user's choice wins but a
// detection that disagrees is shown, and disagreeing detections are never decided.

export const HIBY_VID = 0x32bb;

// The players of build-info, or [] before it answered.
export function modelsOf(info) {
  return Array.isArray(info?.models) ? info.models.filter((m) => m && typeof m.id === 'string') : [];
}

export function modelById(models, id) {
  return models.find((m) => m.id === id) ?? null;
}

// The USB devices Windows sees (PowerShell Get-PnpDevice, see usbQuery in server.mjs), as
// { vid, pid, product, kind } with kind 'audio' (USB DAC mode), 'storage' or 'other'.
export function parsePnp(text) {
  let list;
  try { list = JSON.parse(text || '[]'); } catch { return []; }
  if (!Array.isArray(list)) list = [list];
  const out = [];
  for (const d of list) {
    const m = /^USB\\VID_([0-9A-F]{4})&PID_([0-9A-F]{4})/i.exec(String(d?.id ?? ''));
    if (!m) continue;
    const service = String(d.service ?? '');
    const cls = String(d.cls ?? '');
    const kind = /usbaudio/i.test(service) || /^(media|audioendpoint)$/i.test(cls) ? 'audio'
      : /usbstor/i.test(service) || /^diskdrive$/i.test(cls) ? 'storage' : 'other';
    out.push({ vid: parseInt(m[1], 16), pid: parseInt(m[2], 16), product: typeof d.desc === 'string' ? d.desc.trim() : '', kind });
  }
  return out;
}

// One signal per HiBy USB device. In audio (DAC) mode the product string is the model name of
// the player's config.json; in storage mode both models say "R1": that names no model.
export function usbSignals(devices, models) {
  const out = [];
  const audio = devices.some((d) => d.vid === HIBY_VID && d.kind === 'audio');
  for (const d of devices) {
    if (d.vid !== HIBY_VID || !d.product) continue;
    if (audio && d.kind !== 'audio') continue;            // the DAC's own name wins over its parent node
    // the names come from the table (tools/models.json "identify", passed on by build-info)
    const m = audio ? models.find((x) => x.identify?.usb_audio_product === d.product) : null;
    out.push({ source: 'usb', model: m?.id ?? null, detail: `${audio ? 'USB audio' : 'USB storage'} product=${d.product}` });
  }
  return out;
}

// The signals of byos-cli model-detect (the player's own files read over adb).
export function adbSignals(result) {
  return Array.isArray(result?.signals) ? result.signals.map((s) => ({ source: 'adb', model: s.model ?? null, detail: s.detail ?? '' })) : [];
}

// The choice: { model, manual, detected, sources, conflict, ask }.
export function decideModel(signals, manual) {
  const named = signals.filter((s) => s.model);
  const models = [...new Set(named.map((s) => s.model))];
  const detected = models.length === 1 ? models[0] : null;
  const sources = [...new Set(named.map((s) => s.source))];
  if (manual) {
    const conflict = models.length > 0 && !(models.length === 1 && models[0] === manual);
    return { model: manual, manual: true, detected, sources, conflict, ask: conflict };
  }
  const conflict = models.length > 1;
  return { model: detected, manual: false, detected, sources, conflict, ask: conflict || !detected };
}

// The arguments the page may send for a build: the player, and the ByOS kernel only with the
// explicit acknowledgement of its warning.
export function buildParams(choice, kernel) {
  const p = {};
  if (choice?.model) p.model = choice.model;
  if (kernel?.on) {
    if (!kernel.acknowledged) throw new Error('the ByOS kernel needs the acknowledgement of its warning');
    p.kernel = 'byos';
    p.acceptKernelRisk = true;
  }
  return p;
}
