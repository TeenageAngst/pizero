# Pi Zero W — Y2K Desktop

A Bryce/Y2K-styled 3D desktop scene for a Raspberry Pi Zero W, presented as a
**KMS scanout** directly to HDMI (no X11, no compositor): GLES2 via
GBM/EGL on the VideoCore IV, rendered into buffers that are page-flipped
straight onto the display's primary plane.

**Status: working** (first desktop this Pi has ever shown — Dec 2026).
See `STATUS.md` for the full current state, hard-won mechanics, and open
questions. This README is the map.

## Layout

| Path | What |
|---|---|
| `scene.c` | The desktop. All-in-one renderer + KMS scanout presenter. |
| `ui.h` | Label/UI helpers, desktop orb selection, MUSIC panel, WireGuard app (panel/peer detail/config editor, batched text, EXIT cone, dark app mode). |
| `wg.h` | Pure WireGuard domain logic: config/dump parsing, model merge, formatters, raw editor buffer. |
| `wgctl.h` | POSIX WireGuard controller: toggle, refresh, atomic save/apply/rollback. |
| `term.h` | PTY + libvterm terminal core (no GL): spawn as `carl`, output pump, evdev key translation. |
| `termdraw.h` | Terminal cell renderer: one shader, one dynamic VBO on the terminal cube face. |
| `keymap.h` | Pure US-QWERTY evdev key mapping (host-testable). |
| `font_data.h`, `labels_data.h` | Generated font/label texture data (build inputs); labels are MUSIC / WIREGUARD / TERMINAL. |
| `genfont.py`, `genlabels.py` | Regenerate the above (PIL + Windows fonts). |
| `font_atlas.png` | Output/reference for the font atlas. |
| `tests/` | Host tests (`test_keymap`, `wg_test`), Pi smoke tests (terminal, `wgctl_smoke`), font atlas check. |
| `y2k-desktop.service` | systemd unit: autostart the desktop at boot. |
| `wifi-watchdog.sh/.service` | Reboots the Pi if wlan0 is dark 3x20s (self-heal). |
| `install-heal.sh` | One-shot Pi setup: binary, watchdog, service, kernel.panic=10. |
| `fix.sh` | Persistent WiFi power-save disable + boot trim. |
| `check_pi.sh` | Post-mortem: why did the Pi die? |
| `bootwatch.sh/.service` | Boot-time process-tree snapshot (tmpfs log). |
| `find_pi.ps1`, `wait_pi.ps1`, `grab.ps1` | PC-side helpers: find/wait for the Pi, dump state. |
| `field-test.sh` | Staged on-Pi test script (stop service, run, dump DRM state). |
| `egltest.c` | Headless EGL/GLES2 de-risk probe (GPU diagnostics). |
| `tracks/*.wav` | Audio assets. |

## Build (on the Pi)

```sh
sudo apt-get install -y libvterm-dev    # one-time: terminal VT engine
cd ~/src
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c \
    -o /usr/local/bin/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil
```

`-DW`/`-DH` default to 640x360 — **always pass them** (a mismatched build
fails SetCrtc with ENOSPC or presents wrong-sized planes). The deployed
service renders 1280x720 and the plane scales it onto the live 1080p CRTC
(see `y2k-desktop.service`). `-O2 -ffast-math` is the Phase-7 build line
(measured: GPU-bound, -O0 vs -O2 delta was 0 at baseline; kept -O2 as the
conventional default).

## Run / manage

```sh
sudo systemctl start y2k-desktop     # or: stop / restart / status
journalctl -u y2k-desktop -b         # honest logging: setcrtc/setplane verdicts
```

The service runs `--scanout --nosetcrtc`: it **borrows fbcon's active CRTC
and presents via `drmModeSetPlane`** (plane-only atomic). Do NOT use plain
`--scanout` (drmModeSetCrtc) while fbcon owns the display — on kernel
6.18+rpt that modeset parks the HDMI pixel clock and the TV goes NO INPUT.
Full root-cause writeup in `STATUS.md`.

## Terminal

Select **TERMINAL** on the desktop and press Enter (or Space): the camera flies
in (~0.45 s), the cube settles face-on, and an 80x24 bash prompt appears. The
shell runs as user `carl` on a real PTY with `TERM=xterm-256color`, so `htop`,
`nano`, `less`, tab completion, history, arrows, Ctrl keys and shifted symbols
all work. Esc is passed through to the running program.

Leave the terminal with **Super** or **Ctrl+Alt+Q**; the camera flies back out
and the session stays alive for the next visit (your cwd and running jobs are
preserved). Exiting the shell (`exit` or Ctrl+D) zooms out automatically; the
next Enter on TERMINAL starts a fresh shell. While the terminal is open the
keyboard devices are grabbed (`EVIOCGRAB`) so VT switches and Ctrl+Alt+Del do
not steal the display.

