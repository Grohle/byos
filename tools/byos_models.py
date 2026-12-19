"""The players ByOS knows (tools/models.json) and what a .upt file the user picked really is.

The table is shared: the Patcher reads it here, tools/export_bundle.py copies it into the
bundle of ByOS (Android) and byos-cli (ByOS Desktop). See docs/PATCHER.md, "Players".

A HiBy .upt does not name its player: the R3 II (2025) and the R1 files have the same layout,
the same image names and the same header. What tells them apart is inside the root file system
(usr/share/web/hostname, usr/resource/config.json), so identify_upt() reads those two files
from the user's own firmware. Nothing of HiBy's is stored: only the short model names the
table compares them with.
"""
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = getattr(sys, "_MEIPASS", HERE)          # PyInstaller one-file bundle
TABLE_NAME = "models.json"
FORMAT = 1

# what a model's "identify" block may name, and the file of the stock root file system it is read from
IDENTIFY_KEYS = ("web_hostname", "resource_hostname", "config_device", "usb_audio_product")


class ModelError(Exception):
    pass


def table_path():
    for d in (BASE, HERE, os.path.join(HERE, "..", "tools")):
        p = os.path.join(d, TABLE_NAME)
        if os.path.isfile(p):
            return os.path.abspath(p)
    raise ModelError("the list of players (models.json) was not found next to the patcher")


def load(path=None):
    """The models of the table, checked: ids are unique, a supported model has every stock field."""
    path = path or table_path()
    with open(path, encoding="utf-8") as f:
        t = json.load(f)
    if t.get("format") != FORMAT:
        raise ModelError(f"{path}: format {t.get('format')!r} is not known")
    models = t.get("models")
    if not isinstance(models, list) or not models:
        raise ModelError(f"{path}: no models")
    seen = set()
    for m in models:
        mid = m.get("id")
        if not isinstance(mid, str) or not re.fullmatch(r"[a-z0-9_]{1,32}", mid) or mid in seen:
            raise ModelError(f"{path}: bad or repeated model id {mid!r}")
        seen.add(mid)
        if not isinstance(m.get("name"), str) or not isinstance(m.get("supported"), bool):
            raise ModelError(f"{path}: {mid}: name and supported are required")
        ident = m.get("identify") or {}
        if set(ident) - set(IDENTIFY_KEYS):
            raise ModelError(f"{path}: {mid}: unknown identify keys {sorted(set(ident) - set(IDENTIFY_KEYS))}")
        if m["supported"]:
            s = m.get("stock") or {}
            for k in ("label", "version", "file", "size", "md5", "sha256", "page"):
                if s.get(k) in (None, ""):
                    raise ModelError(f"{path}: {mid} is supported but stock.{k} is missing")
            if not re.fullmatch(r"[0-9a-f]{32}", s["md5"]) or not re.fullmatch(r"[0-9a-f]{64}", s["sha256"]):
                raise ModelError(f"{path}: {mid}: bad stock checksums")
            if not m.get("out_name"):
                raise ModelError(f"{path}: {mid} is supported but out_name is missing")
        kp = (m.get("kernel") or {}).get("partition_size")
        if kp is not None and (not isinstance(kp, int) or kp <= 0):
            raise ModelError(f"{path}: {mid}: bad kernel.partition_size")
    # the same name may not point to two models
    for k in IDENTIFY_KEYS:
        vals = [m["identify"][k] for m in models if (m.get("identify") or {}).get(k)]
        if len(vals) != len(set(vals)):
            raise ModelError(f"{path}: two models share identify.{k}")
    return models


def by_id(models, mid):
    for m in models:
        if m["id"] == mid:
            return m
    raise ModelError(f"unknown player {mid!r}; known: " + ", ".join(m["id"] for m in models))


def supported(models):
    return [m for m in models if m["supported"]]


def match(models, key, value):
    """The model whose identify.<key> is exactly `value` (stripped), or None."""
    if value is None:
        return None
    v = value.strip()
    for m in models:
        if v and (m.get("identify") or {}).get(key) == v:
            return m
    return None


def stock_line(m):
    """One line that says exactly which official file a clean install of `m` starts from."""
    s = m["stock"]
    return (f"{s['label']} ({s['file']}, {s['size']:,} bytes, md5 {s['md5']})")


# ------------------------------------------------------------------ what a .upt is
def file_hashes(path):
    md5, sha = hashlib.md5(), hashlib.sha256()
    n = 0
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            md5.update(chunk)
            sha.update(chunk)
            n += len(chunk)
    return n, md5.hexdigest(), sha.hexdigest()


def _lookup(root, rel):
    node = root
    for part in rel.encode().split(b"/"):
        if node is None or node.kind != "dir":
            return None
        node = node.children.get(part)
    return node


def _small_file(img, root, rel, limit=1 << 16):
    n = _lookup(root, rel)
    if n is None or n.kind != "file" or n.size > limit:
        return None
    return n.data if n.data is not None else img.read_file(n)


