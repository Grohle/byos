# ByOS installer (SD payload)

> **Install-time caveat:** before a fresh install, set the player's HiBy theme to **Dark**
> (Theme color off). Installing from scratch in the light theme can fail to boot into ByOS
> and leave the original HiBy menu on screen; switching to Dark and restarting restores it.
> This is a known issue until fixed.

The rootfs has barely any room (~0.5 MB free), so the shell, its binaries, the display
library and the theme live on the data partition (`/usr/data/hibymod`, UBIFS, survives
flashing). A public release is distributed in two pieces:

| Piece | Where it goes | What it is |
|---|---|---|
| `r3ii_2025.upt` | SD root | firmware (rootfs with `hibyos_install.sh` and the hooks) |
| `ByOS/` | SD root | payload that the installer copies to `/usr/data/hibymod` |

## Building the payload

```
python tools\make_payload.py            # version = the one in overlay/usr/bin/hibymod ("ByOS 0.6.0")
python tools\make_payload.py --version 0.6.1
python tools\make_payload.py --out DIR --expect DIR2   # another output folder; --expect: see "Testing on the PC"
python tools\make_payload.py --model r1   # the HiBy R1 payload: out/sd/ByOS/payload-r1/ (binaries from bin_r1/)
```

Players: each one has its own folder on the card, `ByOS/payload` (R3 II (2025)) and
`ByOS/payload-r1` (R1), and a build replaces only its own folder, so one card can hold both.
An installer older than the R1 port only knows `ByOS/payload` and can never see an R1
payload. The R1 payload also carries `MODEL` ("r1"); a payload without it is an R3 II one
(the R3 II payload does not get the file, so it stays byte-identical). The R1 binaries are
built with `-DHM_MODEL_R1` by `bash tools/wsl/zbuild_all.sh --model r1` (into `bin_r1/`;
without `--model` it builds the R3 II ones into `bin/` with the usual command lines). The R1
payload has `wall.raw` and `Pictures/` at 320x533, `shell/home.sig` from `shell/r1/home.sig`
(`python tools/shell_assets.py --r1-home-sig SCREENSHOT.png`, from a 480x800 screenshot of the
stock home screen in the dark theme, kept outside the repository) and no `theme/`, `mirror/`
or theme files in `derive/` yet. Its stock root file system defaults to
`~/hiby/r1v20/extracted/rootfs`; the script checks that `usr/share/web/hostname` of the one
used is the player's.

The script needs **your own unpacked copy** of the official root file system, outside the
repository: set `HIBY_STOCK_ROOT` to it (or `HIBY_STOCK` to its `usr/resource` folder). It
is only read: to compute the lists in `derive/`, to check that copy against known hashes
and to make sure nothing of it ends up in the payload.

Beforehand: build in WSL (`~/hiby/tools/zbuild_shell.sh`, `zbuild_so.sh`, `zbuild_wall.sh`,
`zbuild_mix.sh`, `zbuild_tag.sh` → `bin/`), `python tools\shell_assets.py`,
`python theme\build_theme.py`, `python theme\topbar.py`, `python theme\hibyos_brand.py`.
The script warns if a binary is older than its source code.

Output `out/sd/ByOS/payload/` (~4 MB):

```
VERSION, MANIFEST.md5        version and md5 of everything (verified before installing)
bin/      hibyshell hibywall hibymix hibytag hibymod_disp.so
shell/    layers *.ov, icons/*.ov, wall.raw, home.sig
theme/    ONLY our own artwork for layout/theme3 and litegui/theme3 (paths under
          /usr/resource): home icons, wallpaper.png, dock.png (from theme/out)
mirror/   "mirror" home: transparent icons
derive/   how to build ON THE PLAYER the six files that are HiBy's layouts with our changes
          (home view, mirror home view, status bar, the two About views, volume dialog):
          INDEX + one list of operations per file. Only our changes, never HiBy's text
Pictures/ the 9 wallpapers (theme/wallpapers.py)
sys/      newer copies of root file system scripts + MANIFEST.sha256 (docs/OTA.md)
licenses/ THIRD_PARTY_NOTICES.md + the licence texts of the third-party components inside
          bin/ (chosen by tools/notices.py; the build stops if one is missing)
```

Nothing from HiBy is redistributed: the script refuses to ship any text file that exists in
the official firmware and deletes any image identical to the stock one. The full theme is
assembled on the device by copying its own stock `theme3`, putting our artwork on top and
rebuilding the edited layouts from the player's own copies (next section).

### Files rebuilt on the player (`derive/`)

A layout that is HiBy's file with our changes is not in the payload. The payload carries a
recipe and the installer rebuilds the file from the copy in the player's own firmware, then
checks the result against its SHA-256. Format (version 1):

