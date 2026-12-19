# ByOS patcher

ByOS cannot redistribute HiBy's firmware. The patcher is a small program that users run
on their own computer to turn **their own copy** of the official HiBy R3 II (2025) firmware
v1.3 (`r3ii_2025.upt`, md5 `0d16d09c1458dd2f2cdaf38d0047917a`) into the ByOS firmware.
It ships only ByOS files (the `overlay/` folder) and the list of changes. No file of the
official firmware is inside it, and no text of one: the few official files that ByOS edits
(two start-up scripts and five screen layouts) are described as a list of edits that the
patcher applies to the copy in the user's own firmware (see "Edits to HiBy's own files").

It needs no external tools, no WSL and no administrator/root rights: it is pure Python
(plus the pure-Python `pycdlib` library), packaged as a single `ByOS-Patcher.exe` for
Windows. The same code runs with `python3` on macOS and Linux.

## Using it

- Windows: drag `r3ii_2025.upt` onto `ByOS-Patcher.exe`, or double-click the .exe and
  drop the file into the window, or run `ByOS-Patcher.exe C:\path\to\r3ii_2025.upt`.
- macOS/Linux: unzip `ByOS-Patcher-<version>-python.zip` and run
  `python3 hibyos_patcher.py /path/to/r3ii_2025.upt` (pycdlib is bundled in `vendor/`).

The result is `ByOS-<version>/r3ii_2025.upt`, next to the input file. The input is never
modified. Any other input file is refused (md5 check) and nothing is written.
Options: `--out-dir DIR` (another output folder), `--no-pause` (Windows: do not wait for
Enter at the end), `--model ID` (your player, see "Players"), `--list-models`, and the
optional ByOS kernel (`--kernel byos`, see below).

## Players (`tools/models.json`)

One table names every player ByOS knows and the exact official firmware a clean install of
each starts from: label, version, date, file, size, MD5, SHA-256, the images' MD5, HiBy's
download links and page, the names that identify the model, the kernel partition size and
how HiBy's recovery starts. The Patcher reads it (`tools/byos_models.py`);
`android/hibyos-install/tools/export_bundle.py` copies it into `bundle.json` ("models",
"model"), so ByOS (Android) and byos-cli / ByOS Desktop use the same data. A player with
`"supported": false` (the HiBy R1 today) is listed as "coming soon" and never installed. A
stock field stays `null` until it is measured on HiBy's own file (the R1 entry now has its
official V2.0 `r1.upt`: size, md5, sha256, images, HiBy's page and Drive link; its date and
BuildTime are still `null`).

What each player gets (`--model`, default `r3ii_2025`; `tools/build.py` has the same rules):

| | R3 II (2025) | R1 |
|---|---|---|
| input / output | `r3ii_2025.upt` v1.3 → `r3ii_2025.upt` | `r1.upt` V2.0 → `r1.upt` |
| overlay | everything | everything except the R3 II artwork: `usr/resource/litegui/**` (theme2/theme3 images, boot animation) and `etc/logo*.jpeg` (`OVERLAY_SKIP`) |
| `vendor_edits.json` | entries without `"models"` and those naming it | only the entries whose `"models"` names `r1`: `S11jpeg_display_shell` and `hiby_player.sh`, byte-identical on both firmwares |
| `TEXT_PATCHES` | all, as before | a patch whose new text is already in the firmware is skipped (V2.0 already has `lyric_color_enable` and `standby` on); a missing original text still stops the build |
| `BIN_PATCHES` | all, as before | only where the file exists (the ES9219 module is R3 II only) |
| rootfs limit | 0x2D00000 × 0.95 | the same (same partition) |

The R1 is refused while `"supported"` is `false`. The R1 alpha (a separate, optional pre-release,
never tested on a real R1) is built with the hidden `--allow-unsupported` flag
(`hibyos_patcher.py --model r1 --allow-unsupported r1.upt`) **and** a typed confirmation: once
the file is recognised as the official R1 V2.0, the Patcher shows the alpha warning and writes
nothing unless the user types `R1 ALPHA AT MY OWN RISK` (case and extra spaces ignored) at the
keyboard. Without a terminal (stdin is not a TTY), an empty answer or any other text it stops
("Nothing was changed"). The hidden `--accept-alpha-risk` skips the typing for automated tests
only. The R3 II path never reaches this code (its output is byte for byte the same).
`python tools/build_patcher.py --alpha-model r1 --alpha-version 0.1.0-alpha` packages the same
Patcher as `ByOS-R1-Patcher-0.1.0-alpha-python.zip` (and `-windows.zip` on Windows) with an R1
README (the warnings, the exact command and the phrase).

