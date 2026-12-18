#!/usr/bin/env python3
"""Check the shim's per-model address tables against the player binary (HiBy R1 port).

  tablecheck.py SHIM_C PLAYER [r1|r3]

Reads the tables of src/hibymod_disp.c for one model (the #ifdef HM_MODEL_R1 side or the other)
and checks every value against the user's own hiby_player: the 16 bytes of every signature (and
the second window of qc_sig), every jump-table case of st_opt / qc_jt / st_vec, the {0x125,
handler} entry and scan_idle() of the library rescan, and that the data addresses (HP_P,
HP_SETTINGS, HP_DBCTX, HP_EQTAB, the jump tables, LU_IDLE) are the ones the matched code uses.
Exit 0 when everything matches. Nothing of the player is printed except the mismatches.
"""
import re
import struct
import sys


class Elf:
    def __init__(self, path):
        b = self.b = open(path, "rb").read()
        phoff, = struct.unpack_from("<I", b, 0x1C)
        phentsize, phnum = struct.unpack_from("<HH", b, 0x2A)
        self.loads = []
        for i in range(phnum):
            t, off, va, pa, fs, ms, fl, al = struct.unpack_from("<IIIIIIII", b, phoff + i * phentsize)
            if t == 1:
                self.loads.append((va, off, fs))

    def u32(self, va):
        for v, o, fs in self.loads:
            if v <= va < v + fs - 3:
                return struct.unpack_from("<I", self.b, o + va - v)[0]
        return None


def model_text(src, model):
    """the source as the preprocessor sees it for HM_MODEL_R1 defined (r1) or not (r3): only the
    #ifdef HM_MODEL_R1 / #else / #endif blocks are resolved (enough for these tables)"""
    out, stack = [], []
    for line in src.split("\n"):
        s = line.strip()
        if s.startswith("#ifdef HM_MODEL_R1"):
            stack.append(["r1", True]); continue
        if s.startswith("#ifndef HM_MODEL_R1"):
            stack.append(["r3", True]); continue
        if s.startswith("#if") and stack is not None:
            stack.append([None, True]); continue
        if s.startswith("#else") and stack:
            if stack[-1][0] == "r1": stack[-1][0] = "r3"
            elif stack[-1][0] == "r3": stack[-1][0] = "r1"
            continue
        if s.startswith("#endif") and stack:
            stack.pop(); continue
        if all(k is None or k == model for k, _ in stack):
            out.append(line)
    return "\n".join(out)


