# Y2K Desktop Terminal — Design

**Date:** 2026-12-20
**Branch:** `feat/desktop-app` (cut from `main`)
**Status:** approved

## Intent

Replace the TERMINAL placeholder with a fully usable interactive Linux terminal on the Pi Zero W Y2K desktop. Pressing Enter on the TERMINAL icon flies the camera in to the terminal cube; the cube's face becomes the terminal screen; leaving flies back out to the desktop. It must keep the Y2K aesthetic and must not hurt the desktop's existing performance.

## Context (what exists today)

- `scene.c` (~1035 lines) is the whole desktop: GLES2 renderer + KMS scanout, no window system. `ui.h` is the in-scene UI.
- Three chrome icons: MUSIC (torus), MAIL (small orb), TERMINAL (cube `m_box`, unit 1×1×1) at `lx=(i-1)*2.8`, `ly=1.7+0.08·sin(1.5t+i)`, `z=4.6`; each spins `ry=t*0.6+i*0.7`; terminal cube has X-tilt 0.45 (`scene.c:438-440`). Left/Right selects, Enter/Space opens (`ui_key`).
- `ui_state==4` is placeholder: local echo into `tbuf[18][77]`, hint "pty shell: stage 2". States 1=MUSIC, 2=MAIL inbox, 3=mail view.
- Text: atlas 192×120, 95 ASCII glyphs (32..126), 12×20 cells, 1-bit alpha (`genfont.py` → `font_data.h`); drawn via `ui_text`/`lblP` (one uniform color per draw, `scene.c:415-416`).
- Input: `/dev/input/event*` nonblocking, polled once per frame (`scene.c:822-833`); `ui_key` drops releases, no modifiers; `ui_keychar` has lowercase/digits/few punctuation only — no shifted symbols, Tab, arrows.
- Camera fixed: eye (0,2.6,11) → ctr (0,1.8,0), fov 55°, `view` computed once (`scene.c:734-737`). Baked static-view assumptions: T4 sky texture, env silhouettes, water reflections.
- Perf (Phase 7, deployed): 30fps sustained, 2-vblank cadence (33.3ms); render ~21.4ms, CPU 4.4ms; GPU-bound. A frame skipping the world costs almost nothing.
- Pi: armv6l, Raspbian trixie; `libvterm-dev 0.3.3-3` in apt (not installed); bash/htop/less/nano installed; service runs as root, `carl` (uid 1000) has passwordless sudo.

## Goals

1. Real shell on a PTY as **carl**: interactive bash, line editing, history, Tab completion, Ctrl+C/D/L/Z.
2. Full-screen programs work: htop, nano, less — alt screen, cursor addressing, erase, SGR colors (16/256/RGB), bold/underline/reverse, cursor show/hide/shape, application cursor keys; box-drawing/block glyphs render.
3. Enter on TERMINAL → ~0.45s camera fly-in (cube eases flat and face-on) → terminal mode: cube face is the screen, world not drawn. Leave chord or shell exit → fly back out; desktop resumes unchanged.
4. Terminal mode targets 60fps (measure; 30 acceptable). Desktop fps unchanged (~30).
5. Aesthetic: warm CRT palette on dark in the Y2K scene, existing Consolas glyphs, chrome cube as frame.

## Non-goals (v1)

Mouse, selection, clipboard (OSC 52 no-op); scrollback view (hooks exist, stage 2); grid resizing (fixed 80×24); wide/CJK/combining glyphs; italic/blink/strike rendering (ignored); MUSIC/MAIL changes; any dependency beyond libvterm; no X11/compositor/kernel-console terminal.

## Approaches (chosen)

- **Presentation:** cube zoom-in with world skipped in terminal mode (chosen) vs flat panel over live scene (rejected: no cube, pays for world while typing) vs flat panel/world skipped (folded into chosen: terminal mode is that plus cube and camera move).
- **VT engine:** libvterm 0.3.3 via apt (chosen — parser+state+screen, cells/attrs/colors, alt screen, cursor props, damage callbacks, scrollback hooks, keyboard encoder) vs hand-rolled subset (rejected: full-screen edge-case tail) vs kernel VT/fbterm/kmscon (rejected: display ownership conflicts).

## Design

### A. Files & boundaries

