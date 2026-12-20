# WireGuard Full-Screen App Mode Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make the WireGuard app responsive everywhere by rendering it on a dark full-screen backdrop (skipping the 3D desktop scene), batching all UI text into one draw call, adding a spinning mint-green cone EXIT button to the main panel, and pacing/redrawing app frames only when needed.

**Architecture:** `ui.h` replaces its per-string text upload/draw with one accumulated per-vertex-color text batch flushed once per frame, adds a small vertex-color fill shader for the cone, and owns the EXIT selection/navigation in state 2. `scene.c` clears to dark navy and draws only the UI while `ui_state` is 2..4, and on scanout only paces state 2 to ~30 fps and skips idle redraws in states 3/4 with a short input poll. `README.md` documents the mode.

**Tech Stack:** C (single translation unit, GLES2/EGL/GBM/KMS), existing `font_data.h`/`keymap.h`, Linux `poll(2)`, Raspberry Pi Zero W.

**Spec:** `docs/superpowers/specs/2026-12-20-wireguard-app-mode-design.md` (also builds on `docs/superpowers/specs/2026-12-20-wireguard-app-design.md`)

## Global Constraints

- Repo `D:\PiZero`, branch `main`. Never `git add -A`; `renders/`, `tests/test_keymap.exe`, `tests/wg_test.exe` are pre-existing untracked files. Stage named files only. Current HEAD is `4c3f8ac` (design committed).
- Pi: `ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224` (passwordless sudo); source in `~/src`; service `y2k-desktop` runs as root (service file unchanged), `ExecStart=/usr/local/bin/scene720 --scanout --nosetcrtc --select 1 --fps_ms 0`.
- Build on Pi (from `~/src`):
  `gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil`
- Deploy: `sudo install -m 755 /tmp/scene720 /usr/local/bin/scene720 && sudo systemctl restart y2k-desktop`.
- Offscreen capture pattern (all Tasks): stop the service and always restart it via `trap 'sudo systemctl start y2k-desktop' EXIT`; run the binary with `sudo` (config is 0600); `sudo rm -f /tmp/scene.ppm` first (stale root-owned file); the final frame is written as P6 1280x720 `/tmp/scene.ppm`; copy it and view as PNG (PIL). `GLERR 0x502` at startup is the pre-existing baseline.
- DDT (AGENTS.md): implement, deploy, hand off playtest, and wait for user confirmation before writing lock-in tests. Stop after Task 5; Task 6 runs only after the user confirms Task 5. Existing `tests/wg_test.c` and `tests/wgctl_smoke.c` must keep passing.
- Never show private/preshared key values in status/peer/detail/status-error views (raw editor displays config verbatim as before), and do not change save/apply/rollback behavior, caps, status words or file paths.
- Panel geometry/layout stays `px=-3.3f, py=0.3f, pw=6.6f, ph=4.0f, sc=0.010f`, z=`6.0f`, `ui_z=6.05f`; editor stays 10 rows x 80 cols. UI strings ASCII 32..126 only.
- Offscreen runs (`--frames`, `--fps_ms`, i.e. `scanout==0`) always render every frame; live pacing/polling applies only when `scanout` is set.
- MUSIC (state 1) keeps its dimmed animated desktop look; TERMINAL and its zoom transitions are unchanged. Desktop scene animation is wall-clock based, so skipping render frames resumes at the current time naturally.
- No new dependencies, no X11, no new CLI flags.

## Review Focus

- **Batched text capacity/order** — a full editor (10x80), MUSIC (24 tracks), panel and detail all fit the 1600-glyph frame batch with no missing glyphs, and the editor's inverted caret glyph still draws over the amber caret cell. Covered by Task 1 captures of states 1–4 and Task 6 render smoke ink checks.
- **Cone depth, overlap, and spin** — the cone is fully visible in front of the panel face, mint green, reads as 3D, never overlaps the status/hint lines through a full rotation, and visibly changes between pinned `--tfix` values. Covered by Task 3 captures at two `t` values and Task 6 cone/spin checks.
- **EXIT selection and refresh** — Up/Down reaches EXIT past the last peer and back, with zero peers EXIT is the only item, Enter on EXIT exits, Enter on a peer opens detail, Esc exits everywhere, and EXIT stays selected when a refresh changes the peer count. Covered by Task 3 build checks and the Task 5 playtest checklist (confirmed before Task 6).
- **Live pacing/idle and desktop resume** — state 2 redraws ~30 fps for the cone, states 3/4 draw only on snapshot/clock change with a 10 ms input poll, key presses force an immediate draw, and Esc restores the desktop loop at ~30 fps. Covered by Task 4 offscreen frame-count checks, journal checks, and the Task 5 playtest checklist.
- **MUSIC/TERMINAL/depth regressions** — no 3D scene in app mode, MUSIC still dims the animated desktop, terminal zoom path untouched, and returning from app mode restores depth/cull state. Covered by Task 1/2 captures and Task 5 playtest steps.

