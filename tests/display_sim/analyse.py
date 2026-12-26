"""Per-phase report of a display_sim run: python3 analyse.py SEQ MARKS MODE.

SEQ: one line per scanned panel frame (fakefb.c): "ms buffer id [TORN]".
MARKS: the fake shell's phase marks: "ms name".
What counts as wrong:
  torn       a scanned frame with two images in it
  flash      a single frame different from the two around it (A B A)
  leak       a player frame on screen while the shell owns it (capture, after its first frame; app: a program between two shell frames);
             anything that is not the program, once it has drawn (program), and anything but the shell from there on (after)
  player_buf a frame scanned from the player's own buffer (0) while the compositor is on
  overlay    the overlay never shown while on, or still shown after it was switched off
Modes lock, noveil and old (shell.c): what the panel showed from every unblank until the shell opened.
"""
import sys


def main(seq_path, marks_path, mode):
    marks = []
    for line in open(marks_path):
        t, name = line.split()
        marks.append((int(t), name))
    frames = []
    for line in open(seq_path):
        p = line.split()
        if len(p) < 4 or "OFF" in p:         # (the panel is off, or an event)
            continue
        frames.append((int(p[0]), int(p[1]), int(p[2], 16), int(p[3]), "TORN" in p))
    if not marks or not frames:
        print(f"{mode}: no data")
        return 1

    def phase(t):
        name = "start"
        for mt, mn in marks:
            if t >= mt:
                name = mn
        return name

    order = [m for _, m in marks]
    stats = {m: dict(frames=0, torn=0, flash=0, leak=0, player_buf=0, ov=0) for m in order}
    comp = mode != "legacy"
    shell_seen = prog_seen = False
    ids = []
    for t, buf, fid, ov, torn in frames:
        ph = phase(t)
        if ph not in stats:
            continue
        s = stats[ph]
        s["frames"] += 1
        s["torn"] += torn
        s["ov"] += ov
        cur = None if torn else fid
        if len(ids) >= 2 and ids[-2] is not None and cur is not None and ids[-1] != ids[-2] and cur == ids[-2]:
            s["flash"] += 1
        ids.append(cur)
        if ph == "capture":
            if fid & 0x8000:
                shell_seen = True
            elif shell_seen and fid:
                s["leak"] += 1
        if comp and ph == "app" and not fid & 0x8000:
            s["leak"] += 1
        prog = fid & 0xC000 == 0xC000
        if comp and ph == "program":
            if prog:
                prog_seen = True
            elif prog_seen:
                s["leak"] += 1
        if comp and ph == "after" and not fid & 0x8000:
            s["leak"] += 1
        if comp and buf == 0 and ph != "start" and not prog:
            s["player_buf"] += 1
    bad = 0
    print(f"== {mode}")
    for m in order:
        if m == "end":
            continue
        s = stats[m]
        bad += s["torn"] + s["flash"] + s["leak"] + s["player_buf"]
        print(f"  {m:8s} frames {s['frames']:4d}  torn {s['torn']:3d}  flash {s['flash']:3d}  leak {s['leak']:3d}  player_buf {s['player_buf']:3d}  overlay {s['ov']:3d}")
    # the overlay must show while it is on and never after it is switched off
    if stats.get("overlay", {}).get("ov", 0) == 0:
        print("  DEFECT: the overlay never reached the panel")
        bad += 1
    if comp and "program" in stats and not prog_seen:
        print("  DEFECT: the program was never seen")
        bad += 1
    late = sum(stats[m]["ov"] for m in order if m in ("capture", "release", "hold"))
    if late:
        print(f"  DEFECT: {late} frames still showed the overlay after it was switched off")
        bad += late
    print(f"  total defects: {bad}")
    return bad


def lock(seq_path, marks_path, mode):
    marks = [(int(t), n) for t, n in (x.split() for x in open(marks_path))]
    ev, frames = [], []
    for line in open(seq_path):
        p = line.split()
        if p[1] == "EV":
            ev.append((int(p[0]), p[2]))
        else:
            frames.append((int(p[0]), int(p[2], 16), "OFF" in p))
    last = marks[-1][0]
    after = lambda what, src, t, d: next((x for x, n in src if n == what and x > t), d)
    print(f"== {mode}")
    bad = 0
    ups = [t for t, n in ev if n == "unblank" and t > marks[0][0]]
    for u in ups:
        off = max(t for t, n in ev if n == "blank" and t <= u)
        end = after("open", marks, u, last) if mode in ("lock", "noveil") else min(u + 900, last)
        fs = [(t, i) for t, i, dark in frames if u <= t < end and not dark]
        black = sum(i == 0 for _, i in fs)
        mine = sum(0x9000 <= i < 0xA000 for _, i in fs)
        was = len(fs) - black - mine
        t_lock = next((t - u for t, i in fs if 0x9000 <= i < 0xA000), None)
        light = after("light", ev, u, last) - u
        print(f"  off {u - off:4d} ms: black {black:2d}  lock screen {mine:2d}  what was there {was:2d}   (first lock frame {t_lock} ms after the unblank, light {light} ms)")
        bad += {"lock": was + (mine == 0), "noveil": 0, "old": black}[mode]
    bad += not ups
    print(f"  total defects: {bad}")
    return bad


if __name__ == "__main__":
    sys.exit(1 if (lock if sys.argv[3] in ("lock", "noveil", "old") else main)(*sys.argv[1:4]) else 0)
