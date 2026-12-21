# Desktop Exit/Enter (brycemode) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans (native inline — the repo's standing default per AGENTS.md) to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Esc → confirm dialog exits the y2k desktop to carl's console on tty1; `brycemode` typed at any carl shell (console or SSH) brings the desktop back.

**Architecture:** The systemd service is the door. Exit = scene720 sets a quit flag → breaks the main loop → normal cleanup → `exit(0)` → `y2k-desktop.service` goes inactive (`Restart=on-failure` ignores status 0) → the auto-login console underneath is revealed. Enter = `/usr/local/bin/brycemode` → `sudo systemctl start y2k-desktop`. The dialog reuses the existing `ui_state` machine and the WireGuard-panel confirm pattern. Auto-login via a `getty@tty1` drop-in adding `--autologin carl`, activated at next reboot (deliberately not restarted while the desktop is up — see Global Constraints).

**Tech Stack:** C (scene.c single translation unit with ui.h/wg.h/term.h/keymap.h), EGL/GLES2/GBM + DRM KMS scanout (`--scanout --nosetcrtc` plane borrow), systemd units/drop-ins, agetty/login, POSIX sh.

**Spec:** `docs/superpowers/specs/2026-12-20-desktop-exit-enter-design.md`

## Global Constraints

- **DDT gate (AGENTS.md overrides the TDD default):** no committed lock-in tests until the user has playtested and confirmed (Task 4). Throwaway on-device checks are fine; committed tests are Task 5 only.
- Never modify: `y2k-desktop.service`, WireGuard config/iptables, panel Esc semantics (Music/WG/editor/peer-detail), the TERMINAL icon + Ctrl+Alt+Q behavior, or the `--select 1` start.
- Exit must be a clean `exit(0)` through the normal main-loop cleanup. Dying by signal would trigger `Restart=on-failure` and the desktop would reappear after 5 s.
- Dialog copy verbatim: `EXIT TO TERMINAL?` and `ENTER EXIT   ESC CANCEL` (the WG precedent line `ENTER EXIT   ESC STAY` uses three spaces between the halves).
- Auto-login user: `carl` (uid 1000, shell `/bin/bash`).
- The getty drop-in preserves the live unit's ExecStart arguments verbatim and only adds `--autologin carl`. Live line (verified 2026-12-20): `ExecStart=-/sbin/agetty -o '-- \\u' --noreset --noclear - ${TERM}`.
- **Do not restart `getty@tty1` while the desktop is running.** The unit has `TTYVTDisallocate=yes` and the desktop borrows fbcon's CRTC/plane — a VT dealloc/realloc under a live plane is the exact fragility the service's own comments warn about. Drop-in activates at next getty start (reboot). If immediate activation is ever wanted: restart getty@tty1 only while the console is showing (desktop stopped).
- Strip CR from every payload file copied to the Pi after transfer with `sed -i 's/\r//g' <files>` (no `$` — PowerShell can't eat it; CRs only occur at line ends in these text payloads, so a global strip is exact). The repo checks out CRLF on Windows; stripping is mandatory for `.sh`/`.conf`/`.py`. C files need no stripping (gcc tolerates CRLF; previous scene.c deploys scp'd directly).
- Build on the Pi, canonical line: `gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil` (sources in `~/src`; if flags drift, cross-check the newest build line in `docs/superpowers/plans/2026-12-20-wireguard-app-mode.md`).
- SSH to the Pi: `ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224` (passwordless sudo). From PowerShell, inner double quotes in remote commands get stripped — two proven forms only: (1) **PS single-quoted remote command** when it contains no inner quotes (remote `$var`/`$?` pass through literally and expand in remote bash — e.g. `echo RC=$?`); (2) **PS double-quoted remote command with inner single quotes** for sed et al, keeping every `$` out of the remote script (e.g. `s/\r//g`, never `s/\r$//`).
- Restarting `y2k-desktop` is for deployment only; reboots are user-driven only.

## Review Focus

