# os/recovery: the ByOS Recovery (HiBy R3 II 2025)

A small menu that opens before the player starts, worked with the player's own keys (and by touch).
It changes the kernel or the ByOS version, tries a kernel once, and repairs the installation. It
needs the RAM-started kernel of `os/kernel44/ramboot`, whose start script calls it. Nothing is
flashed: it is two files in `/usr/data/hibymod/recovery`.

## Opening it

Hold **previous song** from power-on until the menu shows (about 5 s after the logo). Then: wheel to
move, play to choose, previous song to go back, next song for the main menu. With no key pressed for
60 s the start goes on with HiBy's kernel.

It also opens by itself once after two ByOS-kernel starts in a row that were not confirmed, and after
a kernel trial, to say how it went. Without a reason to open it adds a few milliseconds to a start.

| menu | |
|---|---|
| Normal start / HiBy's kernel | for this start only |
| Kernel | the kernels found inside and on the card (`ByOS/kernel`): try one for three minutes (it comes back by itself), make it the usual one, go back to the previous one |
| ByOS ROM | the packages on the card (`ByOS/payload*`): install, reinstall, go back; the version that was there stays on the card |
| Repair | check the files, reset the counters of failed starts, icon layout, free space, zram size, always HiBy's kernel |
| Log | the last lines, and a copy on the card |

## Limits

- It is no way in when HiBy's kernel or the player's own file system does not start: those live in the flash, and
  nothing here writes to it.
- After a start that failed (no player for 120 s), the firmware's own start script does not call ByOS's at the next
  start, so the key does nothing in that one. It does again in the one after.
- An image is tried only when it is listed in `images` with `dl` (patch 0007, the deadline that brings a hung
  kernel back). Packages whose installer is older than revision 7 are shown but not offered: they would remove the
  recovery's way in.
- ADB starts after the player, so there is none while the menu is up.

## Files

| file | |
|---|---|
| `byosrecovery.c`, `recovery_font.h` | the menu: framebuffer, keys, touch, texts in Spanish and English. It only shows and asks |
| `recovery.sh` | when it opens, what each option does, how the start goes on, and every net under it (a menu that crashes, hangs or loses power never stops a start) |
| `build.sh` | builds the menu (static, under 200 KB); `mkrecfont.py` makes the font |
| `pack.sh`, `install.sh` | the folder to copy to the player, and its installer (reads everything back; the script that calls the recovery comes last) |
| `test/render.sh` | every screen drawn on the PC and compared, in both languages |
| `../../tests/recovery_sim.sh` | the executor on the PC against a made-up player: every way in, every choice, every way to die |

```bash
os/recovery/build.sh && os/recovery/test/render.sh && tests/recovery_sim.sh
os/recovery/pack.sh "k4-r3 xImage-k4-r3 dl" "k4-r2 xImage-k4-r2 dl"      # -> out/recovery/pack
# on the player: sh pack/install.sh
```

`recovery.sh arm` opens the menu once at the next start without the key, `status` and `selftest` say how it is.

To remove it:

```sh
mv -f /usr/data/hibymod/kernel/byoskernel.sh.prev /usr/data/hibymod/kernel/byoskernel.sh
rm -rf /usr/data/hibymod/recovery
```
