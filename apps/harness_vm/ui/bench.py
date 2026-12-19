#!/usr/bin/env python3
"""ByOS Bench - local web UI and controller for the HiBy R3 II (2025) / R1 emulator harness.

It drives the existing QEMU harness (`apps/harness_vm` / ~/hiby/vm):
  * chooses the emulated model (HiBy R3 II 2025, HiBy R1, or the Malta L1 lab),
  * loads a firmware (.upt), kernel and/or mtd0 SPL dump from the browser (stored in
    $VM/uploads; local user dumps outside the repo are also detected),
  * starts/stops the VM with the matching machine/model properties, memory profile and zram,
  * streams the guest framebuffer / X1600 DPU screen to a virtual device,
  * sends touch gestures and side buttons for Malta L1 via hibyinput, and for
    X1600 models injects touch, every physical key/wheel and battery state over
    QEMU's HMP monitor (`/machine touch`, `key-*`, `adc-ch0-mv`, `wheel-steps`,
    `battery-*`; see X1600_KEYS),
  * shows the serial log and live MemAvailable/Swap stats.

Nothing here touches a physical device: it only launches QEMU and talks to
hibyinput or the QEMU monitor.

Run (in WSL/Linux, where QEMU and the harness live):
    python3 apps/harness_vm/ui/bench.py --host 0.0.0.0 --port 8790
    # open http://localhost:8790

Options:
    --vm DIR       harness directory (default: $HIBY_VM or ~/hiby/vm)
    --vm-port N    host TCP port forwarded to guest hibyinput (default: 5555)
    --autostart    start the VM at server startup (with the saved/default config)
"""
import argparse
import collections
import hashlib
import json
import mimetypes
import os
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
STATIC = os.path.join(HERE, "static")
SCREEN_W, SCREEN_H = 320, 480
PROFILES = ["own", "real", "coexist", "solo", "none"]
CPUS = ["24Kf", "24KEc"]
MACHINES = ["malta", "x1600"]
MODEL_ORDER = ["r3ii_2025", "r1", "malta_l1"]
MODELS = {
    "r3ii_2025": {
        "id": "r3ii_2025",
        "name": "HiBy R3 II (2025)",
        "short": "R3 II (2025)",
        "label": "HiBy R3 II (2025) · X1600 · 320×480",
        "soc": "X1600",
        "machine": "x1600",
        "ram_mb": 64,
        "screen": [320, 480],
        "storage": "SPI NAND 1 Gbit (W25N01GV)",
        "dac": "ES9219",
        "firmware_hint": "r3ii_2025.upt",
        "uboot_hint": "mtd0_uboot.bin",
        "snapshot_prefix": "r3ii",
        # Physical controls (stock module_driver parameters): POWER PC31,
        # PREV PC28, PLAY/NEXT on the SADC ch0 ladder, volume = wheel PC25/PB21.
        "keys": ["POWER", "PREV", "PLAY", "NEXT", "VOLUP", "VOLDOWN"],
        "volume": "wheel",
        "firmware_paths": ["~/hiby/orig/r3ii_2025.upt"],
        "uboot_paths": ["~/hiby/bootloader/mtd0_uboot.bin",
                        "{vm}/x1600/mtd0_uboot.bin"],
        "note": "Arranca el firmware real: U-Boot SPL + kernel 4.4.94 + rootfs "
                "squashfs desde la NAND emulada (SPI NAND 1 Gbit W25N01GV, DPU "
                "320×480, DAC ES9219).",
    },
    "r1": {
        "id": "r1",
        "name": "HiBy R1",
        "short": "R1",
        "label": "HiBy R1 · X1600E · 480×800",
        "soc": "X1600E",
        "machine": "x1600",
        "ram_mb": 64,
        "screen": [480, 800],
        "storage": "SPI NAND 1 Gbit (W25N01GV)",
        "dac": "CS43131",
        "firmware_hint": "r1.upt",
        "uboot_hint": "mtd0_uboot_r1.bin",
        "snapshot_prefix": "r1",
        # POWER PC31, NEXT PC28, PLAY/VOLDOWN/VOLUP on the SADC ch0 ladder.
        "keys": ["POWER", "PLAY", "NEXT", "VOLUP", "VOLDOWN"],
        "volume": "keys",
        "firmware_paths": ["~/hiby/orig/r1.upt",
                           "~/hiby/orig/r1(v1.6).upt",
                           "~/hiby/orig/r1(v2.0).upt"],
        "uboot_paths": ["~/hiby/bootloader/mtd0_r1.bin",
                        "~/hiby/bootloader/mtd0_uboot_r1.bin",
                        "~/hiby/bootloader/r1_mtd0.bin",
                        "{vm}/x1600/mtd0_r1.bin"],
        "note": "Arranca el firmware real del R1: U-Boot SPL (falcon) + kernel "
                "4.4.94 + rootfs squashfs desde la NAND emulada (X1600E, SPI "
                "NAND 1 Gbit W25N01GV, DPU 480×800, DAC CS43131).",
    },
    "malta_l1": {
        "id": "malta_l1",
        "name": "Laboratorio L1 · Malta",
        "short": "L1 Malta",
        "label": "Laboratorio L1 · Malta (kernel propio)",
        "soc": "Malta (MIPS)",
        "machine": "malta",
        "ram_mb": 64,
        "screen": [320, 480],
        "storage": "rootfs ext4 del banco",
        "dac": "ALSA dummy",
        "firmware_hint": "",
        "uboot_hint": "mtd0_uboot.bin",
        "snapshot_prefix": "malta",
        "keys": ["POWER", "PREV", "PLAY", "NEXT", "VOLUP", "VOLDOWN"],
        "volume": "keys",
        "firmware_paths": [],
        "uboot_paths": [],
        "note": "",
    },
}
MACHINE_TO_MODEL = {"malta": "malta_l1", "x1600": "r3ii_2025"}
KEY_NAMES = {
    "POWER", "VOLUMEUP", "VOLUMEDOWN", "PLAYPAUSE", "NEXTSONG", "PREVIOUSSONG",
    "VOLUP", "VOLDOWN", "PLAY", "NEXT", "PREV",
}
# Accepted key names -> canonical name (both the short set and the Linux
# KEY_* style names the web front-end sends).
KEY_ALIASES = {
    "POWER": "POWER", "POWERKEY": "POWER",
    "PREV": "PREV", "PREVIOUSSONG": "PREV",
    "NEXT": "NEXT", "NEXTSONG": "NEXT",
    "PLAY": "PLAY", "PLAYPAUSE": "PLAY",
    "VOLUP": "VOLUP", "VOLUMEUP": "VOLUP",
    "VOLDOWN": "VOLDOWN", "VOLUMEDOWN": "VOLDOWN",
}
# X1600 physical controls as the QEMU machine models them (patch 0003):
#   ("gpio", prop)      /machine <prop> = 1 pressed / 0 released
#   ("adc", mV)         /machine adc-ch0-mv = mV while pressed, 3300 released
#   ("wheel", detents)  /machine wheel-steps += detents (R3 II volume wheel:
#                       -1 = KEY_RIGHT 106 = volume up, +1 = KEY_LEFT 105)
X1600_KEYS = {
    "r3ii_2025": {
        "POWER": ("gpio", "key-power"),        # PC31, KEY_POWER 116
        "PREV": ("gpio", "key-prev"),          # PC28, KEY_PREVIOUSSONG 165
        "PLAY": ("adc", 0),                    # keyboard_adc key1 164
        "NEXT": ("adc", 2150),                 # keyboard_adc key2 163
        "VOLUP": ("wheel", -1),                # keyboard_ring ccw 106
        "VOLDOWN": ("wheel", 1),               # keyboard_ring cw 105
    },
    "r1": {
        "POWER": ("gpio", "key-power"),        # PC31, KEY_POWER 116
        "NEXT": ("gpio", "key-next"),          # PC28, KEY_NEXTSONG 163
        "PLAY": ("adc", 0),                    # keyboard_adc_multifunc 164
        "VOLDOWN": ("adc", 1000),              # 114
        "VOLUP": ("adc", 1650),                # 115
    },
}
ADC_IDLE_MV = 3300
WHEEL_DETENT_S = 0.15       # QEMU turns one detent in ~124 ms
MAX_UPLOAD = 512 * 1024 * 1024

