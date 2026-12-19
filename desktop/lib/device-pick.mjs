// Which HiBy the app shows, from byos-cli's "devices" lines (shared with the tests).
//
// The remembered HiBy (the one this computer paired with, "ByOS link") stays the selected one
// when it is out of reach: its pages show what was last read from it and say that it is not
// connected, instead of falling back to "Connect your HiBy". When it comes back (USB, or Wi-Fi
// at the same or a new address) the app notices the change and reads its status again.

// One entry per HiBy: byos-cli lists a HiBy once, but an older byos-cli (or a HiBy seen over
// USB and announced over Wi-Fi at the same moment) may list it twice. The entry in reach wins,
// then USB, then the one with more facts.
export function mergeDevices(found) {
  const out = [];
  const byId = new Map();
  const rank = (d) => (d.reachable !== false ? 4 : 0) + (d.transport === 'usb' ? 2 : 0) + (d.byos_version ? 1 : 0);
  for (const d of found ?? []) {
    if (!d || typeof d !== 'object') continue;
    if (!d.id) { out.push(d); continue; }
    const prev = byId.get(d.id);
    if (!prev) { byId.set(d.id, d); out.push(d); continue; }
    if (rank(d) > rank(prev)) {
      // keep what only the other one knew (the remembered name, when it was last seen)
      const merged = { ...prev, ...d, paired: !!(prev.paired || d.paired), last_seen: d.last_seen ?? prev.last_seen };
      out[out.indexOf(prev)] = merged;
      byId.set(d.id, merged);
    } else if (d.paired && !prev.paired) prev.paired = true;
  }
  return out;
}

const usable = (d) => d && d.id && d.reachable !== false;

// The HiBy to select after a refresh. [selectedId] stays selected while it is listed (in reach
// or remembered); a selection that was only made because nothing else was there ([auto]) gives
// way to a HiBy that is in reach. With nothing selected: the first HiBy in reach, else the
// remembered one seen most recently.
export function pickSelected(devices, selectedId, { auto = false } = {}) {
  const list = devices ?? [];
  const cur = selectedId ? list.find((d) => d.id === selectedId) : null;
  const online = list.find(usable);
  if (cur) {
    if (auto && cur.reachable === false && online && online.id !== cur.id) return { id: online.id, auto: false };
    return { id: cur.id, auto: auto && cur.reachable === false };
  }
  if (online) return { id: online.id, auto: false };
  const remembered = list.filter((d) => d.id && d.paired).sort((a, b) => (b.last_seen ?? 0) - (a.last_seen ?? 0))[0];
  return remembered ? { id: remembered.id, auto: true } : { id: null, auto: false };
}

// What changed for the selected HiBy between two refreshes: "back" (it came into reach, or
// reached by another way: USB <-> Wi-Fi, or ByOS Sync started), "lost" (out of reach), or null.
export function linkChange(before, after) {
  if (!after) return null;
  const was = !!before && before.reachable !== false && !before.state;
  const is = after.reachable !== false && !after.state;
  if (is && (!was || before.transport !== after.transport || before.address !== after.address)) return 'back';
  if (!is && was) return 'lost';
  return null;
}
