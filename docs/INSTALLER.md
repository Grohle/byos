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
| `hiby_player.sh`, before the theme and the player | `boot` | If the SD is already mounted and its version differs, installs. If ByOS is **not** installed, waits up to 15 s for the SD (the boot animation keeps running) and mounts it itself (revision 8), installs, with a progress bar under the animation, and lets it go. Installed and no SD: exits immediately (0 ms wait), unless `late` left the installation for this start (revision 9, below). Finishes an installation that a power cut stopped half way. It also enables the home-screen mirror, removes a half-finished `theme2`, puts back HiBy's settings if they were lost (below), turns on HiBy's dark theme (unless the user picked the light one in HiBy) and prepares HiBy's light theme (below). If an installation holds the player back while ADB is set to USB, `S95hibymod` finds no USB gadget and changes it to Wi-Fi: the choice is noted (`/data/.hibymod_adbkeep`) and put back once the player runs, or at the next start. |
| `S95hibymod`, with the SD mounted (~8 s) | `late` | If the SD version differs, installs and the player **restarts** (the SD is mounted ~4 s after the player starts, so an update costs one restart). Since revision 8 the installer itself asks `hibyguard` for the restart; `/sbin/reboot`, which S95 used before, switches the R3 II off. With the cable in, or without room while the player runs (revision 9), it does not install: it leaves a note and restarts the player, and `boot` installs. Exit 0 the player has to restart (installed, or left for that start), 1 nothing to do or it failed, 3 the card went away half way, 4 no room, 5 another installation is running. |
| hibyshell, when a card that was lent to a computer comes back | `late` | The same, without the restart (the shell does it). With the cable in, only once the card has stayed for 6 s. After a 3 the shell runs it again when the card is back. |
| ADB, Settings (update from the Internet) | `install` | Installs even if the version is the same; same exit codes. |
| ADB | `status` | Shows versions and the tail of the log. |
| hibyshell (1.2.4+), first start of a version with the same version on the card | `verify` | Changes nothing and runs at low priority, because the player is still starting: compares every installed file with the card's payload (md5 against `MANIFEST.md5`; derived files: sha256 against `derive/INDEX`; theme files the mirror home replaced against the mirror's copy). Exit 0 all match (the shell writes `verified`), 1 some differ (logged; the shell reinstalls from the card once, within `heal_tries`), 2 cannot check now. |

Never in safe mode; `/data/.hibymod_noinstall` disables it (and with it everything else `boot` does, the ByOS kernel included). Log in `ByOS/install.log`
on the SD (and `/tmp/hibymod/install.txt`).

Players (revision 5, kept in 6): the installer reads the player from `/usr/share/web/hostname` (`R1` =
HiBy R1, anything else = R3 II (2025); `HIBYOS_MODEL` overrides it in the PC tests) and uses
its folder (`ByOS/payload` or `ByOS/payload-r1`). A payload whose `MODEL` names another
player is refused after the MANIFEST check and before anything is changed (logged, recorded in
`install_failed` like any failed version); `verify` does not compare it (2). On the R1 the
theme folders are `layout/theme2` and `litegui/theme2` (its dark theme; it has no theme3),
and the home mirror and the launcher backups use its theme2 (`HOMETH`, `MIRROR_PNG`): an R1
payload carries its theme in theme2 (`make_payload.py --model r1`). `dark_theme` writes 2 at 0x1c of `user.ini` on the R3 II and
1 on the R1 (same offsets; the colour flag at 0x3e0 is cleared on both). The R3 II path is the
one of revision 4.

Installation steps (revision 9; `do_install_locked`):
1. Copies `MANIFEST.md5` to memory and checks that it is whole, checks every file of the payload against it, copies
   the recipes of `derive/` to memory and builds their files there (previous section). From here on nothing is
   decided from what the card shows: the card can go away at any moment (next section).
