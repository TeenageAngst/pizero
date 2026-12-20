# WireGuard App — Full-Screen App Mode and UI Performance

**Date:** 2026-12-20
**Status:** draft for approval
**Follows:** `2026-12-20-wireguard-app-design.md`

## Problem (measured on the Pi)

Playtest of the WireGuard app found it too slow to use. Offscreen `--pass-time`
on the Pi (720p):

| Mode | UI draw pass | 3D background | Frame | fps |
|---|---|---|---|---|
| Desktop | 0 ms | ~47 ms | ~51 ms | ~19.8 (`--fps_ms 0`, offscreen) |
| WireGuard panel | 55 ms | ~46 ms | 174 ms | 5.8 |
| Peer detail | 115 ms | ~46 ms | 239 ms | 4.2 |
| Editor | 90 ms | ~46 ms | 211 ms | 4.8 |

The animated 3D desktop keeps rendering behind the panel, and the panel itself
is expensive because every text string is a separate VBO upload + draw call
(8–25 per frame). Freezing the background alone would still leave the UI pass
dominant.

## Decision

The user chose **Option 3: full-screen app mode like TERMINAL**. While the
WireGuard app is open the 3D desktop scene is not drawn at all; the panel is
drawn over a clean dark backdrop. Supporting changes:

1. **Skip the 3D scene in app mode** — no water, reflections, spiral, scene
   objects, sky, desktop labels, or camera work while `ui_state` is 2, 3 or 4;
   just a dark clear and the UI.
2. **Batch UI drawing** — all text glyphs of a frame go into one vertex buffer
   upload with per-vertex color and one draw call (solids stay separate, a few
   draws). This removes the 55–115 ms per-string overhead.
3. **Redraw on demand where static** — on the live scanout service, peer
   detail and editor mode skip drawing and presenting when nothing
   UI-visible changed, and wait for input with a short poll timeout. The main
   panel (state 2) redraws continuously, capped at ~30 fps, because it has an
   EXIT button: a gently spinning mint green cone (below).
4. **EXIT button (main panel only)** — a selectable item at the bottom of the
   WireGuard main menu, drawn as a gently spinning mint green 3D cone with an
   `EXIT` label. Up/Down navigation continues past the last peer onto EXIT;
   Enter on EXIT returns to the desktop (same as Esc). Esc still works
   everywhere, and Enter on a peer still opens peer detail.

## Goals

- WireGuard panel, peer detail and editor feel responsive: selection, typing,
  caret movement and status updates redraw within one short frame, not
  100–250 ms.
- Desktop scene (MUSIC/TERMINAL icons, animation, 30 fps scanout) unchanged and
  resumes where it would have been when leaving app mode.
- Main panel has a keyboard-selectable EXIT button rendered as a gently
  spinning mint green cone; the spin looks smooth (~30 fps) while the app is
  open.

## Non-goals

- No change to panel geometry or text scale (panel stays at
  `px=-3.3, py=0.3, pw=6.6, ph=4.0`, `sc=0.010f`; editor stays 10x80); the
  main menu gains the EXIT item in its bottom band.
- No fly-in/out animation for the app; entering and leaving app mode is instant.
- No change to editor behavior, save/apply/rollback, caps, status words or
  file handling; peer detail is unchanged.
- MUSIC (state 1) keeps its current look (still over the animated desktop; it
  does benefit from batched text).
- No change to TERMINAL mode or its zoom animation.

## Behavior

- **Entering app mode:** `ui_state` becomes 2, 3 or 4 (Enter on WIREGUARD, `E`
  in panel, Enter on a peer, or `--open 2/3/4`). The next frame clears to a
  dark Y2K navy (e.g. `0.02, 0.02, 0.05`) and draws the existing panel and
  text; the desktop scene is not rendered. Returning to `ui_state` 0 resumes
  the normal desktop render/animation.