```
derive/INDEX      text, one line per way of building a file ("#" lines are comments):
                    <req|opt> <dest> <sha256 of the result> <base> <sha256 of the base> <strip> <id>
                  dest   path inside the payload the result is installed as (theme/...,
                         mirror/..., sys/...), exactly as if the payload contained that file
                  base   file of the player's root file system (usr/resource/... or usr/bin/...)
                  strip  1 = delete every CR (0x0D) byte of the base before applying
                  id     "-" = the base already is the result (it is copied); otherwise the
                         name of derive/<id>.ops and derive/<id>.add
derive/<id>.ops   one operation per line:   c <offset> <length>   bytes of the base
                                            a <offset> <length>   bytes of derive/<id>.add
derive/<id>.add   the bytes we add, concatenated (our text only)
```

The result is the concatenation of the pieces in the order of the `.ops` file. Several
lines may have the same `dest`: the first one whose base has the stated SHA-256 is used.
That is how one payload fits the official firmware layout, the layout as the current
patcher leaves it, and the layouts left by older ByOS versions (`previous` in
`tools/vendor_edits.json`). `MANIFEST.md5` covers every file of `derive/`.

What the installer does with it, before changing anything on the player:

- builds every file in a temporary folder and compares its SHA-256 with the one in `INDEX`;
  a result with another hash is thrown away;
- if no line matches the firmware's file but the right file is already installed (same
  SHA-256), it keeps that copy;
- otherwise, for a **`req`** file (the two home views; the shell cannot work without them)
  the installation is refused: nothing is changed, the log says `ERROR: derive: <file>
  cannot be built: the file of this firmware is not a known version`, and the player keeps
  running what it had;
- for an **`opt`** file (status bar, About, volume dialog) the file is skipped: the log
  says `derive: <file> skipped: the file of this firmware is not a known version (the
  firmware's own file stays in use)` and the rest is installed.

The pieces are cut with `awk`; if the result does not have the expected hash the installer
does it again byte by byte with `dd`. A payload in the old format (full files, no
`derive/`) still installs.

## On the device (`/usr/bin/hibyos_install.sh`)

| When | Command | What it does |
|---|---|---|
| `hiby_player.sh`, before the theme and the player | `boot` | If the SD is already mounted and its version differs, installs. If ByOS is **not** installed, waits up to 15 s for the SD (the boot animation keeps running). Installed and no SD: exits immediately (0 ms wait). It also enables the home-screen mirror and removes a half-finished `theme2`. |
| `S95hibymod`, with the SD mounted (~8 s) | `late` | If the SD version differs, installs and S95 **reboots** (the SD is mounted ~4 s after the player starts, so an update costs one reboot). |
| ADB | `install` / `status` | Force the installation / show versions and the tail of the log. |
| hibyshell (1.2.4+), first start of a version with the same version on the card | `verify` | Changes nothing: compares every installed file with the card's payload (md5 against `MANIFEST.md5`; derived files: sha256 against `derive/INDEX`; theme files the mirror home replaced against the mirror's copy). Exit 0 all match (the shell writes `verified`), 1 some differ (logged; the shell reinstalls from the card once, within `heal_tries`), 2 cannot check now. |

Never in safe mode; `/data/.hibymod_noinstall` disables it. Log in `ByOS/install.log`
on the SD (and `/tmp/hibymod/install.txt`).

Players (revision 5): the installer reads the player from `/usr/share/web/hostname` (`R1` =
HiBy R1, anything else = R3 II (2025); `HIBYOS_MODEL` overrides it in the PC tests) and uses
its folder (`ByOS/payload` or `ByOS/payload-r1`). A payload whose `MODEL` names another
player is refused after the MANIFEST check and before anything is changed (logged, recorded in
`install_failed` like any failed version); `verify` does not compare it (2). On the R1 the
theme folders are `layout/theme2` and `litegui/theme2` (its dark theme; it has no theme3),
the home mirror and the launcher backups do not exist, and with no theme in its payload those
steps simply have nothing to do. `dark_theme` writes 2 at 0x1c of `user.ini` on the R3 II and
1 on the R1 (same offsets; the colour flag at 0x3e0 is cleared on both). The R3 II path is the
one of revision 4.

Installation steps:
1. Verifies `MANIFEST.md5`, builds the files of `derive/` (previous section) and checks the
   free space. If that fails, it touches nothing and records the version and the revision of
   the installer (`rev N`, its `HIBYOS_SYS_REV`) in `install_failed`. The same installer
   does not retry that version in a loop (`install` forces it); an installer with another
   revision tries again, because it may know how to install what the older one could not.
