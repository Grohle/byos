# Spotify on the HiBy ("Spohiby", working name): Phase 0

The owner wants a Spotify app on the HiBy that plays your Spotify music and can browse and import your playlists. It should have an iOS-style icon, blue on white, with waves instead of stripes. This document records what was measured, what each mode needs, and what the owner has to decide. Date: 2026-12-15.

**Hard line: Spotify Premium only.**
- No ad blocking and no premium unlock.
- Nothing from "Morphe", ReVanced or xManager-style patching.
- No offline downloads.
- No handling of the audio beyond what librespot already does for a Premium speaker.

## 0. Summary

| Mode | What it is | Verdict |
|---|---|---|
| **A. Spotify Connect speaker** | librespot on the HiBy. You pick "HiBy R3 II" in Spotify on your phone or computer, and the HiBy plays it through its DAC. | **GO to the device trial.** It builds, runs and answers Connect in the VM, at 4.6 MB RSS. Memory, the stock player and one owner decision (§6) are still open. |
| **B. Browse and play on the HiBy** | Your playlists and Liked Songs on the HiBy screen, read through the Web API. "Play" tells Spotify to play that list on the HiBy's own Connect device. | **GO after A.** Needs the user's Client ID (owner decision 15-12) and a token handed over by the companion. |
| **C. Import a playlist into the HiBy library** | Matches the songs of a Spotify playlist against your local files and makes an `.m3u`. The rest is kept as a list of missing songs. No Spotify audio is involved. | **GO.** Same token as B. It shares the matching logic with the companion's import. |
| D. Offline downloads of Spotify songs | — | **NO.** That is DRM circumvention, and the hard line above forbids it. |
| E. Relay on a PC or phone | librespot runs elsewhere and streams to the HiBy. | Fallback only, if the HiBy's memory cannot hold librespot (§5). |

## 1. Building librespot for the HiBy (done, reproducible)

The script `tools/wsl/spotify/build_librespot.sh` (WSL) builds **librespot 0.8.0** (MIT).

| Item | Value |
|---|---|
| Toolchain | Rust nightly 1.102 with `-Z build-std`. A custom target, `tools/wsl/spotify/mipsel-hf-linux-musl.json`, is Rust's `mipsel-unknown-linux-musl` without `+soft-float`; Rust's own target is soft-float, which is ~14× slower for float code on the HiBy. It links through `zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2` (`tools/wsl/spotify/zcc`), the pinned zig the shell already uses. |
| Features | `rustls-tls-webpki-roots` (no OpenSSL), `with-libmdns` (pure-Rust mDNS for Connect), `passthrough-decoder`. No audio backend: `pipe` and `subprocess` only. |
| Result | **6.88 MB** static, hard-float (`readelf -A`: "Hard float (double precision)"), stripped, with `opt-level=z` and fat LTO. Without size optimisation it was 12.9 MB. It runs from the SD card. |
| Patch | `tools/wsl/spotify/patch_librespot.py`: the Connect HTTP server binds `[::]` (dual stack), which a kernel without IPv6 refuses (os error 124). It now falls back to `0.0.0.0`. Our QEMU kernel has no IPv6, and the HiBy's 4.4 kernel may not either. Nothing touches auth, ads or DRM. |
| Glue | `src/spohiby_ogg.c` (66 KB static MIPS, §4), tested by `tests/spohiby_ogg_test.sh`. |

## 2. Measurements in the QEMU harness