2. Makes the list of everything this version installs (`plan`) and compares it with what is installed, in one pass:
   only the files that differ are written. Checks the free space ("No room" below).
3. `theme/layout/theme3` and `theme/litegui/theme3`: stock copy if they are missing; if they are there but were never
   finished (no `.hibyos_complete`), the stock files that are not whole are copied again, by md5 (if the theme is already
   mounted on top, it reads `/usr/resource` through a `mount -o bind /`). `sync`, and only then `.hibyos_complete`. An
   installation of the same version again looks at them too.
4. Copies every file that changes next to the installed one, as `NAME.new`, checks all of them against the list and
   writes `stage/ready`. Until then nothing of the installed version has been touched, and a card that goes away or
   any error removes the copies.
5. `stage_commit`, which does not need the card: makes the lists in memory and counts them, as in the steps before (when
   a memory is full, busybox's `cut` or `grep` writes a short list and says nothing, and a list that is empty here would mean
   that every installed file is left over), deletes `payload_version`, renames the copies over the installed files
   (binaries in use are not broken; all but `sys/`), and only then removes what is no longer in the payload (a theme file
   goes back to the stock one). Binaries are in `shell/`, the library in `preload/hibymod_disp.so`, `mirror_bak/` and
   `launcher_view.bak` are the normal home screen for when the launcher does not start.
6. Draws the home picture and applies the mirror (below); deletes `shell/cache/` (app screenshots, regenerated);
   `preload_ok` only on the first installation and without `/data/.hibymod_nopreload` (command `SIN_LAUNCHER`).
7. The installer itself (`sys/`), `payload_files`, `payload_subs` and finally `payload_version`. Wallpapers to `/Pictures`
   on the SD if missing. `sys/` goes last so that until then the installer in charge of the next start is the one that
   knows how to finish this job (the payload may bring an older one). A power cut between the renames of its two files leaves
   that start to the firmware's own installer, since the hash does not fit: one of before revision 9 finds every new file in
   its place and no `payload_version`, and completes it from the card as any other installation.

If steps 5 to 7 fail, nothing is thrown away: they are tried once more at once, and then at every start (`stage_finish`).
If steps 1 to 4 fail for any reason other than the card going away, nothing has changed, and `install_failed` gets the
version, the revision of the installer (`rev N`), how many times (`tries N`), a hash of the payload's listing
(`look`) and, if there was no room, how much it needs (`room KB`). The same version is tried three times at most; an
installer with another revision, or a payload that was copied again, starts over; one that needed room is tried as soon as
there is; `install` forces it.

A power cut loses what had not been synced: UBIFS keeps the name and leaves the file empty. So whatever replaces
something else is on the flash before it does (`sync` before `stage/ready`, before the renames of the mirror home, before
those of `sys/`, before `payload_version`).

### No room
All the new files next to the old ones take up to 15 MB. While the player runs there are 3 to 7 free: `fast/`, the quick copy of
the player, takes most of the rest, and the programs that are replaced keep theirs until they end. If they do not fit then,
the installation is left for the next start (`at_boot`, as with the cable in) and the answer is 0: whoever called
restarts the player. `boot` removes `fast/` (`S95hibymod` makes it again) and installs. Only if it has been left twice already, or if
there is no room before the player either, the files are replaced one by one; that needs room for the biggest one and, with
the player running, for the programs. If not even that: exit code 4, nothing changed.

### The card can go away
HiBy's player lends the card to a computer some 7 s after it starts with the cable in, and once more when ADB joins the
USB gadget; and anybody can pull it out. Until revision 8 the installer read its list of files from the card again after
checking it. On an R3 II (26-12-2026) the card was lent during that check, which still passed (a card unmounted lazily
stays readable for a process that is inside it), the list came out empty, and every installed file was deleted as "no
longer in this version". Now:

- every list lives in memory and every copied file is checked against it, so it does not matter when the card goes, or
  whether it comes back changed;