2. Deletes `payload_version` (if interrupted, it is repeated on the next boot).
3. `theme/layout/theme3` and `theme/litegui/theme3`: stock copy if they are missing or
   incomplete (if the theme is already mounted on top, it reads `/usr/resource` through a read-only
   `mount -o bind /`). Whatever was ours and is no longer in the payload reverts to stock.
4. Copies each file to `.new`, compares it and renames it (binaries in use are not broken;
   identical files are not rewritten). Binaries → `shell/`, library → `preload/hibymod_disp.so`.
5. `mirror_bak/` and `launcher_view.bak` (normal home screen if the launcher does not start) and
   `payload_mirror/`. If `theme/.../launcher/mirror.png` exists, the mirror is applied.
6. Deletes `shell/cache/` (app screenshots, regenerated).
7. `preload_ok` only on the first installation, with the library already verified and without
   `/data/.hibymod_nopreload` (command `SIN_LAUNCHER`).
8. Wallpapers to `/Pictures` on the SD if missing; `payload_files`, `payload_subs` and finally
   `payload_version`.

**User state that is left untouched**: `shell/launcher.conf`, `shell/wall_custom.raw`,
`shell/mirror*.sig`, `launcher/mirror.png`, `power.conf`, `audio.conf`, `apps/`, `appdata/`,
`archivos/`, `fondos/`, `override/`, the wallpapers on the SD and the music database.

### Mirror home screen
On the first boot `mirror.png` does not exist yet: the stock home screen uses the theme's normal
view and icons (and `home.sig`). hibyshell generates `mirror.png` and `mirror.next.sig`; on the
next boot `boot` applies the mirror view and transparent icons (`mirror_on`).

## Flows

- **Fresh install**: copy `r3ii_2025.upt` and `ByOS/` to the SD → update the
  firmware from the SD. On first boot it is installed before the player.
- **Update**: replace `ByOS/` on the SD and reboot: S95 installs and reboots by itself.
- **No SD or no payload**: boots like the stock firmware + patches; it is installed as
  soon as the folder appears (S95, with one reboot).

## Testing on the PC

```
python tools\make_payload.py --expect out\sd_expect
wsl -d Ubuntu -- bash /mnt/c/Users/alber/Downloads/Hiby/hibymod/tools/simtest_install.sh
```
Covers: from scratch, same version (no writes), no SD, mirror, update with the theme
mounted while preserving state, corrupted payload, first boot without SD, SD without payload,
`SIN_LAUNCHER`, migration of the current development device, and for `derive/`: a player
with the untouched official layouts, an unknown `opt` base (skipped and logged), an unknown
`req` base (refused, nothing changed, not retried), an unknown base with the right file
already installed (kept), an `awk` that fails (the `dd` path gives the same files), a
payload in the old format, and a firmware with the revision 1 installer receiving this
payload.

`--expect DIR` writes the full files that the player must end up with for everything in
`derive/` (they contain HiBy's text: keep that folder out of git and out of releases); the
simulation compares the rebuilt files with them byte by byte. Environment of the simulation
(all optional): `STOCKRES` (the `usr/resource` folder of your unpacked official firmware),
`SRC_SD` (the `ByOS` folder to install, default `out/sd/ByOS`), `EXPECT` (default
`out/sd_expect`) and `SIM_BB`, a command that runs the player's own busybox, for example
`"qemu-mipsel-static -L ROOTFS ROOTFS/bin/busybox"`: the installer and every tool it calls
(`awk`, `dd`, `sha256sum`, `cp`...) then run with that busybox instead of the PC's tools.

## Installer revisions

`hibyos_install.sh` carries `# HIBYOS_SYS_REV=N`; a payload brings the newest installer in
`sys/` and the installer in the firmware hands over to it when it is newer (docs/OTA.md).

- **Revision 5** (current): one folder per player (`ByOS/payload`, `ByOS/payload-r1`),
  refuses a payload of another player (`MODEL`), theme steps per player (see "Players" above).
  On the R3 II it does what revision 4 did.
- **Revisions 3 and 4**: see the comments of the script (revision 4: one installation at a
  time, `sys/` copied first).
- **Revision 2**: understands `derive/` and writes the revision in
  `install_failed`.
- **Revision 1** (development firmware only, never published): does not know `derive/`.
  With a payload that has `derive/`, its first attempt stops at the home-view backup and
  is recorded as failed (the start-up goes on; the installation is not complete yet). That
  attempt has already stored the revision 2 installer in `/usr/data/hibymod/sys/`, so the
  next start hands over to it and installs everything. To avoid the extra start, flash a firmware made by
  the current patcher (its installer is revision 2).
