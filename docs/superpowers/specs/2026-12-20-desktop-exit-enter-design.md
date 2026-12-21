# Desktop Exit/Enter Design (brycemode)

Date: 2026-12-20
Status: approach A approved in conversation; doc pending user approval

## Intent and why

The y2k desktop (`scene720` via `y2k-desktop.service`) has no in-app way to
reach the real console, and no easy way back. Today desktop→shell means SSHing
in and running `sudo systemctl stop y2k-desktop` (STATUS.md:78), and
shell→desktop means `sudo systemctl start y2k-desktop` over SSH. Goal: make
both directions a first-class local operation — Esc + confirm to exit, one
word (`brycemode`) to re-enter.

## What the user decided

- Exit lands on the **real Linux console on tty1**, not the desktop's internal
  TERMINAL-icon app (libvterm) — that app and its leave chords are untouched.
- tty1 **auto-logs in as carl**, so `brycemode` is one word away after exit.
  User accepts: physical keyboard access = carl's shell without a password.
- Exit gesture: **Esc** on the bare desktop opens a prompt dialog; **Enter**
  confirms, **Esc** cancels.
- Enter gesture: carl types **`brycemode`** at a terminal (tty1 console or
  SSH — same command either way) to activate the desktop.

## Goals

1. Esc → dialog → Enter exits the desktop cleanly and reveals carl's logged-in
   console on the physical screen.
2. `brycemode` on any carl shell starts the desktop.
3. No new daemons, no IPC; reuse the systemd service, the ui_state machine,
   and the existing confirm-dialog pattern.

## Non-goals

- No changes to panel Esc semantics (Music / WireGuard / editor / peer detail).
- No desktop session-state persistence across exit/enter (restarts with
  `--select 1`, as today).
- No power actions (shutdown/reboot) in the dialog.
- No changes to `y2k-desktop.service` itself.

## Anti-goals

- Do not break the boot path (fbcon → service borrows the CRTC/plane) or the
  WireGuard/SSH access paths.
- No VT switching: the desktop presents via a DRM plane that covers the screen
  regardless of the active VT, so switching VTs cannot hide it.
- Do not keep scene720 alive while hidden (approach B, rejected below).

## Constraints (from inspection, 2026-12-20)

- scene720 presents with `drmModeSetPlane` into fbcon's borrowed plane
  (`--nosetcrtc`). There is **no exit cleanup today**: no signal handlers, no
  atexit, no scanout teardown (scene.c:1246-1247).
- `y2k-desktop.service`: root, `Restart=on-failure`, `RestartSec=5`;
  ExecStartPre requires HDMI-A-1 connected and waits up to 15 s for a lingering
  scene720 to exit (DRM-master deadlock guard). A clean exit(0) does **not**
  trigger restart; a requested `systemctl stop` does not either.
- Keyboard is raw evdev (scene.c:899-942), **no EVIOCGRAB on the bare desktop**:
  keys typed while the desktop shows also reach the hidden tty1 session. With
  auto-login that is a live bash (readline garbage for arrows/Enter; nothing
  executes unless a full command is typed). Same exposure class as the current
  login-prompt setup; accepted.
- carl has passwordless sudo. `getty@tty1` is active; tty1 is the active VT.
  `consoleblank=0` is already set so the console never blanks.
- `tests/key_inject.c` exists (uinput KEY_ESC injector) for playtesting.

## Design

### Exit path (scene720/ui.h changes)

- New exit-confirm UI: a new `ui_state` value or a `wg_exit_ask`-style flag —
  builder's call, whichever fits the state machine. Visuals must match the
  WireGuard panel confirm precedent: dim backdrop (ui.h:30, 364-369 pattern),
  panel, status-band text in the existing style — proposed copy:
  `EXIT TO TERMINAL?` / `ENTER EXIT   ESC CANCEL` (exact wording tunable in
  playtest).
- Esc opens the dialog **only when `ui_state==0`** (bare desktop). Inside
  panels Esc keeps its current back/close behavior. Zoom states unchanged.