---

## File Structure

- `ui.h` (modify): batched per-vertex-color text shader/buffer + `ui_text`/`ui_text_flush`; vertex-color fill shader + `ui_cone`; dark-backdrop `ui_draw`; EXIT selection state and navigation; `ui_draw` takes animation time `t`.
- `scene.c` (modify): app-mode clear/draw branch skipping 3D scene; `<poll.h>` + `ui_input_wait`; `UiSnap` snapshot helpers; live pacing for state 2 and redraw-on-demand for states 3/4; rendered-frame perf counters.
- `README.md` (modify): document full-screen app mode, EXIT cone, batched UI, and redraw behavior.
- `tests/wg_render_smoke.sh`, `tests/check_wg_ppm.py` (create in Task 6 only, after playtest confirmation): lock-in render checks.

---

### Task 0: Commit the design and plan

**Files:**
- Add: `docs/superpowers/plans/2026-12-20-wireguard-app-mode.md`
- Already committed: `docs/superpowers/specs/2026-12-20-wireguard-app-mode-design.md`

- [ ] **Step 1: Commit the plan**

```bash
git add docs/superpowers/plans/2026-12-20-wireguard-app-mode.md
git commit -m "docs: WireGuard app-mode implementation plan"
```

---

### Task 1: Batch UI text into one draw call per frame

**Files:**
- Modify: `ui.h` (text globals/shader/flush, all `ui_text` calls, `ui_draw` signature)
- Modify: `scene.c:749-751` (drop removed `ui_lTex`/`ui_lCol`/`ui_lP`/`ui_lV` assignments) and `scene.c:1044` (`ui_draw(proj,view)`)

**Interfaces:**
- Consumes: existing `ui_prog` (`u_col`, `uProj`, `uView`), `ui_vbo`, `ui_quad`, `ui_flush`, `ui_panel`, `ui_font` GL_ALPHA atlas.
- Produces (all `static` in `ui.h`):
  - `#define UI_MAX_GLYPHS 1600`, `#define UI_TVF (UI_MAX_GLYPHS*6*8)` (8 floats per vertex: x,y,z,u,v,r,g,b)
  - Globals: `ui_prog`, `ui_tex_prog`, `ui_font`, `ui_vbo`, `ui_tvbo`; solid uniforms `ui_colU`, `ui_pU`, `ui_vU`; text uniforms `ui_tP`, `ui_tV`, `ui_tTex`; accumulator `ui_tbuf[UI_TVF]`, `ui_tn` (floats in use).
  - `static void ui_text(const char *s, float x, float y, float sc, float r, float g, float b);`
  - `static void ui_text_flush(float *proj, float *view);`
  - `static void ui_draw(float *proj, float *view);`

Behavior pinned:
- `ui_init` links a second program `ui_tex_prog`: VS `attribute vec3 aPos; attribute vec2 aUv; attribute vec3 aCol; uniform mat4 uProj,uView; varying vec2 vUv; varying vec3 vCol;` (bind `aPos`=0, `aUv`=1, `aCol`=2 before link); FS `precision mediump float; uniform sampler2D uTex; varying vec2 vUv; varying vec3 vCol; void main(){vec4 c=texture2D(uTex,vUv); if(c.a<0.5)discard; gl_FragColor=vec4(vCol,1.0);}`. Keep the existing solid program; keep the font texture upload; create `ui_tvbo` sized `UI_TVF*sizeof(float)` with `GL_DYNAMIC_DRAW`; set `ui_tTex` texture unit to 0.
- `ui_text` appends each ASCII 32..126 glyph as 6 vertices (same positions/uv as today: advance `FONT_CW*0.62f*sc`, char height `FONT_CH*sc`, z=`ui_z`) with the constant `(r,g,b)` on all 6 vertices; stop silently when `ui_tn + 48 > UI_TVF`. It performs no GL calls.
- `ui_text_flush` returns if `ui_tn==0`; otherwise uses `ui_tex_prog`, sets `ui_tP`/`ui_tV`, binds `ui_font` on unit 0, uploads `ui_tn*sizeof(float)` to `ui_tvbo` via `glBufferSubData`, sets attrib 0 = 3 floats stride 32 offset 0, attrib 1 = 2 floats stride 32 offset 12, attrib 2 = 3 floats stride 32 offset 20, enables 0/1/2, draws `ui_tn/8` vertices as triangles, then resets `ui_tn=0` and disables attrib 2.
- `ui_flush` (solids) additionally disables attrib 2 so the shared attribute state stays clean.
- `ui_draw` draws all text through `ui_text(...)` and ends every non-zero state branch with `ui_text_flush(proj,view); return;`. State 1 keeps its blended dim backdrop over the scene; states 2–4 are unchanged in this task (still dim + panel while app mode is not implemented yet). Editor caret solid still draws before the inverted glyph text; the glyph is at `ui_z` = 6.05 and the caret at 6.045, so with the camera at +z the glyph remains in front.
- `scene.c:1044` calls `ui_draw(proj,view)`; remove the four `ui_l*` uniform assignments after `ui_init()` (`l_*` uniforms for the desktop labels stay).