DEFAULTS = {
    "profile": "own",
    "zram_on": True,
    "zram_size": 32,
    "cpu": "24Kf",
    "kernel": None,
    "firmware": None,
    "machine": "x1600",
    "model": "r3ii_2025",
    "uboot": None,
    "battery_percent": 76,
    "battery_charging": False,
}

# RGB565 (little endian) -> RGB888 lookup table, built once.
_LUT = None


def rgb565_lut():
    global _LUT
    if _LUT is None:
        tab = []
        for px in range(65536):
            r = (px >> 11) & 31
            g = (px >> 5) & 63
            b = px & 31
            tab.append(bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))))
        _LUT = tab
    return _LUT


def png_rgb565(w, h, data):
    """Convert raw little-endian RGB565 rows to a PNG (stdlib only)."""
    lut = rgb565_lut()
    rows = bytearray()
    stride = w * 2
    for y in range(h):
        rows.append(0)
        line = data[y * stride:(y + 1) * stride]
        rows.extend(b"".join(lut[px] for (px,) in struct.iter_unpack("<H", line)))

    def chunk(tag, payload):
        c = struct.pack(">I", len(payload)) + tag + payload
        return c + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(rows), 6)) +
            chunk(b"IEND", b""))


def safe_name(raw):
    name = os.path.basename(str(raw or "").replace("\\", "/")).strip()
    name = re.sub(r"[^A-Za-z0-9._()+\- ]+", "_", name)
    name = name.strip(" .")
    return name[:120]


