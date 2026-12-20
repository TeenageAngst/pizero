# PERF_PLAN.md — GPU optimization plan for the Pi Zero W Y2K desktop

Written for an AI coding agent (opencode) working **on the Pi itself**. Implement the
steps **in order, one commit per step**, benchmark each one on real VideoCore IV
hardware, and **keep a step only if it improves FPS with no visual regression**.

Base: branch `perf/gpu-optimization-plan`, created from `main` @ `61843d5`.
All file paths, symbols and line numbers below were checked against `scene.c`,
`ui.h` and `y2k-desktop.service` at `61843d5`. Line numbers drift as you edit, so
re-find code by symbol name (`grep -n`) after the first change.

---

## 0. Baseline & benchmarking protocol

### Hardware / stack
- Raspberry Pi Zero W: BCM2835, single-core ARM11 (ARMv6) at 1 GHz, 512 MB RAM.
- VideoCore IV GPU, GLES2 through Mesa, GBM/EGL, no X11.
- KMS scanout: the app borrows fbcon's active CRTC/plane and presents with
  `drmModeSetPlane` (`--scanout --nosetcrtc`), which scales the render buffer to the
  1080p CRTC. See `STATUS.md` for why `drmModeSetCrtc` must never be used here.
- Main sources: `scene.c` (renderer + presenter), `ui.h` (keyboard UI panels).

### Current baseline (measured on this Pi, recorded in `y2k-desktop.service`)
| Build / flags | FPS |
|---|---|
| 1080p, `--fps_ms 33` | 6.8 |
| 1080p, `--fps_ms 0` | 9.3 |
| 720p scaled to 1080p, `--fps_ms 33` | 9.8 |
| **720p scaled to 1080p, `--fps_ms 0` (current service)** | **19.0** |

- CPU is only ~8% (`STATUS.md`): the scene is **GPU fill-rate bound**. CPU-side
  micro-optimizations will barely move FPS; full-screen passes and per-fragment
  shader cost are what matter.
- Service command (`y2k-desktop.service:38`):
  `/usr/local/bin/scene720 --scanout --nosetcrtc --select 1 --fps_ms 0`

### Build command (on the Pi)
The deployed binary renders at 1280x720 (see the `y2k-desktop.service` comment), so
build with `-DW=1280 -DH=720`:

```sh
cd ~/src   # wherever this checkout lives
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c \
    -o /tmp/scene720.perf -lEGL -lGLESv2 -lgbm -lm -ldrm
```

- `-O2 -ffast-math`: the README/STATUS build lines have no optimization flag (i.e. `-O0`).
  Use the same flags for **every** benchmark, including the baseline re-measurement,
  so build flags are not a hidden variable. (Measure the `-O0` vs `-O2` difference once
  and note it.)
- **Do NOT add `-mfpu=neon`**: the ARM11 has no NEON.
- Always pass `-DW`/`-DH`; without them the defaults are 640x360 (`scene.c:39-44`).
- Do not overwrite the installed `/usr/local/bin/scene720` until a step is accepted;
  test from `/tmp/scene720.perf`.

### How to measure
1. Stop the service so it releases DRM master:
   `sudo systemctl stop y2k-desktop`
2. Run the test binary with the service's flags:
   `sudo /tmp/scene720.perf --scanout --nosetcrtc --select 1 --fps_ms 0 2>&1 | tee /tmp/perf.log`
   Let it run at least 60 s, then stop it (Ctrl-C / SIGTERM is fine for measurement).
3. Read the periodic line printed every ~5 s by the block at `scene.c:750-766`:
   `perf <frames> frames <t>s = <fps> fps wall | frame min/max <a>/<b> ms`
   - **Caveat:** the printed FPS is the **cumulative average since start**
     (`(f+1)/(tn-t0)`), and min/max are since start too. Ignore the first report
     (startup), then compute the interval FPS between two consecutive reports:
     `interval_fps = (frames2 - frames1) / (t2 - t1)`.
     Average 4+ intervals.
   - Also watch `journalctl -u y2k-desktop -b` when testing via the service.