- [ ] **Step 1: Capture pre-change baselines from the installed binary**

On the Pi, using the offscreen capture pattern, run `/usr/local/bin/scene720 --frames 30 --fps_ms 0 --tfix 2` with `--open 1`, `--open 2`, `--open 3`, `--open 4`, and `--select 1`, saving each PPM as `/tmp/base1.ppm` … `/tmp/base4.ppm` and `/tmp/basedesk.ppm`. Also record the current `--pass-time` numbers for `--open 2 --frames 130 --fps_ms 0 --tfix 2` (expected around ui 62.9 ms, frame 173.7 ms).

- [ ] **Step 2: Implement batched text in `ui.h` and update the `scene.c` call sites**

Replace `ui_text`'s per-string shader/texture/VBO/draw block with accumulation into `ui_tbuf`; add `ui_tex_prog`/`ui_tvbo` setup in `ui_init` and `ui_text_flush`; update all `ui_text(...)` call sites in `ui_draw` to the 7-argument signature (passing each call's existing `r,g,b` color); call `ui_text_flush(proj,view)` before every state branch return. Keep the solid `vb`/`vi` only for `ui_quad`/`ui_flush`/`ui_panel`/caret.

- [ ] **Step 3: Build in `/tmp`, capture, and verify on the Pi**

Copy `ui.h` and `scene.c` to `~/src`, build to `/tmp/scene720` (do not install yet), and capture the same five views with `/tmp/scene720` using identical flags. View each PNG and compare to the baseline images: all text in MUSIC, panel, detail and editor must be present at the same positions/colors with no dropped glyphs; editor caret must still show the inverted character. Run `--open 2 --frames 130 --fps_ms 0 --tfix 2 --pass-time` and confirm the `ui` pass avg is far below the ~63 ms baseline (batched single text draw); `passes` still prints, no new errors in the log. Expect `GLERR 0x502` only as before.

- [ ] **Step 4: Commit**

```bash
git add ui.h scene.c
git commit -m "perf: batch UI text into one draw call per frame"
```

---

### Task 2: Full-screen dark app mode (skip the 3D scene)

**Files:**
- Modify: `scene.c:928-1047` (app-mode clear color and render branch)
- Modify: `ui.h` (`ui_draw` dim backdrop only for state 1)

**Interfaces:**
- Consumes: `ui_state` (2/3/4 WireGuard, 1 MUSIC, 0 desktop), `pmode` (`PM_DESK` etc.), `tg_ui`, `PT_B`/`PT_E`.
- Produces: `int app = (pmode==PM_DESK && ui_state>=2 && ui_state<=4);` in the frame loop; dark navy clear `(0.02f, 0.02f, 0.05f, 1)` in app mode, black otherwise; `else if` split so the 3D scene never runs in app mode.

Behavior pinned:
- When `app` is true: after the clear, no water, reflection, scene, sky, spiral, desktop label, camera or 3D work runs. If `tg_ui` is set, call `ui_draw(proj,view)` wrapped in `PT_B(5)`/`PT_E(5)`; else just the dark clear. `glDisable(GL_CULL_FACE)` in the app branch.
- When `app` is false, the existing `if(pmode!=PM_TERM)` body runs unchanged (including desktop labels and the `pmode==PM_DESK` `ui_draw` call for state 0/1); `pmode==PM_TERM` still calls `termdraw_draw`. `ui_tick`, input handling and zoom transitions stay as they are.
- In `ui_draw`, only `ui_state==1` emits the blended dim backdrop quad (`glEnable(GL_BLEND)`/`glDisable(GL_BLEND)` and `ui_alpha=0.72f` stay inside that branch); states 2/3/4 rely on the dark navy clear and keep `ui_alpha=1.0f`.