- Esc inside an open panel (Music/WG/editor/peer-detail) must back out/cancel, never open the exit dialog → Task 5 logic test pins the state transitions; Task 4 playtest step 4 covers the rest.
- After confirming exit, the desktop must STAY exited (no 5 s restart re-appearance) → systemd semantics can't be unit-tested offscreen; Task 5 pins the code side (`ui_quit` set → loop break → exit 0 path) and Task 4 playtest step 2 pins the behavior.
- Plane handback: the physical screen must show the console prompt after exit, not a frozen last frame or black → hardware-only; Task 4 playtest step 2, with the spec's explicit-handback fallback if it fails.
- `brycemode` while the desktop is already running → no-op success, exactly one scene720 instance → Task 3 verification step (pgrep count).
- Keys typed while the desktop shows leak to the hidden console session (accepted in spec); the dialog's Enter/Esc must not cause visible damage there, and the user decides in playtest whether they want a full keyboard grab → Task 4 playtest notes.

## File Structure

- Modify `ui.h` — new exit-confirm state (5), key handling, draw, `ui_quit` flag, `ui_force` clamp, header comment.
- Modify `scene.c` — main-loop quit check → existing cleanup → exit 0. (`--open N` parsing already passes N through to `ui_force`.)
- Create `brycemode.sh` (repo root) — installed verbatim as `/usr/local/bin/brycemode`.
- Create `getty-tty1-autologin.conf` (repo root) — installed as `/etc/systemd/system/getty@tty1.service.d/override.conf`.
- Create (Task 5, only after confirmation) lock-in tests under `tests/`.
- Pi-side: sources in `~/src`, build at `/tmp/scene720`, install `/usr/local/bin/scene720`.

---

### Task 1: Exit-dialog code + payload files (repo)

**Files:**
- Modify: `ui.h` — state machine (ui.h:17), `wg_exit_ask` precedent (ui.h:22, 319-323), key dispatch `ui_key` (ui.h:297-356), dim backdrop pattern (ui.h:30, 364-369), WG confirm text style (ui.h:459-462), `ui_force` clamp (ui.h:167), header comment (ui.h:4)
- Modify: `scene.c` — input drain (scene.c:920-942), main-loop cleanup (scene.c:1246-1247), `--open` parse (scene.c:582)
- Create: `brycemode.sh`
- Create: `getty-tty1-autologin.conf`

**Interfaces:**
- Consumes: existing `ui_key(code,value,&sel)`, `ui_draw`, `ui_tick`, `ui_force(N)`, `wg_exit_ask` flag pattern, `ui_alpha` dim-backdrop pattern, `ui_panel`/`ui_text` primitives.
- Produces: `ui_state==5` = exit-confirm; global `ui_quit` (int flag, declared exactly like `wg_exit_ask`, set to 1 on Enter in state 5); `ui_force` accepts 0–5 so `--open 5` renders the dialog; scene.c breaks its main loop and exits 0 when `ui_quit`.

- [ ] **Step 1: Read the touchpoints.** Read `ui.h` in full and the `scene.c` main loop + cleanup, confirming the explore references above still match (line numbers drift). Note how existing branches filter key press vs release (value==1) and how `wg_exit_ask` is declared.

- [ ] **Step 2: Add state 5 key handling in `ui_key`.** Name the state per local convention (numeric `5` with a comment is fine). In the state-0 branch: Esc (press only) → `ui_state=5`. New state-5 branch: Enter → `ui_quit=1`; Esc → `ui_state=0`; every other key ignored. No EVIOCGRAB for the dialog (spec: leaks are harmless). States 1–4 untouched.

- [ ] **Step 3: Add state-5 draw/tick + clamp.** `ui_draw` state 5: dim backdrop over the live desktop scene (Music-window pattern), panel, and the two verbatim copy lines from Global Constraints, styled after the WG confirm (ui.h:459-462). `ui_tick` state 5: no-op. Widen `ui_force` clamp to 0–5. Update the ui.h:4 comment if it now misdescribes Esc behavior.