- **Same keys and transitions:** all existing keys and transitions between
  2/3/4 are unchanged, plus EXIT in the main menu (below). `--open 2/3/4` and
  `ui_force(0..4)` keep their meaning; offscreen captures now show the panel
  on the dark backdrop.
- **EXIT button (state 2 only):** in the panel's bottom band (above the
  status/hint lines) sits a small low-poly 3D cone (about 20 side segments,
  mint green ~RGB `0.45, 1.0, 0.72`, flat-shaded against a fixed light) with an
  `EXIT` label beside it. The cone slowly rotates around its vertical axis
  (about 0.6 rad/s) whenever the panel is open. Up/Down selection runs through
  peers `0..n-1` and then EXIT (index `n`); with no peers EXIT is the only
  item. The selected item uses the existing amber highlight and `>` marker;
  when EXIT is selected, Enter returns to the desktop (same as Esc). Esc still
  works everywhere. EXIT stays selected across a model refresh that changes
  the peer count; peer-list scrolling (`wg_top`) is unchanged. The hint line
  becomes `UP/DN SELECT  ENTER OPEN  T TOGGLE  E EDIT  ESC CLOSE`.
- **Batched UI:** text from any state (MUSIC included) is accumulated and
  drawn in one textured draw call with per-vertex color; the amber caret is a
  solid quad plus its inverted glyph, and panel/backdrop quads remain solid
  draws. The cone is drawn as CPU-transformed, per-vertex-shaded triangles
  through the same per-vertex-color path (one extra draw call). Visual result
  for non-cone UI is pixel-equivalent to today's layout/colors.
- **Live redraw rules (scanout only):** the main panel (state 2) renders
  continuously, paced to ~30 fps, so the cone spins smoothly; input is read
  every loop iteration. Peer detail and editor (states 3/4) render and present
  only when a UI-visible snapshot changes: `ui_state`, `wg_sel`, `wg_top`,
  `wg.up`, `wg.act`, `wg.status`, `wg.status_err`, `wg.model`, `wg.ed`, or the
  wall-clock second (relative handshake labels and the 2 s refresh keep
  updating). When idle they wait in a poll on the input fds with a 10 ms
  timeout. Offscreen runs (`--frames`, `--fps_ms`) keep rendering every frame
  so captures and timings stay deterministic. Perf logging counts rendered
  frames.
- `wg_tick` keeps running every loop iteration, so background command
  completion, refresh and external up/down changes still trigger a redraw.

## Files

- `ui.h`: per-vertex-color UI shader, batched text accumulation + flush
  (`ui_tex_prog`), dark app-mode draw path (drop the dim over-scene backdrop
  quad in app mode), cone mesh/transform/shading + EXIT item drawing, caret
  ordering, selection/navigation edits for EXIT.
- `scene.c`: app-mode branch skipping the 3D block, dark clear, `ui_draw`
  call; live pacing for state 2 and redraw-on-demand snapshot + poll wait for
  states 3/4; perf counters count rendered frames. Include `<poll.h>`.
- `README.md`: note app mode (desktop scene paused while an app panel is open;
  dark backdrop; EXIT cone button; detail/editor redraw on demand).
- Tests/render lock-in (existing pending Task 6 of the original plan) are
  calibrated after the user re-playtests and confirms.

## Verification

- Deploy to the Pi, restart `y2k-desktop`, confirm `active`, normal desktop
  ~30 fps, and no new errors in `journalctl`.
- Re-run the WireGuard playtest: open panel/detail/editor, confirm dark
  backdrop with desktop scene gone, responsive selection and typing, status
  transitions and 2 s refresh still update, editor caret/scroll still correct,
  Esc back to desktop restores animation.
- Panel: mint green cone spins gently at the bottom; Up from the first peer
  and Down past the last peer reach the EXIT item (amber highlight); Enter on
  EXIT returns to the desktop; with no peers Up/Down leaves EXIT selected.
- Journal shows desktop ~30 fps, panel app mode smooth (cone spin and key
  response), detail/editor idle quiet.