- [ ] **Step 1: Implement the app branch in `scene.c` and the state-1-only dim quad in `ui.h`**

- [ ] **Step 2: Build and verify offscreen captures on the Pi**

Build `/tmp/scene720` in `~/src`. Capture with `--frames 30 --fps_ms 0 --tfix 2`:
- `--open 2`, `--open 3`, `--open 4`: view PNGs — panel/detail/editor on a clean dark Y2K navy backdrop, no desktop scene anywhere outside the panel, text fully readable.
- `--open 1`: MUSIC still over the animated desktop with its dim backdrop.
- `--select 1`: desktop capture matches baseline.

Run `--open 2 --frames 130 --fps_ms 0 --tfix 2 --pass-time`: only `clear` and `ui` passes are non-zero; frame time/fps should be substantially better than before (background ~47 ms removed). Check no new GL errors.

- [ ] **Step 3: Commit**

```bash
git add ui.h scene.c
git commit -m "feat: full-screen dark app mode for WireGuard"
```

---

### Task 3: Spinning mint-green cone EXIT button

**Files:**
- Modify: `ui.h` (fill shader/VBO, `ui_cone`, EXIT selection + navigation, state 2 EXIT drawing and hint, `ui_draw` time parameter)
- Modify: `scene.c` (`ui_draw(proj,view,t)` calls in both the app branch and the 3D `pmode==PM_DESK` path)

**Interfaces:**
- Consumes: `ui_z`, `ui_prog` conventions, `wg.model.npeers`, `wg_sel`, `wg_top`, `wg_on_exit`, state 0 `Enter` handler, `t` (wall-clock animation time, or `--tfix`).
- Produces (all `static` in `ui.h`):
  - `static int wg_on_exit=0;`
  - `#define UI_CONE_SEG 20`, `static float ui_cone_v[UI_CONE_SEG*3*6];`, program `ui_fill_prog` (VS: `attribute vec3 aPos; attribute vec3 aCol; uniform mat4 uProj,uView; varying vec3 vCol;`; FS: `precision mediump float; varying vec3 vCol; void main(){gl_FragColor=vec4(vCol,1.0);}`; bind `aPos`=0, `aCol`=1; uniforms `ui_fP`, `ui_fV`; VBO `ui_cvbo` sized `sizeof(ui_cone_v)`).
  - `static void ui_cone(float cx,float by,float cz,float radius,float height,float ang,float r,float g,float b);`
  - `static void ui_draw(float *proj, float *view, float t);`

