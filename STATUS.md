# Pi Zero W Y2K Desktop — Pause State (2026-12-19 ~23:20 EST)

> **UPDATE 2026-12-20 — Phase 7 (speed + input lag) complete.** Deployed binary is now built from scene.c at the Phase-7 HEAD with `gcc -O2 -ffast-math -DW=1280 -DH=720`. Scanout went 19.6 → ~30 fps sustained (2-vblank cadence on the 60 Hz panel: frame avg 33.3 ms, p95 33.4 ms) at 720p→1080p plane scaling, with measured input latency (avg/p95, logged by the binary every 120 frames) instead of guessed. CPU per frame halved by the T10 spiral draw-call merge (8.2→4.4 ms). Full per-step results, verdicts, and reverted experiments: `PERF_PLAN.md` (results table + notes). The historical notes below describe the pre-Phase-7 state and remain accurate for the DRM root causes.

## Status: WORKING (first desktop this Pi has ever shown)

Service `y2k-desktop` runs scene720 in borrow-and-present mode; the Y2K scene
is visible and animating on the 1080p TV. Animation is slow (GPU-bound at
1080p on V3D 2.1; strace census suggested roughly 6-12 fps; CPU only ~8%).

**Deployed binary** = built from scene.c @ commit `4d044e8` (below). The
`drmSetMaster` line in scene.c HEAD is EXPERIMENTAL — committed but not yet
built/deployed/verified on the Pi.

Deploy command (on Pi):
    cd ~/src && gcc -I/usr/include/libdrm -DW=1920 -DH=1080 scene.c \
      -o /usr/local/bin/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm
Service unit: /etc/systemd/system/y2k-desktop.service (local copy in repo root).
ExecStart: `/usr/local/bin/scene720 --scanout --nosetcrtc --select 1 --fps_ms 33`

## The two root causes (both proven)

1. **drmModeSetCrtc over a live fbcon kills HDMI on kernel 6.18+rpt.**
   TMDS pixel clock parks (tmds_char_rate 148500000 -> 2000, HVS 8MHz) while
   DRM reports success. Same-mode 1080p->1080p, clean boot, with/without
   flips — every time. Family of raspberrypi/linux#7564; our firmware
   (Sep 15 2026) already includes the announced fw-side fix, so the residual
   bug is kernel-side (clk prepare/unprepare ordering vs vc4_hdmi rate
   requests). NEVER modeset while fbcon owns the CRTC.
2. **Legacy PageFlip refuses format changes** (drm_plane.c:
   `old_fb->format != fb->format -> -EINVAL`). fbcon scans out RG16 (RGB565);
   scene renders XR24. Fix: `drmModeSetPlane` — a plane-only atomic update
   that allows the format change and never modesets. Verified: TMDS steady
   148.5MHz, plane 86 scans out scene720's XR24 fb, picture + animation.

## Key mechanics learned (hard-won, keep)

- `DRM_CLIENT_CAP_UNIVERSAL_PLANES` must be set or GetPlaneResources lists
  ONLY overlay planes (48 of 56 here) — the primaries (incl. fbcon's plane 86)
  are hidden. Discovery: iterate planes, match `pl->crtc_id == kms_crtc`.
- SETPLANE / SETCRTC / PAGE_FLIP ioctls are gated `DRM_MASTER`
  (drm_ioctl.c); non-master clients get **-EACCES**. scene720 holds DRM
  master — proven when a competing probe's drmSetMaster got **EBUSY** while
  scene720 ran. Which startup call acquires master is unidentified (no
  drmSetMaster in scene.c @4d044e8; possibly EGL/GBM/Mesa path). HEAD adds an
  explicit `drmSetMaster(fd)` at open (untested).
- fbcon plane: plane[86] on crtc[97] (pixelvalve-2), connector[35] HDMI-A-1.
  56 planes total (4 primary, 4 cursor, 48 overlay).
- debugfs state: /sys/kernel/debug/dri/0/state — grep `tmds_char_rate`
  (alive=148500000, dead=2000), `Core Clock Rate` (alive=137600000,
  parked=8001000), `plane[86]` section for fb owner/format.
- Old SetCrtc build kept at /usr/local/bin/scene720.setcrtc.bak on the Pi.

## Open questions / next steps (pick up here)

1. **Speed**: scene was designed for 720p (name says it all). Rendering at
   1080p is 2.25x the pixels. Whether vc4/BCM2835 accepts a 1280x720 src
   scaled onto the 1080p CRTC via SetPlane is UNTESTED — the scaling probe
   died on EACCES before master was proven. Test it (stop service first so
   the probe can take master, or add a debug path in scene.c). If scaling
   works: build -DW=1280 -DH=720 and set crtc_w/h from kms_mode (current
   code passes W,H as crtc dims — needs a tweak for a 720p build on a 1080p
   CRTC). Also fps_ms=33 could likely drop (CPU is only ~8%).
2. **Reboot verification**: never done end-to-end. Expected: boot -> fbcon
   (1080p) -> y2k-desktop service -> scene appears unsupervised. This reboot
   also activates `consoleblank=0` (already staged in /boot/firmware/cmdline.
   txt, one line only — firmware ignores line 2+). Without it the console
   blanks after ~10min (DPMS off may kill our presentation).
3. **Cold-boot-without-fbcon path**: if fbcon never comes up (cable late),
   `--nosetcrtc` finds no bound plane -> exit(1) -> systemd retries every 5s.
   Whether a from-scratch SetCrtc (no fbcon to poison) works is unknown.
4. **Lock-in tests** (DDT step 3): only after user confirms final behavior
   across a reboot. High-level: service comes up, TMDS alive, plane owned by
   scene720, no setcrtc/pageflip errors in journal.

## Recovery if the display ever dies

    sudo systemctl stop y2k-desktop   # login console returns (TMDS-proven good)

## Access patterns

    ssh -i "$env:USERPROFILE\.ssh\pi_zero" -o StrictHostKeyChecking=accept-new -o ConnectTimeout=8 -o BatchMode=yes carl@10.0.0.224
    # remote scripts: base64-pipe to avoid CRLF mangling (see field-test.sh)
    # WiFi is flaky under load; find_pi.ps1 recovers the IP after drops.
    # wifi-watchdog reboots the Pi after 3x20s of no router pings.
