# DAC app (tube amp)

The home screen app **DAC** (`src/dacamp.inc.c`, launcher id `dac`) is ByOS's USB DAC mode drawn as a
vacuum-tube amplifier. It replaces the old "DAC USB" shortcut, which only opened Settings > USB
(that page still exists, and long-pressing the DAC tile in Control Center still opens it).

## Screen

| Part | What it shows | Source |
|---|---|---|
| Title and pill | Off, Waiting for USB, No USB data (charger), Connected, Playing, Switching… | `usbmode` (API `'S'`), `/sys/class/power_supply/usb/online`, UDC state |
| Help line | What to do next, up to two lines | same |
| Four tubes | Filaments warm up in ~3 s when DAC mode is on (dark red → orange) and cool down when off | `usbmode == 0` |
| Nixie readout | Sample rate in kHz (`44.1`, `192.0`) or the DSD multiple (`128` + "DSD") and the bit depth | `hm_state.pcm_rate`, `pcm_fmt` (new), DoP flag |
| Two VU meters | Needles with VU ballistics (2nd order, ~300 ms), peak LED when the signal touches 0 dBFS | `hm_state.vu_l / vu_r` (new: peak of each PCM write, measured by the library only while the app asks) |
| Gain knob | Low / High (disabled with line out) | `ps_v[PS_GAIN]` |
| Power switch | DAC mode on (usbmode 0) / off (usbmode 1, storage), with confirmation when the cable is in | `ps_apply_f(PS_USB, HS_FORCE)`, like Settings > USB |
| Filter knob | ES9219 digital filter (7 shapes with the patched module, else 2); full name in a toast | `amixer` (in a thread) |

Nothing is animated without a signal: with no level data (DSD, an older library) the needles rest.

## Drawing and cost

The static scene (background, chassis, tubes, nixie housings, VU faces) is drawn once on open into
`img_under`, with an 8-bit light mask (filaments and VU lamps). When the warmth changes, `img_app` =
scene + light ramp; each frame only restores and redraws what moves and calls `present_rows`.
Own memory: the light mask (92 KB) and the nixie digit masks (28 KB), both freed on exit.

PC numbers (`bash tests/dacamp_render.sh`): static scene 2.3 ms once, warm-up compose 0.12 ms,
full dynamic draw 0.8 ms, needle-only frame 0.02 ms. Expect roughly ×10 on the device.

## Simulations

`bash tests/dacamp_render.sh` (WSL) renders every state to `out/dacamp_render/` with the real
drawing code, checks the 13 languages for cut texts and the `lang/dac_tr.inc.c` table.

## Device checks still to do

1. Open the app with DAC mode off and on (no warm-up when already on); check `disp.log`/shell log
   lines `dac: abierta…` and `dac: pintado medio…`.
2. Power switch without cable: usbmode flips, tubes warm/cool. With a computer attached: the
   confirmation, then the computer sees the audio device (ADB over USB drops: use Wi-Fi ADB).
3. Play 44.1/16, 96/24, 192/24 and DSD (native and DoP) from the computer: nixies and bits. If the
   player always opens the codec as S32, "32 bit" is what the DAC receives; that is the truth to show.
4. VU needles move with the music (needs the new `hibymod_disp.so`); silence rests them.
5. Charger only: pill "No USB data". Check `/sys/class/udc/*/state` exists (else the app falls back
   to the cable state and shows "Connected" on a charger).
6. HiBy's own USB screen on plug-in: with the computer attached in DAC mode, note which `.view` /
   `.dlg` appears in `vlog` (shell `hibyctl` / state dump). It is not replaced yet; the plan is a
   ByOS sheet (Charge only / Files / DAC → opens this app) keyed on that view name, like `syspop`.