class Bench:
    def __init__(self, vm_dir, vm_port):
        self.vm = os.path.abspath(os.path.expanduser(vm_dir))
        self.vm_port = int(vm_port)
        self.uploads = os.path.join(self.vm, "uploads")
        self.kernels_dir = os.path.join(self.uploads, "kernels")
        self.firmware_dir = os.path.join(self.uploads, "firmware")
        self.uboot_dir = os.path.join(self.uploads, "uboot")
        self.bench_dir = os.path.join(self.vm, "logs", "bench")
        for d in (self.uploads, self.kernels_dir, self.firmware_dir, self.uboot_dir, self.bench_dir):
            os.makedirs(d, exist_ok=True)
        self.mon_sock = os.path.join(self.bench_dir, "x1600-mon.sock")
        self.nand_path = os.path.join(self.bench_dir, "x1600-nand.bin")
        self.x1600_runner = os.path.join(self.vm, "x1600", "qemu-system-mipsel")
        # x1600/nand_image.py lives in the harness tree, not copied into the VM dir
        here_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        self.nand_script = os.path.join(here_root, "x1600", "nand_image.py")
        self.active_machine = None
        self.active_model = None
        self.state_path = os.path.join(self.bench_dir, "state.json")
        self.meta_path = os.path.join(self.uploads, "meta.json")
        self.lock = threading.RLock()       # VM lifecycle / state
        self.io_lock = threading.Lock()     # one connection to hibyinput at a time
        self.proc = None
        self.proc_out = None
        self.active_kernel = None
        self.active_port = self.vm_port
        self.started_at = None
        self.last_exit = None
        self.activity = collections.deque(maxlen=120)
        self.serial_path = os.path.join(self.vm, "logs", "serial.log")
        self.last_frame_raw = None
        self.last_frame_png = None
        self.stats_cache = {"t": 0.0, "data": None}
        self.saved = self._load_json(self.state_path, {})
        self.meta = self._load_json(self.meta_path, {})
        self.state = dict(DEFAULTS)
        for k in DEFAULTS:
            if k in self.saved:
                self.state[k] = self.saved[k]
        # Migrate state written before the model dropdown existed.
        if self.state.get("model") not in MODELS:
            self.state["model"] = MACHINE_TO_MODEL.get(self.saved.get("machine"),
                                                       DEFAULTS["model"])
        self.state["machine"] = MODELS[self.state["model"]]["machine"]
        # Validate persisted choices against what actually exists.
        kernels = self.kernels()
        ids = [k["id"] for k in kernels]
        if self.state["kernel"] not in ids:
            self.state["kernel"] = self._default_kernel(kernels)
        fws = self.firmwares()
        fw_ids = [f["id"] for f in fws]
        if self.state["firmware"] not in fw_ids:
            self.state["firmware"] = self._default_firmware(fws, self.state["model"])
        else:
            fw = next(f for f in fws if f["id"] == self.state["firmware"])
            if fw.get("kind") == "builtin" and fw.get("model") != self.state["model"]:
                self.state["firmware"] = self._default_firmware(fws, self.state["model"])
        ubs = self.uboots()
        ub_ids = [u["id"] for u in ubs]
        if self.state["uboot"] not in ub_ids:
            self.state["uboot"] = self._default_uboot(ubs, self.state["model"])
        else:
            ub = next(u for u in ubs if u["id"] == self.state["uboot"])
            if ub.get("kind") == "builtin" and ub.get("model") != self.state["model"]:
                self.state["uboot"] = self._default_uboot(ubs, self.state["model"])
        if self.state["profile"] not in PROFILES:
            self.state["profile"] = DEFAULTS["profile"]
        if self.state["cpu"] not in CPUS:
            self.state["cpu"] = DEFAULTS["cpu"]
        try:
            self.state["zram_size"] = max(4, min(256, int(self.state["zram_size"])))
        except Exception:
            self.state["zram_size"] = DEFAULTS["zram_size"]
        self.state["zram_on"] = bool(self.state["zram_on"])
        try:
            self.state["battery_percent"] = max(0, min(100, int(self.state["battery_percent"])))
        except Exception:
            self.state["battery_percent"] = DEFAULTS["battery_percent"]
        self.state["battery_charging"] = bool(self.state["battery_charging"])
        self.serial_sock = os.path.join(self.bench_dir, "x1600-serial.sock")
        self._x1600_reset_inputs()
        self._save_state()

    def _x1600_reset_inputs(self):
        self._x1600_touch_state = [0, 0, 0]     # x, y, down (as last sent)
        self._x1600_display = {"t": 0.0, "on": None}

    # ---- persisted state ---------------------------------------------------------------
    @staticmethod
    def _load_json(path, default):
        try:
            with open(path, "r", encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            return default

    def _save_json(self, path, data):
        tmp = path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=2, sort_keys=True)
        os.replace(tmp, path)

    def _save_state(self):
        self._save_json(self.state_path, self.state)
        self._save_json(self.meta_path, self.meta)

    # ---- kernels / firmware ------------------------------------------------------------
    def kernels(self):
        out = []
        out_dir = os.path.join(self.vm, "out")
        seen = set()
        try:
            names = sorted(os.listdir(out_dir))
        except OSError:
            names = []
        for n in names:
            p = os.path.join(out_dir, n)
            if not os.path.isfile(p) or "vmlinux" not in n or n.endswith(".config"):
                continue
            if n.endswith(".stripped") or n.startswith("."):
                continue
            seen.add(n)
            out.append({
                "id": "b:" + n,
                "name": n,
                "path": p,
                "size": os.path.getsize(p),
                "kind": "builtin",
                "label": self._kernel_label(n),
            })
        try:
            unames = sorted(os.listdir(self.kernels_dir))
        except OSError:
            unames = []
        for n in unames:
            p = os.path.join(self.kernels_dir, n)
            if not os.path.isfile(p) or n.startswith("."):
                continue
            out.append({
                "id": "u:" + n,
                "name": n,
                "path": p,
                "size": os.path.getsize(p),
                "kind": "uploaded",
                "label": self._kernel_label(n),
            })
        return out

    @staticmethod
    def _kernel_label(name):
        if "letux" in name or "7.4" in name or name == "vmlinux-hiby-7.4":
            return "Letux 7.4 (malta) · " + name
        if name == "vmlinux-hiby":
            return "Linux 6.1.192 (malta) · " + name
        return name

    @staticmethod
    def _default_kernel(kernels):
        for wanted in ("b:vmlinux-hiby-7.4", "b:vmlinux-hiby"):
            if any(k["id"] == wanted for k in kernels):
                return wanted
        return kernels[0]["id"] if kernels else None

    def kernel_by_id(self, kid):
        for k in self.kernels():
            if k["id"] == kid:
                return k
        return None

    @staticmethod
    def model_public(model_id):
        m = MODELS.get(model_id)
        if not m:
            return None
        return {k: m[k] for k in (
            "id", "name", "short", "label", "soc", "machine", "ram_mb",
            "screen", "storage", "dac", "firmware_hint", "uboot_hint",
            "snapshot_prefix", "note", "keys", "volume")}

    def _expand_path(self, raw):
        return os.path.expanduser(raw.replace("{vm}", self.vm))

    def _local_builtins(self, kind):
        """First existing local path per model (user dumps outside the repo)."""
        out, seen = [], set()
        key = "firmware_paths" if kind == "firmware" else "uboot_paths"
        for mid in MODEL_ORDER:
            for raw in MODELS[mid][key]:
                p = self._expand_path(raw)
                if os.path.isfile(p):
                    base = os.path.basename(p)
                    if base not in seen:
                        seen.add(base)
                        out.append((mid, base, p))
                    break
        return out

    @staticmethod
    def _default_firmware(firmwares, model):
        for f in firmwares:
            if f.get("kind") == "builtin" and f.get("model") == model:
                return f["id"]
        # an upload that carries the model's own file name (it hides the
        # local copy of the same name)
        hint = MODELS.get(model, {}).get("firmware_hint")
        for f in firmwares:
            if hint and f.get("kind") == "uploaded" and f.get("name") == hint:
                return f["id"]
        return None

    @staticmethod
    def _firmware_of_other_model(fw, model):
        """True for an uploaded .upt named after another model's firmware
        (e.g. r3ii_2025.upt still selected after switching to the R1)."""
        if not fw or fw.get("kind") != "uploaded":
            return False
        return any(m != model and MODELS[m].get("firmware_hint") == fw.get("name")
                   for m in MODELS)

    @staticmethod
    def _default_uboot(uboots, model):
        for u in uboots:
            if u.get("kind") == "builtin" and u.get("model") == model:
                return u["id"]
        if model == "r1":
            # R1 and R3 II share the X1600 SPL/partition layout; if the user
            # only has the R1 .upt, the R3 II mtd0 dump boots it fine.
            for u in uboots:
                if u.get("kind") == "builtin" and u.get("model") == "r3ii_2025":
                    return u["id"]
        return None

    def _apply_model(self, model):
        if model not in MODELS:
            raise ValueError("Modelo no válido")
        self.state["model"] = model
        self.state["machine"] = MODELS[model]["machine"]
        fws = self.firmwares()
        fw = self.firmware_by_id(self.state["firmware"]) if self.state["firmware"] else None
        if fw and fw.get("kind") == "builtin" and fw.get("model") != model:
            fw = None
        if self._firmware_of_other_model(fw, model):
            fw = None
        if fw is None:
            self.state["firmware"] = self._default_firmware(fws, model)
        ubs = self.uboots()
        ub = self.uboot_by_id(self.state["uboot"]) if self.state["uboot"] else None
        if ub and ub.get("kind") == "builtin" and ub.get("model") != model:
            ub = None
        if ub is None:
            self.state["uboot"] = self._default_uboot(ubs, model)

    def firmwares(self):
        out, seen = [], set()
        try:
            names = sorted(os.listdir(self.firmware_dir))
        except OSError:
            names = []
        for n in names:
            p = os.path.join(self.firmware_dir, n)
            if not os.path.isfile(p) or n.startswith("."):
                continue
            seen.add(n)
            meta = self.meta.get("firmware", {}).get(n, {})
            out.append({
                "id": "u:" + n,
                "name": n,
                "path": p,
                "size": meta.get("size", os.path.getsize(p)),
                "sha256": meta.get("sha256", ""),
                "uploaded": meta.get("uploaded", os.path.getmtime(p)),
                "kind": "uploaded",
                "model": None,
                "local": False,
                "label": n,
            })
        for mid, base, p in self._local_builtins("firmware"):
            if base in seen:
                continue
            out.append({
                "id": "b:" + base,
                "name": base,
                "path": p,
                "size": os.path.getsize(p),
                "sha256": "",
                "uploaded": 0,
                "kind": "builtin",
                "model": mid,
                "local": True,
                "label": base + " (local)",
            })
        return out

    def firmware_by_id(self, fid):
        for f in self.firmwares():
            if f["id"] == fid:
                return f
        return None

    def uboots(self):
        out, seen = [], set()
        try:
            names = sorted(os.listdir(self.uboot_dir))
        except OSError:
            names = []
        for n in names:
            p = os.path.join(self.uboot_dir, n)
            if not os.path.isfile(p) or n.startswith("."):
                continue
            seen.add(n)
            out.append({"id": "u:" + n, "name": n, "path": p,
                        "size": os.path.getsize(p), "kind": "uploaded",
                        "model": None, "label": n + " (subido)"})
        for mid, base, p in self._local_builtins("uboot"):
            if base in seen:
                continue
            out.append({"id": "b:" + base, "name": base, "path": p,
                        "size": os.path.getsize(p), "kind": "builtin",
                        "model": mid,
                        "label": "%s (%s)" % (base, MODELS[mid]["short"])})
        return out

    def uboot_by_id(self, uid):
        for u in self.uboots():
            if u["id"] == uid:
                return u
        return None

    # ---- VM lifecycle ------------------------------------------------------------------
    def running(self):
        with self.lock:
            if self.proc is not None and self.proc.poll() is not None:
                self.last_exit = self.proc.returncode
                self.proc = None
                if self.proc_out:
                    try:
                        self.proc_out.close()
                    except Exception:
                        pass
                    self.proc_out = None
            return self.proc is not None and self.proc.poll() is None

    def serial_text(self, tail=20000):
        try:
            with open(self.serial_path, "rb") as f:
                f.seek(0, os.SEEK_END)
                size = f.tell()
                f.seek(max(0, size - tail))
                return f.read().decode("utf-8", "replace")
        except OSError:
            return ""

    def ready(self):
        if not self.running():
            return False
        text = self.serial_text(200000)
        if self.active_machine == "x1600":
            return "U-Boot SPL" in text or "Linux version" in text
        return "HIBY-VM READY" in text

    def activity_add(self, text):
        self.activity.appendleft({"t": time.strftime("%H:%M:%S"), "text": text})

    def start(self, overrides=None):
        with self.lock:
            if self.running():
                raise RuntimeError("La VM ya está en marcha")
            overrides = overrides or {}
            if "model" in overrides or "machine" in overrides:
                model = overrides.get("model")
                if model is None:
                    model = MACHINE_TO_MODEL.get(overrides.get("machine"))
                if model not in MODELS:
                    raise RuntimeError("Modelo no válido")
                self._apply_model(model)
            for k in ("profile", "zram_on", "zram_size", "cpu", "kernel", "firmware",
                      "uboot"):
                if k in overrides:
                    self.state[k] = overrides[k]
            self.state["machine"] = MODELS[self.state["model"]]["machine"]
            if self.state["machine"] not in MACHINES:
                raise RuntimeError("Modelo no válido")
            if self.state["machine"] == "x1600":
                model = self.state["model"]
                minfo = MODELS[model]
                fw = self.firmware_by_id(self.state["firmware"]) if self.state["firmware"] else None
                if not fw or not os.path.isfile(fw["path"]):
                    raise RuntimeError("Carga un firmware .upt para arrancar %s" % minfo["name"])
                ub = self.uboot_by_id(self.state["uboot"]) if self.state["uboot"] else None
                if not ub or not os.path.isfile(ub["path"]):
                    raise RuntimeError("Carga el volcado mtd0 (U-Boot SPL) para arrancar %s" %
                                       minfo["name"])
                if not os.path.isfile(self.x1600_runner):
                    raise RuntimeError("Falta %s: ejecuta scripts/build_qemu_x1600.sh" % self.x1600_runner)
                if not os.path.isfile(self.nand_script):
                    raise RuntimeError("Falta %s" % self.nand_script)
                self._save_state()
                os.makedirs(os.path.join(self.vm, "logs"), exist_ok=True)
                try:
                    os.remove(self.serial_path)
                except OSError:
                    pass
                for sock in (self.mon_sock, self.serial_sock):
                    try:
                        os.remove(sock)
                    except OSError:
                        pass
                self.activity.clear()
                self.activity_add("Construyendo NAND X1600 · %s · %s + %s" % (
                    minfo["name"], ub["name"], fw["name"]))
                res = subprocess.run([sys.executable, self.nand_script, "--out", self.nand_path,
                                      "--uboot", ub["path"], "--upt", fw["path"], "--ota", "kernel",
                                      "--model", model, "--theme", "2", "--skip-cywdhd"],
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                if res.returncode != 0:
                    raise RuntimeError("nand_image.py falló: " + (res.stdout or "")[-600:])
                env = dict(os.environ)
                deps = os.path.join(self.vm, "qemu-deps")
                libs = [os.path.join(deps, "usr", "lib", "x86_64-linux-gnu"),
                        os.path.join(deps, "lib", "x86_64-linux-gnu")]
                old_ld = env.get("LD_LIBRARY_PATH", "")
                env["LD_LIBRARY_PATH"] = ":".join([p for p in libs if os.path.isdir(p)] +
                                                  ([old_ld] if old_ld else []))
                self.active_machine = "x1600"
                self.active_model = model
                self.active_kernel = {"name": "%s · %s" % (minfo["name"], fw["name"]),
                                      "path": fw["path"], "id": fw["id"]}
                self.active_port = self.vm_port
                self.last_frame_raw = None
                self.last_frame_png = None
                self._x1600_reset_inputs()
                self.stats_cache = {"t": 0.0, "data": None}
                # The UART2 console goes to the serial log; the same chardev is
                # also a local unix socket (the stock inittab runs a shell on the
                # console), used by x1600_input_smoke.py to read kernel input
                # events with the stock /usr/bin/getevent.
                cmd = [self.x1600_runner, "-M", "x1600", "-m", "64M", "-nographic",
                       "-monitor", "unix:%s,server,nowait" % self.mon_sock,
                       "-machine", "flash-file=%s,hiby-model=%s" % (self.nand_path, model),
                       "-chardev", "socket,id=ser0,path=%s,server=on,wait=off,logfile=%s" % (
                           self.serial_sock, self.serial_path),
                       "-serial", "chardev:ser0"]
                out_path = os.path.join(self.bench_dir, "vm.out")
                self.proc_out = open(out_path, "wb")
                self.activity_add("Arrancando %s · firmware %s · SPL %s" % (
                    minfo["name"], fw["name"], ub["name"]))
                self.proc = subprocess.Popen(cmd, cwd=self.vm, stdout=self.proc_out,
                                             stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                             env=env, start_new_session=True)
                for _ in range(40):
                    if os.path.exists(self.mon_sock):
                        break
                    time.sleep(0.05)
                try:
                    self._x1600_apply_battery()
                except Exception:
                    pass
                self.started_at = time.time()
                self.last_exit = None
                return self.proc.pid
            if self.state["profile"] not in PROFILES:
                raise RuntimeError("Perfil de memoria no válido")
            if self.state["cpu"] not in CPUS:
                raise RuntimeError("CPU no válida")
            try:
                self.state["zram_size"] = max(4, min(256, int(self.state["zram_size"])))
            except Exception:
                raise RuntimeError("Tamaño de zram no válido")
            self.state["zram_on"] = bool(self.state["zram_on"])
            k = self.kernel_by_id(self.state["kernel"])
            if not k:
                raise RuntimeError("Elige un kernel válido")
            if not os.path.isfile(k["path"]):
                raise RuntimeError("No existe el kernel: " + k["path"])
            if self.state["firmware"] and not self.firmware_by_id(self.state["firmware"]):
                self.state["firmware"] = None
            self._save_state()
            run_sh = os.path.join(self.vm, "run_vm.sh")
            if not os.path.isfile(run_sh):
                raise RuntimeError("No existe run_vm.sh en " + self.vm)
            os.makedirs(os.path.join(self.vm, "logs"), exist_ok=True)
            os.makedirs(os.path.join(self.vm, "share"), exist_ok=True)
            try:
                os.remove(self.serial_path)
            except OSError:
                pass
            self.active_machine = "malta"
            self.active_model = self.state["model"]
            self.active_kernel = k
            self.active_port = self.vm_port
            self.last_frame_raw = None
            self.last_frame_png = None
            self.stats_cache = {"t": 0.0, "data": None}
            cmd = ["bash", run_sh, "--cpu", self.state["cpu"], "--profile", self.state["profile"],
                   "--port", str(self.vm_port), "--kernel", k["path"]]
            if self.state["zram_on"]:
                size = int(self.state["zram_size"])
                limit = min(16, max(1, size))
                cmd += ["--zram", "%d,%d" % (size, limit)]
            out_path = os.path.join(self.bench_dir, "vm.out")
            self.proc_out = open(out_path, "wb")
            self.activity.clear()
            self.activity_add("Arrancando VM · kernel %s · perfil %s · zram %s" % (
                k["name"], self.state["profile"],
                ("%d MB" % self.state["zram_size"]) if self.state["zram_on"] else "no"))
            self.proc = subprocess.Popen(cmd, cwd=self.vm, stdout=self.proc_out,
                                         stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                         start_new_session=True)
            self.started_at = time.time()
            self.last_exit = None
            return self.proc.pid

    def stop(self):
        with self.lock:
            p = self.proc
            if p is None:
                return False
            try:
                os.killpg(p.pid, signal.SIGTERM)
            except Exception:
                try:
                    p.terminate()
                except Exception:
                    pass
            try:
                p.wait(timeout=3)
            except Exception:
                try:
                    os.killpg(p.pid, signal.SIGKILL)
                except Exception:
                    pass
                try:
                    p.wait(timeout=2)
                except Exception:
                    pass
            self.last_exit = p.returncode
            self.proc = None
            if self.proc_out:
                try:
                    self.proc_out.close()
                except Exception:
                    pass
                self.proc_out = None
            self.last_frame_raw = None
            self.last_frame_png = None
            self.stats_cache = {"t": 0.0, "data": None}
            for sock in (self.mon_sock, self.serial_sock):
                try:
                    os.remove(sock)
                except OSError:
                    pass
            self._x1600_reset_inputs()
            self.activity_add("VM detenida")
            return True

    # ---- guest protocol (hibyinput over TCP) -------------------------------------------
    def _connect(self):
        if not self.running():
            raise RuntimeError("La VM no está en marcha")
        port = self.active_port
        last = None
        for _ in range(4):
            try:
                s = socket.create_connection(("127.0.0.1", port), timeout=15)
                s.settimeout(15)
                return s, s.makefile("rb")
            except OSError as e:
                last = e
                time.sleep(0.15)
        raise RuntimeError("No se puede conectar con hibyinput en el puerto %d: %s" % (port, last))

    @staticmethod
    def _readline(f):
        line = f.readline()
        if not line:
            raise RuntimeError("Conexión cerrada por el invitado")
        return line.decode("utf-8", "replace").rstrip("\n")

    def guest_cmd(self, line, raw_shot=False, timeout=20):
        with self.io_lock:
            s, f = self._connect()
            try:
                s.settimeout(timeout)
                s.sendall((line + "\n").encode("utf-8"))
                if raw_shot:
                    hdr = self._readline(f).split()
                    if not hdr or hdr[0] != "shot":
                        raise RuntimeError("Respuesta inesperada: " + " ".join(hdr))
                    if len(hdr) < 3:
                        raise RuntimeError("Cabecera shot incompleta")
                    w, h, n = int(hdr[1]), int(hdr[2]), int(hdr[3])
                    bpp = int(hdr[4]) if len(hdr) > 4 else 16
                    if bpp != 16:
                        raise RuntimeError("Formato de framebuffer no soportado: %d bpp" % bpp)
                    if n <= 0 or n > 16 * 1024 * 1024:
                        raise RuntimeError("Tamaño de captura no válido: %d" % n)
                    data = b""
                    while len(data) < n:
                        chunk = f.read(n - len(data))
                        if not chunk:
                            raise RuntimeError("Captura de framebuffer incompleta")
                        data += chunk
                    return w, h, data
                first = self._readline(f)
                if line.startswith("sh "):
                    def is_term(x):
                        return len(x) >= 2 and x[0] == "." and x[1:].lstrip("-").isdigit()
                    if is_term(first):
                        return "", int(first[1:])
                    out = [first]
                    while True:
                        l = self._readline(f)
                        if is_term(l):
                            return "\n".join(out), int(l[1:])
                        out.append(l)
                return first, 0
            finally:
                try:
                    s.sendall(b"quit\n")
                except Exception:
                    pass
                try:
                    s.close()
                except Exception:
                    pass

    def frame(self):
        if self.active_machine == "x1600":
            return self._x1600_frame()
        w, h, raw = self.guest_cmd("shot", raw_shot=True, timeout=12)
        if w != SCREEN_W or h != SCREEN_H:
            # Accept the frame anyway; the browser scales it.
            pass
        if raw == self.last_frame_raw and self.last_frame_png is not None:
            return self.last_frame_png
        png = png_rgb565(w, h, raw)
        self.last_frame_raw = raw
        self.last_frame_png = png
        return png

    def _x1600_frame(self):
        """Grab the QEMU DPU console via the HMP monitor's screendump (PPM -> PNG)."""
        # The monitor serves one client at a time: share io_lock with the
        # input/battery HMP commands instead of queueing in the backlog.
        with self.io_lock:
            return self._x1600_frame_locked()

    def _x1600_frame_locked(self):
        ppm = os.path.join(self.bench_dir, "frame.ppm")
        try:
            os.remove(ppm)
        except OSError:
            pass
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(2.0)
            s.connect(self.mon_sock)
        except OSError as e:
            raise RuntimeError("No se puede abrir el monitor X1600: %s" % e)
        try:
            try:
                s.settimeout(0.05)
                s.recv(4096)
            except OSError:
                pass
            s.settimeout(1.0)
            s.sendall(("screendump %s\n" % ppm).encode())
            deadline = time.time() + 1.5
            while time.time() < deadline:
                if os.path.isfile(ppm) and os.path.getsize(ppm) > 20:
                    break
                try:
                    if not s.recv(4096):
                        break
                except socket.timeout:
                    pass
                time.sleep(0.01)
        finally:
            try:
                s.close()
            except Exception:
                pass
        try:
            data = open(ppm, "rb").read()
        except OSError:
            raise RuntimeError("screendump no generó imagen DPU")
        # QEMU writes a plain binary PPM: P6\n<w> <h>\n255\n<pixels>
        parts = data.split(b"\n", 3)
        if len(parts) != 4 or parts[0].strip() != b"P6":
            raise RuntimeError("PPM inesperado del DPU")
        w, h = (int(v) for v in parts[1].split()[:2])
        rgb = parts[3]
        if len(rgb) < w * h * 3:
            raise RuntimeError("PPM del DPU incompleto")
        if rgb == self.last_frame_raw and self.last_frame_png is not None:
            return self.last_frame_png

        def chunk(tag, payload):
            c = struct.pack(">I", len(payload)) + tag + payload
            return c + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        rows = bytearray()
        for y in range(h):
            rows.append(0)
            rows.extend(rgb[y * w * 3:(y + 1) * w * 3])
        png = (b"\x89PNG\r\n\x1a\n" +
               chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
               chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))
        self.last_frame_raw = rgb
        self.last_frame_png = png
        return png

    _ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

    def _x1600_hmp(self, commands, settle=None):
        """Run HMP commands over the X1600 monitor socket (serialized).

        Each command is sent only after the previous one has finished (QEMU
        printed its next "(qemu) " prompt), so ordered qom-sets cannot race.
        Returns the output lines of each command; an "Error: ..." reply
        raises ValueError (e.g. a key the model does not have).  `settle` is
        accepted for compatibility and ignored.
        """
        outs = []
        with self.io_lock:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(2.0)
            s.connect(self.mon_sock)
            try:
                def read_prompt(deadline):
                    buf = b""
                    while time.time() < deadline:
                        try:
                            d = s.recv(65536)
                        except socket.timeout:
                            continue
                        if not d:
                            break
                        buf += d
                        if buf.rstrip().endswith(b"(qemu)"):
                            break
                    return buf.decode("utf-8", "replace")

                s.settimeout(0.2)
                read_prompt(time.time() + 2.0)          # banner + first prompt
                for c in commands:
                    s.sendall((c + "\n").encode("ascii"))
                    raw = read_prompt(time.time() + 3.0)
                    text = self._ANSI.sub("", raw).replace("\r", "")
                    lines = text.split("\n")
                    # line 0 is the echoed command (with line-editing noise)
                    lines = [l for l in lines[1:]
                             if l.strip() and not l.startswith("(qemu)")]
                    for l in lines:
                        if l.startswith("Error:"):
                            raise ValueError("QEMU: " + l[6:].strip())
                    outs.append(lines)
            finally:
                try:
                    s.close()
                except OSError:
                    pass
        return outs

    def x1600_display_on(self, max_age=1.0):
        """Panel state from the DPU model (False while the stock UI has the
        screen off: backlight 0, DPU stopped, touch driver suspended)."""
        if not (self.running() and self.active_machine == "x1600"):
            return None
        now = time.time()
        if now - self._x1600_display["t"] < max_age:
            return self._x1600_display["on"]
        on = None
        try:
            out = self._x1600_hmp(["qom-get /machine/dpu panel-on"])
            val = (out[0][-1] if out and out[0] else "").strip()
            on = {"true": True, "false": False}.get(val)
        except Exception:
            on = None
        self._x1600_display = {"t": now, "on": on}
        return on

    def _x1600_apply_battery(self):
        pct = max(0, min(100, int(self.state.get("battery_percent",
                                                DEFAULTS["battery_percent"]))))
        chg = 1 if self.state.get("battery_charging") else 0
        self._x1600_hmp(["qom-set /machine battery-percent %d" % pct,
                         "qom-set /machine battery-charging %d" % chg])

    def set_battery(self, percent, charging):
        with self.lock:
            try:
                pct = int(percent)
            except Exception:
                raise ValueError("Porcentaje de batería no válido")
            self.state["battery_percent"] = max(0, min(100, pct))
            self.state["battery_charging"] = bool(charging)
            self._save_state()
            if self.running() and self.active_machine == "x1600":
                self._x1600_apply_battery()
        return self.snapshot_state()

    def _x1600_touch(self, x=None, y=None, down=None):
        """Set the touch point atomically (/machine touch "X,Y,DOWN").

        The QEMU touch model (patch 0003) reports every 10 ms while the
        finger is down, like the real GT9xx/CST816S, so no warm-up pulse or
        serial-log heuristic is needed for the stock drivers' debounce."""
        st = self._x1600_touch_state
        if x is not None:
            st[0] = int(x)
        if y is not None:
            st[1] = int(y)
        if down is not None:
            st[2] = 1 if down else 0
        self._x1600_hmp(["qom-set /machine touch %d,%d,%d" % tuple(st)])

    @staticmethod
    def canonical_key(name):
        key = KEY_ALIASES.get(str(name or "").strip().upper())
        if key is None:
            raise ValueError("Tecla no válida: %s (usa %s)" % (
                name, ", ".join(sorted(set(KEY_ALIASES.values())))))
        return key

    def _x1600_key_spec(self, key):
        model = self.active_model
        keys = X1600_KEYS.get(model, {})
        if key not in keys:
            minfo = MODELS.get(model, {})
            have = [k for k in minfo.get("keys", []) if k in keys]
            other = [MODELS[m]["name"] for m in X1600_KEYS
                     if m != model and key in X1600_KEYS[m]]
            raise ValueError("La tecla %s no existe en %s (teclas: %s)%s" % (
                key, minfo.get("name", model), ", ".join(have),
                (" — existe en " + ", ".join(other)) if other else ""))
        return keys[key]

    def _x1600_key_set(self, spec, pressed):
        kind, arg = spec
        if kind == "gpio":
            self._x1600_hmp(["qom-set /machine %s %d" % (arg, 1 if pressed else 0)])
        elif kind == "adc":
            mv = arg if pressed else ADC_IDLE_MV
            self._x1600_hmp(["qom-set /machine adc-ch0-mv %d" % mv])
        elif kind == "wheel" and pressed:
            self._x1600_hmp(["qom-set /machine wheel-steps %d" % arg])
            time.sleep(WHEEL_DETENT_S * abs(arg))

    def x1600_input(self, body):
        if not self.running():
            raise RuntimeError("La VM no está en marcha")
        sc = (MODELS.get(self.active_model) or {}).get("screen", [320, 480])
        W, H = int(sc[0]), int(sc[1])
        typ = body.get("type")
        # The stock UI turns the screen off after ~30 s idle; the touch
        # drivers are then suspended (IRQ freed) until POWER wakes it, and
        # the DPU model shows a dark panel.  Report it with the result.
        warn = ""
        if typ in ("tap", "down", "swipe") and self.x1600_display_on(0.0) is False:
            warn = " [pantalla apagada: el táctil está suspendido, pulsa POWER]"

        def xy(name, lim):
            try:
                v = int(body.get(name, -1))
            except Exception:
                v = -1
            if not (0 <= v < lim):
                raise ValueError("Coordenadas fuera de pantalla")
            return v

        if typ in ("tap", "down", "move"):
            x, y = xy("x", W), xy("y", H)
            if typ == "tap":
                # >= 50 ms: like a finger, several 10 ms reports reach the driver
                ms = max(50, min(5000, int(body.get("ms", 120))))
                self._x1600_touch(x, y, 1)
                time.sleep(ms / 1000.0)
                self._x1600_touch(x, y, 0)
                return "tap (%d, %d)%s" % (x, y, warn)
            if typ == "down":
                self._x1600_touch(x, y, 1)
                return "down (%d, %d)%s" % (x, y, warn)
            self._x1600_touch(x, y)
            return "move (%d, %d)" % (x, y)
        if typ == "up":
            self._x1600_touch(down=0)
            return "up"
        if typ == "swipe":
            x1, y1 = xy("x1", W), xy("y1", H)
            x2, y2 = xy("x2", W), xy("y2", H)
            ms = max(50, min(3000, int(body.get("ms", 250))))
            steps = max(2, min(40, int(body.get("steps", 12))))
            self._x1600_touch(x1, y1, 1)
            time.sleep(0.05)
            for i in range(1, steps + 1):
                x = int(round(x1 + (x2 - x1) * i / steps))
                y = int(round(y1 + (y2 - y1) * i / steps))
                self._x1600_touch(x, y, 1)
                time.sleep(ms / 1000.0 / steps)
            time.sleep(0.04)
            self._x1600_touch(x2, y2, 0)
            return "swipe (%d,%d)->(%d,%d)%s" % (x1, y1, x2, y2, warn)
        if typ == "key":
            key = self.canonical_key(body.get("key"))
            mode = body.get("mode", "click")
            if mode not in ("click", "down", "up"):
                raise ValueError("Modo de tecla no válido")
            spec = self._x1600_key_spec(key)
            if spec[0] == "wheel":
                # a wheel has no held state: click/down turn one detent
                if mode != "up":
                    self._x1600_key_set(spec, True)
                return "key %s %s (rueda %+d)" % (key, mode, spec[1])
            if mode in ("click", "down"):
                self._x1600_key_set(spec, True)
            if mode == "click":
                # ADC keys are polled every 100 ms by the stock driver
                time.sleep(0.3 if spec[0] == "adc" else 0.12)
            if mode in ("click", "up"):
                self._x1600_key_set(spec, False)
            return "key %s %s" % (key, mode)
        if typ == "hold":
            key = self.canonical_key(body.get("key"))
            ms = max(100, min(10000, int(body.get("ms", 1500))))
            spec = self._x1600_key_spec(key)
            if spec[0] == "wheel":
                n = max(1, int(round(ms / 1000.0 / WHEEL_DETENT_S)))
                n = min(n, 64)
                self._x1600_key_set((spec[0], spec[1] * n), True)
                return "hold %s %d ms (rueda %+d)" % (key, ms, spec[1] * n)
            self._x1600_key_set(spec, True)
            try:
                time.sleep(ms / 1000.0)
            finally:
                self._x1600_key_set(spec, False)
            return "hold %s %d ms" % (key, ms)
        raise ValueError("Tipo de entrada no válido")

    def stats(self):
        if self.active_machine == "x1600":
            return {"ok": False, "error": "X1600: sin shell de invitado (consola serie)"}
        now = time.time()
        if self.stats_cache["data"] is not None and now - self.stats_cache["t"] < 0.7:
            return self.stats_cache["data"]
        if not self.ready():
            return None
        cmd = ("echo K=$(uname -r); echo U=$(cut -d' ' -f1 /proc/uptime); "
               "grep -E 'MemTotal|MemFree|MemAvailable|Buffers|Cached|SwapCached|SwapTotal|SwapFree' /proc/meminfo; "
               "echo SWAPS; tail -n +2 /proc/swaps; echo ZRAM; cat /sys/block/zram0/mm_stat 2>/dev/null; true")
        try:
            out, _code = self.guest_cmd("sh " + cmd, timeout=8)
        except Exception as e:
            data = {"ok": False, "error": str(e)}
            self.stats_cache = {"t": now, "data": data}
            return data
        info = {"ok": True, "kernel": "", "uptime": 0.0, "swaps": [], "zram": None}
        section = "mem"
        for line in out.splitlines():
            if line.startswith("K="):
                info["kernel"] = line[2:]
            elif line.startswith("U="):
                try:
                    info["uptime"] = float(line[2:])
                except Exception:
                    pass
            elif line == "SWAPS":
                section = "swaps"
            elif line == "ZRAM":
                section = "zram"
            elif section == "mem" and ":" in line:
                k, v = line.split(":", 1)
                m = re.search(r"(\d+)", v)
                key = {"MemTotal": "mem_total", "MemFree": "mem_free",
                       "MemAvailable": "mem_available", "Buffers": "buffers",
                       "Cached": "cached", "SwapCached": "swap_cached",
                       "SwapTotal": "swap_total", "SwapFree": "swap_free"}.get(k.strip())
                if key and m:
                    info[key] = int(m.group(1))
            elif section == "swaps" and line.strip():
                p = line.split()
                if len(p) >= 5:
                    try:
                        info["swaps"].append({"name": p[0], "type": p[1], "size": int(p[2]),
                                              "used": int(p[3]), "priority": int(p[4])})
                    except ValueError:
                        pass
            elif section == "zram" and line.strip():
                vals = line.split()
                if len(vals) >= 4:
                    try:
                        info["zram"] = {"orig": int(vals[0]), "compr": int(vals[1]),
                                        "mem_used": int(vals[2]), "mem_limit": int(vals[3])}
                    except ValueError:
                        pass
        self.stats_cache = {"t": now, "data": info}
        return info

    # ---- uploads -----------------------------------------------------------------------
    def upload(self, kind, name, rfile, length):
        name = safe_name(name)
        if not name:
            raise ValueError("Nombre de archivo no válido")
        if kind not in ("kernel", "firmware", "uboot"):
            raise ValueError("Tipo de archivo no válido")
        if length < 0 or length > MAX_UPLOAD:
            raise ValueError("Archivo demasiado grande")
        dest_dir = self.kernels_dir if kind == "kernel" else (
            self.firmware_dir if kind == "firmware" else self.uboot_dir)
        dest = os.path.join(dest_dir, name)
        tmp = dest + ".part"
        h = hashlib.sha256()
        left = length
        with open(tmp, "wb") as f:
            while left > 0:
                chunk = rfile.read(min(1 << 20, left))
                if not chunk:
                    break
                f.write(chunk)
                h.update(chunk)
                left -= len(chunk)
        if left != 0:
            os.remove(tmp)
            raise ValueError("Subida incompleta")
        os.replace(tmp, dest)
        digest = h.hexdigest()
        size = os.path.getsize(dest)
        entry = {"size": size, "sha256": digest, "uploaded": time.time()}
        if kind == "kernel":
            with open(dest, "rb") as f:
                entry["elf"] = f.read(4) == b"\x7fELF"
            self.meta.setdefault("kernels", {})[name] = entry
            with self.lock:
                self.state["kernel"] = "u:" + name
                self._save_state()
        elif kind == "firmware":
            self.meta.setdefault("firmware", {})[name] = entry
            with self.lock:
                self.state["firmware"] = "u:" + name
                self._save_state()
        else:
            self.meta.setdefault("uboot", {})[name] = entry
            with self.lock:
                self.state["uboot"] = "u:" + name
                self._save_state()
        return entry

    # ---- state snapshot ----------------------------------------------------------------
    def snapshot_state(self):
        with self.lock:
            running = self.running()
            machine = self.active_machine if running else MODELS[self.state["model"]]["machine"]
            return {
                "vm": {
                    "running": running,
                    "ready": self.ready() if running else False,
                    "pid": self.proc.pid if self.proc is not None else None,
                    "started_at": self.started_at,
                    "last_exit": self.last_exit,
                    "port": self.vm_port,
                    "active_kernel": self.active_kernel["name"] if self.active_kernel else None,
                    # /api/sh works only with the Malta lab's hibyinput daemon;
                    # the X1600 models run the stock firmware (no guest agent).
                    "guest_shell": machine == "malta",
                    # X1600: the panel is dark (stock screen-off) -> touch is
                    # suspended until POWER; None when unknown / not X1600.
                    "display_on": self.x1600_display_on() if running else None,
                },
                "state": dict(self.state),
                "models": [self.model_public(m) for m in MODEL_ORDER],
                "model": self.state["model"],
                "model_info": self.model_public(self.state["model"]),
                "active_model": self.active_model,
                "active_model_info": (self.model_public(self.active_model)
                                      if self.active_model else None),
                "machines": MACHINES,
                "active_machine": self.active_machine,
                "kernels": self.kernels(),
                "firmwares": self.firmwares(),
                "uboots": self.uboots(),
                "profiles": PROFILES,
                "cpus": CPUS,
                "activity": list(self.activity)[:60],
                "paths": {"vm": self.vm, "uploads": self.uploads, "logs": self.bench_dir,
                          "serial_sock": self.serial_sock},
            }