def _config_value(text, key):
    """"key": "value" of HiBy's config.json, read as text (the file is not always strict JSON)."""
    m = re.search(r'"%s"\s*:\s*"([^"\n]{1,64})"' % re.escape(key), text)
    return m.group(1) if m else None


def identify_upt(path, models, files=None):
    """What the .upt at `path` is. Returns a dict:

      size, md5, sha256       of the whole file
      container               "upt" | "not_upt" | "damaged" (an image does not match its own md5)
      model                   model id from the table, or None
      web_hostname, config_device, version   as read from its root file system (None if absent)
      byos                    True when it carries /etc/hibymod_build (made by ByOS)
      kernel_md5, rootfs_md5  of its images
    """
    import build                     # pycdlib is only needed from here on
    import squashfs
    size, md5, sha = file_hashes(path)
    info = {"size": size, "md5": md5, "sha256": sha, "container": "not_upt", "model": None,
            "web_hostname": None, "config_device": None, "resource_hostname": None, "version": None,
            "byos": False, "kernel_md5": None, "rootfs_md5": None}
    try:
        files = files or build.read_upt(path)
        imgs = build.parse_update_in(files["ota_v0/ota_update.in"].decode("utf-8", "replace"))
        kern = next(i for i in imgs if i.get("img_type") == "kernel")
        rfs = next(i for i in imgs if i.get("img_type") == "rootfs")
    except Exception:                 # not an ISO, no image list: not a HiBy firmware file
        return info
    info["container"] = "upt"
    info["kernel_md5"], info["rootfs_md5"] = kern.get("img_md5"), rfs.get("img_md5")
    try:
        for i in (kern, rfs):
            d = build.extract_image(files, i["img_name"], i["img_md5"])
            if build.md5(d) != i["img_md5"] or len(d) != int(i["img_size"]):
                raise ValueError(i["img_name"])
            if i is rfs:
                rdata = d
    except Exception:
        info["container"] = "damaged"
        return info
    try:
        img = squashfs.Image(rdata)
        root = img.read_tree()
    except Exception:
        info["container"] = "damaged"
        return info
    web = _small_file(img, root, "usr/share/web/hostname")
    res = _small_file(img, root, "usr/resource/hostname")
    cfg = _small_file(img, root, "usr/resource/config.json")
    info["web_hostname"] = web.decode("utf-8", "replace").strip() if web else None
    info["resource_hostname"] = res.decode("utf-8", "replace").strip() if res else None
    if cfg:
        t = cfg.decode("utf-8", "replace")
        info["config_device"] = _config_value(t, "device")
        info["version"] = _config_value(t, "version")
    info["byos"] = _lookup(root, "etc/hibymod_build") is not None
    found = {m["id"] for m in (match(models, "web_hostname", info["web_hostname"]),
                               match(models, "config_device", info["config_device"]),
                               match(models, "resource_hostname", info["resource_hostname"])) if m}
    info["model"] = found.pop() if len(found) == 1 else None
    return info


# reasons a file is refused, in the order they are checked
REASONS = ("not_firmware", "damaged", "unknown_model", "wrong_model", "model_not_supported",
           "byos_build", "wrong_version", "modified")


def check(info, models, want=None):
    """("ok", model) or (reason, message) for a clean install from the file described by `info`
    (see identify_upt) on the player `want` (a model id; None: the file's own model)."""
    for m in supported(models):
        s = m["stock"]
        if info["md5"] == s["md5"] and info["sha256"] == s["sha256"] and info["size"] == s["size"]:
            if want and want != m["id"]:
                w = by_id(models, want)
                return "wrong_model", (f"this is the official firmware of the {m['name']}, not of the {w['name']}. "
                                       f"Choose the player you have, or get the firmware of the {w['name']}.")
            return "ok", m
    if info["container"] == "not_upt":
        return "not_firmware", "this is not a HiBy firmware file (.upt)."
    if info["container"] == "damaged":
        return "damaged", ("this firmware file is damaged: a part of it does not match its own checksums. "
                           "Download it again from HiBy.")
    if info["model"] is None:
        return "unknown_model", "this is a firmware for a player ByOS does not know."
    m = by_id(models, info["model"])
    if want and want != m["id"]:
        w = by_id(models, want)
        return "wrong_model", (f"this is firmware for the {m['name']}, not for the {w['name']}. "
                               f"Choose the player you have, or get the firmware of the {w['name']}.")
    if not m["supported"]:
        return "model_not_supported", (f"this is firmware for the {m['name']}. ByOS for the {m['name']} is coming soon: "
                                       "it cannot be installed yet.")
    s = m["stock"]
    if info["byos"]:
        return "byos_build", ("this is a ByOS firmware (made by the patcher or the apps), not HiBy's official file. "
                              f"ByOS starts from {s['label']}.")
    if info["version"] and info["version"] != s["version"]:
        return "wrong_version", (f"this is {m['name']} firmware v{info['version']}, but ByOS starts only from "
                                 f"{s['label']}.")
    return "modified", (f"this file says it is {m['name']} firmware v{info['version'] or '?'}, but it is not HiBy's "
                        "original file (its checksum is different): it was changed or damaged. "
                        "Download it again from HiBy.")