4. Visual check: keep a reference capture of the baseline (photo of the TV, or run
   without `--scanout` for a fixed frame count and compare the `/tmp/scene.ppm`
   written at exit, `scene.c:774-779`; use the same frame count / time base).
   Check: sky colours/banding, water and reflections, chrome/marble shading, object
   silhouettes (missing faces = winding/culling bug), depth ordering (objects poking
   through each other), labels and UI panels.
5. Restart the service afterwards: `sudo systemctl start y2k-desktop`.

### Rules
- One step = one commit, message like `perf: step N - <what>`.
- Record every step in the results table at the bottom.
- Keep a step only if interval FPS improves beyond run-to-run noise (~0.3 fps) **and**
  visuals match. Otherwise `git revert` that commit (or reset it) and note "reverted".
- If a step is reverted, later steps must still build on the kept state.

---

## Step 0 — Decouple animation time from FPS (do this FIRST)

**Where:** `scene.c:631`: `float t=1.0f+f*0.016f;` inside the frame loop (`scene.c:630`).

**Problem:** animation time advances 0.016 per *rendered frame*, not per second. At
19 fps the animation runs at ~0.32x the intended speed, and every FPS gain from the
later steps speeds the animation up, which makes before/after visual comparisons
misleading.

**Change:** drive `t` from wall-clock time using `mono()` (`scene.c:386-389`,
`CLOCK_MONOTONIC`). `t0` is captured at `scene.c:629`:

```c
float t=1.0f+(float)(mono()-t0);   /* seconds, independent of frame rate */
```

This keeps the original "60 fps-frame" pacing as real-time pacing.

**Verify:** FPS unchanged (expected), animation speed now constant. **Keep Step 0
even though it does not raise FPS**: it is a correctness prerequisite, and the
"keep only if FPS improves" rule does not apply to it. From here on, compare motion
speed across steps freely. Note: after this change the offscreen `/tmp/scene.ppm`
depends on elapsed wall time rather than frame index, so compare captures by eye.
Commit.

---

## Step 1 — Render directly to the window surface (drop the offscreen FBO + full-screen blit)

**Where:**
- `scene.c:450`: EGL config attribs `ca[]` request RGB8 but **no `EGL_DEPTH_SIZE`**.
- `scene.c:456`: `gbm_surface_create(..., GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING)`.
- `scene.c:562-585`: creates `fbo`, `fboTex` (RGBA8 WxH), `fboDep` (depth16 WxH) and the
  pass-through `blitP` program. Comment: "offscreen FBO with real depth".
- `scene.c:636`: `glBindFramebuffer(GL_FRAMEBUFFER,fbo)`.
- `scene.c:708-714`: binds framebuffer 0 and draws a full-screen quad sampling `fboTex`.

**Why it costs:** every frame writes the full scene to the FBO, then reads that
texture and writes the scanout buffer again: roughly two extra full-screen memory
passes per frame on a fill-bound GPU.

**Change:**
1. Add depth to the config: in `ca[]` (`scene.c:450`) add `EGL_DEPTH_SIZE,16` before `EGL_NONE`.
2. After `eglChooseConfig` (`scene.c:451`), verify the chosen config really has depth:
   ```c
   EGLint depth_bits=0, vid=0;
   eglGetConfigAttrib(dpy,cfg,EGL_DEPTH_SIZE,&depth_bits);
   eglGetConfigAttrib(dpy,cfg,EGL_NATIVE_VISUAL_ID,&vid);
   fprintf(stderr,"egl config: depth=%d native_visual=0x%x\n",depth_bits,vid);
   ```
   Also check `n>0`. If `depth_bits==0`, **stop and keep the FBO path** (try
   `EGL_DEPTH_SIZE,24`); record "not supported".
   Also check `vid` is compatible with `GBM_FORMAT_XRGB8888` (it should be
   `GBM_FORMAT_XRGB8888` or `ARGB8888`); a mismatch can make surface creation fail.
3. Bind the default framebuffer instead of the FBO at `scene.c:636`:
   `glBindFramebuffer(GL_FRAMEBUFFER,0)`.
4. Remove the blit at `scene.c:708-714`. Then remove the now-unused FBO setup at
   `scene.c:562-585` (`blitP`, `fbo`, `fboTex`, `fboDep`, `blitT`).
   Keep `skyVbo` (`scene.c:560-561`): the sky quad uses it.