Behavior pinned:
- **Cone mesh/draw:** 20 side segments, no bottom cap. For segment `i`, angles `a0=ang+i*2pi/20`, `a1=ang+(i+1)*2pi/20`; base points `(cx+radius*cos a, by, cz+radius*sin a)`, apex `(cx, by+height, cz)`; emit one triangle (3 vertices x 6 floats position+color) per segment. Outward face normal from midpoint angle `am=(a0+a1)/2`: `n = normalize(height*cos(am), radius, height*sin(am))`; fixed light `L = normalize(-0.35, 0.55, 0.75)`; `lit = 0.32 + 0.68*max(0, dot(n,L))`; vertex color `(r*lit, g*lit, b*lit)`. Draw with `ui_fill_prog`, `ui_fP`/`ui_fV`, `ui_cvbo` upload, attrib 0 = 3 floats stride 24 offset 0, attrib 1 = 3 floats stride 24 offset 12, enable 0/1, disable 2, `glDrawArrays(GL_TRIANGLES,0,UI_CONE_SEG*3)`. Depth test stays enabled (camera is at +z; larger z is closer).
- **EXIT item:** in state 2, below the peer list/status band and above the status line, the EXIT item baseline y is `1.20f`, marker at `tx` (`">"` when selected, `" "` otherwise), label `"EXIT"` at `tx+0.72f` at the same baseline and `sc`. Cone call in state 2 before `ui_text_flush`: `ui_cone(tx+0.42f, 1.03f, ui_z+0.18f, 0.13f, 0.36f, 0.6f*t, 0.45f, 1.0f, 0.72f);` (cone center z=6.23, min z 6.10, fully in front of panel face 6.01 and text plane 6.05; base y 1.03, apex 1.39, status text top 0.90, hint top 0.62, no overlap).
- **Selection model:** `n = wg.model.npeers`; selected item is EXIT when `wg_on_exit || n==0`, otherwise peer `wg_sel` (clamped `0..n-1`). Peer rows highlight only when `i==wg_sel && !exit_sel`; EXIT label/marker use amber `(1.0f,0.85f,0.55f)` when selected and normal unselected color `(0.78f,0.82f,0.90f)` otherwise. Cone stays mint green.
- **Navigation in state 2 (KEY_UP/KEY_DOWN on value 1 or 2):** with `n==0`, Up/Down are no-ops (EXIT selected). If EXIT is selected, Up selects peer `n-1` (`wg_on_exit=0`, `wg_sel=n-1`), Down stays on EXIT. If a peer is selected, Up decrements `wg_sel` if >0 else stays; Down increments if `<n-1`, else moves selection to EXIT (`wg_on_exit=1`). When a peer is selected after navigation, adjust scroll: if `wg_sel<wg_top` then `wg_top=wg_sel`; if `wg_sel>=wg_top+6` then `wg_top=wg_sel-5`. Keep `wg_top` unchanged while EXIT is selected.
- **Enter/Esc:** Enter on EXIT (`wg_on_exit || n==0`) sets `ui_state=0` (same as Esc); Enter on a peer sets `ui_state=3`. Esc anywhere in state 2 still sets `ui_state=0`. T toggle and E editor unchanged.
- **Refreshes/clamps:** move selection/scroll clamping out of `ui_draw` into `ui_tick`, after `wg_tick`: when `n<=0` set `wg_sel=0; wg_top=0; wg_on_exit=1;`; when `n>0` clamp `wg_sel` to `[0,n-1]`, clamp `wg_top` to `[0, max(n-6,0)]`, and leave `wg_on_exit` as-is (so EXIT stays selected when the peer count changes, including when the list was empty). State 0 Enter on WIREGUARD resets `wg_sel=0; wg_top=0; wg_on_exit=0;` before `wg_open(&wg)` (so a normal open selects peer 0 if config peers exist).
- **Hint line:** state 2 hint becomes `UP/DN SELECT  ENTER OPEN  T TOGGLE  E EDIT  ESC CLOSE`.
- Pass animation time `t` from the scene loop to both `ui_draw` call sites.

- [ ] **Step 1: Implement fill shader, `ui_cone`, EXIT selection/navigation, and drawing in `ui.h`; update `scene.c` calls**

- [ ] **Step 2: Build and verify on the Pi**

Build `/tmp/scene720` in `~/src`, then capture with `--open 2 --frames 30 --fps_ms 0` at `--tfix 3` and `--tfix 4` (different cone angles). View PNGs: mint green low-poly cone with visible shaded facets at the bottom of the panel, `EXIT` label beside it, no overlap with peer rows/status/hint; compare the two captures — the cone region must differ while surrounding text layout is unchanged. Capture `--open 3` and `--open 4` to confirm unchanged detail/editor views on dark backdrop. Check logs for no new GL errors.

- [ ] **Step 3: Commit**

```bash
git add ui.h scene.c
git commit -m "feat: add spinning mint cone EXIT button to WireGuard panel"
```

---

### Task 4: Live panel pacing and redraw-on-demand for detail/editor

**Files:**
- Modify: `scene.c` (include `<poll.h>`; `ui_input_wait`, `UiSnap` helpers; frame loop gating, poll wait, snapshot, rendered-frame counters)

**Interfaces:**
- Consumes: `scanout`, `inFD[]`, `inN`, `pmode`, `ui_state`, `wg`, `wg_sel`, `wg_top`, `mono()`, `time(NULL)`.
- Produces (all `static` in `scene.c`):
  - `static void ui_input_wait(int *fds, int n, int timeout_ms);` — fills `struct pollfd pf[8]` with `fd=fds[i]`, `events=POLLIN` and calls `poll(pf, n, timeout_ms)` (valid for `n==0` too).
  - `typedef struct { int ui_state, wg_sel, wg_top, up, act, status_err; char status[160]; WgModel model; WgEditor ed; long long sec; } UiSnap;`
  - `static void ui_snap_take(UiSnap *s, long long sec)` — `memset(s,0,sizeof *s)`, copy `ui_state`, `wg_sel`, `wg_top`, `wg.up`, `(int)wg.act`, `wg.status_err`, `snprintf(s->status,...,"%s",wg.status)`, `s->model=wg.model`, `s->ed=wg.ed`, `s->sec=sec`.
  - `static int ui_snap_eq(const UiSnap *a, const UiSnap *b)` — `memcmp(a,b,sizeof *a)==0`.