- **`term.h`** (new, header-only like `ui.h`, included by `scene.c`): terminal core. libvterm/screen setup; forkpty session; nonblocking PTY pump; output callback → PTY writes (pending buffer on EAGAIN); child reap/respawn; `term_key(code,value)`; session state (vterm pointers, pty fd, pid, modifiers, dirty flag). The GL renderer is split out to `termdraw.h` (keeps the PTY core testable without GL).
- **`termdraw.h`** (new): terminal cell renderer — per-vertex-color text program, dynamic VBO, bg/glyph/underline/cursor quads, cursor blink.
- **`keymap.h`** (new): pure evdev (US QWERTY) → terminal key translation + modifier tracking; host-testable without libvterm.
- **`ui.h`**: delete state-4 placeholder; Enter on TERMINAL triggers zoom-in. MUSIC/MAIL unchanged.
- **`scene.c`**: presentation state machine (`DESK / ZOOM_IN / TERM / ZOOM_OUT`) + clock; camera interpolation during zooms; draw dispatch; key routing; `term_pump()` every frame while a session exists; keyboard grab in TERM.
- **`genfont.py` → `font_data.h`**: add box drawing U+2500–257F (128) and blocks U+2580–259F (32) after ASCII; 255 glyphs → 16×16 cells = 192×320 px. Lookup: ASCII→cp-32, U+2500..→95+(cp-0x2500), U+2580..→223+(cp-0x2580); else space. ASCII stays Consolas 16; box drawing comes from Cascadia Mono (Consolas lacks 24 glyphs); blocks are drawn geometrically (the font's shades are anti-aliased below the alpha cutoff).

### B. Session / PTY (as carl)

- Grid 80×24; lazy start on first Enter.
- `forkpty(&master, name, NULL, &ws)`: child does `initgroups("carl",1000)` → `setgid(1000)` → `setuid(1000)`, env `HOME=/home/carl USER=LOGNAME=carl SHELL=/bin/bash TERM=xterm-256color LANG=C.UTF-8`, cwd `$HOME`, execs login bash (`argv0 = "-bash"`). Parent chowns the pts slave (`name`) to `carl:carl` (1000:1000) right after fork so carl's processes can reopen it. Master nonblocking.
- Pump every frame regardless of presentation state: bounded reads (~64KB/frame) → `vterm_input_write`; `waitpid(WNOHANG)`; on exit, if in TERM/ZOOM_IN force ZOOM_OUT; session cleared; next open respawns.
- Leave chord keeps session alive; re-enter returns to the same live screen.
- Output callback writes to master; EAGAIN → pending buffer (cap ~64KB), flushed next frame.

### C. Presentation & camera

- States: DESK → (Enter) ZOOM_IN → TERM → (chord/exit) ZOOM_OUT → DESK; 0.45s smoothstep.
- ZOOM_IN: eye/ctr lerp from seat to end pose; terminal cube's `ry` eases to the nearest multiple of π/2 (shortest turn ≤45° to face-on), tilt 0.45→0, y eases to 1.7. End: square-on, eye=(2.8,1.7,5.74), ctr=(2.8,1.7,4.6), with the cube front face at z=5.10. At that distance the 0.86-wide text block spans ~959 px (80 cols × 12 px, ≈1:1 with the 12×20 atlas cells) and the 0.90 screen square (~988 px) fills the viewport height with chrome rails left/right and black side margins. `m_lookat` per frame during zooms only.
- ZOOM_*: full world drawn with moving view; accepted <0.5s artifacts (baked sky/env assume fixed view); builder may skip heavy passes if needed.
- TERM: all world passes skipped; terminal frame only (chrome frame + dark CRT screen + 80×24 grid).
- ZOOM_OUT: reverse from the current camera and cube pose (so an aborted ZOOM_IN also returns smoothly); cube eases back to the live spin angle (equivalent angle nearest its frozen orientation), tilt 0.45 and live y wobble for seamless resume.
- **VT-switch guard:** while in TERM, `EVIOCGRAB` the keyboard devices so kernel VT switches / Ctrl+Alt+Del can't fire; released on zoom-out (grab failure logged, non-fatal).
- Leave chord: Super/LeftMeta (or Ctrl+Alt+Q) in TERM. Keys during ZOOM ignored.

### D. Keyboard (US QWERTY)

- Modifier state from press/release of L/R Shift, Ctrl, Alt; `value==2` autos ignored for modifiers, forwarded as presses otherwise.
- US layout table evdev→(unshifted, shifted) ASCII for all printable keys incl. shifted symbols; Ctrl combos via `vterm_keyboard_unichar(cp, VTERM_MOD_CTRL)` (letters, `[ \ ] ^ _ @` etc.); Alt → `VTERM_MOD_ALT`; Shift+Tab.
- Special keys → `vterm_keyboard_key`: Enter (KEY_ENTER/KPENTER), Tab, Backspace, Escape, arrows, Home, End, PgUp, PgDn, Insert, Delete, F1–F12.
- No compose/dead keys/AltGr/CapsLock. In TERM, `ui_key` not called; in DESK/ZOOM, `term_key` not called.

### E. Terminal rendering

- World-space quads on the cube face plane, 80×24 grid fitted inside with margin; camera static in TERM so it reads flat.
- Frame: dark CRT background; cube may stay drawn via sceneP for a chrome rim (builder's aesthetic call).
- Cells via `vterm_screen_get_cell`: bg quad when non-default bg or reverse (swapped); glyph quad from atlas (skip blanks with default bg); underline quad. Bold brightens fg (`vterm_state_set_bold_highbright`); reverse swaps; italic/blink/strike ignored; bold brightens fg (via `bold_highbright` + a small multiply); concealed glyphs render blank.
- Colors: RGB/indexed/default; indexed resolved via `vterm_screen_convert_color_to_rgb`; 16-color palette + default fg/bg set to a Y2K CRT theme (warm amber/cream on deep blue-black).
- Cursor: position/visibility/shape from libvterm props; drawn inverted; blink ~530ms or steady (builder's call).
- New `termP` shader: `aPos(3), aUV(2), aCol(3)` + atlas (GL_ALPHA) → discard alpha<0.5, `gl_FragColor=vec4(vCol,1)`. Solid rects via flat per-vertex-color program. Dynamic VBO(s); worst case 1920 bg + 1920 glyph quads.
- Dirty: rebuild vertices only on damage/moverect/cursor move/termprop/blink; re-issue draws each frame (frame re-presented every vblank).
- Atlas grows to 192×320; `ui_text` ASCII indices unchanged.

### F. Frame loop & budgets

- TERM: evdev poll → key/chord → `term_pump()` (bounded) → rebuild if dirty → clear → draw terminal → swap. Pump in DESK too. TERM target ≤ a few ms GPU → 60fps (measure; fallback 30). DESK unchanged; ZOOM ~30fps. No per-frame logging added.
- **Present/scanout path untouched.** If the existing SetPlane pacing caps TERM at 30, 30 ships; chasing 60 on the KMS path is a separate task.

### G. Errors/edges

forkpty fail → log once, stay DESK. Shell exit → ZOOM_OUT; next Enter respawns. PTY flood → bounded reads (backpressure throttles app). Enter repeat in ZOOM ignored. Unknown glyph → space; wide chars skipped. Missing libvterm → link error; README documents the apt install.

### H. Build, deploy, docs

- Pi one-time: `sudo apt-get install -y libvterm-dev`.
- Build: `gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /usr/local/bin/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil`
- Deploy: copy binary, `systemctl restart y2k-desktop`; service unchanged. README: dependency, controls, font regen note.

### I. Verification (DDT)

Playtest on the Pi: open; ls/cd/Tab/history/Ctrl+C/L; Ctrl+D exits → desktop; htop, nano, less; colors; leave/re-enter keeps session; fps in TERM vs DESK; zoom feel. Lock-in tests only after the user confirms behavior.

## Calls made

- Leave chord = Super/Meta, Ctrl+Alt+Q also works; Esc goes to programs.
- Keyboard grab in TERM to block VT switches (not a general grab).
- Present path untouched; 30 acceptable in terminal mode.
- 80×24 fixed; no scrollback in v1; session persists across zoom; shell exit auto-zooms out.
- Palette/CRT values, cursor blink, 0.45s zoom; terminal appears when zoom completes.
- Login bash as carl (same env as SSH).

## Left to the builder

Camera end pose/rim, cube settle animation, frame bezel styling, palette values, blink, text scale in face, whether zoom frames skip world passes, VBO layout, leave-chord hint, scrollback stage 2.