**Verify:**
- Log shows depth >= 16.
- Depth testing still works: objects correctly occlude each other and the water;
  no painter's-algorithm artefacts (the reason the FBO was added, comment at 562-563).
- Reflections still paint on the water (reflection pass disables depth at 675).
- Labels/UI unchanged. Present still works (`setplane ok` in the log).
- FPS should rise. Keep only if it does and visuals match.

---

## Step 2 — Bake the static sky once at startup

**Where:**
- `SKY_VS`/`SKY_FS` `scene.c:294-301`; per-fragment `envS()` with `atan`/`asin` at `scene.c:284`.
- Sky draw `scene.c:639-644`.
- Camera is fixed: `eye`/`ctr` set once at `scene.c:608`, `fwd`/`rs`/`us` computed once at
  `scene.c:611-618`. The sky shader has no `u_time`. So the sky image is identical every frame.

**Change:**
1. At startup (after programs and env textures are ready, and after `fwd`/`rs`/`us` are
   computed), render the sky **once** into a `W x H` texture `skyBakeTex`:
   - Create a temporary FBO with a colour texture (`GL_RGB` + `GL_UNSIGNED_SHORT_5_6_5`
     to save bandwidth/memory, or `GL_RGBA`), no depth needed.
   - Bind it, set viewport `W x H`, draw the existing sky quad with `skyP` exactly as
     `scene.c:639-644` does (including `grade()`, so dithering is baked in too).
   - `glFinish()`, delete the temporary FBO. Restore framebuffer 0.
   - Texture params: `GL_NEAREST` min/mag (1:1 blit), clamp to edge.
2. Each frame, instead of the procedural sky, draw the full-screen quad with a
   trivial textured program (same as the old blit shader at `scene.c:577`:
   `uv=pos*0.5+0.5; gl_FragColor=texture2D(uTex,uv);`).
3. If Step 1 was reverted and the scene still renders into the old FBO, bake into the
   temporary FBO the same way; nothing else changes.

**Verify:** sky looks the same (gradient, sun, clouds, dither). Watch for vertical
flip: the bake and the replay quad must use the same orientation (both in FBO/window
coordinates, no y flip). FPS should rise. Commit if kept.

---

## Step 3 — Draw the sky last, at far depth, to kill sky overdraw

**Where:** `scene.c:636-652`: clear, sky (639-644), then water (646-652), then objects.
The sky shades every pixel, and then the water (a 60-unit plane, `mesh_water(&m_water,32,60.0f)`
at `scene.c:413`) and the meshes overwrite much of it.

**Note:** `SKY_VS` currently puts the sky at `z=0.999` (`scene.c:294`:
`gl_Position=vec4(pos,0.999,1.0)`), not 1.0.

**Change:**
1. Move the sky draw so it happens **after** the opaque objects (`scene.c:686-693`) and
   **before** the labels (`scene.c:695`).
2. Put the sky at the far plane and let depth reject covered pixels:
   - In the sky/baked-sky vertex shader use `gl_Position=vec4(pos,1.0,1.0);` (z = 1.0).
   - Before drawing it: `glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_FALSE);`
   - After drawing it: `glDepthMask(GL_TRUE); glDepthFunc(GL_LESS);` (restore defaults).
   - `GL_LEQUAL` is required at z = 1.0: background pixels still hold the clear depth
     1.0, and `GL_LESS` would reject them (sky would vanish).
3. Reflections (`scene.c:675-683`) are painted with depth writes off onto the water,
   but the water itself wrote depth, so the far sky fails the depth test there and
   reflections survive. Confirm visually.

**Interaction with Step 2:** if the sky is already a cheap baked textured quad, this
step saves only a cheap texture blit over covered pixels, so the gain may be small.
Still worth measuring; revert if it doesn't help.

**Verify:** no sky bleeding over water/objects, no missing sky at edges, labels and UI
on top. Commit if kept.

---

## Step 4 — Replace per-fragment `atan`/`asin` env lookups with a GLES2 cubemap

**Where:**
- `ENVSAMP` macro `scene.c:282-285`: `uniform sampler2D uEnv;` and
  `envS()` computes `atan(r.z,r.x)` and `asin(r.y)` per lookup.