Before anything is read the Patcher prints which file it starts from ("HiBy R3 II (2025),
official firmware v1.3 of 2 March 2026 (r3ii_2025.upt, 46,759,936 bytes, md5 …)") and HiBy's
page. A file that is not that one is identified and refused with what it is: not a HiBy
firmware, damaged (an image fails its own md5 chain), a player ByOS does not know, another
player (`--model` given) or a player coming soon, a ByOS build (it carries
`/etc/hibymod_build`), another version, or a changed file. A `.upt` does not name its player
(same header, same image names on the R3 II and the R1): the model and version are read from
`usr/share/web/hostname` and `usr/resource/config.json` inside its root file system.

## Optional ByOS kernel (experimental, not recommended)

`--kernel byos [--kernel-image XIMAGE] --accept-kernel-risk` puts the kernel built by
`os/kernel44/build.sh --profile k4-cpufreq-nodtb` in the `.upt` instead of HiBy's. Without
`--accept-kernel-risk` the warning is shown and the Patcher asks to type "yes" (or refuses when
it cannot ask). The image (`--kernel-image`, or `kernel/<player>/xImage` of a Patcher package
built with `build_patcher.py --kernel-image`) must be a uImage with right CRCs, the stock
image's loader fields (load/entry address, type, name), fit the kernel partition of
`tools/models.json`, carry the version string `Linux version 4.4.94+ (byos@…`, and carry **no
device tree**: an empty 32 KiB slot at the end of its compressed kernel and no FDT blob
anywhere (an image built with a device tree inside is refused).

The device tree comes from the user's own firmware. The Patcher decompresses the stock kernel
of the `.upt` (already md5-checked), takes its built-in DTB, checks it against
`kernel.dtb` of `tools/models.json` (size, md5, sha256: the R3 II (2025) and the R1 stock DTBs
are the same, 15,833 bytes, md5 `e5c1217c3bc7b517bf1152d2bf4b36f0`), writes it into the slot
in place and recomputes the gzip CRC32 and the uImage data and header CRCs, then re-reads the
result. The image keeps its size; the kernel finds the DTB as a raw appended DTB (how this
works: `os/kernel44/README.md`, "Publishable image").

The kernel block of `ota_update.in` gets the new md5/size, the written file is verified
against the intended kernel, and `/etc/hibymod_build` gets a second line:
`kernel=byos 4.4.94+ (byos@k4) #1 PREEMPT … sha256=<published image> dtb_md5=<device tree>`.
Without `--kernel` the output is byte for byte what it was before this option existed. The
kernel is GPL-2.0: its source offer is in `THIRD_PARTY_NOTICES.md`, section 9.

With the ByOS kernel the Patcher also adds the files of `overlay_kernel/`, right after
`overlay/`. Today that is only `etc/init.d/S00bootguard`, the userland half of the kernel's boot
guard: it reports healthy and offers the recovery key. Builds with HiBy's kernel never get it.
In the app bundle these files are `kernel_overlay` (`export_bundle.py`, `Bundle.kt`) and are
applied the same way. Design and VM evidence: `docs/research_bootloader.md` §10–§11.

## How it works

`tools/hibyos_patcher.py`, using `tools/build.py` (the `.upt` code and the patch lists are
shared, not copied), `tools/squashfs.py` and `tools/lzo1x.py`:

1. Checks the md5 of the whole input file.
2. Opens the `.upt` (an ISO 9660 image) and rebuilds the kernel (`xImage`) and root file
   system (`rootfs.squashfs`) images from their 512 KiB chunks, checking every chunk's md5
   chain and the `img_md5`/`img_size` values of `ota_update.in` (same code as `build.py`).
3. Reads the SquashFS 4.0 (LZO) root file system in memory: superblock, id table,
   fragment table, inode and directory tables. Hard links are kept as shared inodes.
4. Applies exactly what `build.py` does:
   - the `overlay/` files (CRLF converted to LF for scripts, `.sh`, `.json`, `.ini`,
     `.view`); new files are 0755 if they start with `#!` or are ELF, else 0644; a
     replaced file keeps its original mode and owner; new folders are 0755 root:root;
     the overlay may replace an official file only when it is an image (our own artwork
     under HiBy's file name); any other official file in `overlay/` aborts the build;
   - the edits of `tools/vendor_edits.json`: each listed official file is checked (size and
     SHA-256), rebuilt with our changes, checked again (size and SHA-256 of the result) and
     put in place with the mode and owner of the official file. If a file is not the
     expected one the patcher stops and writes nothing;
   - `/etc/hibymod_build` with a random build id;
   - `TEXT_PATCHES` and `BIN_PATCHES` from `build.py`, with the same checks (text found
     exactly once, md5 and original bytes of binary files);
   - ownership as `build.py` ends up producing it (it unpacks in a user namespace and
     restores owners with a mksquashfs pseudo file): symlinks and `/` are root:root,
     symlinks are 0777, every other original entry keeps its owner and mode.
5. Writes a new SquashFS image (`tools/squashfs.py`), mksquashfs layout (data, inode table,
   directory table, fragment table, NFS export table, id table; no xattrs; 128 KiB blocks):
   - the compressed data blocks and fragment blocks of untouched files are **copied byte
     for byte** from HiBy's image (only relocated); HiBy's data is never recompressed;
   - new and patched files are compressed with a pure-Python LZO1X-1 compressor
     (`tools/lzo1x.py`); a block is stored uncompressed when compression does not help,
     as mksquashfs does. Identical new files share their data. Files smaller than a block
     go into new fragment blocks;
   - metadata blocks (8 KiB) are LZO compressed too.
6. Checks the size against the rootfs partition limit used by `build.py`
   (95 % of 0x2D00000 bytes).
7. Verifies the new image by reading it back: every entry's type, mode, owner, link target
   and hard links, and the full content of every file (all of ByOS and HiBy's files are
   decompressed and compared by SHA-256 with the intended content).
8. Writes the `.upt` exactly like `build.py` (same chunking, `ota_update.in` changes only
   in the rootfs `img_md5`/`img_size`), to a temporary file, re-reads it like the recovery
   does (md5 chains, sizes, kernel unchanged, rootfs identical to the one built) and only
   then renames it to `r3ii_2025.upt`.

Taking about 10 seconds, it is faster than the Linux build because nothing of HiBy's
data is decompressed and recompressed except for the files being patched (and the
verification pass).

## Edits to HiBy's own files (`tools/vendor_edits.json`)

Seven files of the official firmware are changed in a way that the simple text patches of
`build.py` cannot express: `etc/init.d/S11jpeg_display_shell`, `usr/bin/hiby_player.sh`,
the status bar (`usr/resource/layout/theme2|theme3/topbar/topbar.view`) and the About
screen (`usr/resource/layout/theme2|theme3/hiby_about_dev.view`,
`usr/resource/litegui/theme3/hiby_about_dev.view`). The repository and the patcher do not
contain those files. `tools/vendor_edits.json` holds, for each one, how to rebuild the
ByOS version from the official copy, storing only the text written for ByOS.

Format (version 1; `tools/vendor_edits.py` is the reference implementation and its
docstring repeats this):

```
{"format": 1,
 "files": [
   {"path": "usr/bin/hiby_player.sh",          path in the root file system, no leading "/"
    "stock":  {"size": N, "sha256": "..."},    the official file, as found in the firmware
    "strip_cr": false,                         true: delete every 0x0D byte of the official
                                               file BEFORE applying the ops
    "result": {"size": N, "sha256": "..."},    the file ByOS installs
    "ops": [ {"copy": [offset, length]}        bytes of the official file (after strip_cr)
           | {"add": ["line", "line", ...]}    our text: the lines joined with one
                                               line feed (0x0A) between them, UTF-8
           , ... ],
    "previous": [ {"result": {...}, "ops": [...]}, ... ]     optional
   }, ...]}
```

To apply an entry:

1. read the official file; its size and SHA-256 must be `stock`, otherwise stop (unknown
   firmware, nothing is written);
2. base = those bytes, minus every 0x0D byte when `strip_cr` is true;
3. result = the concatenation, in order, of `base[offset : offset + length]` for each
   `copy` (0 <= offset, length > 0, offset + length <= len(base)) and, for each `add`, of the UTF-8 bytes of
   its lines joined with one line feed (0x0A) between them (no line feed after the last
   one; an empty last string therefore means "the text ends with a line feed");
4. the size and SHA-256 of the result must be `result`, otherwise stop;
5. the result replaces the file; the mode and owner of the official file are kept.

`previous` lists older ByOS versions of the same file (same base, same kind of ops). The
firmware builders ignore it; `tools/make_payload.py` uses it so that a new SD payload can
also update a player whose firmware carries one of those older versions (docs/INSTALLER.md).

Changing one of these files (you need your own unpacked copy of the official root file
system, outside the repository):

```
python tools/vendor_edits.py export --stock ROOTFS     # full files -> out/vendor_files/ (not tracked by git)
#   edit the files in out/vendor_files/
python tools/vendor_edits.py update --stock ROOTFS     # rebuild tools/vendor_edits.json from them
python tools/vendor_edits.py check  --stock ROOTFS     # verify every entry, show the numbers
```

`update --keep-previous` keeps the version being replaced in `previous` (use it when a
released firmware carried it); `update --add PATH` starts editing another official file.
Never commit the exported files: they contain HiBy's text. `check` also prints, per file,
how many bytes are copied from the official file, how many are ours, and the longest run
of stored text that also exists in the official file (15 bytes at most today: short
coincidences such as a path or a JSON key).

A port of the patcher (the Android app) needs `vendor_edits.json`, the five steps above and
the patch lists of `build.py`; it does not need any of the official files.

## Differences from the `build.py` image

The file tree is identical (same files, types, modes, owners, symlinks, hard links and
content; only the random build id differs). The image bytes differ: `build.py` recompresses
everything with mksquashfs (LZO1X-999), the patcher keeps HiBy's original compressed
blocks and uses LZO1X-1 for the new data. The patcher image is about 140 KB bigger
(for 0.6.1: 44,130,304 bytes, 98.4 % of the limit, vs 43,986,944 bytes, 98.1 %).
Data of files replaced by the overlay that lived in a shared fragment block stays in that
block (the block is still used by other files).

## Verification done for 0.6.1

- Reference image built with `tools/build_hibyos.sh` (WSL) and patcher image both
  extracted with `unsquashfs` (liblzo2): zero errors, same 4,830 entries, same type,
  mode, uid/gid, size and symlink target for each, same SHA-256 for all 4,095 files
  (except `/etc/hibymod_build`), same 208 hard link groups. `unsquashfs -s` reports the
  usual LZO, 128 KiB, exportable, no xattrs image.
- Both images mounted read-only with the Linux kernel squashfs driver (WSL2, Linux 6.6):
  identical `find` listing (type, mode, owner, link count, size, link target), identical
  `diff -r` and SHA-256 of every file read through the kernel; no kernel errors.
- `.upt` container: chunk md5 chains, `img_md5`/`img_size`, kernel image identical to
  HiBy's, `ota_config.in`/`ota_v0.ok` identical to the official ones.
- `tools/lzo1x.py` cross-checked against the real liblzo2 on ~3,000 inputs: liblzo2's
  `lzo1x_decompress_safe` decodes all of our streams, and we decode all of liblzo2's
  `lzo1x_1_compress` streams. The decompressor also unpacks all 84 MB of HiBy's rootfs.
- The Windows .exe, Windows Python 3.14 and Linux Python 3.12 (from the python zip)
  produce byte-identical `.upt` files for the same build id (`--build-id`, hidden test
  option) and `SOURCE_DATE_EPOCH` (fixes the ISO 9660 dates).

- After the seven edited official files were removed from `overlay/` and replaced by
  `tools/vendor_edits.json`: each file rebuilt from the official firmware is byte-identical
  to the copy that used to be in `overlay/`, and the patcher produces a byte-identical
  `.upt` (same md5) for the same build id and `SOURCE_DATE_EPOCH`, from the sources, from
  the python zip and from the Windows .exe.

To repeat the comparison after changing the overlay or the patches, build both images and
compare their `unsquashfs -lln` listings and extracted files as above.

## Building the patcher

```
python tools/build_patcher.py [--out DIR]
```

Creates (in `out/patcher/`, not tracked by git) a private venv with PyInstaller and
pycdlib if they are missing, then writes to `out/patcher/` (or `DIR`):

- `ByOS-Patcher.exe` (Windows only) and `ByOS-Patcher-<version>-windows.zip`
  (the .exe, `README.txt` and `licenses/`);
- `ByOS-Patcher-<version>-python.zip`: the patcher modules (`hibyos_patcher.py`,
  `build.py`, `vendor_edits.py`, `squashfs.py`, `lzo1x.py`), `vendor_edits.json`,
  `overlay/`, pycdlib in `vendor/` (LGPL-2.1, license included), a README and `licenses/`.

`licenses/` holds `THIRD_PARTY_NOTICES.md` and the licence texts of the third-party
components inside that package (`tools/notices.py` decides which; the build stops if one
is missing). Publish the two zips, not the bare `ByOS-Patcher.exe`: a single .exe cannot
carry the notices next to it.

`<version>` comes from `overlay/usr/bin/hibymod` (`ByOS 0.6.1` -> `0.6.1`).
