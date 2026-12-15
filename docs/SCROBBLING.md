# Scrobbling: Last.fm and ListenBrainz

ByOS sends what you play on the HiBy to Last.fm and/or ListenBrainz. It keeps the plays while
there is no Wi-Fi and sends them later. Settings > Scrobbling.

Code: `src/scrobble_core.inc.c` (rules, queue, both services, worker thread),
`src/scrobble_ui.inc.c` (the Settings pages), `src/lang/scrob_tr.inc.c` (13 languages),
`hibynet req` (HTTPS, `src/hibynet.c`). Ideas from Sonix (sonix-os.dev, GPL-3.0); no code taken.

## What is scrobbled

- Tracks that `hiby_player` plays from files (the library's own record of the open file, or
  `/proc`), **with title and artist in the tags**. Untagged files are skipped: the file name and
  folder guesses would pollute the profile.
- Not scrobbled: radio (its recordings live in `ByOS/cache/radio`), anything else under
  `ByOS/cache`, and Tidal/Qobuz (HiBy's own apps; the shell does not see what they play).
  Vinyl downloads are tagged files on the card, so they are scrobbled.
- Rule (Last.fm's, used for both): the track lasts more than 30 s and has really been listened
  to for half its length or 4 minutes, whichever comes first. Listening time is wall time while
  playing; pauses and seeks do not count. A repeat counts again. "Now playing" goes out after 2 s.
- The timestamp is the HiBy's clock when the track started. If the clock is wrong, Last.fm
  ignores old plays; they show as "Rejected" in Recent Plays.

## Queue

`/usr/data/hibymod/scrobble.q`, one line per play:
`ts \t duration_s \t LastfmState \t ListenBrainzState \t artist \t title \t album`, state
`P` pending, `S` sent, `X` rejected by the service, `-` not for that service. Appends only; the
worker rewrites the file after each batch, streaming, with constant memory. It keeps at most
2000 pending plays, dropping the oldest first, and the last 60 finished ones for Recent Plays.
Batches of 50 go out when there is a default route, with exponential backoff (30 s up to 30 min).
"Send now" resets the backoff.

## Last.fm

### The key: own key now, the ByOS key later (owner, 15-12)

Last.fm needs an API account (a key and a shared secret) for any app. There are two sources:

1. **The user's own key** (today's path). Settings > Scrobbling > Last.fm > *Use My Own API Key*
   shows a QR to `https://www.last.fm/api/account/create`, the steps, and two fields (API key,
   shared secret) typed with the ByOS keyboard. They are stored in
   `/usr/data/hibymod/lastfm_api.txt`, mode 0600, as two lines: the key, then the secret
   (32 hex characters each). **ByOS Desktop can write that same file** (e.g. over ByOS Sync);
   the Last.fm page re-reads it every time it opens.
2. **The ByOS key, built in**: `src/lastfm_keys.h`, generated at build time by
   `tools/lastfm_keys.py` from a file outside the repository and never committed
   (`.gitignore`). `tools/wsl/zbuild_shell.sh` runs it before compiling. When a build includes
   it, the page simply offers *Connect to Last.fm*; the own-key page becomes optional.

If both exist, the user's key wins. A switch, *Use the ByOS Key*, goes back to the built-in one.
A Last.fm session belongs to one API key, so changing key signs the account out. The user then
connects again; pending plays are kept.

What a user fills in at last.fm/api/account/create (signed in to Last.fm):

| Field | What to put |
|---|---|
| Contact email | their email (pre-filled) |
| Application name | `ByOS` (anything) |
| Application description | anything, e.g. "Scrobbling from my HiBy" |
| Callback URL | empty |
| Application homepage | empty |

After *Submit* the page shows **API key** and **Shared secret**: those two go into ByOS.

### What the owner does for the ByOS key (when wanted)

1. Signed in to the ByOS Last.fm account, open https://www.last.fm/api/account/create and fill
   in: application name `ByOS`, description "ByOS for HiBy music players: scrobbling",
   callback URL empty, homepage `https://github.com/Grohle/hibyos`.
2. Copy **API key** and **Shared secret** into `C:/Users/alber/.hibyos/lastfm_api.txt`, two
   lines, nothing else. The OTA signing key lives in the same folder.
3. Build as usual. `tools/lastfm_keys.py` (called by `zbuild_shell.sh`) writes
   `src/lastfm_keys.h`; `tools/make_payload.py` warns when a payload is built without it.

A key built into a binary can be extracted from it. This is the norm for open desktop
scrobblers, and Last.fm's terms accept it for non-commercial apps. If the key is ever abused,
Last.fm disables that one key; users with their own key are unaffected.

### Sign-in (both keys)

This is the desktop flow: no password ever goes through the HiBy.

1. `auth.getToken` (signed).
2. A QR with `https://www.last.fm/api/auth/?api_key=KEY&token=TOKEN`. The user scans it,
   signs in on the phone and allows access.
3. `auth.getSession` every 3 s while the page is on screen. Error 14 means "not yet". The page
   gives up after 10 minutes or once it has left the screen.
4. Only the session key, the user name and which API key it belongs to are stored, in
   `/usr/data/hibymod/scrobble.conf` (0600).

Every call carries `api_sig`, the md5 of the parameters sorted by name, name followed by value,
in UTF-8, then the secret. `track.scrobble` sends up to 50 plays per POST, and each play's
`ignoredMessage` code marks it `S` or `X`. Error 9 (invalid session) signs out and asks to
reconnect. Errors 10 and 26 mean the key is bad or suspended. Other failures back off.

`track.love` (the favourite heart) is not wired yet.

## ListenBrainz

The user token comes from https://listenbrainz.org/settings/. The page shows a QR to it. The
token is typed with the ByOS keyboard; spaces and line breaks are ignored. It is checked with
`GET /1/validate-token` (`Authorization: Token …`). Plays go out as `submit-listens`:

| `listen_type` | Used for |
|---|---|
| `import` | batches of up to 50 |
| `single` | one play |
| `playing_now` | "now playing" |

Each play carries `media_player`/`submission_client` = ByOS and `duration_ms`. A 400 on a batch
switches to one play at a time, to find the play the service refuses (`X`). A 401 clears the
token.

## Tests (PC, no device)

- `bash tests/scrobble_test.sh` runs:
  - md5 and `api_sig` vectors;
  - the play rules: half or 4 min, pauses, seeks, short tracks, repeats, untagged files, radio;
  - queue limits and compaction;
  - the two keys: the user's wins, switching back, a key change drops the session, a file
    written by Desktop is picked up;
  - end to end through `hibynet` (x86) against `tests/scrobble_fake.py`, which checks
    signatures, POST, headers and JSON like the real services. It covers the QR sign-in with two
    "not yet" polls, a wrong and then a right ListenBrainz token, a batch with one ignored play,
    UTF-8 and quotes, ListenBrainz down, and an invalid session.
- `bash tests/scrobble_render.sh` renders every screen to `out/sims/scrobbling/` with the shell's
  real page renderer. It fails if a text is cut (es/en/fr; `SCR_ALL=1` for all 13 languages) or
  a translation row is empty or has different `%` formats.

## Device test plan

1. Install the shell **and** `hibynet`; the new `req` command is needed.
2. **Own key.** Settings > Scrobbling > Last.fm > Use My Own API Key. Scan the QR, create the API
   account, then type the key and the secret.
3. **Sign in.** Connect to Last.fm, scan, allow. The page turns to "Connected as …" by itself;
   `shell.log` shows `scrobble: Last.fm conectado`.
4. **Scrobble.** Play a tagged FLAC past half. `scrobble: …` then `Last.fm acepto 1` must appear
   in the log, and the play must show on last.fm within a minute. "Now playing" should appear on
   the profile after about 2 s.
5. **Offline.** With Wi-Fi off, play 3 tracks. Settings shows 3 pending. Turn Wi-Fi on and use
   "Send now": they must arrive with their original times.
6. **ListenBrainz.** Enter the token and repeat steps 4 and 5.
7. **Exclusions.** Radio and an untagged file must not appear.