- Used per fragment by the marble branch in `SCENE_FS` (`scene.c:330`) and by
  `WATER_FS` (`scene.c:346`). Also used per vertex by `SCENE_VS` (`scene.c:311`, `scene.c:321`)
  and per fragment by `SKY_FS` (`scene.c:298`, irrelevant if Step 2 baked the sky).
- Two env textures: `envTex` (plain, `bake_env(0)`) and `envTexS` (with silhouettes,
  `bake_env(1)`), `scene.c:528-529`, uploaded at `scene.c:534-541`.
  Sky and water bind `envTex` (`scene.c:642`, `scene.c:649`); the scene binds `envTexS`
  (`scene.c:671`).

**Change:**
1. Build a cubemap on the CPU from each baked equirect image (`ENVW=512`, `ENVH=256`,
   `scene.c:46-47`). For each cube face and each texel, compute the direction, convert
   it to equirect UV with the **same formula** `envS()` uses, and bilinearly sample the
   equirect image (wrap in U, clamp in V).
   Face size: 128x128 or 256x256 per face is plenty.
   Standard GL cube-map direction for face coords `s,t` in [-1,1]
   (`s = 2*(x+0.5)/N - 1`, `t = 2*(y+0.5)/N - 1`):

   | Face target | Direction (x, y, z) |
   |---|---|
   | `GL_TEXTURE_CUBE_MAP_POSITIVE_X` | ( 1, -t, -s) |
   | `GL_TEXTURE_CUBE_MAP_NEGATIVE_X` | (-1, -t,  s) |
   | `GL_TEXTURE_CUBE_MAP_POSITIVE_Y` | ( s,  1,  t) |
   | `GL_TEXTURE_CUBE_MAP_NEGATIVE_Y` | ( s, -1, -t) |
   | `GL_TEXTURE_CUBE_MAP_POSITIVE_Z` | ( s, -t,  1) |
   | `GL_TEXTURE_CUBE_MAP_NEGATIVE_Z` | (-s, -t, -1) |

   Equirect lookup (matching `scene.c:284`):
   `u = atan2(z, x)/(2*pi) + 0.5`, `v = asin(clamp(y/|d|,-1,1))/pi + 0.5`.
   Mind the image row convention: `bake_env` writes row `j` with
   `v=(j+0.5f)/ENVH` (`scene.c:82`), and GL texture row 0 is v=0, so keep the same
   orientation as the current `glTexImage2D` upload (`scene.c:540`).
2. Upload with `glBindTexture(GL_TEXTURE_CUBE_MAP, ...)` and
   `glTexImage2D(<face target>, 0, GL_RGBA, N, N, 0, GL_RGBA, GL_UNSIGNED_BYTE, face)`
   for all six faces. Parameters: `GL_LINEAR` min/mag,
   `GL_CLAMP_TO_EDGE` for S and T (GLES2 has no seamless cubemap filtering, so check
   for faint seams along face edges in reflections).
3. In `ENVSAMP`, change to:
   ```glsl
   uniform samplerCube uEnv;
   vec3 envS(vec3 r){ return textureCube(uEnv, r).rgb; }
   ```
   `textureCube` takes the direction directly; no trig needed. Keep the uniform name
   `uEnv` so the lookups at `scene.c:598-602` still work.
4. Bind with `GL_TEXTURE_CUBE_MAP` instead of `GL_TEXTURE_2D` at `scene.c:642`,
   `scene.c:649`, `scene.c:671` (unit 0). Marble texture stays on unit 1.

**Caveat:** `SCENE_VS` samples `uEnv` in the **vertex** shader (chrome `scene.c:311`,
crystal `scene.c:321`). Vertex texture fetch is optional in GLES2; it works today with
2D textures, but confirm cubemap sampling in the vertex shader compiles and renders on
vc4. If it does not, move that chrome/crystal env lookup into `SCENE_FS` (pass the
reflection vector as a varying).

**Verify:** reflections on water, chrome crystals, marble and the orb match the
baseline (orientation, mirrored left/right, seams). FPS should rise. Commit if kept.

---

## Step 5 — Enable back-face culling (after fixing inconsistent windings)