- a card that went away is not a failure of the payload: exit code 3, no `install_failed`, and it is tried again when the
  card is back. While it reads the card the installer looks 5 times a second whether it is still mounted and lets it go at once:
  the computer must not find it open here;
- a power cut before `stage/ready` leaves the version there was; after it, the next `boot` finishes the installation without
  the card (`stage_resume`). First it checks that every file of that version is there and right, as `NAME.new` or in its
  place (`stage_whole`, against `stage/want`): leftovers of an installation that an older installer did not know about are
  removed, not applied. A later revision has to keep that format: the installer that finishes may be the one before;
- files that have to be replaced one by one ("No room") are checked one by one, and nothing is deleted until all are in
  place. The newer of the two installers goes in first (or leaves last), together with the list that vouches for it;
- at start-up with the cable in there is no time to install before the card is lent. `late` writes `at_boot` and restarts
  the player; `boot` then mounts the card itself and installs before the player starts, when nobody can take the card.
  At most twice per version, and not for a version that has failed;
- while `boot` installs, that start is off `hiby_player.sh`'s counter of failed starts (`count_off`). With two, `sys/` is not
  used and the installer in charge is the one of the firmware: after a power cut in the middle it would be one that
  knows nothing of `stage/`. Three times in a row at most for the same version (`boot_tries`), so that an
  installation that always takes the player down still ends in safe mode.

**User state that is left untouched**: `shell/launcher.conf`, `shell/wall_custom.raw`,
`shell/mirror*.sig`, `launcher/mirror.png`, `power.conf`, `audio.conf`, `apps/`, `appdata/`,
`archivos/`, `fondos/`, `override/`, the wallpapers on the SD and the music database.

### Mirror home screen
Since revision 8 the installation draws `mirror.png` (`hibyshell --draw-home`) and applies the mirror
view and transparent icons (`mirror_on`) at once. If it could not be drawn, the stock home screen
uses the theme's normal view and icons (and `home.sig`) until the next start: hibyshell generates
`mirror.png` and `mirror.next.sig`, and the next `boot` applies them.

### HiBy's settings (`user.ini`), revision 6 (R3 II)
The player rewrites `/usr/data/user.ini` in place on every change, without `fsync`, and
`/usr/data` has no `-o sync`: a power cut a few seconds after a save could leave it empty, and the
player then started with its factory settings (research_settings_api.md §13). hibyshell flushes
the file each time the player closes it and keeps a last-known-good copy in
`/usr/data/hibymod/state/` (`user.ini.good`, `region.good`, `localtime.good`;
`src/health.inc.c`). `boot` (`userini_guard`) puts the copy back before the player starts when
`user.ini` is **damaged** (missing, shorter than 0xad0 bytes, first word not `0xff`) or **reset to
defaults** (version word 0, or region `0x814` empty), and only from a copy that is complete, of
this firmware's format (0xad0 bytes, `0xff`, version `0x0134fe6e`) and configured (region set).
Region and time zone are put back when missing. HiBy's own "Restore factory settings" deletes
`state/` with the rest of `/data`, so a deliberate reset is never undone. It writes
`/tmp/hibymod/userini_checked`: the shell keeps new copies only in a start that was checked.
R3 II only (`UI_GUARD`): the R1 V2.0 player keeps another settings struct (fields past `0x111c`)
whose format this guard does not know, and the shell never keeps a copy of it, so on the R1
`userini_guard` returns at once (no `userini_checked`, no copy).

