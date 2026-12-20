# Y2K Desktop Terminal Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the TERMINAL placeholder with a real interactive Linux terminal (PTY + libvterm) presented on the terminal cube's face via a camera fly-in, with the desktop unchanged.

**Architecture:** `keymap.h` translates evdev US-QWERTY events; `term.h` owns the PTY shell (as `carl`), libvterm screen, and key encoding; `termdraw.h` renders the 80x24 grid with per-cell colors on the cube face; `scene.c` gets a four-state presentation machine (desk / zoom-in / terminal / zoom-out), camera interpolation, keyboard grab in terminal mode, and the leave chord. `genfont.py` grows the atlas with box-drawing and block glyphs.

**Tech Stack:** C (single translation unit, GLES2/EGL/GBM/KMS), libvterm 0.3.3, `forkpty` (-lutil), evdev, Python/PIL for the atlas, Raspberry Pi Zero W (armv6l, Raspbian trixie).

**Spec:** `docs/superpowers/specs/2026-12-20-terminal-app-design.md`

## Global Constraints

- Repo `D:\PiZero`, branch `feat/desktop-app`. Never `git add -A`; `renders/` is pre-existing untracked output. Stage named files only.
- Target: Pi Zero W (armv6l), 1280x720 render, KMS scanout via `--scanout --nosetcrtc`; service file and scanout/present path are **not** modified.
- Only new dependency: `libvterm-dev` (apt, 0.3.3-3). No X11, no compositor, no other libraries.
- Terminal session runs as **carl** (uid 1000, gid 1000, `/home/carl`, `/bin/bash`) even though the service runs as root; `carl` has passwordless sudo.
- Keyboard is **US QWERTY**. 80x24 fixed grid. No scrollback UI, mouse, clipboard, wide/CJK glyphs, resize, caps-lock/compose in v1.
- Leave chord while in terminal: **Super/Meta** (either Meta key, press) or **Ctrl+Alt+Q**. Esc goes to the running program.
- Grab keyboards with `EVIOCGRAB` from zoom-in start until zoom-out end so Ctrl+Alt+F1..F12 / Ctrl+Alt+Del cannot reach the kernel VT.
- Terminal performance target: 60 fps if the existing SetPlane present path allows; 30 fps is acceptable. Desktop fps must stay unchanged (~30 fps, 2-vblank).
- Pi test box: `ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224` (passwordless sudo). Source lives in `~/src` on the Pi. Build there:
  `gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil`
- Repo methodology is **DDT** (AGENTS.md): construction uses capture/smoke checks; behavioral lock-in tests are written only after the user playtests and confirms. Exception: `keymap.h` is pure logic and uses TDD (tests first). Do not write lock-in tests before the Task 6 playtest confirmation.
- Atlas: 1-bit alpha, 12x20 cells, 16 columns, ASCII 32..126 unchanged at indices 0..94, then box drawing U+2500..U+257F at 95..222, blocks U+2580..U+259F at 223..254. Total 255 glyphs, 16x16 cells = 192x320.
- Geometry pinned: terminal cube center (2.8, 1.7, 4.6), front face toward camera at z=5.10; camera end pose eye=(2.8,1.7,5.74), ctr=(2.8,1.7,4.6); zoom duration 0.45 s smoothstep; frame outer 1.00 at z=5.105, screen quad 0.90 at z=5.11, text block 0.86 wide at z=5.12. At eye z=5.74 (0.62 from the text plane) one 12x20 atlas cell maps to ~12.0x20.0 render pixels (1:1 crisp text, 80 cols = ~959 px, 24 rows = ~480 px, vertically centered); the 0.90 screen square is ~988 px (fills viewport height, cropped top/bottom), the 1.00 frame is ~1089 px (~51 px chrome rails each side), and the space outside the frame is clear-color black (~95 px margins).

## Review Focus

- **Modifier state across zoom boundaries** — Shift/Ctrl/Alt pressed while leaving or entering must not stick; expected: first key typed after re-entering is unshifted/uncontrolled. Pinned by the `term_reset_mods()` check in Task 3's smoke test and called at both zoom boundaries in Task 5.
- **Shell exit or exec failure while zoomed in** — expected: automatic zoom-out and the desktop resumes; next Enter respawns a shell. Pinned by the `exit` assertion in Task 3's smoke test and the exit check in Task 5.
- **PTY output flood** — expected: bounded pumping, no dropped input, shell still responsive after a large output burst. Pinned by the `seq 1 5000` step in Task 3's smoke test.
- **Auto-repeat and key release** — expected: held keys repeat exactly once per repeat event, releases emit nothing. Pinned by the `value==2` assertions in Task 2's host test.
- **VT-switch keys in terminal mode** — expected: Ctrl+Alt+F2/F3 and Ctrl+Alt+Del do nothing visible. Grab is implemented in Task 5; verified in the Task 6 playtest checklist (hardware behavior, not host-testable).

---

### Task 0: Commit the spec and plan

**Files:**
- Add: `docs/superpowers/specs/2026-12-20-terminal-app-design.md`
- Add: `docs/superpowers/plans/2026-12-20-terminal-app.md`

- [ ] **Step 1: Commit**

```bash
git add docs/superpowers/specs/2026-12-20-terminal-app-design.md docs/superpowers/plans/2026-12-20-terminal-app.md
git commit -m "docs: terminal app design and implementation plan"
```

---

### Task 1: Extend the font atlas with box-drawing and block glyphs

**Files:**
- Modify: `genfont.py`
- Regenerate: `font_data.h`, `font_atlas.png`
- Create: `tests/check_atlas.py`

**Interfaces:**
- Produces: `FONT_W 192`, `FONT_H 320`, `FONT_CW 12`, `FONT_CH 20`, `FONT_COLS 16` in `font_data.h`; glyph index mapping `ASCII 32..126 -> cp-32`, `U+2500..U+257F -> 95+(cp-0x2500)`, `U+2580..U+259F -> 223+(cp-0x2580)`.

- [ ] **Step 1: Write the atlas check**

`tests/check_atlas.py` (run from repo root):

```python
from PIL import Image
im = Image.open("font_atlas.png").convert("RGBA")
assert im.size == (192, 320), im.size

def cell(idx):
    cx, cy = (idx % 16) * 12, (idx // 16) * 20
    return im.crop((cx, cy, cx + 12, cy + 20)).getchannel("A")

# ASCII unchanged: 'A' has ink
assert max(cell(ord("A") - 32).tobytes()) == 255

# U+2500 horizontal line touches both horizontal edges (connects across cells)
box = cell(95)
assert box.getbbox() is not None
assert any(box.getpixel((0, y)) > 0 for y in range(20))
assert any(box.getpixel((11, y)) > 0 for y in range(20))

# U+2502 vertical line (95 + 2 = 97) touches top and bottom edges
vert = cell(97)
assert any(vert.getpixel((x, 0)) > 0 for x in range(12))
assert any(vert.getpixel((x, 19)) > 0 for x in range(12))

# U+2588 full block is almost a full 12x20 solid
block = cell(223 + 8)
assert sum(1 for v in block.tobytes() if v > 200) >= 200

# U+2591 light shade is a partial pattern
shade = list(cell(223 + 17).tobytes())
assert 0 < sum(1 for v in shade if v > 128) < 240
print("atlas OK")
```

- [ ] **Step 2: Run it to confirm it fails on the old atlas**

Run: `python tests/check_atlas.py`
Expected: `AssertionError: (192, 120)`