**Where:** `scene.c:620`: `glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);`
Opaque object pass `scene.c:686-693`; reflection pass `scene.c:675-683`;
water `scene.c:646-652`.

**Winding audit (computed from the builders at `61843d5`; GL default front face is CCW):**

| Mesh (builder) | Used for | Winding |
|---|---|---|
| pyramid (`mesh_pyramid`, `scene.c:151-161`) | centre pyramid | outward (CCW from outside); **open bottom** (no base face) |
| sphere (`mesh_sphere`, `scene.c:162-181`) | orb, small orb | **inward** (all triangles CW from outside) |
| box (`mesh_box`, `scene.c:189-203`) | staircase steps, one crystal | **mixed**: +y, -x, -z faces outward; +x, -y, +z faces inward |
| torus (`mesh_torus`, `scene.c:204-213`) | crystal, `m_torus` | outward |
| lathe (`mesh_lathe`, `scene.c:214-233`) | columns, statue | **inward** |
| water (`mesh_water`, `scene.c:182-188`) | water plane | faces +Y (toward the camera) |
| wire (`mesh_wire`, `scene.c:234-245`) | drawn with `GL_LINES` | n/a |

So **do not just turn on `GL_CULL_FACE`**: it would delete visible faces of the
spheres, lathes and half of every box.

**Change:**
1. Make every closed mesh consistently outward-wound by swapping two indices of each
   inward triangle (or reversing the emitted vertex order): sphere, lathe, and the
   +x/-y/+z faces of the box. Re-run a winding check (per triangle, face normal vs.
   direction from mesh centre / face normal) on the Pi or host.
2. Enable culling for the opaque pass: `glEnable(GL_CULL_FACE); glCullFace(GL_BACK);`
   before `scene.c:686`. The pyramid is open at the bottom; check its reflection.
3. Reflection pass (`scene.c:675-683`): `m_mirror()` (`scene.c:275`) flips Y, which
   reverses winding. Either use `glCullFace(GL_FRONT)` for the reflection pass or leave
   culling disabled there; restore `GL_BACK` afterwards.
4. Water: culling is fine if enabled while it is drawn (front faces point up), but
   check the horizon/far water.
5. The wire torus is `GL_LINES`; culling does not affect lines.

**Verify:** no missing faces on any object or its reflection, from the fixed camera.
Expect a small-to-moderate gain. Commit if kept.

---

## Step 6 — Shader & clear quick wins (each can be its own commit)

1. **Depth-only clear** — `scene.c:637`:
   `glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);`
   The sky covers every pixel, so use `glClear(GL_DEPTH_BUFFER_BIT);`.
   If Step 3 draws the sky last, this is still fine because the sky fills every
   remaining background pixel. Check for garbage pixels at the borders.
2. **`mediump` in fragment shading** — `scene.c:325` declares
   `uniform highp float u_refl; uniform highp vec3 u_cam; uniform highp float u_mat;`
   and `varying highp vec3 vWorld; ... varying highp vec3 vNrm;`; the matching vertex
   outputs are at `scene.c:305`. VC4 fragment `highp` is slower than `mediump`.
   Change them to `mediump` (varyings must match between VS and FS) and inspect
   marble veins/UVs, fresnel rims and reflection placement for precision artefacts.
   Revert if anything shifts visibly.
3. **Integer powers → multiplies**:
   - `pow(fr,2.0)` at `scene.c:315`, `scene.c:320`, `scene.c:321`, `scene.c:329`, `scene.c:346` → `fr*fr`.
   - `pow(fr,3.0)` at `scene.c:330` → `fr*fr*fr`.
   - `pow(lam,8.0)` at `scene.c:321` → `l2=lam*lam; l2*l2*l2*l2`.
   - **Keep** `pow(...,2.5)` (`scene.c:311`) and `pow(...,80.0)` (`scene.c:348`).
   - Note: `pow(x,2.0)` differs from `x*x` for x < 0, but all these bases are
     `1.0-max(dot,0.0)` or `max(dot,0.0)`, i.e. >= 0, so it is safe.

**Verify** each sub-step separately; keep only those that help without visual change.

---

## Step 7 — Build & housekeeping