Behavior pinned:
- **App condition:** `int app = (pmode==PM_DESK && ui_state>=2 && ui_state<=4); int live_app = scanout && app;`
- **Live app frame decision** (after input drain, `ui_tick(mono())` and zoom handling; before `PT_B(0)`): track `int had_input=0` reset each loop iteration and set to 1 whenever an `EV_KEY` event is read (press or release). Maintain `static UiSnap last_snap; static int last_valid=0; static double next_draw=0;`.
  - State 2: draw if `!last_valid || last_snap.ui_state!=2 || had_input || mono() >= next_draw`; otherwise poll with timeout `ceil((next_draw-now)*1000)` clamped to `[1,10]` ms and `continue` (skip the frame). When drawing state 2, set `next_draw = now + 1.0/30.0`. Thus panel redraws at ~30 fps continuously, key presses render immediately, and idle loops poll at ≤10 ms.
  - States 3/4: take current snapshot with `(long long)time(NULL)`; draw if `had_input || !last_valid || !ui_snap_eq(&cur,&last_snap)`; otherwise `ui_input_wait(inFD,inN,10); continue;`. Idle redraws occur when the wall-clock second changes (ago labels), refresh/model fields change, or status/act/editor/selection changes.
  - Skipped frames skip clear/draw/present and all pass/ring timing for that iteration; `ui_tick` and input reading still run every iteration.
- **Snapshot update:** after a rendered frame, if `app` then `ui_snap_take(&last_snap,(long long)time(NULL)); last_valid=1;` else `last_valid=0;` (so re-entering app mode always draws). Place after the present/sleep block, before the timing counters.
- **Perf accounting counts rendered frames:** add `long rframes=0;` before the loop; increment `rframes` at the start of the end-of-frame perf block and replace uses of `f` in that block with `rframes` (first-frame check `if(rframes>1)` for ring push, `perf %ld frames` using `rframes`, and final `Rendered %ld frames` using `rframes`). Change the first-frame `GLERR` check (`if(f==0)`) to `if(rframes==0)`.
- Offscreen runs (`scanout==0`) never skip: every loop iteration draws, so `rframes == frames` and capture/timing behavior is identical. Live desktop/MUSIC/TERMINAL loops are unchanged (always draw).

- [ ] **Step 1: Implement `ui_input_wait`, `UiSnap`, frame gating, poll wait, and rframes counters in `scene.c`**

- [ ] **Step 2: Build and verify on the Pi**

Build `/tmp/scene720`, then:
- Offscreen determinism: `sudo /tmp/scene720 --open 2 --frames 5 --fps_ms 0 --tfix 2` and `--open 4 --frames 5 --fps_ms 0 --tfix 2` must print `Rendered 5 frames` and write `/tmp/scene.ppm`; the state-2 capture must match the Task 3 view.
- Deploy `/tmp/scene720` to `/usr/local/bin/scene720` and restart `y2k-desktop`; confirm `systemctl is-active y2k-desktop` is `active` and journal replay shows desktop `perf` lines still ~28–30 fps with no GL/crash errors.
- Commit.

```bash
git add scene.c
git commit -m "perf: pace WireGuard panel and redraw detail/editor on demand"
```

---

### Task 5: Document, deploy, and hand off playtest (DDT gate)

**Files:**
- Modify: `README.md`

- [ ] **Step 1: Update `README.md`**

- WireGuard section: note that while the WireGuard app is open (panel, peer detail, or editor) the 3D desktop scene is paused and the app is drawn on a dark navy backdrop; Esc/EXIT returns and the desktop scene resumes. Add the EXIT button: bottom of the main panel, a gently spinning mint-green cone with `EXIT` label, selectable with Up/Down after the last peer (the only item with no peers), Enter on it exits; hint line `UP/DN SELECT  ENTER OPEN  T TOGGLE  E EDIT  ESC CLOSE`. Keep the existing toggle/editor/detail/save documentation.
- Mention UI text is batched (one text draw per frame), the main panel redraws continuously (~30 fps) for the cone, and peer detail/config editor redraw on demand (input, status, 2 s refresh, or clock second). `--open 2/3/4` offscreen captures render the dark full-screen app view.
- Add `tests/wg_render_smoke.sh` / `tests/check_wg_ppm.py` to the docs/test notes as pending lock-in (or describe once present).