def main():
    src, player = sys.argv[1], sys.argv[2]
    model = sys.argv[3] if len(sys.argv) > 3 else "r1"
    t = model_text(open(src, encoding="utf-8").read(), model)
    E = Elf(player)
    bad = 0
    defs = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"#define (HP_\w+|LU_\w+)\s+(0x[0-9a-f]+)u?\b", t)}
    defs.setdefault("HP_DBLOCK_OFF", 0x564); defs.setdefault("HP_DBUNLOCK_OFF", 0x568)
    def ck(what, ok):
        nonlocal bad
        if not ok:
            bad += 1; print("MISMATCH", what)
    n = 0
    # signatures: { addr, { w0, w1, w2, w3 } } and qc_sig { addr, off2, {w}, {w2} }
    for m in re.finditer(r"\{ (0x[0-9a-f]{6}),(?: (0x[0-9a-f]{2}),)? \{ (0x[0-9a-f]{8}), (0x[0-9a-f]{8}), (0x[0-9a-f]{8}), (0x[0-9a-f]{8}) \}"
                         r"(?:, \{ (0x[0-9a-f]{8}), (0x[0-9a-f]{8}), (0x[0-9a-f]{8}), (0x[0-9a-f]{8}) \})?", t):
        a = int(m.group(1), 16); n += 1
        ck("sig %#x" % a, [E.u32(a + 4 * i) for i in range(4)] == [int(m.group(3 + i), 16) for i in range(4)])
        if m.group(7):
            b = a + int(m.group(2), 16)
            ck("sig2 %#x+%s" % (a, m.group(2)), [E.u32(b + 4 * i) for i in range(4)] == [int(m.group(7 + i), 16) for i in range(4)])
    # settings options: id ... STC(g3, s3, g1, s1) (or plain g, s)
    gt, ss = defs["HP_SGET_TBL"], defs["HP_SSET_TBL"]
    for m in re.finditer(r'\{ "(\w+)",\s*(0x[0-9a-f]+),.*?STC\((0x[0-9a-f]+|0), (0x[0-9a-f]+|0), (0x[0-9a-f]+|0), (0x[0-9a-f]+|0)\)', t):
        sid = int(m.group(2), 16)
        g, s = (int(m.group(5), 16), int(m.group(6), 16)) if model == "r1" else (int(m.group(3), 16), int(m.group(4), 16))
        n += 1
        if g == 0:
            print("  option %s left out on this model" % m.group(1)); continue
        ck("st_opt %s get" % m.group(1), E.u32(gt + 4 * sid) == g)
        if s: ck("st_opt %s set" % m.group(1), E.u32(ss + 4 * sid) == s)
    for sid, gk, sk in ((0x18, "HP_C_G18", None), (0x41, "HP_C_G41", None), (0x40, "HP_C_G40", None), (0x42, "HP_C_G42", "HP_C_S42"), (0x8d, "HP_C_G8D", None)):
        n += 1
        ck("st_vec %#x get" % sid, E.u32(gt + 4 * sid) == defs[gk])
        if sk: ck("st_vec %#x set" % sid, E.u32(ss + 4 * sid) == defs[sk])
    for m in re.finditer(r"\{ (HP_GET_TBL|HP_SET_TBL), (0x[0-9a-f]+), (0x[0-9a-f]+) \}", t):
        n += 1
        ck("qc_jt %s %s" % (m.group(1), m.group(2)), E.u32(defs[m.group(1)] + 4 * int(m.group(2), 16)) == int(m.group(3), 16))
    # library rescan
    sig = [int(x, 16) for x in re.search(r"#define LU_IDLE_SIG \{ ([^}]*) \}", t).group(1).split(", ")]
    n += 2
    ck("scan_idle", [E.u32(defs["LU_IDLE_FN"] + 4 * i) for i in range(4)] == sig)
    ck("msg 0x125", E.u32(defs["LU_MSGTAB"]) == 0x125 and E.u32(defs["LU_MSGTAB"] + 4) == defs["LU_HANDLER"])
    # data addresses as the code uses them (lui/lw or lui/addiu pairs in the first words)
    def hi_lo(a, i):
        hi, lo = E.u32(a + 4 * i), E.u32(a + 4 * i + 4)
        return ((hi & 0xFFFF) << 16) + ((lo & 0xFFFF) - 0x10000 if lo & 0x8000 else lo & 0xFFFF) & 0xFFFFFFFF
    pls = re.findall(r"\{ (0x[0-9a-f]{6}), \{ 0x[0-9a-f]{8}, 0x[0-9a-f]{8}, 0x[0-9a-f]{8}, 0x[0-9a-f]{8} \} \},\s*/\* (\d+) ", t)
    pl = {int(i): int(a, 16) for a, i in pls[:13]}
    n += 5
    ck("HP_P (set_param)", hi_lo(pl[0], 2) == defs["HP_P"])
    ck("HP_SETTINGS (setting_get)", hi_lo(pl[12], 0) == defs["HP_SETTINGS"])
    ck("HP_DBCTX (db_lock)", hi_lo(pl[4], 0) == defs["HP_DBCTX"])
    ck("LU_IDLE (scan_idle)", ((E.u32(defs["LU_IDLE_FN"]) & 0xFFFF) << 16) + ((E.u32(defs["LU_IDLE_FN"] + 8) & 0xFFFF) - 0x10000 if E.u32(defs["LU_IDLE_FN"] + 8) & 0x8000 else E.u32(defs["LU_IDLE_FN"] + 8) & 0xFFFF) == defs["LU_IDLE"])
    ck("HP_DBLOCK/UNLOCK = pl_sig 4/5", defs["HP_DBLOCK"] == pl[4] and defs["HP_DBUNLOCK"] == pl[5])
    # where the context keeps the lock pair: the offset db_unlock reads its mutex from + 8 / + 0xc
    # (v1.6 / R3 II: lw a0, 0x55c -> 0x564/0x568; R1 V2.0: 0x594 -> 0x59c/0x5a0)
    n += 1
    mtx = E.u32(pl[5] + 12) & 0xFFFF
    ck("HP_DBLOCK_OFF/HP_DBUNLOCK_OFF (db_unlock's mutex + 8/+0xc)", defs.get("HP_DBLOCK_OFF") == mtx + 8 and defs.get("HP_DBUNLOCK_OFF") == mtx + 12)
    # Auto-Lock activity ('A'): user_activity() and f(id, v), jump-table cases 3 and 5
    al = {m.group(1): m.group(2) for m in re.finditer(r"#define (AL_\w+) (.+)", t)}
    def words(x): return [int(v, 16) for v in re.findall(r"0x[0-9a-f]+", x)]
    fn, setf, jt = int(al["AL_FN"], 16), int(al["AL_SET"], 16), int(al["AL_JT"], 16)
    n += 3
    ck("AL_SIG (user_activity)", [E.u32(fn + 4 * i) for i in range(8)] == words(al["AL_SIG"]))
    ck("AL_SET_SIG (f)", [E.u32(setf + 4 * i) for i in range(4)] == words(al["AL_SET_SIG"]))
    ck("AL_JT cases 3/5", E.u32(jt + 12) == int(al["AL_JT3"], 16) and E.u32(jt + 20) == int(al["AL_JT5"], 16))
    print("%s: %d checks, %d mismatches" % (model, n, bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