1. **Build flags:** adopt `-O2 -ffast-math` in the documented build lines
   (`README.md` "Build (on the Pi)", `STATUS.md` deploy command). No `-mfpu=neon`.
   Expect little FPS change (GPU-bound), but faster startup bakes
   (`bake_env` at `scene.c:528-529`) and CPU submission.
2. **Skip the exit PPM dump in scanout mode** — `scene.c:774-779` reads pixels and
   writes `/tmp/scene.ppm` byte by byte with `fputc`. Wrap it in `if(!scanout)`.
   Shutdown only; not an FPS issue.
3. **UI text batching (optional)** — `ui.h`: `ui_text` issues one
   `glBufferSubData` + `glDrawArrays` per string (`ui.h:55-65`), the terminal draws 16
   lines separately (`ui.h:253-257`), `ui_panel` flushes twice (`ui.h:86`, `ui.h:88`).
   `ui_draw` returns immediately when no panel is open (`ui.h:196`), so this does not
   affect the idle desktop. Only do this if open panels visibly lag.
4. **`bootwatch.sh`** snapshots `ps` every 0.5 s for the first ~115 s of boot. If it
   is enabled and diagnostics are finished: `sudo systemctl disable --now bootwatch.service`.
   (It is not enabled by `install-heal.sh`; check with `systemctl is-enabled bootwatch`.)
5. **Presentation warnings:**
   - **Never** switch the present path to `drmModeSetCrtc` while fbcon owns the CRTC:
     on kernel 6.18+rpt it parks the HDMI pixel clock and the TV goes "NO INPUT"
     (`STATUS.md`, `scene.c:11-14`).
   - Do **not** blindly replace `drmModeSetPlane` (`scene.c:739`) with
     `drmModePageFlip`: legacy page flip refuses the RG16→XR24 format change, and the
     current path is proven. Only experiment with a fallback back to `SetPlane` on
     failure, and stop the service first so recovery is just a restart.
   - Keep `--nosetcrtc` in the service.

---

## Results tracking

Fill in on the Pi. FPS = average interval FPS from consecutive `perf ... fps wall`
lines (see protocol), 720p render scaled to 1080p, `--fps_ms 0`, same build flags.