- [ ] **Step 3: Extend `genfont.py`**

- Build the codepoint list: `list(range(32, 127)) + list(range(0x2500, 0x2580)) + list(range(0x2580, 0x25A0))` (255 entries).
- Keep `COLS = 16`, `CW, CH = 12, 20`; `ROWS = (len(CHARS)+COLS-1)//COLS` becomes 16, so `W, H = 192, 320`.
- ASCII glyphs: keep exactly the current rendering (`font` at size 16, `d.text((cx+1, cy+2), ...)`).
- Box-drawing glyphs U+2500..U+257F: Consolas lacks 24 of U+2500..U+259F, so render these with **Cascadia Mono** (`CascadiaMono.ttf`, fallback `CascadiaCode.ttf`, both cover all 160) at **size 20** (advance is exactly 12 px at this size), anchored `"ls"` at `(0, 17)` inside a fresh 12x20 transparent cell, threshold the alpha (`>=128 -> 255`), clipped to the cell, then `img.alpha_composite(white, (cx, cy))`. This places the single horizontal stroke on rows 9..11 and the vertical stroke on cols 4..6 so adjacent cells connect; double lines, corners, arcs and diagonals all align.
- Block glyphs U+2580..U+259F: draw geometrically in the 12x20 cell (exact coverage): upper/lower/left/right 1/8..7/8 and half blocks, quadrants, and 25%/50%/75% dither shades for U+2591/U+2592/U+2593 (the font's shades are anti-aliased below the 0.5 alpha cutoff and would vanish).
- Write the PNG and `font_data.h` exactly as today (alpha channel only).

- [ ] **Step 4: Regenerate and check**

Run: `python genfont.py; python tests/check_atlas.py`
Expected: `wrote font_data.h 192 x 320 glyphs 255` then `atlas OK`.
Open `font_atlas.png` and confirm box-drawing cells connect (horizontal/vertical lines, corners, tees, double lines) and blocks/shades look filled.

- [ ] **Step 5: Commit**

```bash
git add genfont.py font_data.h font_atlas.png tests/check_atlas.py
git commit -m "feat: extend font atlas with box-drawing and block glyphs"
```

---

### Task 2: US-QWERTY evdev keymap (`keymap.h`) with host tests

**Files:**
- Create: `keymap.h`
- Create: `tests/host_keycodes.h`
- Create: `tests/test_keymap.c`

**Interfaces:**
- Produces:
  - `enum { KM_NONE=0, KM_CHAR=1, KM_KEY=2 };`
  - `enum { KM_MOD_SHIFT=1, KM_MOD_ALT=2, KM_MOD_CTRL=4 };` (same bit values as `VTERM_MOD_*`)
  - `enum { KM_K_ENTER=1, KM_K_TAB, KM_K_BACKSPACE, KM_K_ESCAPE, KM_K_UP, KM_K_DOWN, KM_K_LEFT, KM_K_RIGHT, KM_K_INS, KM_K_DEL, KM_K_HOME, KM_K_END, KM_K_PGUP, KM_K_PGDN, KM_K_F1, ..., KM_K_F12 };` (F1=15 .. F12=26)
  - `typedef struct { int shift, ctrl, alt; } KmState;`
  - `typedef struct { int kind; uint32_t ch; int key; int mods; } KmEvent;`
  - `static void km_init(KmState *st);`
  - `static KmEvent km_translate(KmState *st, int code, int value);`
- `keymap.h` assumes `KEY_*` constants are already defined by the includer (`<linux/input.h>` in `scene.c`/`term.h`, `tests/host_keycodes.h` in the host test). It includes only `<stdint.h>`.

- [ ] **Step 1: Write `tests/host_keycodes.h`**

Copy the numeric values from Linux `input-event-codes.h` for every key used: `KEY_ESC 1`, `KEY_1..KEY_0 2..11`, `KEY_MINUS 12`, `KEY_EQUAL 13`, `KEY_BACKSPACE 14`, `KEY_TAB 15`, `KEY_Q 16` .. `KEY_P 25`, `KEY_LEFTBRACE 26`, `KEY_RIGHTBRACE 27`, `KEY_ENTER 28`, `KEY_LEFTCTRL 29`, `KEY_A 30` .. `KEY_L 38`, `KEY_SEMICOLON 39`, `KEY_APOSTROPHE 40`, `KEY_GRAVE 41`, `KEY_LEFTSHIFT 42`, `KEY_BACKSLASH 43`, `KEY_Z 44` .. `KEY_M 50`, `KEY_COMMA 51`, `KEY_DOT 52`, `KEY_SLASH 53`, `KEY_RIGHTSHIFT 54`, `KEY_KPASTERISK 55`, `KEY_LEFTALT 56`, `KEY_SPACE 57`, `KEY_F1 59` .. `KEY_F10 68`, `KEY_KP7 71`, `KEY_KP8 72`, `KEY_KP9 73`, `KEY_KPMINUS 74`, `KEY_KP4 75`, `KEY_KP5 76`, `KEY_KP6 77`, `KEY_KPPLUS 78`, `KEY_KP1 79`, `KEY_KP2 80`, `KEY_KP3 81`, `KEY_KP0 82`, `KEY_KPDOT 83`, `KEY_F11 87`, `KEY_F12 88`, `KEY_KPENTER 96`, `KEY_RIGHTCTRL 97`, `KEY_KPSLASH 98`, `KEY_RIGHTALT 100`, `KEY_HOME 102`, `KEY_UP 103`, `KEY_PAGEUP 104`, `KEY_LEFT 105`, `KEY_RIGHT 106`, `KEY_END 107`, `KEY_DOWN 108`, `KEY_PAGEDOWN 109`, `KEY_INSERT 110`, `KEY_DELETE 111`, `KEY_LEFTMETA 125`, `KEY_RIGHTMETA 126`, `KEY_PAUSE 119`. Guard with `#ifndef HOST_KEYCODES_H`.

- [ ] **Step 2: Write the failing test `tests/test_keymap.c`**

```c
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "host_keycodes.h"
#include "keymap.h"

static int fails = 0, passes = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); fails++; } else passes++; } while (0)

static KmState st;
static KmEvent ev(int code, int value) { return km_translate(&st, code, value); }

int main(void) {
    KmEvent e;
    km_init(&st);
    e = ev(KEY_A, 1); CHECK(e.kind == KM_CHAR && e.ch == 'a' && e.mods == 0);
    e = ev(KEY_A, 0); CHECK(e.kind == KM_NONE);
    e = ev(KEY_A, 2); CHECK(e.kind == KM_CHAR && e.ch == 'a');          /* auto-repeat */

    e = ev(KEY_LEFTSHIFT, 1); CHECK(e.kind == KM_NONE && st.shift == 1);
    e = ev(KEY_A, 1); CHECK(e.kind == KM_CHAR && e.ch == 'A');
    e = ev(KEY_1, 1); CHECK(e.kind == KM_CHAR && e.ch == '!');
    e = ev(KEY_APOSTROPHE, 1); CHECK(e.kind == KM_CHAR && e.ch == '"');
    e = ev(KEY_GRAVE, 1); CHECK(e.kind == KM_CHAR && e.ch == '~');
    e = ev(KEY_BACKSLASH, 1); CHECK(e.kind == KM_CHAR && e.ch == '|');
    e = ev(KEY_SLASH, 1); CHECK(e.kind == KM_CHAR && e.ch == '?');
    e = ev(KEY_LEFTSHIFT, 0); CHECK(e.kind == KM_NONE && st.shift == 0);
    e = ev(KEY_RIGHTSHIFT, 1); e = ev(KEY_A, 1); CHECK(e.kind == KM_CHAR && e.ch == 'A');
    e = ev(KEY_RIGHTSHIFT, 0);

    e = ev(KEY_TAB, 1); CHECK(e.kind == KM_KEY && e.key == KM_K_TAB && e.mods == 0);
    e = ev(KEY_LEFTSHIFT, 1); e = ev(KEY_TAB, 1);
    CHECK(e.kind == KM_KEY && e.key == KM_K_TAB && (e.mods & KM_MOD_SHIFT));
    e = ev(KEY_LEFTSHIFT, 0); e = ev(KEY_TAB, 0);

    e = ev(KEY_UP, 1); CHECK(e.kind == KM_KEY && e.key == KM_K_UP);
    e = ev(KEY_F5, 1); CHECK(e.kind == KM_KEY && e.key == KM_K_F5);
    e = ev(KEY_KP7, 1); CHECK(e.kind == KM_CHAR && e.ch == '7');
    e = ev(KEY_KPENTER, 1); CHECK(e.kind == KM_KEY && e.key == KM_K_ENTER);

    e = ev(KEY_LEFTCTRL, 1);
    e = ev(KEY_C, 1); CHECK(e.kind == KM_CHAR && e.ch == 'c' && (e.mods & KM_MOD_CTRL));
    e = ev(KEY_C, 2); CHECK(e.kind == KM_CHAR && e.ch == 'c' && (e.mods & KM_MOD_CTRL));
    e = ev(KEY_LEFTCTRL, 0);
    e = ev(KEY_RIGHTCTRL, 1); e = ev(KEY_X, 1); CHECK(e.kind == KM_CHAR && (e.mods & KM_MOD_CTRL)); e = ev(KEY_RIGHTCTRL, 0);

    e = ev(KEY_LEFTALT, 1); e = ev(KEY_X, 1); CHECK(e.kind == KM_CHAR && (e.mods & KM_MOD_ALT)); e = ev(KEY_LEFTALT, 0);
    e = ev(KEY_RIGHTALT, 1); e = ev(KEY_LEFTCTRL, 1); e = ev(KEY_Q, 1);
    CHECK(e.kind == KM_CHAR && e.ch == 'q' && e.mods == (KM_MOD_CTRL | KM_MOD_ALT));
    e = ev(KEY_LEFTCTRL, 0); e = ev(KEY_RIGHTALT, 0);

    e = ev(KEY_PAUSE, 1); CHECK(e.kind == KM_NONE);
    e = ev(KEY_LEFTMETA, 1); CHECK(e.kind == KM_NONE);
    e = ev(KEY_LEFTMETA, 0); CHECK(e.kind == KM_NONE);

    printf("%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
```

- [ ] **Step 3: Run the test to confirm it fails**

Run: `gcc -std=c99 -Wall -Wextra -I. tests/test_keymap.c -o tests/test_keymap.exe`
Expected: compile error (keymap.h missing).

- [ ] **Step 4: Write `keymap.h`**

- Modifiers: `KEY_LEFTSHIFT/KEY_RIGHTSHIFT`, `KEY_LEFTCTRL/KEY_RIGHTCTRL`, `KEY_LEFTALT/KEY_RIGHTALT`. value 1 sets, value 0 clears, value 2 ignored; always return `KM_NONE`. Meta keys are not tracked here (Task 5 handles the Super chord).
- Any other code: value 0 → `KM_NONE`; value 1 or 2 → translate.
- Printable table `{code, unshifted, shifted}` covering grave, 1..0, minus, equal, left/right brace, backslash, semicolon, apostrophe, comma, dot, slash, space, a..z (shifted = uppercase), plus keypad 0..9, KP dot/minus/plus/asterisk/slash (shifted same as unshifted). `ch = shift ? shifted : unshifted`, `mods` = current shift/ctrl/alt bits (shift is still reported in `mods`).
- Special table → `KM_K_*`: Enter and KPEnter, Tab, Backspace, Esc, Up/Down/Left/Right, Home, End, PgUp, PgDn, Insert, Delete, F1..F12. Special events report full current `mods`.
- Unknown code → `KM_NONE`.

- [ ] **Step 5: Run the test**

Run: `gcc -std=c99 -Wall -Wextra -I. tests/test_keymap.c -o tests/test_keymap.exe; .\tests\test_keymap.exe`
Expected: `... passed, 0 failed`

- [ ] **Step 6: Commit**

```bash
git add keymap.h tests/host_keycodes.h tests/test_keymap.c
git commit -m "feat: add US-QWERTY evdev keymap with host tests"
```

---

### Task 3: PTY + libvterm core (`term.h`) and Pi smoke test

**Files:**
- Create: `term.h`
- Create: `tests/term_smoke.c`

**Interfaces:**
- Consumes: `keymap.h` (KEY_* already defined by `<linux/input.h>`), `<vterm.h>`.
- Produces:
  - `#define TERM_ROWS 24`, `#define TERM_COLS 80`
  - `static VTerm *term_vt; static VTermScreen *term_screen; static int term_dirty;` (read/cleared by renderer)
  - `static int term_open(void);` — 0 ok, -1 fail; spawns `/bin/bash` login shell as carl on an 80x24 pty
  - `static int term_is_open(void);` (pty fd >= 0)
  - `static int term_is_dead(void);` (last session exited; reset by `term_open`)
  - `static void term_pump(void);` — read up to 64 KB/frame into `vterm_input_write`, `vterm_screen_flush_damage`, flush pending output, `waitpid(WNOHANG)`
  - `static int term_key(int code, int value);` — returns 1 if Ctrl+Alt+Q leave chord, else 0; translates via `km_translate` and calls `vterm_keyboard_unichar` / `vterm_keyboard_key`
  - `static void term_reset_mods(void);`
  - `static void term_cursor(int *row, int *col, int *visible, int *shape);`
  - `static int term_cursor_visible, term_cursor_shape;`

- [ ] **Step 1: Install libvterm-dev on the Pi**

```powershell
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "sudo apt-get update && sudo apt-get install -y libvterm-dev && ls -l /usr/include/vterm.h"
```
Expected: `/usr/include/vterm.h` exists.

- [ ] **Step 2: Write `term.h`**

Required details:
- Includes (header-only, guard `TERM_H`): `<stdio.h>`, `<stdlib.h>`, `<string.h>`, `<errno.h>`, `<fcntl.h>`, `<unistd.h>`, `<grp.h>`, `<pty.h>`, `<sys/wait.h>`, `<stdint.h>`, `<vterm.h>`, `"keymap.h"`. Assumes `KEY_*` are already defined by the includer (`<linux/input.h>` in `scene.c` and in `tests/term_smoke.c`).
- File-scope state: `static VTerm *term_vt; static VTermState *term_state; static VTermScreen *term_screen; static int term_dirty=1; static int term_fd=-1; static pid_t term_pid=-1; static int term_dead=0; static int term_cursor_visible=1, term_cursor_shape=VTERM_PROP_CURSORSHAPE_BLOCK; static unsigned char term_outbuf[65536]; static size_t term_outlen=0; static KmState term_km; static int term_fail_logged=0;`.
- Palette constants in `term.h`: default fg `(255,217,160)`, default bg `(5,7,13)`; 16-color palette: 0 `(10,12,18)`, 1 `(255,95,86)`, 2 `(126,231,135)`, 3 `(255,209,102)`, 4 `(108,182,255)`, 5 `(210,168,255)`, 6 `(103,232,249)`, 7 `(216,222,233)`, 8 `(76,86,106)`, 9 `(255,123,114)`, 10 `(167,243,160)`, 11 `(255,224,138)`, 12 `(158,203,255)`, 13 `(226,184,255)`, 14 `(165,243,252)`, 15 `(255,255,255)`. Build `VTermColor` with the 0.3.3 helper `vterm_color_rgb(&c, r, g, b)` (verified in `/usr/include/vterm.h`); `vterm_state_set_palette_color(term_state, i, &c)` takes a pointer.
- Lazy init in `term_open` (create once): `term_vt=vterm_new(TERM_ROWS,TERM_COLS)`, `vterm_set_utf8(term_vt,1)`, `term_state=vterm_obtain_state(term_vt)`, `term_screen=vterm_obtain_screen(term_vt)`, register `VTermScreenCallbacks` (damage/moverect/movecursor set `term_dirty=1` and return 1; `settermprop`: `VTERM_PROP_CURSORVISIBLE` -> `term_cursor_visible=val->boolean`, `VTERM_PROP_CURSORSHAPE` -> `term_cursor_shape=val->number`, set `term_dirty=1`, return 1; bell/resize no-op return 0; `sb_pushline`/`sb_popline`/`sb_clear` return 0), `vterm_screen_enable_altscreen(term_screen,1)`, `vterm_screen_set_damage_merge(term_screen,VTERM_DAMAGE_SCREEN)`, `vterm_screen_reset(term_screen,1)`, `vterm_screen_set_default_colors(term_screen,&fg,&bg)`, palette loop + `vterm_state_set_bold_highbright(term_state,1)`, `vterm_output_set_callback(term_vt,term_output,NULL)`.
- On respawn (`term_vt` already exists): just `vterm_screen_reset(term_screen,1)`, `term_outlen=0`, and reset cursor defaults to visible=1 / BLOCK (reset callbacks will also update them).
- `term_open()`: first `if(term_is_open()) return 0;`. Create vterm if needed (above), reset if respawned. Spawn: `struct winsize ws={.ws_row=TERM_ROWS,.ws_col=TERM_COLS}; char name[128]={0}; pid_t pid=forkpty(&term_fd,name,NULL,&ws);`
  (Define `term_output` and `term_flush_out` before `term_open`, or forward-declare them above it, since `term_open` passes `term_output` to `vterm_output_set_callback`.)
  - Child (`pid==0`): if `geteuid()==0` do `initgroups("carl",1000)`, `setgid(1000)`, `setuid(1000)` (any failure `_exit(126)`); `chdir("/home/carl")`; setenv `HOME=/home/carl`, `USER=carl`, `LOGNAME=carl`, `SHELL=/bin/bash`, `TERM=xterm-256color`, `LANG=C.UTF-8`, `PATH=/usr/local/bin:/usr/bin:/bin:/usr/local/games:/usr/games`; `execl("/bin/bash","-bash",(char*)NULL)`; `_exit(127)`.
  - Parent: if `geteuid()==0 && name[0]` do `chown(name,1000,1000)`; set `term_fd` nonblocking (`fcntl(F_GETFL|O_NONBLOCK)`); `term_pid=pid; term_dead=0; term_dirty=1; term_outlen=0; km_init(&term_km);` return 0. On `forkpty<0`: if `!term_fail_logged` log once with `fprintf(stderr,...)` and set `term_fail_logged=1`; `term_fd=-1; term_pid=-1; return -1`.
- Output callback `term_output(const char *s, size_t len, void *user)`: ignore if `term_fd<0`. If `term_outlen>0`, append to `term_outbuf` (up to capacity; drop excess) and return — never write ahead of buffered bytes. Otherwise loop `write(term_fd, s+off, len-off)`: advance on `w>0`; retry on `EINTR`; on `EAGAIN/EWOULDBLOCK` append the remainder to `term_outbuf` (up to capacity, drop excess) and stop; on any other error stop. `term_flush_out()`: while `term_fd>=0 && term_outlen>0`, `write` from `term_outbuf`, on `w>0` shift remaining bytes left (`memmove`) and continue, retry `EINTR`, else break. This preserves byte order across partial writes and EAGAIN.
- `term_pump()`: if `term_fd<0` return (dead pid already reaped; no zombies). Else read loop (≤64 KB/frame into a 16 KB stack buffer): `n>0` → `vterm_input_write(term_vt,buf,n)`, `n<0 && EINTR` retry, `EAGAIN/EWOULDBLOCK`/`0`/`EIO` break; then `if(got) vterm_screen_flush_damage(term_screen); term_flush_out();` then `waitpid(term_pid,&st,WNOHANG)`; on `r==term_pid`: `close(term_fd); term_fd=-1; term_pid=-1; term_outlen=0; term_dead=1; term_dirty=1;`.
- `term_key(int code,int value)`: first `if(value==1 && code==KEY_Q && term_km.ctrl && term_km.alt) return 1;` (before `km_translate`); `KmEvent e=km_translate(&term_km,code,value);` if `!term_vt || !term_is_open()` return 0; `KM_CHAR` → `vterm_keyboard_unichar(term_vt,e.ch,(VTermModifier)(e.mods & ~KM_MOD_SHIFT))`; `KM_KEY` → `vterm_keyboard_key(term_vt,term_vkey(e.key),(VTermModifier)e.mods)` with `term_vkey`: F1..F12 → `VTERM_KEY_FUNCTION(1..12)` (macro is `VTERM_KEY_FUNCTION_0+n`, so pass 1..12), Enter→`VTERM_KEY_ENTER`, Tab, Backspace, Escape, arrows, Ins, Del, Home, End, PageUp, PageDown. Return 0.
- `term_reset_mods()` → `km_init(&term_km);`.
- `term_cursor(int *row,int *col,int *visible,int *shape)`: if `term_vt` use `vterm_state_get_cursorpos(term_state,&pos)` else set 0,0; return tracked `term_cursor_visible` / `term_cursor_shape`.

- [ ] **Step 3: Write `tests/term_smoke.c`**

```c
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <linux/input.h>
#include "keymap.h"
#include "term.h"

static int has(const char *s) {
    char buf[4096];
    VTermRect r = { .start_row = 0, .end_row = TERM_ROWS, .start_col = 0, .end_col = TERM_COLS };
    size_t n = vterm_screen_get_text(term_screen, buf, sizeof(buf) - 1, r);
    buf[n] = 0;
    return strstr(buf, s) != NULL;
}
static void press(int code) { term_key(code, 1); term_key(code, 0); }
static int code_of(char c) {
    switch (c) {
    case 'a': return KEY_A; case 'b': return KEY_B; case 'c': return KEY_C;
    case 'd': return KEY_D; case 'e': return KEY_E; case 'f': return KEY_F;
    case 'g': return KEY_G; case 'h': return KEY_H; case 'i': return KEY_I;
    case 'j': return KEY_J; case 'k': return KEY_K; case 'l': return KEY_L;
    case 'm': return KEY_M; case 'n': return KEY_N; case 'o': return KEY_O;
    case 'p': return KEY_P; case 'q': return KEY_Q; case 'r': return KEY_R;
    case 's': return KEY_S; case 't': return KEY_T; case 'u': return KEY_U;
    case 'v': return KEY_V; case 'w': return KEY_W; case 'x': return KEY_X;
    case 'y': return KEY_Y; case 'z': return KEY_Z;
    case '0': return KEY_0; case '1': return KEY_1; case '2': return KEY_2;
    case '3': return KEY_3; case '4': return KEY_4; case '5': return KEY_5;
    case '6': return KEY_6; case '7': return KEY_7; case '8': return KEY_8;
    case '9': return KEY_9; case ' ': return KEY_SPACE; case '/': return KEY_SLASH;
    default: return 0;
    }
}
static void type(const char *s) {
    for (; *s; s++) { int c = code_of(*s); if (!c) { printf("no code for %c\n", *s); _exit(2); } press(c); }
}
static int pump_until(const char *needle, int ms) {
    for (int i = 0; i < ms / 10; i++) {
        term_pump();
        if (needle && has(needle)) return 1;
        if (!needle && term_is_dead()) return 1;
        usleep(10000);
    }
    return 0;
}
int main(void) {
    if (term_open() != 0) { printf("FAIL open\n"); return 1; }
    pump_until(NULL, 300);                 /* let the prompt arrive */
    type("pwd");                           /* output "/home/carl" is not in the typed text */
    press(KEY_ENTER);
    if (!pump_until("/home/carl", 3000)) { printf("FAIL echo\n"); return 1; }

    term_key(KEY_LEFTSHIFT, 1);            /* stuck-shift reset check */
    term_reset_mods();
    type("id");                            /* "id" still runs; "ID" would not print uid= */
    press(KEY_ENTER);
    if (!pump_until("uid=1000", 3000)) { printf("FAIL reset\n"); return 1; }

    type("seq 1 5000");                    /* PTY flood / backpressure */
    press(KEY_ENTER);
    if (!pump_until("4999", 5000)) { printf("FAIL flood\n"); return 1; }
    type("uname");                         /* output "Linux" is not in the typed text */
    press(KEY_ENTER);
    if (!pump_until("Linux", 5000)) { printf("FAIL after flood\n"); return 1; }

    type("exit");
    press(KEY_ENTER);
    if (!pump_until(NULL, 5000)) { printf("FAIL exit\n"); return 1; }
    printf("term_smoke OK\n");
    return 0;
}
```

- [ ] **Step 4: Sync and run the smoke test on the Pi**

```powershell
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "mkdir -p ~/src/tests"
scp -i "$env:USERPROFILE\.ssh\pi_zero" keymap.h term.h carl@10.0.0.224:~/src/
scp -i "$env:USERPROFILE\.ssh\pi_zero" tests/term_smoke.c carl@10.0.0.224:~/src/tests/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -Wall -Wextra -I. tests/term_smoke.c -o /tmp/term_smoke -lvterm -lutil && /tmp/term_smoke"
```
Expected: `term_smoke OK` (exit 0). If libvterm's screen callbacks or cursor APIs differ, check `/usr/include/vterm.h` on the Pi (0.3.3) and adjust. (Files in `~/src/tests` pick up `term.h`/`keymap.h` from `~/src` through `-I.`.)

- [ ] **Step 5: Commit**

```bash
git add term.h tests/term_smoke.c
git commit -m "feat: add PTY + libvterm terminal core with Pi smoke test"
```

---

### Task 4: Terminal renderer (`termdraw.h`) + TERM frame capture

**Files:**
- Create: `termdraw.h`
- Modify: `scene.c` (includes, `linkP` aCol binding, `termdraw_init` call, `--term` flag, camera end pose, terminal draw)

**Interfaces:**
- Consumes: `term.h` (`term_screen`, `term_dirty`, `term_cursor`, `term_pump`, `term_open`), `ui.h` (`FONT_*`, `ui_font`, `ui_init`), `compile`/`linkP` from `scene.c`.
- Produces:
  - `static void termdraw_init(GLuint fontTex);`
  - `static void termdraw_draw(float *proj, float *view, double now);` — rebuilds the VBO if `term_dirty` or cursor blink toggled, then issues one draw call.

- [ ] **Step 1: Extend `linkP` and include placement**

In `scene.c`:
- Add `#include "term.h"` right after `#include "ui.h"` (line 36).
- Add `glBindAttribLocation(v,2,"aCol");` in `linkP` (line 422, next to the existing 0/1 bindings).
- Add `#include "termdraw.h"` immediately after `linkP`'s definition (after line 424), so it can call `compile`/`linkP`.

- [ ] **Step 2: Write `termdraw.h`**

Geometry constants:
```c
#define TD_CX 2.8f
#define TD_CY 1.7f
#define TD_FRAME_Z 5.105f
#define TD_SCREEN_Z 5.11f
#define TD_TEXT_Z 5.12f
#define TD_FRAME_W 1.00f
#define TD_SCREEN_W 0.90f
#define TD_TEXT_W 0.86f
```
Derived: `adv = TD_TEXT_W/80 = 0.01075`, `cellh = adv*20.0f/12.0f = 0.0179167`, `x0 = TD_CX - TD_TEXT_W/2`, `ytop = TD_CY + 24*cellh/2`.

Shaders (attribute names bound 0=aPos, 1=aUV, 2=aCol):
- VS: `attribute vec3 aPos;attribute vec2 aUV;attribute vec3 aCol;uniform mat4 uProj,uView;varying vec2 vUv;varying vec3 vCol;void main(){vUv=aUV;vCol=aCol;gl_Position=uProj*uView*vec4(aPos,1.0);}`
- FS: `precision mediump float;uniform sampler2D uTex;varying vec2 vUv;varying vec3 vCol;void main(){vec4 c=(vUv.x<0.0)?vec4(1.0):texture2D(uTex,vUv);if(c.a<0.5)discard;gl_FragColor=vec4(vCol,1.0);}`

`solid` quads use UV (-1,-1) (the fragment shader treats `vUv.x<0` as opaque white).

Vertex layout: 8 floats `[x,y,z,u,v,r,g,b]`, 6 vertices per quad, worst case 3 quads per cell (bg + glyph + underline) plus cursor/frame: `TD_VF = ((TERM_ROWS*TERM_COLS)*3 + 64) * 6 * 8` (~1.1 MB). One dynamic VBO `td_vbo`; rebuild writes into a static CPU array `td_v[TD_VF]` and before emitting any quad checks `td_n + 48 <= TD_VF` (drop the quad rather than overflow).

Quad helper: for a glyph quad use UV `(u0,v0)` = atlas top-left `(gx/FONT_W, gy/FONT_H)` and `(u1,v1)` = bottom-right `((gx+FONT_CW)/FONT_W, (gy+FONT_CH)/FONT_H)`, matching `ui_text`'s orientation: top-left vertex `(x0,y1)` gets `(u0,v0)`, bottom-left `(x0,y0)` gets `(u0,v1)`, top-right `(x1,y1)` gets `(u1,v0)`, bottom-right `(x1,y0)` gets `(u1,v1)`.

`termdraw_init(fontTex)`: link program with `compile`/`linkP`, get uniforms `uProj`, `uView`, `uTex`; `glUseProgram(td_prog); glUniform1i(td_texU,0);` create VBO, store `td_font=fontTex`, `td_dirty=1`.

Rebuild (`td_rebuild(int blink_on)`), in this order, all in one vertex buffer:
1. Frame: outer quad 1.00x1.00 at `TD_FRAME_Z` in chrome `(0.78,0.81,0.87)`; then screen quad 0.90x0.90 at `TD_SCREEN_Z` in bg `(5/255,7/255,13/255)`.
2. For each row 0..23, col 0..79: `vterm_screen_get_cell(term_screen, (VTermPos){row,col}, &cell)`; skip if `cell.width==0` (continuation).
   - Copy `fg=cell.fg`, `bg=cell.bg`; `vterm_screen_convert_color_to_rgb(term_screen,&fg)` and same for bg; take `.rgb.red/green/blue / 255.0f`.
   - `reverse` → swap fg/bg. `bold` → multiply fg by 1.25, clamp to 1.0.
   - Cell rect: `cx = x0 + col*adv`, `cy = ytop - (row+1)*cellh` (`cy` is the cell's bottom edge, y up; top is `cy+cellh`).
   - Background quad when `!VTERM_COLOR_IS_DEFAULT_BG(&cell.bg) || cell.attrs.reverse`, color bg, solid.
   - Glyph: `cp=cell.chars[0]`; `gi = (cp>=32&&cp<=126)?cp-32 : (cp>=0x2500&&cp<=0x257F)?95+(cp-0x2500) : (cp>=0x2580&&cp<=0x259F)?223+(cp-0x2580) : -1`. If `gi>=0 && cp!=32 && !cell.attrs.conceal`, emit one quad at `TD_TEXT_Z` using the glyph UV mapping above, color fg.
   - Underline (`attrs.underline != 0`): solid quad `cx..cx+adv`, height `cellh*0.08` at the cell bottom (`cy..cy+cellh*0.08`), color fg.
3. Cursor: `term_cursor(&crow,&ccol,&cvis,&cshape)`; cursor on when `cvis && blink_on`. If on and cell in range: read the cell, resolve fg/bg with reverse; `BLOCK` → solid quad over the whole cell in fg, then re-emit its glyph in bg (if any, using the same glyph rules); `UNDERLINE` → bottom bar in fg; `BAR_LEFT` → left bar in fg.

`termdraw_draw(proj,view,now)`:
- `int blink_on = (fmod(now,1.06)<0.53); int need = td_dirty || term_dirty || blink_on!=td_blink_on;`
- If `need`, rebuild (`td_n = term_screen ? td_rebuild(blink_on) : 0;`), clear `td_dirty=0; term_dirty=0; td_blink_on=blink_on;`.
- `glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);`
- `glUseProgram(td_prog)`; set `uProj`/`uView`; `glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, td_font);`; bind `td_vbo`; if rebuilt, `glBufferSubData(GL_ARRAY_BUFFER,0,(size_t)td_n*8*sizeof(float),td_v)`; set attribs 0 (3 floats, offset 0), 1 (2 floats, offset 12), 2 (3 floats, offset 20), stride 32; enable 0,1,2; `glDrawArrays(GL_TRIANGLES,0,td_n)`; disable attrib 2.
- Reset blend off.

- [ ] **Step 3: Wire the `--term` capture path in `scene.c`**

- Parse `--term` into `int term_test=0;` in `main`.
- After `ui_init()` and the `ui_l*` uniform lookups (line ~694): `termdraw_init(ui_font);`.
- After the camera setup (line ~745): `if(term_test){ eye[0]=2.8f;eye[1]=1.7f;eye[2]=5.74f; ctr[0]=2.8f;ctr[1]=1.7f;ctr[2]=4.6f; m_lookat(view,eye,ctr,up); term_open(); }`
- At the top of the frame loop, after reading input: `term_pump();`
- After the `ui_draw` block (line ~951) and before the present cleanup: `if(term_test) termdraw_draw(proj,view,mono()-t0);`
- Do not skip the world passes in this task; the terminal frame covers the viewport (the real TERM skip lands in Task 5).

- [ ] **Step 4: Build and capture on the Pi**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" scene.c ui.h term.h termdraw.h keymap.h font_data.h carl@10.0.0.224:~/src/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil"
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "sudo systemctl stop y2k-desktop; /tmp/scene720 --term --frames 600 --fps_ms 5 >/tmp/term.log 2>&1; tail -3 /tmp/term.log; cp /tmp/scene.ppm /tmp/term.ppm"
scp -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224:/tmp/term.ppm "$env:TEMP\opencode\term.ppm"
python -c "from PIL import Image; Image.open(r'$env:TEMP\opencode\term.ppm').save(r'$env:TEMP\opencode\term.png')"
```
Expected: build succeeds; `term.png` (1280x720) shows a deep blue-black screen filling the viewport height, chrome rails left/right (x≈95..146 and 1134..1185), black margins outside the frame, and a crisp amber `carl@...:~$` bash prompt at x≈160, y≈120 (upper-left of the centered text block). The block cursor after the prompt is visible only when the capture lands in the 0.53 s "on" blink phase (absence is not a failure). Confirm glyphs are crisp and box-drawing/block characters are not boxes.

Also capture the untouched desktop: `/tmp/scene720 --frames 30 --fps_ms 0`, convert and confirm it matches the usual desktop (atlas change did not break labels/UI).

- [ ] **Step 5: Commit**

```bash
git add termdraw.h scene.c
git commit -m "feat: render libvterm terminal grid on the terminal cube face"
```

---

### Task 5: Cube zoom presentation, input routing, grab, leave chord

**Files:**
- Modify: `scene.c`
- Modify: `ui.h`
- Test: interactive playtest (Task 6)

**Interfaces:**
- Consumes: `termdraw_draw`, `term_open/term_is_open/term_is_dead/term_pump/term_key/term_reset_mods`, `km_translate` state.
- Produces: presentation states, `--term` jumps straight to the terminal pose with the session open.

- [ ] **Step 1: Remove the terminal placeholder from `ui.h`**

- Update the header comment (states are 0=scene, 1=music, 2=mail inbox, 3=mail view).
- Delete `tbuf`, `trow`, `tcol`, `ui_term_scroll`, `ui_term_put`, `ui_keychar`.
- In `ui_key` state 0: `if(code==KEY_ENTER||code==KEY_SPACE){ if(*sel==0)ui_state=1; else if(*sel==1)ui_state=2; }` (sel==2 is handled by `scene.c`).
- Delete the `if(ui_state==4)` blocks in `ui_key` and `ui_draw`.
- Clamp `ui_force`: `static void ui_force(int u){ui_state=(u>=0&&u<=3)?u:0;}`.

- [ ] **Step 2: Add the state machine, zoom math, and routing to `scene.c`**

Add `#include <sys/ioctl.h>` to `scene.c`'s include block. Placement:
- Put the state constants/globals immediately above `imodel` (line 426), since `imodel`'s case 5 reads the `zoom_pose_*` globals.
- Put the helper functions (`smooth01`, `input_grab`, `zoom_in_begin`, `zoom_out_begin`) right after `mono()` (line 452, before `rtmono()` or before `main`), since they call `mono()`.

State:
```c
enum { PM_DESK=0, PM_ZOOM_IN=1, PM_TERM=2, PM_ZOOM_OUT=3 };
static int pmode=PM_DESK;
static double zoom_t0=0;
static float zoom_ry0=0, zoom_target_ry=0, zoom_ly0=1.7f;
static float zoom_out_ry0=0, zoom_out_rx0=0, zoom_out_ly0=1.7f, zoom_out_koff=0;
static float zoom_out_eye[3]={0,0,0}, zoom_out_ctr[3]={0,0,0};
static int zoom_pose_on=0;
static float zoom_pose_ry=0, zoom_pose_rx=0, zoom_pose_ly=1.7f;
static const float SEAT_EYE[3]={0.0f,2.6f,11.0f}, SEAT_CTR[3]={0.0f,1.8f,0.0f};
static const float TERM_EYE[3]={2.8f,1.7f,5.74f}, TERM_CTR[3]={2.8f,1.7f,4.6f};
#define ZOOM_SECS 0.45f
#define ZOOM_TAU (2.0f*(float)M_PI)
```
- `smooth01(u)` = `clamp(u,0,1)` smoothstep `u*u*(3-2u)`.
- `input_grab(int *fds,int n,int on)`: for each fd call `ioctl(fds[i],EVIOCGRAB,(void*)(intptr_t)(on?1:0))` — EVIOCGRAB takes the flag as the argument value itself (non-NULL grabs, NULL/NULL releases; **not** a pointer to int). Log failures only when grabbing; non-fatal.
- `zoom_in_begin(float t, int *fds, int n)`:
  `live_ry=t*0.6f+1.4f; live_ly=1.7f+0.08f*sinf(1.5f*t+2.0f); pmode=PM_ZOOM_IN; zoom_t0=mono(); zoom_ry0=live_ry; zoom_target_ry=roundf(live_ry/((float)M_PI*0.5f))*((float)M_PI*0.5f); zoom_ly0=live_ly; zoom_pose_on=1; zoom_pose_ry=live_ry; zoom_pose_rx=0.45f; zoom_pose_ly=live_ly; term_reset_mods(); input_grab(fds,n,1);`
  (Starts from the live pose so frame 0 of the zoom matches the desktop exactly; face-on target is the nearest π/2 multiple, ≤45° turn.)
- `zoom_out_begin(const float *eye0, const float *ctr0, float t)`:
  `live_ry=t*0.6f+1.4f; pmode=PM_ZOOM_OUT; zoom_t0=mono(); copy eye0/ctr0 into zoom_out_eye/zoom_out_ctr; zoom_out_ry0=zoom_pose_ry; zoom_out_rx0=zoom_pose_rx; zoom_out_ly0=zoom_pose_ly; zoom_out_koff=roundf((zoom_pose_ry-live_ry)/ZOOM_TAU)*ZOOM_TAU; zoom_pose_on=1; term_reset_mods();`
  (Takes the current camera/pose so an abort mid-ZOOM_IN also flies back smoothly instead of snapping to the TERM pose.)
- `imodel` case 5 (line 438): keep live `ly=1.7f+0.08f*sinf(t*1.5f+i)`, `ry=t*0.6f+i*0.7f`, `tilt=(i==2)?0.45f:((i==0)?0.30f:0)`; for `i==2 && zoom_pose_on`, override `ly=zoom_pose_ly`, `ry=zoom_pose_ry`, `tilt=zoom_pose_rx`. Other cubes unchanged.

Frame loop:
- Camera setup: replace the Task 4 `--term` block with:
  `if(term_test){ term_open(); pmode=PM_TERM; zoom_pose_on=1; zoom_pose_ry=0; zoom_pose_rx=0; zoom_pose_ly=1.7f; for(int k=0;k<3;k++){eye[k]=TERM_EYE[k];ctr[k]=TERM_CTR[k];} m_lookat(view,eye,ctr,up); }`
- After computing `t`, route input per event (replacing the unconditional `ui_key` call):
  - `pmode==PM_TERM`: `if(ev.value==1 && (ev.code==KEY_LEFTMETA || ev.code==KEY_RIGHTMETA)) zoom_out_begin(eye,ctr,t); else if(term_key(ev.code,ev.value)) zoom_out_begin(eye,ctr,t);`
  - `pmode==PM_DESK`: `if(ui_state==0 && sel==2 && ev.value==1 && (ev.code==KEY_ENTER||ev.code==KEY_SPACE)){ if(term_is_open() || term_open()==0) zoom_in_begin(t,inFD,inN); } else ui_key(ev.code,ev.value,&sel);`
  - `PM_ZOOM_IN` / `PM_ZOOM_OUT`: ignore keys.
- Call `term_pump()` every frame in all states (before draw). Immediately after: `if((pmode==PM_TERM||pmode==PM_ZOOM_IN)&&term_is_dead()) zoom_out_begin(eye,ctr,t);` (shell exit in TERM starts zoom-out; an exit during zoom-in also returns instead of entering a dead terminal).
- Zoom update (after input + pump, before draw):
  - For `PM_ZOOM_IN` or `PM_ZOOM_OUT`: `float u=(float)((mono()-zoom_t0)/ZOOM_SECS);` clamp `u` to 0..1; `float p=smooth01(u);`.
    - IN: `eye[k]=SEAT_EYE[k]+(TERM_EYE[k]-SEAT_EYE[k])*p`, `ctr[k]=SEAT_CTR[k]+(TERM_CTR[k]-SEAT_CTR[k])*p`; `zoom_pose_ry=zoom_ry0+(zoom_target_ry-zoom_ry0)*p`; `zoom_pose_rx=0.45f*(1.0f-p)`; `zoom_pose_ly=zoom_ly0+(1.7f-zoom_ly0)*p` (y eases to 1.7 so the cube face is exactly where the terminal frame expects it); if `u>=1` → `pmode=PM_TERM`.
    - OUT: `eye[k]=zoom_out_eye[k]+(SEAT_EYE[k]-zoom_out_eye[k])*p`, `ctr[k]=zoom_out_ctr[k]+(SEAT_CTR[k]-zoom_out_ctr[k])*p`; `live_ry=t*0.6f+1.4f`, `live_ly=1.7f+0.08f*sinf(1.5f*t+2.0f)`; `zoom_pose_ry=zoom_out_ry0+((live_ry+zoom_out_koff)-zoom_out_ry0)*p`; `zoom_pose_rx=zoom_out_rx0+(0.45f-zoom_out_rx0)*p`; `zoom_pose_ly=zoom_out_ly0+(live_ly-zoom_out_ly0)*p`; if `u>=1` → `pmode=PM_DESK; zoom_pose_on=0; input_grab(inFD,inN,0);` (at p=1 ry differs from live by the fixed 2π multiple, so handing back to live `imodel` is visually seamless; rx/ly match live).
    - `m_lookat(view,eye,ctr,up)` every zoom frame.
- Draw dispatch:
  - Clear color/framebuffer as today (clear color is black, giving the black side margins).
  - `pmode==PM_TERM`: skip water, reflections, scene objects, sky, labels and `ui_draw`; call only `termdraw_draw(proj,view,mono()-t0);` after the clear. Wrap the whole existing world/label/ui block (from `glEnable(GL_CULL_FACE)` at line ~839 through the `tg_ui` block ending ~952) in `if(pmode!=PM_TERM){ ... }`.
  - Inside the world block: scene pass `glUniform1f(s_sel,(pmode==PM_DESK)?(float)sel:-1.0f);`; labels loop unchanged; `if(tg_ui){ ...labels...; if(pmode==PM_DESK) ui_draw(proj,view,lblP); }` (labels stay visible during zooms, panels only on the desktop).
  - Do **not** draw `termdraw` during ZOOM_IN/ZOOM_OUT: it is a fixed world-space decal while the cube rotates/tilts during the zoom, so drawing it during zoom-out would float off the cube face. It appears when zoom-in completes and disappears when zoom-out begins. In ZOOM_OUT the cube's face shows its normal texture again while flying out.
  - TERM still re-presents every frame; the terminal VBO rebuilds only on `term_dirty`/cursor blink.

- [ ] **Step 3: Build on the Pi and run the regression captures**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" scene.c ui.h carl@10.0.0.224:~/src/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil && /tmp/scene720 --term --frames 300 --fps_ms 5 >/tmp/t.log 2>&1 && cp /tmp/scene.ppm /tmp/term.ppm && /tmp/scene720 --open 1 --frames 30 --fps_ms 0 >/tmp/m.log 2>&1 && cp /tmp/scene.ppm /tmp/music.ppm && /tmp/scene720 --frames 30 --fps_ms 0 >/tmp/d.log 2>&1 && cp /tmp/scene.ppm /tmp/desk.ppm && tail -1 /tmp/t.log /tmp/m.log /tmp/d.log"
```
Copy the three PPMs to `%TEMP%\opencode`, convert to PNG, and view: terminal frame, MUSIC panel unchanged, desktop unchanged.

- [ ] **Step 4: Commit**

```bash
git add scene.c ui.h
git commit -m "feat: cube zoom presentation, terminal key routing and input grab"
```

---

### Task 6: Deploy, document, and hand off playtest (DDT gate)

**Files:**
- Modify: `README.md`
- Deploy to Pi (binary only; service file unchanged)

- [ ] **Step 1: Update `README.md`**

- Layout table: add `term.h` (PTY + libvterm core), `termdraw.h` (terminal cell renderer), `keymap.h` (US-QWERTY evdev mapping), `tests/` (host keymap test, Pi smoke test, atlas check).
- Build section: add `sudo apt-get install -y libvterm-dev` (one-time) and append `-lvterm -lutil` to the gcc line.
- Add a "Terminal" section: Enter on TERMINAL opens (0.45 s camera fly-in); the shell runs as `carl` with `TERM=xterm-256color`; leave with **Super** or **Ctrl+Alt+Q**; Esc goes to programs; `--term` renders the terminal offscreen for capture; box/block glyphs come from regenerating `genfont.py`.

- [ ] **Step 2: Build, install, and restart the service**

```powershell
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil && sudo install -m 755 /tmp/scene720 /usr/local/bin/scene720 && sudo systemctl start y2k-desktop && sleep 3 && systemctl is-active y2k-desktop && journalctl -u y2k-desktop -n 20 --no-pager"
```
Expected: `active`, log shows the usual fliponly/setplane lines, no GL errors/crashes. (The service was inactive before this task; `start` is fine.)

- [ ] **Step 3: Hand off the playtest to the user (do not write lock-in tests yet)**

Give the user these steps and ask them to confirm each:
1. Desktop: Left/Right still select; MUSIC and MAIL still open/close; desktop animation looks the same.
2. Select TERMINAL (Right from the default MAIL selection) and press Enter: the camera flies in (~0.45 s), the cube settles face-on, and a bash prompt appears on the screen.
3. Type `ls`, Enter, `cd /home/carl`, `pwd`, `echo $((6*7))` (42), and `echo 'A@#"~|'` (all shifted symbols correct).
4. Tab-complete a filename, press Up for history, run `sleep 100` then Ctrl+C, Ctrl+L to clear, Ctrl+D to exit the shell → auto zoom-out to the desktop. Press Enter on TERMINAL again → a fresh shell.
5. Leave with Super and with Ctrl+Alt+Q; re-enter → the same live session (e.g. a running `sleep 100` is still running, cwd preserved). Esc inside nano/less does not leave the terminal.
6. Run `htop` (colors, arrows, q quits), `nano /tmp/t.txt` (type, save, exit), `less /etc/services` (scroll, q). Box-drawing lines in htop connect; no tofu/blank glyphs.
7. While in the terminal, press Ctrl+Alt+F2, Ctrl+Alt+F3, and Ctrl+Alt+Del: the display must stay on the desktop/terminal (no console switch, no reboot).
8. Watch `journalctl -u y2k-desktop -f` for the `perf` line: desktop ~30 fps, terminal should be higher (60 target; 30 is acceptable). Typing should feel immediate.

Stop here and wait for the user's confirmation. If the user reports a problem, fix the implementation first, redeploy, and re-playtest. Do not write lock-in tests until the user confirms the behavior is right.

- [ ] **Step 4: Commit**

```bash
git add README.md
git commit -m "docs: document terminal app, libvterm dependency and controls"
```

---

### Task 7: Lock-in tests after playtest confirmation (DDT)

**Files:**
- Modify: `tests/term_smoke.c` (add confirmed-behavior checks)
- Create: `tests/render_smoke.sh`
- Create: `tests/check_ppm.py`

- [ ] **Step 1: Add the confirmed-behavior checks to `tests/term_smoke.c`**

After the existing checks, add:
- **Ctrl+C interrupts:** type `sleep 5`, Enter, pump 300 ms, send Ctrl+C (`term_key(KEY_LEFTCTRL,1); term_key(KEY_C,1); term_key(KEY_C,0); term_key(KEY_LEFTCTRL,0);`), then type `echo after` + Enter; expect `after` within 5000 ms (proves the interrupt worked, since `sleep 5` would otherwise block the shell).
- **Ctrl+D exits:** open a fresh session if needed, send Ctrl+D (`LEFTCTRL` down, `KEY_D` press/release, `LEFTCTRL` up), pump until `term_is_dead()` within 5000 ms; assert dead.
- Repeat the whole binary twice in one run? No — run it once; it already starts a session, exits it, and the Ctrl+D check uses a second `term_open()`.

Only add assertions that match what the user confirmed in Task 6; if playtest changed a behavior, encode the confirmed version.

- [ ] **Step 2: Write the render smoke test**

`tests/check_ppm.py` (run on the Pi, `python3 tests/check_ppm.py /tmp/term.ppm`):
- Parse `P6`, assert width 1280, height 720.
- Assert the text band (x 80..1200, y 80..640) has at least 1500 pixels with luminance > 120 (amber prompt/text).
- Assert the left rail (x 0..25) has at least 50% pixels with luminance > 60 (chrome frame).
- Print `ppm OK`.

`tests/render_smoke.sh` (run on the Pi from `~/src`, as carl):
```sh
#!/bin/sh
set -e
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil
sudo systemctl stop y2k-desktop || true
/tmp/scene720 --term --frames 400 --fps_ms 5 >/tmp/render_smoke.log 2>&1
cp /tmp/scene.ppm /tmp/term.ppm
python3 tests/check_ppm.py /tmp/term.ppm
sudo systemctl start y2k-desktop || true
echo "render_smoke OK"
```

- [ ] **Step 3: Run all tests on the Pi and on the host**

Host: `gcc -std=c99 -Wall -Wextra -I. tests/test_keymap.c -o tests/test_keymap.exe; .\tests\test_keymap.exe` → `0 failed`.
Pi:
```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" tests/term_smoke.c tests/render_smoke.sh tests/check_ppm.py carl@10.0.0.224:~/src/tests/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -Wall -Wextra -I. -Itests tests/term_smoke.c -o /tmp/term_smoke -lvterm -lutil && /tmp/term_smoke && sh tests/render_smoke.sh"
```
Expected: `term_smoke OK`, `ppm OK`, `render_smoke OK`.

- [ ] **Step 4: Commit**

```bash
git add tests/term_smoke.c tests/render_smoke.sh tests/check_ppm.py
git commit -m "test: lock in confirmed terminal behavior and render smoke"
```