`scene.c --term` opens the session directly into the terminal camera pose and
renders offscreen (use with `--frames N --fps_ms 5` for deterministic captures).
The font atlas includes box-drawing and block glyphs (U+2500-259F); regenerate
it with `python genfont.py` (needs Cascadia Mono alongside Consolas).

## WireGuard

Select **WIREGUARD** on the desktop (middle orb, formerly MAIL) and press Enter
to open the tunnel panel for `wg0`. Up/Down selects a peer, Enter opens peer
details, the bottom **EXIT** item (or Esc) closes the panel, T toggles the
tunnel persistently (`systemctl enable wg-quick@wg0` + `restart` to bring it
UP; `systemctl disable --now wg-quick@wg0` to bring it DOWN), E opens the raw
config editor. Hint line: `UP/DN SELECT  ENTER OPEN  T TOGGLE  E EDIT  ESC
CLOSE`. Esc in the panel asks `EXIT WIREGUARD?` first (`ENTER EXIT  ESC STAY`)
so a stray Esc cannot close the app.

**Full-screen app mode:** while the app is open (panel, peer detail, or
editor) the 3D desktop scene is paused and the app is drawn over a dark navy
backdrop; Esc/EXIT returns to the desktop, which resumes where wall-clock time
says it should be. The main panel's EXIT button is a gently spinning mint-green
cone, selectable with Up/Down after the last peer (with no peers it is the only
item) and it stays selected across refreshes. All UI text is batched into one
draw call per frame; the panel redraws continuously (~30 fps, so the cone
spins) while peer detail and the editor redraw on demand (input, status
changes, the 2 s refresh, or the clock second) and idle on a short input poll.

The panel shows tunnel state (UP/DOWN/transitioning), interface address/port,
the public endpoint clients need (`ENDPOINT <public IP>:<port>` — the public IP
is fetched from an echo service while the panel is open and retried after 10 s
if the query fails), server public key, and peers (name from the first
`#`/`;` comment in each `[Peer]` block, else the short public key; allowed IPs,
last handshake, rx/tx).
While open and UP it refreshes from `wg show all dump` every 2 s. Peer details
show the full public key, allowed IPs, endpoint, handshake, transfer,
keepalive, and preshared key set/none. Private and preshared key **values** are
never shown in the panel, detail view, or status/error messages.

### Config editor

E opens `/etc/wireguard/wg0.conf` as raw text in a 10-row x 80-column viewport
with scrolling and an amber block caret (the raw file, including key lines, is
shown so it can be edited verbatim).

- Type US-QWERTY text; Enter newline; Backspace/Delete; arrows, Home/End,
  PageUp/PageDown; Tab is a no-op.
- **Ctrl+S** validates (`wg-quick strip` on a temp copy), saves, and applies.
  While the tunnel is UP the unit is restarted and the previous config is
  rolled back if that fails; while DOWN the config is saved and starts on the
  next UP. Status reports `SAVED (STARTS ON UP)`, `SAVED + APPLIED`,
  `CONFIG INVALID: ...`, `APPLY FAILED - REVERTED: ...` or `REVERT FAILED`.
- **Esc** goes back; with unsaved changes the first Esc warns
  `UNSAVED - ESC AGAIN TO DISCARD` and a second Esc discards; any other key
  clears the warning.
- Caps: 128 lines, 159 characters per line, 16 KiB serialized; exceeding them
  is refused without touching the file.
- Files: previous config is backed up to `wg0.conf.bak`; the candidate is
  written as `.wg0.tmp.conf` (the name must end in `.conf` for `wg-quick`),
  mode 0600. Only one external command runs at a time.

Offscreen renders: `scene.c --open 2` (panel), `--open 3` (peer detail),
`--open 4` (editor) render the dark full-screen app view, with `--frames N
--fps_ms 5` (run as root to read the 0600 config). Render lock-in:
`sudo sh tests/wg_render_smoke.sh` builds from source, captures desktop /
MUSIC / panel (endpoint pending + resolved) / detail / editor / cone-spin
pairs / Esc-confirm (KEY_ESC injected via `tests/key_inject.c`, fired 8 s in
so the scene's input fds are open by then), and checks pixels with
`tests/check_wg_ppm.py`.

## Health checks

```sh
# pixel clock alive?  (148500000 = good, 2000 = dead)
sudo cat /sys/kernel/debug/dri/0/state | grep tmds_char_rate
# who owns the primary plane? (should be scene720, format XR24)
sudo cat /sys/kernel/debug/dri/0/state | sed -n '/plane\[86\]/,/crtc-pos/p'
```

## Recovery if the display dies

```sh
sudo systemctl stop y2k-desktop   # login console comes back (TMDS-proven good)
```

## Repo history note

Debug artifacts (~50 A/B render PNGs, stale state dumps, superseded
prototypes `desktop.c`/`raytest.c`) were purged 2026-12-19. Everything
removed remains in git history — restore any file with:
`git checkout a89cb03 -- <path>`.