Setup:
- `tools/wsl/spotify/vm_run.sh` runs a private copy of the harness, `~/hiby/vm_spot`.
- QEMU flags: `--cpu 24Kf --icount`, profile `coexist`, so MemAvailable is 10 000 kB: what is free on the HiBy with `hiby_player` running.
- Guest script: `tools/wsl/spotify/vm_bench.sh`.
- Test audio: 60 s of 352 kbit/s Ogg Vorbis (libvorbis q9, about Spotify's "Very high" 320 kbit/s).

| Test | Result |
|---|---|
| FPU: 50 M float multiply-adds vs 50 M integer ones (`fpcheck.c`) | 4.37 s vs 3.64 s. **The FPU is real** (kernel emulation would be 10–100× slower), so the timings below are valid. |
| libvorbis decode (what `hiby_player` does with an Ogg file), 60 s of audio | 28.8 s of guest CPU = **7.9× the integer loop** |
| symphonia decode (librespot's own decoder, if it decoded), 60 s | 19.8 s = **5.4× the integer loop**. RSS 2.1 MB. |
| librespot Connect idle (zeroconf, pipe + passthrough), 30 s | **RSS 4.6 MB** (VmHWM 4.66 MB), 4 threads, VmPeak 14.2 MB virtual. ~0.7 s of CPU to start, then ~0. |
| Connect `getInfo` (what a phone asks), from the guest and from the host through a forwarded port | **Answers**: `"remoteName":"HiBy R3 II","deviceType":"Speaker","accountReq":"PREMIUM","statusString":"OK"`. mDNS bound on UDP 5353. |

**Reading the CPU numbers.** The `--icount` clock of this harness runs ~10× slower than a 1 GIPS guest would: the integer loop is ~6 instructions × 50 M, yet it took 3.64 s. So absolute times are meaningless, and only the ratios to the integer loop carry over.
- On the XBurst at ~1.1 GHz, IPC 0.5–1, that loop should take **0.27–0.55 s**.
- Decoding 320 kbit/s Vorbis would then cost about **3.6–7.2 % CPU in `hiby_player`** (libvorbis), or **2.4–5 %** if librespot decoded with symphonia.
- That agrees with `research_mpd_player.md`'s estimate for Ogg/Opus. Decoding is not the problem.
- The first device check is running `fpcheck` there to get the real factor.

**Not measurable here: no Premium account in this environment, and slirp gives no LAN multicast.**
- Login.
- RSS while streaming (fetch buffers, TLS sessions).
- CPU of TLS, AES and network.
- A real phone discovering the HiBy.

My estimate for streaming is +1–2 MB over idle, so **~6–7 MB peak**. The encrypted read-ahead file goes to the SD card with `--tmp-dir` (§4), never to `/tmp` (RAM).

## 3. Memory budget (the real risk)

| Process | Used |
|---|---|
| `hiby_player` | ~12–14 MB |
| `hibyshell` | ~4.5 MB |
| Free with both running | **7–11 MB** |
| librespot | 4.6 MB idle, ~6–7 MB streaming (estimated) |

It may fit, but with 1–4 MB to spare. The rules follow from that:
- **Connect is off by default.** It is switched on in the app or the Control Center. librespot only runs while it is on, and quits after N minutes idle unless "Always visible as a speaker" is on.
- **The shell's `mem_guard` treats librespot like the other helpers.** It is the first thing to stop under pressure, with a toast.
- **If the device measurement says it does not fit, mode E is the fallback.** librespot runs on the PC or phone, and the HiBy receives audio like a radio station through `hibynet radio`, as in `research_youtube_music.md`.

## 4. The audio path

What the stock engine accepts, checked on the device for the Radio (`docs/RADIO.md`):
- It plays **files only**: not URLs, not `/tmp`.
- It follows a file that keeps growing, but stops if it reaches the end.

So:

```
phone/PC Spotify app ──Connect──▶ librespot (on the HiBy)
                                   --passthrough --backend subprocess --device "spohiby_ogg DIR"
                                   --tmp-dir /usr/data/mnt/sd_0/ByOS/cache/spotify/tmp   (encrypted read-ahead, SD)
                                   --cache   /usr/data/hibymod/spotify                    (reusable Connect credentials, 0600)
                                   --onevent <helper>   (track_changed/playing/paused…: NAME, ARTISTS, COVERS, DURATION_MS, POSITION_MS)
                     Ogg Vorbis (one chained stream) ──stdin──▶ spohiby_ogg
                                   DIR/<n>.ogg per track (transient) + DIR/state
shell (spohiby app) ── hands DIR/<n>.ogg to hiby_player as a one-song list (the Radio's growing-file handoff)
```

- **Passthrough** means librespot only fetches and decrypts, as any Premium speaker does, and **`hiby_player` decodes** with its own libvorbis. That saves the 2–5 % CPU and the RAM of decoding twice, and the audio goes through HiBy's DSP, EQ, MSEB and DAC settings.
- **`spohiby_ogg`** splits the chained Ogg stream at each beginning-of-stream page into one file per track, byte for byte.
  - It keeps only the current and the previous track, wipes the folder at start, and never adds anything to the library.
  - The test checks: three tracks fed in random-sized pieces come out byte-exact; it resyncs after junk; a cut stream ends cleanly.
- **Volume:** `--volume-ctrl fixed`. The phone's volume slider is mapped to the player's volume through the settings API from `--onevent volume_changed`, so there is one volume, the HiBy's.
- **Gapless is not possible:** each track is a new one-song list. Expect a short gap, as with Vinyl and Audiobooks.
- **Transport from the HiBy:**
  - Play/pause from the buttons pauses `hiby_player`, and librespot pauses too as the pipe backs up.
  - **Next/previous from the HiBy needs the Web API** (`POST /me/player/next`), so it needs mode B's token. librespot has no local control API in 0.8.
  - With Connect only, next/previous come from the phone.

## 5. Modes in detail

**A. Connect speaker:**
1. The phone's Spotify app finds "HiBy R3 II" by mDNS.
2. It sends an encrypted credential blob to the HiBy: no password, and no Client ID of ours.
3. With `--cache`, the HiBy keeps a reusable credential, so it can reconnect after a reboot.
- What the shell needs:
  - the app (state, now playing, cover from the `COVERS` URL through hibynet);
  - an on/off switch;
  - a `mem_guard` rule.

**B. Browse and play on the HiBy:**
1. The Web API reads `GET /me/playlists`, `/me/tracks` (Liked Songs) and `/playlists/{id}/tracks`.
2. To play, the HiBy calls `PUT /me/player/play` with `device_id` = its own librespot device and the playlist's `context_uri`.
3. Spotify then streams it to the HiBy through mode A. No audio goes through the Web API.
- Scopes: `playlist-read-private`, `playlist-read-collaborative`, `user-library-read`, `user-read-playback-state`, `user-modify-playback-state`.

**C. Import:**
1. The same lists are matched against the HiBy library, by ISRC when the local tag has it, otherwise by normalised title + artist + duration ±3 s, using the `hibymix` database.
2. The matches become an `.m3u`, like the lists `hibymix` already writes.
3. The missing songs go to `Spotify/<list> (faltan).txt` to look for later.
- The companion's import (Windows/Android) uses the same rules, and the code should be shared.

## 6. Owner decisions

1. **The transient decrypted buffer on the SD card (mode A).**
   - The stock engine only plays files, so the track librespot already decrypted lives for a few minutes as a file on the card, then is deleted. Only the current and the previous track exist; nothing is ever added to the library.
   - This is what librespot's own `pipe` backend does when pointed at a file, so it adds no DRM circumvention of our own.
   - But it is audio outside Spotify's player. **Yes or no?** The alternative is librespot decoding and writing straight to ALSA, which needs `hiby_player` to release the DAC. That is unknown, likely no.
2. **Name.** Spotify's Developer Policy says an app's name must not begin with "Spot" or be confusingly similar in sound or spelling to Spotify. "Spohiby" starts with "Spo" and echoes "Spotify". **Proposed:** **Ondas** (matches the waves icon), **Marea**, **Eco**.
   - Inside the app, "Spotify Connect" and "Spotify" can name the service (nominative use).
   - Spotify's logo and attribution rules apply wherever we show their content (covers, metadata). The mock-ups show no Spotify logo.
3. **Domain for the QR link** (`byos.link` in the mock-up is a placeholder). It is a small HTTPS page that opens the ByOS app, or Desktop, with the pairing data. A plain `byos://` custom scheme also works for Android without a domain, but not from a desktop browser.
4. **Accept the account risk.** librespot is not an official Spotify client. Spotify's terms forbid unauthorised clients, though spotifyd, raspotify, Volumio and moOde have used librespot for years with Premium accounts. **This must be said plainly in the app and the docs.**
5. **Policy check on importing** (mode C). The Developer Policy restricts moving Spotify content to other services. A personal, local `.m3u` that matches files you already own is a different case, but read the current policy text before release. I could not confirm the exact clause from here.

## 7. Credentials: what was decided and the flows that are ready

**Owner decision 15-12: each user brings their own Spotify developer app Client ID.**
- **Why:** since February 2026, Development Mode requires a Premium account on the developer app and allows 5 users per app. Since May 2025, extended quota is only granted to organisations, and secondary sources say with ≥250k monthly users. A shared ByOS Client ID would therefore serve at most a handful of testers.
- **Steps for the user** (they appear in the "no Client ID" screen):
  1. developer.spotify.com › Dashboard › Create app.
  2. Redirect URIs: whatever the companion documents (its loopback, e.g. `http://127.0.0.1:<port>/callback`, and the Android scheme).
  3. Web API.
  4. Copy the Client ID.
  5. Paste it in ByOS Desktop or the Android app › Spotify.
- **Connect (mode A) needs none of this.**

**Token handoff (companion → HiBy):**
1. The companion runs Authorization Code + PKCE with the user's Client ID.
2. It sends the HiBy `{client_id, refresh_token, scope, account}` over the existing ByOS sync channel. The Companion-sync fork documents the handoff; this fork has not seen that code.
3. The HiBy refreshes the token itself: `POST https://accounts.spotify.com/api/token` with `grant_type=refresh_token&refresh_token=…&client_id=…`, through `hibynet`. PKCE needs no secret.
4. Refresh tokens rotate, so the new one is stored atomically in `/usr/data/hibymod/spotify/token` (0600).

**QR flow on the HiBy (written, mock-up `06_conectar_qr`), for when the device is connected:**
1. The HiBy shows a QR with `https://byos.link/s?h=<hiby id>&p=<6-digit PIN>` and the PIN in large digits.
2. The phone opens the ByOS app through the App Link, or Desktop opens the same URL. The user signs in to Spotify there; the password never touches the HiBy.
3. The companion pushes the token to the HiBy that matches `h`.
4. The HiBy accepts only if the PIN matches.

Why not sign in on the HiBy directly:
- Spotify only accepts HTTPS redirect URIs (loopback excepted), so a `http://<HiBy LAN IP>/callback` is refused.
- Spotify has no device-code grant.

**Built-in ByOS Client ID (ready for later, never committed):**
- If `C:/Users/alber/.hibyos/spotify_client_id.txt` exists, the release scripts generate a header (gitignored), and the app uses it when the user has none. This is the same pattern as the OTA and Last.fm keys.
- It only makes sense if ByOS ever gets extended quota.

## 8. Device test plan (in order; nothing here was run on the device)

1. **CPU factor and memory baseline:**
   - Copy `librespot`, `spohiby_ogg` and `fpcheck` (from `~/spot/out`) to `/usr/data/mnt/sd_0/ByOS/spotify/`.
   - Run `./fpcheck`. Its integer time gives the real CPU factor for §2.
   - Check `free` with `hiby_player` running.
2. **Connect, discovery only:**
   - Run: `TMPDIR=… ./librespot -n "HiBy R3 II" --device-type speaker -b 320 --passthrough --backend subprocess --device "./spohiby_ogg /usr/data/mnt/sd_0/ByOS/cache/spotify/play" --tmp-dir /usr/data/mnt/sd_0/ByOS/cache/spotify/tmp --cache /usr/data/hibymod/spotify --volume-ctrl fixed -v`
   - Does the HiBy appear in the phone's device list? Does `[::]` fail there too (the patch covers it)?
3. **Play from the phone:**
   - `VmHWM` and `VmRSS` of librespot every 10 s, with `hiby_player` running.
   - `top` CPU of librespot and of `hiby_player`.
   - Files appearing in `…/play/` and `state`.
4. **Hand `…/play/1.ogg` to `hiby_player` as a one-song list** (the Radio's handoff):
   - Does it play a growing Ogg file? How much lead does it need? (The Radio needs 15 s for MP3.)
   - Does it seek?
5. **Under memory pressure** (open Music, Books, the store): does anything get killed? Which one?
6. **Next track from the phone:** a new file, a new list, and how long the gap is.
7. **Web API, once the companion handoff exists:** `GET /me/playlists`, then `PUT /me/player/play` to the HiBy's `device_id`.

## 9. Plan after the device checks

| Step | Work |
|---|---|
| P1 | Steps 1–6 above. Go or no-go on memory. Tune the lead time. |
| P2 | App: Connect on/off, now playing (`--onevent` → state file → shell), cover via hibynet, volume mapping, `mem_guard` rule, 13 languages (rows to a `src/lang/` table), launcher entry and icon (already in `theme/launcher_icons.js` as `spohiby`, `.ov` in `shell/icons/`). |
| P3 | Web API with the handed-over token: lists, Liked Songs, play on the HiBy, next/previous from the HiBy, the QR pairing sheet. |
| P4 | Import (mode C) sharing the matcher with the companion. Spotify attribution on content screens. Docs and the user-facing risk note. |

## 10. Files

| Path | What |
|---|---|
| `tools/wsl/spotify/build_librespot.sh` | Builds `~/spot/out/{librespot,vbench,fpcheck}` |
| `tools/wsl/spotify/mipsel-hf-linux-musl.json`, `zcc`, `zar` | Hard-float musl Rust target and zig wrappers |
| `tools/wsl/spotify/patch_librespot.py` | IPv4 fallback for the Connect server |
| `tools/wsl/spotify/vbench/` | Vorbis decode benchmark (symphonia) |
| `tools/wsl/spotify/fpcheck.c` | FPU check / CPU calibration |
| `tools/wsl/spotify/vm_run.sh`, `vm_bench.sh` | VM measurements (private `~/hiby/vm_spot`) |
| `src/spohiby_ogg.c`, `tests/spohiby_ogg_test.sh` | Chained-Ogg splitter (prototype, tested) |
| `src/spohiby.inc.c` | App drawing (render-only prototype, not wired into the launcher) |
| `tests/spohiby_render.c`, `.sh` | Mock-ups → `out/sims/spohiby/` |
| `theme/launcher_icons.js` (`ICONS.spohiby`), `shell/icons/spohiby_{48,56,64}.ov` | Icon: three blue waves on a white squircle |

Sources:
- [Updating the Criteria for Web API Extended Access (2025-04-15)](https://developer.spotify.com/blog/2025-04-15-updating-the-criteria-for-web-api-extended-access)
- [Update on Developer Access and Platform Security (2026-02-06)](https://developer.spotify.com/blog/2026-02-06-update-on-developer-access-and-platform-security)
- [Web API quota updates for Development Mode (2026-07-23)](https://developer.spotify.com/blog/2026-07-23-web-api-quota-updates)
- [Quota modes](https://developer.spotify.com/documentation/web-api/concepts/quota-modes)
- [Spotify Developer Policy](https://developer.spotify.com/policy/)
- [Design & Branding Guidelines](https://developer.spotify.com/design/)
- [librespot](https://github.com/librespot-org/librespot)
- [librespot releases](https://github.com/librespot-org/librespot/releases)