- In the dialog: Enter → exit sequence; Esc → back to `ui_state=0`. Other keys
  are ignored by the dialog (they leak to the hidden bash; accepted). Whether
  to EVIOCGRAB while the dialog is up is the builder's call; leaking is
  harmless (Enter = empty command, Esc cancels a readline line).
- Exit sequence: hand the display back to fbcon (see below), then exit with
  status 0 → unit goes inactive, no restart. If handback proves awkward, the
  fallback is forking `systemctl stop y2k-desktop` before exiting — same end
  state.

### Plane handback (the risk area — hardware decides)

- STATUS.md:78 reports the console returns when the service is stopped, but no
  cleanup code exists. Plan: start with the simplest exit (clean `exit(0)`,
  whatever process teardown/kernel already do) and playtest on the real screen.
- If the screen freezes or stays black: add explicit handback before exit —
  disable our plane (`drmModeSetPlane` with fb 0) and wake fbcon (fbcon
  blank/unblank sysfs or a VT re-activate) — then exit.
- This is the main playtest iteration point.

### Enter path (`brycemode`)

- New `/usr/local/bin/brycemode`, root:root 0755, POSIX sh:

      #!/bin/sh
      exec sudo systemctl start y2k-desktop

- Works from tty1 (auto-login carl shell) and SSH (passwordless sudo). If the
  desktop is already running, `systemctl start` is a no-op success.
- The unit's ExecStartPre guards (HDMI connected, wait for lingering scene720)
  make re-entry race-safe. No unit changes.

### Auto-login (getty@tty1)

- Drop-in `/etc/systemd/system/getty@tty1.service.d/override.conf`:

      [Service]
      ExecStart=
      ExecStart=-/sbin/agetty <existing flags preserved> --autologin carl

- Exact existing flags are read from `systemctl cat getty@tty1` at
  implementation time — do not guess them.
- Effect: carl's login bash runs on tty1 from boot, hidden beneath the desktop
  plane; revealed on exit.
- `systemctl daemon-reload` + `systemctl restart getty@tty1` to apply. Restart
  of getty@tty1 does not touch the desktop; doing it while the desktop covers
  the screen is invisible to the user.

### Testing (DDT)

- Build/install per the existing flow (build in /tmp on the Pi → install to
  /usr/local/bin per install-heal.sh pattern; restart service to test).
- Playtest with the user on real hardware:
  1. Esc on the bare desktop → dialog appears; Esc cancels; Enter exits →
     carl's console prompt visible on the physical screen.
  2. Type `brycemode` → desktop returns.
  3. Reboot (user performs) → desktop autostarts; console auto-logged-in
     beneath; exit/enter cycle still works.
  4. Regression: Esc inside Music/WG/editor unchanged; `--select 1` start icon
     unchanged; TERMINAL icon + Ctrl+Alt+Q unchanged.
- Lock-in tests only after the user confirms behavior (DDT rule).

## Left to the builder

- ui_state vs flag implementation of the dialog; dialog key-grab decision.
- Whether plane handback needs the explicit reset (hardware decides).
- Final dialog copy (match existing style; user may tweak in playtest).
- Install mechanics on the Pi: get `brycemode` and the getty drop-in onto the
  device (scp or ssh heredoc), `daemon-reload`, restart getty@tty1.

## Approaches (considered)

- **A (chosen): the systemd service is the door.** Exit = clean process exit →
  unit inactive → auto-login console revealed; enter = `sudo systemctl start`
  via `brycemode`. Reuses service, UI machine, evdev, existing dialog pattern;
  no new daemons; keeps systemd restart protection for crashes.
- **B (rejected): keep scene720 alive, hide the plane.** Exit disables the
  plane and the process idles; `brycemode` signals it to re-present. Rejected:
  invisible long-running process needing new idle logic, a new signal/IPC path,
  dual input targets (hidden process + console), and loss of systemd restart
  protection. Same plane-handback risk as A.
- **C (rejected): VT switch.** Leave the desktop on tty1, switch to another
  getty VT. Rejected: the DRM plane covers the screen regardless of active VT,
  so a VT switch cannot hide the desktop.