### HiBy's light theme ("stock mode"), revision 6 (R3 II)
`boot` turns on HiBy's dark theme (`user.ini` `0x1c` = 2) at every start, unless the user picked
the light one in HiBy's own settings while ByOS was running (`state/theme_light`, kept by the
shell). When the player runs light (theme2), `boot` (`stock_binds`) adds bind mounts before it
starts: `layout/theme2/topbar/topbar.view` with a black bar (rebuilt in `/tmp` from the
firmware's own file, `"color":"0xe4f5fe"` → `"0x000000"`: ByOS's white status glyphs were
invisible on HiBy's light-blue bar), and, while the ByOS launcher runs, `layout/theme2/launcher`,
`litegui/theme2/launcher` and `layout/theme2/dialog` from ByOS's theme3 (the mirror home and
the dialogs ByOS recognises). HiBy's own pages keep its light theme; what the shell reads from the
player's frames is the same in both themes.

R3 II only (`STOCK_MODE`). On the R1 theme2 is the dark theme ByOS itself lives in and HiBy's
light theme is theme1, so the R3 II's theme2 mounts would land on ByOS's own theme; the R1 keeps
the rule of the R1 port: `dark_theme` writes 1 at every start, `state/theme_light` is ignored
(the shell never writes it there: it only reads `user.ini` files of the R3 II's format) and
`stock_binds` does nothing.

### Restarts the installer asks for
`restart_player` (after an install that left no 8 MiB block) restarts through `hibyguard`: the one
running, or `hibyguard reboot` when none is yet (a first installation). Such a restart is not a failed start: the safe-mode counter that `hiby_player.sh`
raised for this start is lowered once (`boot_uncount`, `/tmp/hibymod/boot_ok`; the guard does the
same for every requested restart, `src/hibyguard.c`).

## Flows

- **Fresh install**: copy `r3ii_2025.upt` and `ByOS/` to the SD → update the
  firmware from the SD. On first boot it is installed before the player.
- **Update**: replace `ByOS/` on the SD and reboot: S95 installs and reboots by itself (with the cable in it reboots
  first and installs before the player starts). If the folder was replaced from a computer through the player, it is
  installed when the card comes back.
- **No SD or no payload**: boots like the stock firmware + patches; it is installed as
  soon as the folder appears (S95, with one reboot).

## Testing on the PC

```
python tools\make_payload.py --expect out\sd_expect
wsl -d Ubuntu -- bash tools/simtest_all.sh
```
`tools/simtest_all.sh` runs the parts of `tools/simtest_install.sh` at the same time (`SIM_PART`, `SIM_SLICE`), each in
its own folder. Part E (`tools/simtest_away.inc.sh`) takes the card away, takes it away and gives it back, and cuts the
power (what was not synced is lost) just before every single command of an installation, one run for each
(`tools/simstep.c` counts them), and checks that the installed version is as it was or the new one is complete, and that the
next start finishes the job. Part F fills the internal memory, and then the one of `/tmp`, at any of those moments (it needs `unshare -Urm`).
`SIM_INST` runs the same tests on another installer: with that of revision 8 part E fails. Case 36 goes back to 1.2.7
(its installer comes from git, or from `SIM_OLD_INST`) and forward again, with the power cut at any moment.

Covers: from scratch, same version (no writes), no SD, mirror, update with the theme
mounted while preserving state, corrupted payload, first boot without SD, SD without payload,
`SIN_LAUNCHER`, migration of the current development device, and for `derive/`: a player
with the untouched official layouts, an unknown `opt` base (skipped and logged), an unknown
`req` base (refused, nothing changed, not retried), an unknown base with the right file
already installed (kept), an `awk` that fails (the `dd` path gives the same files), a
payload in the old format, and a firmware with the revision 1 installer receiving this
payload; HiBy's settings (`user.ini` emptied, truncated, zeroed, missing, reset to defaults,
another format, a copy that must not be used, a factory reset, region and time zone), the
theme rule, the light-theme bind mounts and the installer's own restart. `HISIM_T` gives the
simulation another folder than `/tmp/hisim` (two runs at once must not share one).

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