- [ ] **Step 2: Deploy and restart the service**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" scene.c ui.h wg.h wgctl.h keymap.h labels_data.h font_data.h carl@10.0.0.224:~/src/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil && sudo install -m 755 /tmp/scene720 /usr/local/bin/scene720 && sudo systemctl restart y2k-desktop && sleep 3 && systemctl is-active y2k-desktop && journalctl -u y2k-desktop -n 20 --no-pager"
```
Expected: `active`, normal scanout lines, no new GL/crash errors; `/etc/wireguard/wg0.conf` and `wg-quick@wg0` untouched.

- [ ] **Step 3: Commit docs**

```bash
git add README.md
git commit -m "docs: document WireGuard full-screen app mode and EXIT button"
```

- [ ] **Step 4: Hand off playtest to the user (do not write lock-in tests yet)**

Give these steps and ask the user to confirm each (record any behavior changes for Task 6):
1. **Desktop unchanged:** middle orb/WIREGUARD label selected, MUSIC and TERMINAL still work; `journalctl -u y2k-desktop -f` `perf` line still ~30 fps.
2. **Open WireGuard:** Enter on the middle orb — instantly a dark navy backdrop (desktop scene gone), same panel layout/style, and at the bottom above the status/hint lines a gently spinning mint-green 3D cone with `EXIT`; hint line reads `UP/DN SELECT  ENTER OPEN  T TOGGLE  E EDIT  ESC CLOSE`. Cone facets should shade and rotate smoothly (~30 fps; journal `perf` ~30 fps while panel is open).
3. **Navigation:** Down moves through peers then onto EXIT (amber `>` and amber `EXIT`); Up returns from EXIT to the last peer; Up at the first peer stays. With a peer selected, Enter opens peer detail; with EXIT selected, Enter returns to the desktop. Esc returns to the desktop from panel, detail and editor.
4. **EXIT stays selected across refresh:** with EXIT selected, wait for a refresh/model change (e.g. tunnel up/down or 2 s refresh / runtime peer appearing or disappearing) — EXIT should remain selected; with no peers, Up/Down leaves EXIT selected.
5. **Panel responsiveness:** Up/Down/T/E and status updates (STOPPING.../STARTING..., toggle) respond immediately and the cone keeps spinning smoothly.
6. **Peer detail:** dark backdrop, same detail fields (full public key, allowed IPs, endpoint, handshake, transfer, keepalive, preshared set/none), back via Enter/Backspace/Esc; while idle the journal should show far fewer redraws (about the clock-second refresh, not 30 fps).
7. **Editor:** dark backdrop, 10x80 viewport, typing/caret movement/scroll immediate, amber inverted-cell caret visible, Ctrl+S saving/applying/rollback statuses and dirty-Esc discard unchanged; idle journal quiet (no continuous redraw).
8. **MUSIC/TERMINAL:** MUSIC still shows its dimmed animated desktop and text; TERMINAL and zoom in/out still work; closing the app restores the desktop animation where it would be by wall clock.
9. **Finish the earlier WireGuard playtest** (tasks 3–5 steps 4–8 from the earlier handoff, if not already confirmed): toggle persistence ON/OFF, edit+save while DOWN and UP, invalid config rejection, apply-failure rollback, long-line scroll/caret.

Stop here and wait for the user's confirmation. If the user reports a problem, fix the implementation first, redeploy, and re-playtest. Do not write lock-in tests until the user confirms the behavior is right.

---

### Task 6: Lock-in tests after playtest confirmation (DDT)

**Files:**
- Create: `tests/wg_render_smoke.sh`
- Create: `tests/check_wg_ppm.py`
- Modify: `tests/wg_test.c` and/or `tests/wgctl_smoke.c` only if playtest confirmed a different behavior than currently asserted.

(This supersedes the unexecuted Task 6 of `docs/superpowers/plans/2026-12-20-wireguard-app.md`; it covers the confirmed WireGuard app behavior and the new app mode.)

- [ ] **Step 1: Write `tests/wg_render_smoke.sh` and `tests/check_wg_ppm.py`**

`tests/wg_render_smoke.sh` (run from `~/src` on Pi; `sudo` because `wg0.conf` is 0600; always restart the service via `trap`; `sudo rm -f /tmp/scene.ppm` before each run):
```sh
#!/bin/sh
set -e
cd "$(dirname "$0")/.."
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil
sudo systemctl stop y2k-desktop || true
trap 'sudo systemctl start y2k-desktop || true' EXIT
sudo rm -f /tmp/scene.ppm
sudo /tmp/scene720 --open 2 --tfix 3 --frames 30 --fps_ms 5 >/tmp/wg_panel.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_panel.ppm
sudo rm -f /tmp/scene.ppm
sudo /tmp/scene720 --open 2 --tfix 4 --frames 30 --fps_ms 5 >/tmp/wg_panel_b.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_panel_b.ppm
sudo rm -f /tmp/scene.ppm
sudo /tmp/scene720 --open 3 --frames 80 --fps_ms 5 >/tmp/wg_detail.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_detail.ppm
sudo rm -f /tmp/scene.ppm
sudo /tmp/scene720 --open 4 --frames 30 --fps_ms 5 >/tmp/wg_editor.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_editor.ppm
sudo rm -f /tmp/scene.ppm
sudo /tmp/scene720 --open 1 --select 1 --frames 30 --fps_ms 5 --tfix 3 >/tmp/wg_music.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_music.ppm
sudo rm -f /tmp/scene.ppm
sudo /tmp/scene720 --select 1 --frames 30 --fps_ms 5 --tfix 3 >/tmp/wg_desk.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_desk.ppm
python3 tests/check_wg_ppm.py /tmp/wg_panel.ppm panel
python3 tests/check_wg_ppm.py /tmp/wg_panel_b.ppm panel_b
python3 tests/check_wg_ppm.py /tmp/wg_detail.ppm detail
python3 tests/check_wg_ppm.py /tmp/wg_editor.ppm editor
python3 tests/check_wg_ppm.py /tmp/wg_music.ppm music
python3 tests/check_wg_ppm.py /tmp/wg_desk.ppm desk
python3 tests/check_wg_ppm.py /tmp/wg_panel.ppm panel_spin /tmp/wg_panel_b.ppm
echo "wg_render_smoke OK"
```
`tests/check_wg_ppm.py <ppm> <panel|panel_b|detail|editor|music|desk|panel_spin> [second.ppm]`: parse P6 (same reader pattern as `tests/check_ppm.py`), assert 1280x720. Assertions (calibrate thresholds from the confirmed captures, not tighter than needed; print `wg ppm OK`):
- `panel`/`panel_b`/`detail`/`editor`: outside the central panel region the image is the dark navy clear (all corner/top-strip samples within a small tolerance of the confirmed navy RGB ~5,5,13, and effectively uniform — desktop scene is gone); panel region has dark face plus bright UI ink (title/hint bands; `panel` also peer rows/status; `detail` detail rows; `editor` ink in all 10 editor row bands). `panel`/`panel_b` additionally require mint-green cone pixels in the bottom band (g clearly dominant over r and b, above a brightness threshold) with a minimum pixel count.
- `panel_spin`: compare the two files in the EXIT/cone band region; require a meaningful number of changed pixels (cone rotated), and require the panel region above that band to be unchanged within tolerance if confirmed stable (otherwise limit to the cone band).
- `music`: dimmed 3D desktop still visible outside the panel (not the uniform navy clear) and panel ink present.
- `desk`: 3D desktop scene present (bright/varied outside center; not uniform navy).
- Also assert saved logs contain `Rendered` with the expected frame count and no fatal errors (`GLERR 0x502` baseline allowed).

- [ ] **Step 2: Verify only confirmed behavior is encoded**

Compare assertions with the user's confirmed Task 5 playtest (including any wording/layout/navigation tweaks made after the handoff). Do not encode unconfirmed guesses; if the playtest changed a behavior, update implementation-facing tests to the confirmed version.

- [ ] **Step 3: Run all tests on host and Pi**

Host:
```powershell
gcc -std=c99 -Wall -Wextra -I. tests/wg_test.c -o tests/wg_test.exe; .\tests\wg_test.exe
```
Expected: `wg_test: <N> passed, 0 failed`.

Pi:
```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" tests/wg_test.c tests/wgctl_smoke.c tests/wg_render_smoke.sh tests/check_wg_ppm.py carl@10.0.0.224:~/src/tests/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -Wall -Wextra -I. tests/wgctl_smoke.c -o /tmp/wgctl_smoke && /tmp/wgctl_smoke && sh tests/wg_render_smoke.sh"
```
Expected: `wgctl_smoke OK`, `wg ppm OK` x7, `wg_render_smoke OK`; service `y2k-desktop` active afterwards; `/etc/wireguard/wg0.conf` unchanged and no temp/backup artifacts from tests (smoke uses `/tmp/wgsmoke`).

- [ ] **Step 4: Commit**

```bash
git add tests/wg_test.c tests/wgctl_smoke.c tests/wg_render_smoke.sh tests/check_wg_ppm.py
git commit -m "test: lock in confirmed WireGuard app behavior"
```