- [ ] **Step 4: Quit plumbing in `scene.c`.** After the input-drain block in the main loop: `if (ui_quit) break;` so control falls through to the existing EGL/GBM cleanup and the process ends with status 0. No signal handlers, no direct `exit()` from ui.h.

- [ ] **Step 5: Create `brycemode.sh`** (repo root), verbatim:

```sh
#!/bin/sh
exec sudo systemctl start y2k-desktop
```

- [ ] **Step 6: Create `getty-tty1-autologin.conf`** (repo root), verbatim:

```
[Service]
ExecStart=
ExecStart=-/sbin/agetty -o '-- \\u' --noreset --noclear --autologin carl - ${TERM}
```

(Third line = the live unit's ExecStart verified 2026-12-20, with `--autologin carl` inserted before `- ${TERM}`. Keep the `\\u` double backslash exactly as the unit file has it.)

- [ ] **Step 7: Commit.**

```bash
git add ui.h scene.c brycemode.sh getty-tty1-autologin.conf
git commit -m "feat: desktop exit-to-console dialog (Esc) + brycemode/getty-autologin payloads"
```

(No build is possible on Windows; build verification is Task 2. Fix-forward commits are fine.)

---

### Task 2: Deploy, build, offscreen dialog check, service restart

**Files:** Pi-side `~/src/ui.h`, `~/src/scene.c`, `/tmp/scene720`, `/usr/local/bin/scene720`. Throwaway checks only — nothing committed (DDT gate).

**Interfaces:** Consumes Task 1 repo files. Produces: new scene720 running as the service; machine-checked proof the dialog renders.

- [ ] **Step 1: Copy sources.** (No CR stripping — C files, gcc tolerates CRLF; matches previous deploys.)

```
scp -i "$env:USERPROFILE\.ssh\pi_zero" ui.h scene.c carl@10.0.0.224:~/src/
```

- [ ] **Step 2: Build on the Pi.**

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil && echo BUILD-OK'
```

Expected: `BUILD-OK`, no errors (warnings acceptable). If the build fails on flags/sources, cross-check the newest build line in `docs/superpowers/plans/2026-12-20-wireguard-app-mode.md`.

- [ ] **Step 3: Stop the service** (physical screen drops to the console for the duration — expected, seconds):

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'sudo systemctl stop y2k-desktop && systemctl is-active y2k-desktop; echo STOPPED'
```

- [ ] **Step 4: Render every state offscreen.** Established pattern: `docs/superpowers/plans/2026-12-20-terminal-app.md:323`.

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'for N in 0 1 2 3 4 5; do sudo /tmp/scene720 --open $N --frames 30 --fps_ms 0 >/tmp/render_$N.log 2>&1; sudo cp /tmp/scene.ppm /tmp/state_$N.ppm; done; echo RENDER-DONE; ls -la /tmp/state_*.ppm; grep -i error /tmp/render_*.log || echo NO-ERRORS'
```

Expected: `RENDER-DONE`, six `/tmp/state_N.ppm` files, `NO-ERRORS`. State 5 must render without crashing — that alone proves the new state-machine entry works. (PS single-quoted form; `$N` expands in remote bash.)

- [ ] **Step 5: Throwaway pixel sanity (not committed, DDT gate).** Write a checker locally to `C:\Users\wooho\AppData\Local\Temp\opencode\check_exit.py` (NOT in the repo), modeled on `tests/check_wg_ppm.py`: parse `/tmp/state_0.ppm` and `/tmp/state_5.ppm` and assert (a) the frames differ, (b) state_5's outer-region pixels are darker than state_0's (dim backdrop), (c) state_5 has light text-like pixels in the middle band. scp it to the Pi `/tmp/` and run `python3 /tmp/check_exit.py`; expect a printed verdict. If the verdict fails, fix in repo (Task 1 files), re-copy, rebuild, re-check, then commit the fix.

- [ ] **Step 6: Install + restart + verify.**

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'sudo install -m 755 /tmp/scene720 /usr/local/bin/scene720 && sudo systemctl start y2k-desktop && sleep 2 && systemctl is-active y2k-desktop && pidof scene720 && echo DEPLOY-OK'
```

Expected: `active`, one PID, `DEPLOY-OK`.

- [ ] **Step 7: No commit** (deployment task; any code fixes were committed in Step 5's fix-forward).

---

### Task 3: Pi system config — brycemode + auto-login drop-in

**Files:** Pi-side `/usr/local/bin/brycemode`, `/etc/systemd/system/getty@tty1.service.d/override.conf`.

**Interfaces:** Consumes Task 1 payload files. Produces: `brycemode` on PATH for carl (console + SSH); `getty@tty1` configured to auto-login carl at next start (reboot).

- [ ] **Step 1: Copy payloads + strip CR** (form (2) from Global Constraints: PS double-quoted outer, inner single quotes, no `$`).

```
scp -i "$env:USERPROFILE\.ssh\pi_zero" brycemode.sh getty-tty1-autologin.conf carl@10.0.0.224:/tmp/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "sed -i 's/\r//g' /tmp/brycemode.sh /tmp/getty-tty1-autologin.conf; echo STRIPPED"
```

- [ ] **Step 2: Install brycemode + verify content.**

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'sudo install -m 755 /tmp/brycemode.sh /usr/local/bin/brycemode && which brycemode && cat /usr/local/bin/brycemode'
```

Expected: `/usr/local/bin/brycemode`, content exactly the two lines from Task 1 Step 5 (no CR garbage).

- [ ] **Step 3: brycemode no-op test** (desktop is running from Task 2 — must stay a single instance):

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'brycemode; echo RC=$?; systemctl is-active y2k-desktop; pgrep -xc scene720'
```

Expected: `RC=0`, `active`, `1`. (Single-quoted PS string so `$?` survives to remote bash.)

- [ ] **Step 4: Install the drop-in + reload.**

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'sudo mkdir -p /etc/systemd/system/getty@tty1.service.d && sudo install -m 644 /tmp/getty-tty1-autologin.conf /etc/systemd/system/getty@tty1.service.d/override.conf && sudo systemctl daemon-reload && echo DROPIN-OK'
```

- [ ] **Step 5: Verify the unit merges correctly.**

```
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 'systemctl cat getty@tty1 --no-pager | tail -6'
```

Expected: the drop-in shown with `ExecStart=` (clear) followed by the agetty line containing `--autologin carl` and the original flags verbatim. **Do NOT restart getty@tty1** (Global Constraints).

- [ ] **Step 6: No commit** (payloads were committed in Task 1; this task only installs them).

---

### Task 4: Playtest handoff (DDT gate — user confirms before anything is locked in)

**Files:** none (verification task).

**Interfaces:** Consumes Tasks 2–3. Produces: user-confirmed behavior, or a fix list that loops back through Task 1 files → Task 2 redeploy.

- [ ] **Step 1: Ask the user to reboot the Pi** (this also activates the auto-login drop-in and re-verifies desktop autostart). Wait for it to come back; verify reachable and `systemctl is-active y2k-desktop` = `active`.

- [ ] **Step 2: Hand the user this playtest script:**

> 1. At the desktop: press **Esc** once → the "EXIT TO TERMINAL?" dialog appears. Press **Esc** → it closes and the desktop behaves normally.
> 2. Press **Esc**, then **Enter** → the desktop exits. Watch the screen for 10 seconds: carl's bash prompt should appear (possibly with stray garbage lines from keys typed during desktop use — `clear` is fine) and the desktop must NOT reappear after ~5 s. **If the screen freezes on the last desktop frame or goes black, stop and report it** — that's the plane-handback risk; there's a fallback ready.
> 3. At the console: type `brycemode` → the desktop should return within a few seconds.
> 4. Regression: arrows/Enter still navigate desktop icons; open Music → Esc backs out (no dialog); open WireGuard → Esc shows the old "EXIT WIREGUARD?" confirm (not the new dialog) and Enter closes it; editor/peer-detail Esc unchanged; TERMINAL icon + Ctrl+Alt+Q unchanged.
> 5. Report: dialog look/feel, anything weird on the console after exit, and whether auto-login worked (step 2 showed a bash prompt with no password prompt). Note: while the desktop is up, typing letters+Enter on the keyboard reaches the hidden console shell — expected under auto-login; say if you'd rather the desktop grab the keyboard fully.

- [ ] **Step 3: DDT gate.** Wait for the user's verdict. If anything is wrong: fix in the Task 1 files, redeploy via Task 2, hand the script again — repeat until confirmed. **Plane-handback failure** → implement the spec's explicit handback (disable our plane with `drmModeSetPlane` fb 0 + wake fbcon via blank/unblank sysfs or VT re-activate) before exiting, then redeploy.

- [ ] **Step 4: On confirmation, proceed to Task 5.**

---

### Task 5: Lock-in tests (ONLY after Task 4 confirmation)

**Files:**
- Create: `tests/ui_test.c` (preferred form — see Step 1) and/or `tests/check_exit_ppm.py` + `tests/exit_dialog_smoke.sh`
- Test: as created; run on the Pi per existing test patterns

**Interfaces:** Consumes confirmed behavior from Task 4. Produces: committed regression tests covering the confirmed semantics only (DDT: high-level behavior, not implementation detail).

- [ ] **Step 1: Confirm test form.** Review finding: `ui.h` does not compile host-side standalone (GL types, `DIR`/`opendir`, no self-contained includes — it only builds after scene.c's preamble), so a pure logic test would need stub headers. Prefer the on-Pi key-inject scenario harness (Step 2a) + exact-color render assertions (Step 2b); stub-header logic test only if the harness proves infeasible.

- [ ] **Step 2a: Key-inject scenario harness on the Pi** (extend `tests/key_inject.c`; stop the service first so `/tmp/scene.ppm` isn't contended). Run standalone offscreen `scene720 --frames 300` in background, inject uinput keys (events queue in the kernel buffer and are drained per frame — timing-forgiving), read the final `/tmp/scene.ppm` and process state per run:
  - Esc press on bare desktop → dialog drawn (exact text color present);
  - Esc press in dialog → back to state 0 (no dialog text);
  - Esc autorepeat (value==2) on bare desktop → dialog does NOT open;
  - Enter autorepeat in dialog → single quit: standalone process exits 0 once;
  - Enter press in dialog → process exits 0 (the `ui_quit` path);
  - Enter press while any panel is open (states 1-4) → process stays alive, panel still drawn (`ui_quit` negatives — the most destructive regression mode);
  - Esc press in state 2 → old "EXIT WIREGUARD?" confirm drawn, state stays 2 (panel regression);
  - `--open 6` → clamps to state 0 (no dialog text).

- [ ] **Step 2b: Visual render assertions** (follow `tests/wg_render_smoke.sh` + `tests/check_wg_ppm.py`): `--open 5 --tfix F` vs `--open 0 --tfix F` and vs `--open 5 --no-ui --tfix F` → assert exact dialog text color (255,217,140) count above threshold with-ui vs ~0 with `--no-ui`, plus dim-band luminance drop. Never use absolute amber thresholds against the animated sky (ledger ruling, Task 2).

- [ ] **Step 3: Run the tests on the Pi**, copy sources/tests over per the established scp pattern, build, run. Expected: PASS.

- [ ] **Step 4: Commit.**

```bash
git add tests/
git commit -m "test: lock-in desktop exit dialog (Esc confirm, panel regressions)"
```

---

## Out of scope (recorded so nobody sneaks them in)

- Desktop session-state persistence across exit/enter.
- Keyboard grab on the bare desktop (dialog leak is accepted; user may request it after playtest).
- Power actions in the dialog; `getty@tty1` restart while the desktop is up.
- Any change to `y2k-desktop.service`, the WireGuard setup, or panel behavior.