- **Revision 9** (current, ByOS 1.2.8): "The card can go away" above. Also:
  - a payload whose installer is newer than the one installed is installed by its own (checked against the list and run
    from memory, `hand_over`). Until now every update was installed by the installer of the version before, so a fix
    of the installer only counted from the next update on;
  - one pass of `md5sum` and `awk` instead of several processes per file: an update of one program runs about 220
    commands instead of about 1500;
  - an installer started from the card (the shell's repair) moves to memory first, so that it does not keep the card open;
  - `mirror_on` stays while an update puts the mirror home in place. It used to go away for about a second, and a running
    shell that looked just then took it for a first start and restarted the player in the middle of the installation
    (VM, 26-12). The shell of 1.2.8 does not do that during an installation either (`first_setup_tick`);
  - exit codes 4 and 5: an update from the Internet that has no room is not tried again with the installer of the
    firmware, which asked for less and could leave it half done, and one that finds another installation running
    waits for it.
- **Revision 8** (never published):
  - the picture of the home screen that HiBy shows behind its own transitions is drawn during the
    installation (`hibyshell --draw-home`, `mirror_draw`; if it fails, the shell draws it after
    starting, as before), so an update never shows the home of the version before and a clean
    installation needs no second start for it;
  - a first installation mounts the card itself at `boot` (`sd_early`: HiBy only mounts it when its
    player starts), installs and unmounts it before the player starts. With HiBy's kernel, which cannot
    compact memory, no 8 MiB block is left then and the installer restarts the player once. No guard is
    running yet at that point, and that restart used to end in `/sbin/reboot`, that is, in a player that
    switched itself off after its first installation (VM 25-12): now the guard just installed does it;
  - an installation that holds the start says so on the screen: the installer writes a percentage in
    `/tmp/hibyos_boot_install` (`splash_on`, `prog`), and `hibyboot` keeps the start animation going, with
    "Installing ByOS" (`usr/share/hibyos/install.png`, made by `theme/installcap.py`) and a bar under it,
    until the file is gone. If the animation had already ended (32 s), the installer starts it again.
    `hibyboot` is part of the firmware: with one made by an older patcher the animation ends as before;
  - after an update found on the card (`late`) the player restarts by itself. `/sbin/reboot` switches
    the R3 II off: the restart goes through `hibyguard`.
- **Revision 7** (ByOS 1.2.7): `boot` first runs `/usr/data/hibymod/kernel/byoskernel.sh boot`
  if that file exists (the ByOS kernel started from RAM, `os/kernel44/ramboot`). No payload carries
  it, so on every other player nothing changes.
- **Revision 6**: revisions 5 of both branches together. ByOS 1.2.6's boot health
  (puts back HiBy's settings, `userini_guard`; respects a light theme the user picked and
  prepares HiBy's light theme, `stock_binds`; does not count its own restarts as failed starts,
  `boot_uncount`) and the players (one folder per player, `ByOS/payload` and `ByOS/payload-r1`,
  refuses a payload of another player, `MODEL`, theme steps per player, see "Players" above).
  The settings guard and the light theme are R3 II only (`UI_GUARD`, `STOCK_MODE`); the R1 gets
  `boot_uncount` and keeps its dark theme forced at every start. Reaches every player through a
  normal update (`sys/`).
- **Revision 5**: two different installers carried this number: the one of ByOS 1.2.6 (boot
  health, R3 II only) and the one of the R1 port (players). Revision 6 replaces both.
- **Revisions 3 and 4**: see the comments of the script (revision 4: one installation at a
  time, `sys/` copied first).
- **Revision 2**: understands `derive/` and writes the revision in `install_failed`.
- **Revision 1** (development firmware only, never published): does not know `derive/`.
  With a payload that has `derive/`, its first attempt stops at the home-view backup and
  is recorded as failed (the start-up goes on; the installation is not complete yet). That
  attempt has already stored the revision 2 installer in `/usr/data/hibymod/sys/`, so the
  next start hands over to it and installs everything. To avoid the extra start, flash a firmware made by
  the current patcher (its installer is revision 2).