BENCH = None


class Handler(BaseHTTPRequestHandler):
    server_version = "ByOSBench/1.0"
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("[bench] " + (fmt % args) + "\n")

    # ---- helpers -----------------------------------------------------------------------
    def _json(self, obj, status=200):
        body = json.dumps(obj).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _error(self, msg, status=400):
        self._json({"ok": False, "error": str(msg)}, status)

    def _body(self):
        try:
            n = int(self.headers.get("Content-Length", "0"))
        except Exception:
            n = 0
        if n <= 0:
            return {}
        raw = self.rfile.read(n)
        try:
            return json.loads(raw.decode("utf-8"))
        except Exception:
            return {}

    def _static(self, path):
        if path == "/":
            path = "/index.html"
        rel = urllib.parse.unquote(path.lstrip("/"))
        if rel.startswith("static/"):
            rel = rel[len("static/"):]
        full = os.path.abspath(os.path.join(STATIC, rel))
        if not full.startswith(STATIC + os.sep) and full != STATIC:
            return self._error("forbidden", 403)
        if not os.path.isfile(full):
            return self._error("not found", 404)
        ctype = mimetypes.guess_type(full)[0] or "application/octet-stream"
        if ctype.startswith("text/") or ctype in ("application/javascript", "application/json", "image/svg+xml"):
            ctype += "; charset=utf-8"
        with open(full, "rb") as f:
            body = f.read()
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(body)

    # ---- routes ------------------------------------------------------------------------
    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        try:
            if u.path in ("/", "/index.html", "/app.css", "/app.js", "/icon.svg") or u.path.startswith("/static/"):
                return self._static(u.path)
            if u.path == "/api/state":
                return self._json(BENCH.snapshot_state())
            if u.path == "/api/serial":
                tail = min(200000, max(1000, int((q.get("tail") or ["20000"])[0])))
                return self._json({"ok": True, "text": BENCH.serial_text(tail),
                                   "ready": BENCH.ready()})
            if u.path == "/api/frame":
                if not BENCH.running():
                    return self._error("VM apagada", 503)
                try:
                    png = BENCH.frame()
                except Exception as e:
                    return self._error(str(e), 503)
                self.send_response(200)
                self.send_header("Content-Type", "image/png")
                self.send_header("Content-Length", str(len(png)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(png)
                return
            if u.path == "/api/stats":
                if not BENCH.running():
                    return self._json({"ok": False, "error": "apagada"})
                return self._json(BENCH.stats())
            if u.path == "/api/activity":
                return self._json({"ok": True, "activity": list(BENCH.activity)})
            return self._error("not found", 404)
        except BrokenPipeError:
            pass
        except Exception as e:
            try:
                self._error(str(e), 500)
            except Exception:
                pass

    def do_POST(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        try:
            # JSON endpoints: always consume the whole request body so HTTP/1.1
            # keep-alive stays in sync (even when the body is unused).
            if u.path != "/api/upload":
                try:
                    n = int(self.headers.get("Content-Length", "0"))
                except Exception:
                    n = 0
                if n > 0:
                    raw = self.rfile.read(n)
                    try:
                        body = json.loads(raw.decode("utf-8"))
                        if not isinstance(body, dict):
                            body = {}
                    except Exception:
                        body = {}
                else:
                    body = {}
            if u.path == "/api/start":
                try:
                    pid = BENCH.start(body)
                except Exception as e:
                    return self._error(str(e), 409)
                return self._json({"ok": True, "pid": pid, "state": BENCH.snapshot_state()})
            if u.path == "/api/stop":
                stopped = BENCH.stop()
                return self._json({"ok": True, "stopped": stopped, "state": BENCH.snapshot_state()})
            if u.path == "/api/select":
                with BENCH.lock:
                    if "model" in body or "machine" in body:
                        if BENCH.running():
                            return self._error("Detén la VM antes de cambiar de modelo", 409)
                        model = body.get("model")
                        if model is None:
                            model = MACHINE_TO_MODEL.get(body.get("machine"))
                        if model not in MODELS:
                            return self._error("Modelo no válido")
                        BENCH._apply_model(model)
                    if "uboot" in body:
                        if body["uboot"] is not None and not BENCH.uboot_by_id(body["uboot"]):
                            return self._error("Volcado U-Boot no encontrado")
                        BENCH.state["uboot"] = body["uboot"]
                    if "profile" in body:
                        if body["profile"] not in PROFILES:
                            return self._error("Perfil no válido")
                        BENCH.state["profile"] = body["profile"]
                    if "cpu" in body:
                        if body["cpu"] not in CPUS:
                            return self._error("CPU no válida")
                        BENCH.state["cpu"] = body["cpu"]
                    if "zram_on" in body:
                        BENCH.state["zram_on"] = bool(body["zram_on"])
                    if "zram_size" in body:
                        try:
                            BENCH.state["zram_size"] = max(4, min(256, int(body["zram_size"])))
                        except Exception:
                            return self._error("Tamaño de zram no válido")
                    if "kernel" in body:
                        if body["kernel"] is not None and not BENCH.kernel_by_id(body["kernel"]):
                            return self._error("Kernel no encontrado")
                        BENCH.state["kernel"] = body["kernel"]
                    if "firmware" in body:
                        if body["firmware"] is not None and not BENCH.firmware_by_id(body["firmware"]):
                            return self._error("Firmware no encontrado")
                        BENCH.state["firmware"] = body["firmware"]
                    BENCH._save_state()
                return self._json({"ok": True, "state": BENCH.snapshot_state()})
            if u.path == "/api/upload":
                kind = (q.get("kind") or [""])[0]
                name = (q.get("name") or [""])[0]
                try:
                    length = int(self.headers.get("Content-Length", "0"))
                except Exception:
                    return self._error("Content-Length no válido")
                if length > MAX_UPLOAD:
                    return self._error("Archivo demasiado grande (máx. %d MB)" % (MAX_UPLOAD // (1 << 20)), 413)
                try:
                    entry = BENCH.upload(kind, name, self.rfile, length)
                except ValueError as e:
                    return self._error(str(e), 400)
                except Exception as e:
                    return self._error(str(e), 500)
                return self._json({"ok": True, "entry": entry, "state": BENCH.snapshot_state()})
            if u.path == "/api/battery":
                try:
                    pct = int(body.get("percent", BENCH.state.get("battery_percent", 76)))
                    charging = bool(body.get("charging", False))
                    state = BENCH.set_battery(pct, charging)
                except ValueError as e:
                    return self._error(str(e), 400)
                except Exception as e:
                    return self._error(str(e), 503)
                BENCH.activity_add("Batería simulada: %d%% %s" % (
                    BENCH.state["battery_percent"],
                    "cargando" if BENCH.state["battery_charging"] else "descargando"))
                return self._json({"ok": True, "state": state})
            if u.path == "/api/input":
                if not BENCH.running():
                    return self._error("La VM no está en marcha", 409)
                if BENCH.active_machine == "x1600":
                    try:
                        label = BENCH.x1600_input(body)
                    except ValueError as e:
                        return self._error(str(e), 400)
                    except Exception as e:
                        return self._error(str(e), 503)
                    BENCH.activity_add(label)
                    return self._json({"ok": True, "resp": label})
                typ = body.get("type")
                try:
                    if typ in ("tap", "down", "move"):
                        x = int(body.get("x", -1)); y = int(body.get("y", -1))
                        if not (0 <= x < SCREEN_W and 0 <= y < SCREEN_H):
                            return self._error("Coordenadas fuera de pantalla")
                        if typ == "tap":
                            ms = max(20, min(2000, int(body.get("ms", 60))))
                            cmd = "tap %d %d %d" % (x, y, ms)
                            label = "tap (%d, %d)" % (x, y)
                        else:
                            cmd = "%s %d %d" % (typ, x, y)
                            label = "%s (%d, %d)" % (typ, x, y)
                    elif typ == "up":
                        cmd = "up"; label = "up"
                    elif typ == "swipe":
                        x1 = int(body.get("x1", -1)); y1 = int(body.get("y1", -1))
                        x2 = int(body.get("x2", -1)); y2 = int(body.get("y2", -1))
                        if not all(0 <= v < 320 for v in (x1, x2)) or not all(0 <= v < 480 for v in (y1, y2)):
                            return self._error("Coordenadas fuera de pantalla")
                        ms = max(50, min(3000, int(body.get("ms", 250))))
                        cmd = "swipe %d %d %d %d %d" % (x1, y1, x2, y2, ms)
                        label = "swipe (%d,%d)->(%d,%d)" % (x1, y1, x2, y2)
                    elif typ == "key":
                        key = str(body.get("key", "")).upper()
                        mode = body.get("mode", "click")
                        if key not in KEY_NAMES or mode not in ("click", "down", "up"):
                            return self._error("Tecla no válida")
                        cmd = "key %s %s" % (key, mode)
                        label = "key %s %s" % (key, mode)
                    elif typ == "hold":
                        key = str(body.get("key", "")).upper()
                        ms = max(100, min(10000, int(body.get("ms", 1500))))
                        if key not in KEY_NAMES:
                            return self._error("Tecla no válida")
                        BENCH.guest_cmd("key %s down" % key, timeout=5)
                        time.sleep(ms / 1000.0)
                        BENCH.guest_cmd("key %s up" % key, timeout=5)
                        BENCH.activity_add("key %s (mantener %d ms)" % (key, ms))
                        return self._json({"ok": True, "resp": "ok"})
                    else:
                        return self._error("Tipo de entrada no válido")
                    resp, _ = BENCH.guest_cmd(cmd, timeout=10)
                    BENCH.activity_add(label)
                    return self._json({"ok": True, "resp": resp})
                except Exception as e:
                    return self._error(str(e), 503)
            if u.path == "/api/sh":
                if BENCH.active_machine == "x1600":
                    return self._error("La máquina X1600 no tiene shell de invitado todavía", 409)
                cmd = str(body.get("cmd", "")).replace("\r", " ").replace("\n", "; ").strip()
                if not cmd:
                    return self._error("Comando vacío")
                if len(cmd) > 512:
                    return self._error("Comando demasiado largo")
                if not BENCH.running():
                    return self._error("La VM no está en marcha", 409)
                try:
                    out, code = BENCH.guest_cmd("sh " + cmd, timeout=15)
                except Exception as e:
                    return self._error(str(e), 503)
                BENCH.activity_add("sh " + cmd)
                return self._json({"ok": True, "out": out, "code": code})
            if u.path == "/api/snapshot":
                if not BENCH.running():
                    return self._error("La VM no está en marcha", 409)
                try:
                    png = BENCH.frame()
                except Exception as e:
                    return self._error(str(e), 503)
                prefix = MODELS.get(BENCH.active_model or BENCH.state.get("model"),
                                    {}).get("snapshot_prefix", "bench")
                name = prefix + "-" + time.strftime("%Y%m%d-%H%M%S") + ".png"
                path = os.path.join(BENCH.bench_dir, name)
                with open(path, "wb") as f:
                    f.write(png)
                BENCH.activity_add("Captura guardada: " + name)
                return self._json({"ok": True, "name": name, "path": path, "size": len(png)})
            return self._error("not found", 404)
        except BrokenPipeError:
            pass
        except Exception as e:
            try:
                self._error(str(e), 500)
            except Exception:
                pass


def main():
    global BENCH
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8790)
    ap.add_argument("--vm", default=os.environ.get("HIBY_VM", os.path.expanduser("~/hiby/vm")))
    ap.add_argument("--vm-port", type=int, default=int(os.environ.get("HIBY_PORT", "5555")))
    ap.add_argument("--autostart", action="store_true")
    args = ap.parse_args()
    BENCH = Bench(args.vm, args.vm_port)
    if args.autostart:
        try:
            BENCH.start()
            print("[bench] VM arrancada (pid %s)" % BENCH.proc.pid)
        except Exception as e:
            print("[bench] no se pudo arrancar la VM: %s" % e, file=sys.stderr)
    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    srv.daemon_threads = True
    url_host = "localhost" if args.host in ("0.0.0.0", "127.0.0.1", "::") else args.host
    print("[bench] ByOS Bench en http://%s:%d  (VM: %s, puerto invitado: %d)" % (
        url_host, args.port, BENCH.vm, BENCH.vm_port))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
        try:
            BENCH.stop()
        except Exception:
            pass


if __name__ == "__main__":
    main()