| Step | FPS (720p→1080p) | Delta | Visual OK? | Kept? |
|---|---|---|---|---|
| Baseline (`61843d5`, as deployed) | 19.0 (recorded) | — | yes | — |
| Baseline re-measured (with `-O2 -ffast-math`) | 19.6 (min/avg/p95/max 47.0/51.0/56.5/106.6 ms, mean of 3x90s) | 0 vs `-O0` (19.6; 48.5/50.3/50.0/89.8) — GPU-bound; `-O2` adopted for startup + headroom | yes | baseline |
| 0 — wall-clock animation time | 19.6 (unchanged, as expected) | 0 | yes (motion now real-time at 19 fps) | kept (prerequisite, T1) |
| 1 — direct rendering, drop FBO + blit | 19.8 (45.1/50.6/50.1/93.7 ms; run2 19.7, 44.4/50.1/50.0/106.7) | render-only 19.5→20.7 fps (avg 51.4→48.5 ms, −2.9); scanout fps flat on the vblank grid but frame min −2.6 ms toward the 33.3 step; cpu −1.7 ms; swap 0.4→1.6 ms (surface now a render target) | yes — mean abs diff 0.86/255, 24/921600 px >8, max 30 (depth16→24 + path rounding; imperceptible) | kept (vblank rule: frame time fell, fps flat) |
| 2 — bake static sky | 28.9 (32.9/34.4/50.0/75.3 ms; run2 28.8, 32.1/34.2/48.1/83.2) | render-only 20.7→29.6 fps (avg 48.5→33.9 ms); scanout +9.2 fps; frame min now at the 2-vblank (33.3) step; setplane wait 40→23-26 ms | yes — mean abs diff 0.52/255, 24/921600 hot px (same depth residue as T3, none new) | kept |
| 3 — sky last at far depth (LEQUAL) | 29.3 (29.8/33.5/33.4/70.5 ms; run2 29.0, 29.3/37.1/55.1/67.0) | render-only 29.6→32.0 fps (avg 33.9→31.4); scanout +0.3-0.4 fps; clean-run frame p95 50.0→33.4 (frames hold the 2-vblank step) | yes — diff signature identical to T4 (0.52/255 mean, 24 hot px, none new) | kept |
| 4 — cubemap env lookups | 29.7 (25.0/33.6/33.5/72.6 ms; run2 29.8, 25.6/33.3/40.1/65.7) | render-only 32.0→36.1 fps (avg 31.4→27.8); scanout +0.4-0.8 fps | yes — orientation/mirror/seams OK by eye; mean diff 0.88/255, 8522 hot px = reflection-filter change (expected, not a defect) | kept |
| 5 — back-face culling (fixed windings) | 29.8 (26.0/33.3/33.4/71.4 ms; run2 29.8, 25.2/33.5/33.4/68.7) | render-only 36.1→38.0 fps (avg 27.8→26.4); scanout +0.1 fps | partial — opaque objects pixel-identical; reflection silhouettes changed (6.8k px, water region only): FRONT cull shows the mirrored outside consistently vs T6's draw-order-dependent inside. Heatmap + images in SDD ledger; user adjudicated 2026-12-20: keep new look | kept |
| 6a — depth-only clear | (not shipped) | render-only avg 25.4→26.7 ms (+1.3-1.7, 3+3 interleaved A/B + 2 reproductions); min 22.0→23.0 | yes — pixel-identical (diff 0.0) | reverted — removing the color clear SLOWS this vc4 stack (mixed clear likely takes the fast-clear path) |
| 6b — mediump fragment varyings/uniforms | (skipped) | — | — | skipped — varyings are already declared `highp` where needed; remaining float varyings are mediump; no candidate left that is not a visual-risk change (highest-risk lever, deferred behind measured need) |
| 6c — integer pow → multiplies | (not shipped) | T7 25.0-25.4 avg; +8b 25.2-26.1; +8b+8c 24.9-25.1 (3x interleaved) | yes — pow variants pixel-identical (max diff 1) | reverted — pow removal is noise-level (±0.3 ms) under -ffast-math; not worth the shader churn |
| 7 — build flags / housekeeping | (no change) | -O0 vs -O2 delta 0 at baseline (GPU-bound) | n/a | n/a | kept `-O2 -ffast-math` as the conventional line; no flag changes warranted |
| **Final (acceptance)** | **29.8-29.9 sustained** (623 s: 29.8 wall, 20.5/33.3/33.4/116.6 ms; post-redeploy 29.9, 22.8/33.3/35.7/70.7) | vs 19.6 baseline: **+10.2 fps, frame avg 51→33.3 ms** | yes — final.png vs base-t1: 1.05/255 mean, 15.3k hot px = the documented cumulative signature (T3 depth residue + T6 cubemap filtering + T7 reflection silhouettes), every component eyeballed/adjudicated along the way | **deployed** — /usr/local/bin/scene720 (backup .pre-phase7.20261220), service active, NRestarts=0, journal clean (only the pre-existing per-startup GLERR 0x502) |

> **T1 present-blocking verdict** (2026-12-20, 4x90s scanout runs, unanimous): `swap_blocks=no` (med 0.4 ms), `setplane_blocks=yes` (med 39-40 ms ≈ 2.4 vblanks). Frame floor 47-50 ms = 3 vblanks at 60 Hz. Component split at baseline: cpu ~10.3 ms, swap ~0.4 ms, setplane ~40 ms, sleep ~0.1-0.3 ms. Implication for pacing: the loop is already vblank-paced by the blocking SetPlane — T9 uses Branch A (shallowest non-tearing queue + render time under the vblank steps are the levers; there is no sleep to poll() during).

> **T9 pacing/latency result** (2026-12-20): input latency now instrumented (evdev press → post-present, avg/p95 logged every 120f). **Before/only numbers: avg ~48.5 ms, p95 ~65 ms** (uinput injector, 250 ms cadence, 70 s scanout; steady-state after the first jitter window). Kernel gotcha: evdev timestamps are CLOCK_REALTIME on 6.18/rpt, not MONOTONIC — latency computed in realtime on both ends. Branch A analysis: buffer release is already the shallowest safe depth (B_{N-1} released only after the blocking SetPlane(B_N) latched) and input drains at loop top (≤1 frame wait) — no pacing code change was warranted; the remaining latency lever was render time (T3-T8).

> **T11 acceptance (2026-12-20 04:00):** 623 s service run under injected input: 29.8 fps wall, frame min/avg/p95/max 20.5/33.3/33.4/116.6 ms, 0 present failures, NRestarts=0, throttled=0x0, loadavg ~1.0, wifi-watchdog active, wg0 sane, ping 0/20 loss, uptime unchanged (no reboot). **Fallback ladder NOT needed**: 29.8-29.9 wall IS the 2-vblank cadence (33.3 ms period = 30.0 Hz effective on the 60 Hz panel; the ~0.4% wall deficit is loop-measurement overhead), so no 540p rung, no dynamic-res refactor, no clock changes on the gateway box. **Input latency (deployed, post-fix run): avg 47.9 / p95 61.9 ms** (280 samples, 0 stale) vs 48.5/65 pre-Phase-7-end baseline - slight improvement from the CPU cut, as predicted. Harness gotcha for future runs: the uinput device must exist BEFORE scene starts (scene scans /dev/input/event0-9 once at startup); a service restarted after the injector begins sees the device.

> **T10 reflection + spiral result** (2026-12-20): reflection marginal re-measured at ~2.1 ms post-T7 (per-kind: orb 0.5, chrome labels 0.6) — **no-op by ruling**: sub-ms gains can't move the vblank-quantized frame step and the user approved the current reflection look same-day. Spiral merge **kept** (ca88747): 40 per-item `glDrawElements` → one dynamic VBO + static merged IBO, CPU-transformed positions with normals passed through unchanged (shader lights with raw normals). Render-only **26.2→21.4 ms avg (−4.8 ms, −18%)**, frame min 22.1→18.8; scanout 29.9/29.9 fps (frame avg 33.3, p95 33.4 — still the 2-vblank step; setplane med 23.6→27.7 ms absorbs the freed CPU); **CPU 8.2→4.4 ms** (halved driver overhead ≈120µs/draw). Pixel-identical (diff 0.0). First attempt had a rotation-sign bug (caught by heatmap: 8.8k hot px on the spiral arms, max 255) — fixed, then diff 0.0.

> **T4 driver finding (matters for any future FBO→texture use):** on this vc4/Mesa stack, **sampling a texture that was an FBO color attachment reads black** — the bake readback sees the sky, the sampler sees zeros. Bisected over 4 builds: constant-color FS draws fine (draw path OK); sampling a known-good texture (envTex) in the same program works; keeping the FBO alive doesn't help; the old fboTex only worked because it was re-rendered every frame. **Fix: `glCopyTexSubImage2D` into a fresh plain texture at bake time** (driver-internal read-back path). Baked sky is pixel-faithful (diff 0.52/255 mean).

> **T2 toggle cost table** (2026-12-20, render-only 300f, service stopped, 720p; baseline 19.5 fps / min-avg-max 46.8/51.4/87.9 ms):
> marginal savings — sky 16.6 ms (28.8 fps), water 12.2 (25.6), grade-across-3-shaders 10.0 (24.2), blit 4.9 (21.6), refl 2.3 (20.5), labels+ui 1.0 (19.9).
> clean `--pass-time` attribution (glFinish-serialized, absolutes inflated): sky 18.5 / scene 16.7 / water 16.6 / lbl 7.0 / refl 5.6 / blit 5.2 / ui 0.0 ms avg (p95 within 0.2 of avg everywhere).
> **Blit verdict: 4.9 ms = 9.5% of frame ≥ 8% gate → Task 3 (direct-to-GBM, drop FBO+blit) PROCEEDS.**
> **Grade verdict: NOT free — 10.0 ms (19%) across sky+water+scene at baseline. The sky share disappears with the T4 bake; re-measure `--no-grade` after T4 before deciding T8's placement.**
> Ranking: sky ≈ scene > water >> blit > refl > ui. Note: lbl pass-time 7.0 ms vs 1.0 ms marginal — the per-frame label `glBufferSubData` stalls on GPU idle in serialized mode (supports 7.3's sync-point suspicion; marginal cost low, deprioritized).
