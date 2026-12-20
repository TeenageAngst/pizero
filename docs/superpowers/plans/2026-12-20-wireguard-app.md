# Y2K Desktop WireGuard App Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the MAIL app with a WireGuard control app for `wg0`: toggle the tunnel on/off, show status and peer details, and edit `/etc/wireguard/wg0.conf` in a validated raw text editor with rollback.

**Architecture:** `wg.h` is pure domain logic (config/dump parsing, model merge, formatters, line editor buffer). `wgctl.h` is the POSIX controller (non-blocking fork/exec command runner, atomic file IO, toggle, refresh, save/validate/apply/rollback state machine). `ui.h` draws states 2 (panel), 3 (peer detail) and 4 (editor), routes keys, and `scene.c` adds one `ui_tick(mono())` call per frame. Labels change from MAIL to WIREGUARD.

**Tech Stack:** C (single translation unit, GLES2/EGL/GBM/KMS), existing `keymap.h` + `font_data.h`, WireGuard tools (`wg`, `wg-quick`) and `systemd`, Python/PIL for labels, host gcc for pure-logic tests, Raspberry Pi Zero W.

**Spec:** `docs/superpowers/specs/2026-12-20-wireguard-app-design.md`

## Global Constraints

- Repo `D:\PiZero`, branch `main`. Never `git add -A`; `renders/` and `tests/test_keymap.exe` are pre-existing untracked files. Stage named files only.
- Target Pi Zero W (armv6l), 1280x720, service `y2k-desktop` runs as **root** with no `User=` and stays unchanged. No new dependencies, no X11.
- Build line on the Pi (from `~/src`):
  `gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil`
- Pi access: `ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224` (passwordless sudo). Source lives in `~/src`; tests in `~/src/tests`.
- Defaults: `WG_IFACE "wg0"`, `WG_CONF_DIR "/etc/wireguard"`, so paths are `/etc/wireguard/wg0.conf`, `/etc/wireguard/wg0.conf.bak`, `/etc/wireguard/.wg0.tmp.conf`. The temp name **must end in `.conf`** because `wg-quick parse_options` rejects other filenames (`wg-quick` on this Pi checks the `*.conf` basename).
- Caps, exact: `WG_MAX_PEERS 32`, `WG_MAX_LINES 128`, `WG_MAX_COLS 160` (buffer incl. NUL → **159 content chars**), `WG_TEXT_MAX 16384` serialized bytes, `WG_NAME_MAX 32`, `WG_KEY_MAX 45` (44-char base64 + NUL), allowed IPs 256 bytes, endpoint 64 bytes, address 64 bytes, listen port 16 bytes.
- Editor viewport: **10 rows × 80 cols** at `sc=0.010f` in the existing panel (`px=-3.3, py=0.3, pw=6.6, ph=4.0, z=6.0`). UI strings are ASCII 32..126 only (`ui_text` drops other glyphs — use `-`, not an em dash).
- Never render private or preshared key values in the status/peer views, peer detail, or status/error messages. `WgPeer` stores only `psk_set`; `WgModel` has no private-key field. The raw config editor displays the file verbatim (a raw editor of `wg0.conf` necessarily shows its `PrivateKey`/`PresharedKey` lines so it can edit them without corrupting them).
- One external command in flight at a time; fork + `execvp` (PATH lookup, no shell). No timeout in v1.
- Toggle persistence: OFF = `systemctl disable --now wg-quick@wg0`; ON = `systemctl enable wg-quick@wg0` then `systemctl restart wg-quick@wg0`. Apply while UP and rollback both use `systemctl restart wg-quick@wg0`.
- DDT (AGENTS.md): `wg.h` pure logic is TDD (`tests/wg_test.c`). `tests/wgctl_smoke.c` is the controller construction harness. Behavioral lock-in/render tests are written **only after** the Task 5 playtest confirmation. Stop at Task 5 handoff.

## Review Focus

- **Apply failure while tunnel is UP** — old config must be restored byte-for-byte, the tunnel restarted on it, editor buffer stays dirty/open, status shows `APPLY FAILED - REVERTED: ...`; a failing rollback restart shows `REVERT FAILED: ...` and still keeps the buffer dirty. Pinned by the rollback scenarios 5/5b in Task 2 `wgctl_smoke.c`.
- **Caps / oversized or missing config** — loading >128 lines, >159-char lines or >16 KiB, inserting or splitting at the line/line-count/16 KiB text caps, and opening the panel/editor with a missing or oversized file must refuse without truncating disk or corrupting the buffer. Editor open reports `CONFIG TOO LARGE`/`CANNOT READ CONFIG`; panel open reports the read error. Pinned in Task 1 `wg_test.c` and Task 2 scenarios 7/7b.
- **Malformed dump / unmatched or runtime-only peers / secrets** — malformed dump leaves the model untouched; config peer order, names and allowed IPs survive; runtime-only peers append and disappear when absent from the next dump; only `psk_set` is stored, never key values. Pinned in Task 1 `wg_test.c`.
- **External tunnel up/down flip while editor is open or dirty** — model reloads and `up` updates, but editor text and dirty flag stay untouched, including while a dump refresh runs and completes with the editor open. Pinned by scenario 9 in Task 2 `wgctl_smoke.c` (with a refresh in flight).
- **Busy controller / double keypress** — a second toggle/save/open while a command runs is refused with `BUSY`, with no second child or interleaved file write, and the in-flight save still completes exactly once. Pinned in Task 2 `wgctl_smoke.c`.

---

## File Structure

- `wg.h` (create): constants, `WgModel`/`WgPeer`/`WgEditor`, config/dump parse/merge, formatters, editor buffer ops. No GL, no POSIX.
- `wgctl.h` (create): paths/up hook, `WgProc`, `WgAct`, `WgApp`, command runner, file IO, toggle/refresh/editor save-apply-rollback, `wg_tick`. Includes `wg.h`.
- `ui.h` (modify): remove MAIL data/states 2/3; add states 2/3/4, `ui_tick`, `wg` global, selection/scroll, keymap, editor draw/caret, editor keys.
- `scene.c` (modify): one line — `ui_tick(mono());` after `term_pump();` (line 903).
- `genlabels.py` → `labels_data.h` (modify/regenerate): `MAIL` → `WIREGUARD`.
- `tests/wg_test.c` (create, host): pure-logic tests.
- `tests/wgctl_smoke.c` (create, Pi): controller smoke with `/tmp/wgsmoke`, fake `PATH` commands, `WG_IFACE "wgt0"`, overridable `WG_IFACE_UP()`.
- `tests/wg_render_smoke.sh`, `tests/check_wg_ppm.py` (create in Task 6): confirmed render lock-in.
- `README.md` (modify): document the app.

---

### Task 0: Commit the spec and plan

**Files:**
- Add: `docs/superpowers/specs/2026-12-20-wireguard-app-design.md`
- Add: `docs/superpowers/plans/2026-12-20-wireguard-app.md`

- [ ] **Step 1: Commit**

```bash
git add docs/superpowers/specs/2026-12-20-wireguard-app-design.md docs/superpowers/plans/2026-12-20-wireguard-app.md
git commit -m "docs: WireGuard app design and implementation plan"
```

---

### Task 1: Pure domain core (`wg.h`) with host TDD

**Files:**
- Create: `wg.h`
- Test: `tests/wg_test.c`

**Interfaces:**
- Produces (all `static` in `wg.h`, guard `WG_H`, includes `<stdio.h> <stdlib.h> <string.h> <ctype.h> <stddef.h>`):
  - Constants: `WG_MAX_PEERS 32`, `WG_MAX_LINES 128`, `WG_MAX_COLS 160`, `WG_TEXT_MAX 16384`, `WG_NAME_MAX 32`, `WG_KEY_MAX 45`.
  - `typedef struct { char pubkey[WG_KEY_MAX], name[WG_NAME_MAX], allowed[256], endpoint[64]; int keepalive, psk_set, runtime, in_config; long long handshake, rx, tx; } WgPeer;`
  - `typedef struct { char address[64], listen_port[16], pubkey[WG_KEY_MAX]; WgPeer peers[WG_MAX_PEERS]; int npeers, truncated; } WgModel;`
  - `typedef struct { char line[WG_MAX_LINES][WG_MAX_COLS]; int len[WG_MAX_LINES]; int nlines, cx, cy, top, left, dirty, discard_armed; } WgEditor;`
  - `static int wg_conf_parse(const char *text, WgModel *m);`
  - `static int wg_dump_apply(WgModel *m, const char *dump);`
  - `static void wg_short_key(const char *key, char *out, size_t cap);`
  - `static void wg_fmt_bytes(long long n, char *out, size_t cap);`
  - `static void wg_fmt_ago(long long handshake, long long now, char *out, size_t cap);`
  - `static void wg_ed_init(WgEditor *ed);`
  - `static int wg_ed_load(WgEditor *ed, const char *text, size_t len);`
  - `static int wg_ed_serialize(const WgEditor *ed, char *out, size_t cap);`
  - `static int wg_ed_insert(WgEditor *ed, char ch);`
  - `static int wg_ed_newline(WgEditor *ed);`
  - `static int wg_ed_backspace(WgEditor *ed);`
  - `static int wg_ed_delete(WgEditor *ed);`
  - `enum { WG_ED_LEFT=1, WG_ED_RIGHT, WG_ED_UP, WG_ED_DOWN, WG_ED_HOME, WG_ED_END, WG_ED_PGUP, WG_ED_PGDN };`
  - `static void wg_ed_move(WgEditor *ed, int mv, int page);`
  - `static void wg_ed_fit(WgEditor *ed, int rows, int cols);`
  - `static int wg_ed_escape(WgEditor *ed);`
  - `static void wg_ed_clear_armed(WgEditor *ed);`

Behavior pinned:
- `wg_conf_parse`: zeroes `*m`; parses `[Interface]` (`Address`, `ListenPort`) and `[Peer]` blocks in order. In a peer block, the first full-line comment (`#` or `;`) becomes `name` (trimmed, max 31); `PublicKey`, `AllowedIPs`, `Endpoint` are trimmed; `PersistentKeepalive` → `keepalive` (0 if `off`); a present non-empty `PresharedKey` sets `psk_set=1` (value discarded). Each `[Peer]` header creates one peer entry. Unknown keys/sections ignored; whitespace around key/value trimmed. Returns `1` if everything fit, `0` if any cap overflowed (field truncated, extra peers skipped, `truncated=1`); never reads a value past caps.
- `wg_dump_apply`: fields are zero-based. A valid interface line has exactly **5** fields (`iface privkey pubkey port fwmark`); field 1 is the private key and is **never stored**, field 2 → `pubkey` (`"(none)"` → `""`), field 3 → `listen_port`. If there is no 5-field interface line, return `-1` and leave the model byte-identical. Otherwise: drop prior peers with `in_config==0`, clear every config peer's `runtime`, then for each later line with exactly **9** fields (`iface pubkey psk endpoint allowed handshake rx tx keepalive`) merge by exact pubkey: field 1 pubkey, field 2 psk (store only `psk_set = strcmp(field,"(none)") != 0`, never the text), field 3 endpoint (`"(none)"`→`""`), field 4 allowed (used only for appended runtime-only peers), field 5 handshake, field 6 rx, field 7 tx, field 8 keepalive (`"off"`→0). A matched config peer keeps its order/name/allowed; an unmatched key appends a peer with `in_config=0`, empty `name`, dump allowed IPs. Matched and appended peers get `runtime=1`. Returns the number of 9-field dump peer lines merged/appended (≥0).
- Formatters: `wg_short_key`: length > 8 → first 8 chars + `..`; else copy, always NUL. `wg_fmt_bytes`: `<1024` → `"%lld B"`; `<1024²` → `"%.1f KiB"`; `<1024³` → `"%.1f MiB"`; else `"%.1f GiB"` (negative → 0). `wg_fmt_ago`: `handshake<=0` → `"never"`; `now-handshake<5` (incl. negative) → `"just now"`; `<60` → `"%llds ago"`; `<3600` → `"%lldm ago"`; `<86400` → `"%lldh ago"`; else `"%lldd ago"`.
- Editor buffer: line content max 159, lines max 128, serialized bytes (sum of line lengths + `\n` between lines) max 16384. `wg_ed_load` parses LF/CRLF (strips trailing `\r` per line; trailing `\n` yields a final empty line), rejects (`0`, `*ed` untouched) on embedded NUL or any cap overflow; success resets caret/scroll, `dirty=0`, `discard_armed=0`. `wg_ed_serialize` joins lines with `\n` (no extra trailing newline unless last line is empty), returns `1` and NUL-terminates if it fits `cap`, else `0`. `insert` accepts ASCII 32..126 only; `newline` splits at caret; `backspace` deletes char before caret or joins with previous line when at col 0; `delete` deletes at caret or joins next line at EOL; **every edit that grows or adds a line (`insert`, `newline`) must refuse (return `0`) if it would make a line >159 chars, line count >128, or serialized bytes >16384**; joins only if merged length ≤159. Failed/no-op edits return `0` and do not set dirty; successful edits set `dirty=1`. `wg_ed_move`: left/right clamp, up/down change line and clamp col to line length, HOME/END, PGUP/PGDN ±`page` lines clamped. `wg_ed_fit`: adjust `top`/`left` so caret `(cx,cy)` is inside `rows×cols` (caret column is valid up to `left+cols-1`), clamp scroll ≥0. `wg_ed_escape`: clean → return `1`; dirty and not armed → set `discard_armed=1`, return `0`; dirty and armed → return `1`. `wg_ed_clear_armed` sets it `0`.

- [ ] **Step 1: Write `tests/wg_test.c` (failing)**

Use a `CHECK(c)` macro (print `FAIL <line>: <expr>`, keep counters; exit nonzero if failed; final line `wg_test: <passes> passed, <fails> failed`). Assert at least:
- Config: sample `[Interface]` (`Address = 10.6.0.1/24`, `ListenPort = 443`, `PrivateKey = SECRET`) + two `[Peer]` blocks (`# phone` / `# laptop`, PublicKey, AllowedIPs, phone PresharedKey) → address/port/order/names/keys/allowed, `psk_set`, `in_config=1`, `truncated=0`; no field contains `SECRET` (compile-time: model has no privkey member; runtime scan of the model bytes for `SECRET`/`PSKSECRET` fails).
- Config overflow: 33 peer blocks → return `0`, `npeers==32`, `truncated==1`; an overlong AllowedIPs value (300 chars) truncates to 255 chars and returns `0`, `truncated=1`.
- Dump: model with phone (`PHONEPUB`, allowed `10.6.0.2/32`) + laptop (`LAPTOPPUB`, allowed `10.6.0.3/32`); dump text:
  ```
  wg0 SECRET PUB 443 off
  wg0 LAPTOPPUB PSKSECRET 198.51.100.7:51820 10.6.0.8/32 1700000000 1536 512 25
  wg0 PUBX (none) (none) 10.6.0.9/32 0 0 0 off
  ```
  → returns `2`; order stays phone, laptop, runtime-only; laptop keeps config allowed (`10.6.0.3/32`) and name, gains endpoint `198.51.100.7:51820`, `psk_set=1`, `rx=1536`, `tx=512`, `handshake=1700000000`, `keepalive=25`, `runtime=1`; phone stays `runtime=0`; runtime-only peer has `in_config=0`, `name==""`, allowed `10.6.0.9/32`, `runtime=1`; `pubkey=="PUB"`, `listen_port=="443"`; no `SECRET`/`PSKSECRET` bytes anywhere in `WgModel`. Next dump with only the interface line + phone line → runtime-only peer gone, laptop `runtime=0`, order preserved. Malformed dump (`"garbage\n"`, and a dump with only a 9-field peer line) returns `-1` and `memcmp` shows the model unchanged.
- Formatters: `wg_short_key("O51Lyow4mPZx7hR0OguzDUi22KD+x+bWUbAUltLHXi0=")` → `"O51Lyow4.."`; `"short"` → `"short"`; bytes `0`→`"0 B"`, `1023`→`"1023 B"`, `1536`→`"1.5 KiB"`, `1048576`→`"1.0 MiB"`; ago (now `100000`) handshake `0`→`"never"`, `99996`→`"just now"`, `99995`→`"5s ago"`, `99940`→`"1m ago"`, `96400`→`"1h ago"`, `13600`→`"1d ago"`.
- Editor load/serialize: `"a\nb\n"` → `nlines==3`, last empty, serialize exact roundtrip; CRLF `"a\r\nb\r\n"` → serialize `"a\nb\n"`; empty `""` → one empty line, serialize `""`; reject 129 lines, a 160-char line, embedded NUL, and serialized >16384 bytes — and assert editor state byte-identical (`memcmp` against a snapshot) after each rejection.
- 16 KiB text cap on edits: build a valid 128-line buffer whose serialized size is exactly 16384 (127 lines × 127 chars + one line × 128 chars; 16257 content + 127 newlines); `wg_ed_load`→1, `wg_ed_serialize` into `char out[WG_TEXT_MAX+1]`→1, inserting `'x'` at `(0,0)`→0 and buffer unchanged. Build a valid 103-line buffer of exactly 16384 serialized bytes (102 × 159-char lines + one 64-char line); move caret to the last line (call `wg_ed_move(ed, WG_ED_DOWN, 10)` 102 times, then `WG_ED_HOME`), `wg_ed_newline`→0 (line cap not hit but byte cap would be).
- Editor edits: init + insert `"abc"`; newline split middle; backspace/delete across line boundary joins; fill a line to 159 then insert returns `0`; 128 lines then newline returns `0`; movement/fit: load a 120-char line, END puts `cx=120`, `wg_ed_fit(ed,10,80)` gives `left=41` (caret at column 79 of the viewport), HOME then fit gives `cx=0,left=0`; escape clean returns `1`; dirty escape returns `0` and arms, `wg_ed_clear_armed` resets, two escapes in a row return `0` then `1`.

- [ ] **Step 2: Run the host test and verify it fails**

Run: `gcc -std=c99 -Wall -Wextra -I. tests/wg_test.c -o tests/wg_test.exe` → fails because `wg.h` does not exist.

- [ ] **Step 3: Implement `wg.h`**

Implement the interfaces above. Keep parsing byte-oriented with a small trim helper; `wg_fmt_*` use `snprintf`. Do not add a private-key or preshared-key storage field.

- [ ] **Step 4: Run the host test and verify it passes**

Run: `gcc -std=c99 -Wall -Wextra -I. tests/wg_test.c -o tests/wg_test.exe; .\tests\wg_test.exe`
Expected: `wg_test: <N> passed, 0 failed`.

- [ ] **Step 5: Commit**

```bash
git add wg.h tests/wg_test.c
git commit -m "feat: add WireGuard config model and editor buffer core"
```

---

### Task 2: POSIX controller (`wgctl.h`) and Pi smoke harness

**Files:**
- Create: `wgctl.h`
- Test: `tests/wgctl_smoke.c`

**Interfaces:**
- Consumes: everything produced by Task 1 (`WgModel`, `WgEditor`, `wg_conf_parse`, `wg_dump_apply`, `wg_ed_*`).
- Produces (`static`, guard `WGCTL_H`, includes `<stdio.h> <stdlib.h> <string.h> <stdarg.h> <errno.h> <fcntl.h> <unistd.h> <sys/wait.h> <sys/stat.h> <net/if.h> "wg.h"`):
  - Macros:
    ```c
    #ifndef WG_IFACE
    #define WG_IFACE "wg0"
    #endif
    #ifndef WG_CONF_DIR
    #define WG_CONF_DIR "/etc/wireguard"
    #endif
    #ifndef WG_IFACE_UP
    #define WG_IFACE_UP() (if_nametoindex(WG_IFACE) > 0)
    #endif
    #define WG_CONF_FILE WG_CONF_DIR "/" WG_IFACE ".conf"
    #define WG_CONF_BAK  WG_CONF_DIR "/" WG_IFACE ".conf.bak"
    #define WG_CONF_TMP  WG_CONF_DIR "/." WG_IFACE ".tmp.conf"
    ```
    `WG_IFACE_UP` is the smoke-test seam; production always uses `if_nametoindex(WG_IFACE)`.
  - `#define WG_PROC_OUT 32768` (sized to hold a full dump for 32 peers at the field caps; keep the output tail if a runaway command exceeds it).
  - `typedef enum { WG_ACT_IDLE=0, WG_ACT_ENABLE, WG_ACT_START, WG_ACT_STOP, WG_ACT_STRIP, WG_ACT_APPLY, WG_ACT_ROLLBACK, WG_ACT_REFRESH } WgAct;`
  - `typedef struct { pid_t pid; int fd; char out[WG_PROC_OUT]; int status; } WgProc;`
  - `typedef struct { WgModel model; WgEditor ed; int up, editor_open, refresh_enabled, refresh_due; WgAct act; WgProc proc; char prev[WG_TEXT_MAX+1]; size_t prev_len; char apply_err[128]; char status[160]; int status_err; double last_refresh; } WgApp;`
  - `static void wg_proc_init(WgProc *p);` (`pid=-1`, `fd=-1`, empty `out`)
  - `static int wg_proc_running(const WgProc *p);` (`pid > 0`)
  - `static int wg_proc_start(WgProc *p, char *const argv[]);` (refuse if running; pipe + fork + `dup2` stdout/stderr to write end + `execvp(argv[0], argv)` + `_exit(127)`; parent closes write end, sets read fd non-blocking; returns `1`/`0`)
  - `static int wg_proc_poll(WgProc *p);` (0 = still running; 1 = child reaped and pipe drained/closed, `status` set, `pid=-1`; drains non-blocking; keeps the **tail** of output if it exceeds `WG_PROC_OUT-1` bytes)
  - `static int wg_proc_ok(const WgProc *p);` (`WIFEXITED && WEXITSTATUS==0`)
  - `static const char *wg_proc_lastline(WgProc *p);` (last non-empty line of `out`, leading/trailing whitespace trimmed, `""` if none)
  - `static void wg_init(WgApp *wg);` (zero, `wg_proc_init`, `wg_ed_init`, `up = WG_IFACE_UP()?1:0`, load config into `model`, `last_refresh=-1e9`, `refresh_due=1`)
  - `static void wg_open(WgApp *wg);` (clear status/`status_err`; reload config, setting status `CANNOT READ CONFIG` or `CONFIG TOO LARGE` with `status_err=1` if the file cannot be read/does not fit `WG_TEXT_MAX`; request immediate refresh; leaves editor buffer alone)
  - `static int wg_is_busy(const WgApp *wg);` (`act != WG_ACT_IDLE`)
  - `static const char *wg_state_word(const WgApp *wg);` (`ENABLE`/`START`→`"STARTING..."`, `STOP`→`"STOPPING..."`, `STRIP`→`"SAVING..."`, `APPLY`→`"APPLYING..."`, `ROLLBACK`→`"REVERTING..."`, else `""`)
  - `static int wg_toggle(WgApp *wg);`
  - `static int wg_editor_open(WgApp *wg);`
  - `static void wg_editor_close(WgApp *wg);`
  - `static int wg_editor_save(WgApp *wg);`
  - `static void wg_tick(WgApp *wg, double now);`

Behavior pinned:
- All status/`apply_err` writes use `snprintf` bounded to the fixed buffer sizes (formatting `<lastline>` into status/`apply_err` truncates to fit); status/error messages are built only from fixed literals and captured tool output, never from config-file text or key fields.
- Internal file helpers: `wg_read_file(path, buf, cap)` returns byte count (≥0) on success, `-1` on open/read error, `-2` if the file is larger than `cap - 1` (detect overflow by trying to read one byte past `cap - 1`; leaves `buf` NUL-terminated on success); write file with `fchmod(fd, 0600)`, full-write loop, handle EINTR. Config replacement always writes candidate to `WG_CONF_TMP` (0600) then `rename()` over `WG_CONF_FILE`.
- Internal `wg_reload_model(WgApp *wg)` returns `1` on success, `-1` on read error, `-2` too large; on failure it zeroes `wg->model`. `wg_init` calls it and ignores the result; `wg_open` reports its error in status (as above); `wg_tick`'s external-flip reload and post-save reloads call it silently.
- `wg_tick`: if a proc is active, poll; on completion run the action completion handler (which may start the next phase). Then compute `up = WG_IFACE_UP()?1:0`; if it differs from `wg->up`, set it, call `wg_reload_model`, set `refresh_due=1` (never touch `wg->ed`). Then if idle && `up` && `refresh_enabled` && (`refresh_due` || `now - last_refresh >= 2.0`), start `{"wg","show",WG_IFACE,"dump",NULL}` into `WG_ACT_REFRESH`, clear `refresh_due`, set `last_refresh=now`. On refresh completion: success → `wg_dump_apply(&wg->model, out)` (ignore `-1`); failure → leave model/status; always back to IDLE (and if `wg_proc_start` itself fails, IDLE + `last_refresh=now`).
- `wg_toggle`: busy → status `"BUSY"`, `status_err=1`, return `0`. Clear status on starting. `up==0`: start `{"systemctl","enable","wg-quick@" WG_IFACE,NULL}` → `WG_ACT_ENABLE`; completion success starts `{"systemctl","restart","wg-quick@" WG_IFACE,NULL}` → `WG_ACT_START`, completion failure or spawn failure sets error status (lastline or `"COMMAND FAILED"`). `up==1`: start `{"systemctl","disable","--now","wg-quick@" WG_IFACE,NULL}` → `WG_ACT_STOP`; non-zero sets error status. Successful completions also set `refresh_due=1`. Return `1` if the first phase was started, `0` if refused/spawn-failed.
- `wg_editor_open`: busy → `"BUSY"` err, return `0`; read `WG_CONF_FILE` (cap `WG_TEXT_MAX+1`); read `-1` → `"CANNOT READ CONFIG"` err; read `-2` or `wg_ed_load` failure → `"CONFIG TOO LARGE"` err; failures leave the previous editor buffer/`editor_open` untouched. Success clears status/err, sets `editor_open=1`, return `1`. `wg_editor_close`: if not busy, `editor_open=0`, `wg_ed_clear_armed`.
- `wg_editor_save`: busy → `"BUSY"` err, return `0`; `!editor_open` → `"NO EDITOR"` err, return `0`; `!ed.dirty` → status `"NO CHANGES"`, `status_err=0`, return `0`. Clear status; read current on-disk file into `prev`/`prev_len` (`WG_TEXT_MAX+1`; any failure → `"CANNOT READ CONFIG"`, err=1, return `0`); serialize editor into a local `cand[WG_TEXT_MAX+1]` (if `wg_ed_serialize` fails → `"CONFIG TOO LARGE"`, err=1, return `0`); write `WG_CONF_TMP` 0600 (fail → unlink tmp, `"WRITE FAILED"`, err=1, return `0`); start `{"wg-quick","strip",WG_CONF_TMP,NULL}` → `WG_ACT_STRIP`, return `1` (spawn failure → unlink tmp, `"COMMAND FAILED"` err, idle, return `0`).
  - Strip non-zero: unlink tmp; status `"CONFIG INVALID: <lastline>"`, err=1, idle; dirty and editor stay.
  - Strip ok: write `prev` to `WG_CONF_BAK` (0600) then `rename(WG_CONF_TMP, WG_CONF_FILE)`; any failure → unlink tmp, `"WRITE FAILED"`, err=1, idle. If `!up`: `dirty=0`, status `"SAVED (STARTS ON UP)"`, err=0, reload config, `refresh_due=1`, idle. If `up`: start `{"systemctl","restart","wg-quick@" WG_IFACE,NULL}` → `WG_ACT_APPLY`; spawn failure goes to the failure path.
  - Apply ok: `dirty=0`, status `"SAVED + APPLIED"`, err=0, reload config, `refresh_due=1`, idle.
  - Apply non-zero (or spawn failure): save lastline (fallback `"RESTART FAILED"`) into `apply_err`; restore `prev` atomically via `WG_CONF_TMP` + rename; restore failure → status `"REVERT FAILED"`, err=1, idle, dirty stays 1; then start `{"systemctl","restart","wg-quick@" WG_IFACE,NULL}` → `WG_ACT_ROLLBACK` (spawn failure → status `"REVERT FAILED"`, err=1, idle).
  - Rollback completion: ok → status `"APPLY FAILED - REVERTED: <apply_err>"`; non-zero → `"REVERT FAILED: <lastline or apply_err>"`; err=1, dirty stays 1, editor stays open, reload config, `refresh_due=1`, idle. No new backup is written by rollback.

- [ ] **Step 1: Write `tests/wgctl_smoke.c`**

Test-local setup (before `#include "wgctl.h"`):
```c
#define WG_IFACE "wgt0"
#define WG_CONF_DIR "/tmp/wgsmoke"
static int fake_up = 0;
#define WG_IFACE_UP() (fake_up)
```
Harness: recreate `/tmp/wgsmoke/bin`, write executable fake `systemctl`, `wg-quick`, `wg` shell scripts, prepend `/tmp/wgsmoke/bin` to `PATH`, and pass `TESTDIR=/tmp/wgsmoke`. Each fake logs its full argv to `/tmp/wgsmoke/log`. `systemctl` exits 0 except a `restart` when `/tmp/wgsmoke/fail_restart` exists (then removes that marker, prints `restart exploded` to stderr, exits 1) or when `/tmp/wgsmoke/fail_restart_always` exists (prints `restart exploded` to stderr, exits 1, keeps the marker). `wg-quick` exits 1 with `Line unrecognized: BROKEN` to stderr when `strip` reads a file containing `BROKEN`, else 0. `wg` prints `/tmp/wgsmoke/dump`. A `settle()` helper calls `wg_tick(&wg, t); t += 0.01; usleep(1000)` until `!wg_is_busy(&wg)` (loop bound ~2 s).
Scenarios and assertions:
1. Init `fake_up=0`: config parsed (address, port, peer name); `up==0`; toggle ON `wg_toggle`→1; immediate second `wg_toggle`→0 and `status=="BUSY"`; settle → log has exactly `systemctl enable wg-quick@wgt0` then `systemctl restart wg-quick@wgt0` (in order), idle, no error.
2. Refresh: set `fake_up=1`, tick, write dump file, set `wg.refresh_enabled=1; wg.refresh_due=1`, tick + settle → log `wg show wgt0 dump`, model peer has runtime endpoint/rx/tx/handshake/pubkey; clear `refresh_enabled`.
3. Save while UP: `wg_editor_open`→1; insert a comment; set `refresh_enabled=1`; `wg_editor_save`→1; settle → conf updated; `.bak` equals previous bytes; `stat` conf mode `0600`; status `"SAVED + APPLIED"`, `status_err==0`, `dirty==0`, `editor_open==1`, tmp absent; log includes `wg-quick strip /tmp/wgsmoke/.wgt0.tmp.conf` and another `systemctl restart wg-quick@wgt0`; refresh ran after apply.
4. Busy save: start `wg_editor_save` after a dirty insert, immediately call `wg_editor_open` and `wg_toggle` while busy → both return `0`, status `"BUSY"`, editor_open/editor buffer unchanged; then settle → the first save completes once (`SAVED + APPLIED`, conf updated once).
5. Apply failure rollback: create `fail_restart`; insert another comment; `wg_editor_save`→1; settle → conf equals the pre-save bytes from scenario 4 (restored); status starts `"APPLY FAILED - REVERTED:"` and contains `"restart exploded"`; `status_err==1`, `dirty==1`, `editor_open==1`; log shows strip, failing restart, rollback restart (two `restart` after the strip).
5b. Rollback failure: create `fail_restart_always`; insert `"# failroll"`; `wg_editor_save`→1; settle → conf equals pre-save bytes (restore succeeded), status starts `"REVERT FAILED"`, `status_err==1`, `dirty==1`, `editor_open==1`; log shows strip + two failing restarts; remove `fail_restart_always`.
6. Invalid config: insert `BROKEN`; save + settle → status starts `"CONFIG INVALID:"`, `status_err==1`, `dirty==1`, conf unchanged, tmp removed, no further restart logged.
7. Oversized file: write >16 KiB config, `wg_editor_close`, `wg_editor_open`→0 with `"CONFIG TOO LARGE"` and `editor_open==0`; `wg_open(&wg)` also leaves `status=="CONFIG TOO LARGE"`, `status_err==1`, `model.npeers==0`; conf unchanged.
7b. Missing config: `unlink(WG_CONF_FILE)`, `wg_editor_open`→0 with `"CANNOT READ CONFIG"` and `editor_open==0`; `wg_open(&wg)` leaves `status=="CANNOT READ CONFIG"`, `status_err==1`, `model.npeers==0`.
8. Save while DOWN: `fake_up=0`; tick (up becomes 0); restore small config; reopen editor; insert comment; save + settle → status `"SAVED (STARTS ON UP)"`, err 0, `dirty==0`, conf updated, `.bak` previous, no restart logged; `refresh_enabled=1` + tick does not run `wg` while down (log length unchanged).
9. External up flip with dirty editor and refresh: the editor is still open from scenario 8; insert `"# keep"` (dirty), make sure `/tmp/wgsmoke/dump` exists, set `fake_up=1`, `wg.refresh_enabled=1`, call tick → `up==1`, model reloads from disk config, a `wg show wgt0 dump` refresh starts; settle → refresh completes, editor text still contains `"# keep"`, `dirty==1`, `editor_open==1`, model still has the reloaded config peers. Set `wg.refresh_enabled=0`.
10. Toggle OFF while `fake_up=1` (after tick sync): `wg_editor_close` (now idle, so editor_open becomes 0); `wg_toggle`→1; settle → log ends with `systemctl disable --now wg-quick@wgt0`, no error; set `fake_up=0`, tick → `up==0`.
Print `wgctl_smoke OK` on success, exit nonzero on any failed assertion.

- [ ] **Step 2: Deploy the harness/source and verify it fails**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" wg.h carl@10.0.0.224:~/src/
scp -i "$env:USERPROFILE\.ssh\pi_zero" tests/wgctl_smoke.c carl@10.0.0.224:~/src/tests/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -Wall -Wextra -I. tests/wgctl_smoke.c -o /tmp/wgctl_smoke && /tmp/wgctl_smoke"
```
Expected before implementation: compile error (`wgctl.h` does not exist yet) — write the test first, then create `wgctl.h` in Step 3 so this run fails cleanly.

- [ ] **Step 3: Implement `wgctl.h`**

Implement the interfaces/state machine above. Use argv arrays of string literals, `execvp`, and never `system()`/`popen()` in `wgctl.h`. Keep all status text ASCII and one line (UI truncates for display).

- [ ] **Step 4: Run the smoke test and host tests**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" wg.h wgctl.h carl@10.0.0.224:~/src/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -Wall -Wextra -I. tests/wgctl_smoke.c -o /tmp/wgctl_smoke && /tmp/wgctl_smoke"
```
Expected: `wgctl_smoke OK`. Host: rerun Task 1 `tests/wg_test.exe` → `0 failed` (still passes).

- [ ] **Step 5: Commit**

```bash
git add wgctl.h tests/wgctl_smoke.c
git commit -m "feat: add WireGuard controller, command runner and save/apply flow"
```

---

### Task 3: WireGuard panel and peer detail UI + labels + scene tick

**Files:**
- Create/replace: `ui.h` (MAIL removed; states 2 = WireGuard panel, 3 = peer detail; state 4 comes in Task 4)
- Modify: `scene.c` (add `ui_tick(mono());` after `term_pump();`, line 903)
- Modify: `genlabels.py` (`WORDS = ["MUSIC", "WIREGUARD", "TERMINAL"]`)
- Regenerate: `labels_data.h` (`python genlabels.py` on host)

**Interfaces:**
- Consumes: `wg.h`/`wgctl.h` (`WgApp`, `wg_init`, `wg_open`, `wg_tick`, `wg_toggle`, `wg_is_busy`, `wg_state_word`, `wg_short_key`, `wg_fmt_bytes`, `wg_fmt_ago`), `keymap.h`, `font_data.h`, `labels_data.h`.
- Produces in `ui.h`:
  - `static WgApp wg;`
  - `static int wg_sel=0, wg_top=0;`
  - `static void ui_tick(double now);`
  - `ui_state`: 0=scene, 1=music, 2=WireGuard panel, 3=peer detail (`ui_force` accepts 0..3 in this task; Task 4 extends to 4).
  - Helpers: `static float ui_w(const char *s, float sc)` = `strlen(s)*FONT_CW*0.62f*sc`; `static const WgPeer *ui_cur_peer(void)` (clamped selection or NULL); `static const char *ui_peer_label(const WgPeer *p)` (name or `wg_short_key` in a static buffer).

Layout/behavior pinned (base `sc=0.010f`, `tx=px+0.25f`, `ty=py+ph-0.25f`, same panel/backdrop geometry as MUSIC):
- Header comment and constants updated; remove all MAIL globals (`ml_sel`, `mv_msg`, `mtitles`, `mfrom`, `mbox`). Keep MUSIC data and state 1 unchanged. Keep `ui_text`, `ui_panel`, `ui_quad`, `ui_flush` unchanged.
- `ui_init`: after existing font/VBO setup/music scan, call `wg_init(&wg)`; then honour `--open`:
  - state 2: `wg_open(&wg)`.
  - state 3: `wg_open(&wg)`; if `wg.model.npeers==0` → state 2.
  - state 0/1: no wg open.
- `ui_key`:
  - `if(!value)return;` then state 0 Enter/Space on `*sel==1`: `wg_open(&wg); wg_sel=0; wg_top=0; ui_state=2;` (state 0 icon 2 terminal path stays in `scene.c`).
  - State 1 (music) unchanged.
  - State 2: Up/Down on `value==1` or `2` move `wg_sel` clamped to `0..npeers-1` (no-op if 0 peers) and adjust `wg_top` window; `value!=1` ignored otherwise; Esc → `ui_state=0`; Enter → `ui_state=3` if `npeers>0`; `KEY_T` → `wg_toggle(&wg)`. (E is added in Task 4.)
  - State 3: `value==1` and (`KEY_ENTER` || `KEY_ESC` || `KEY_BACKSPACE`) → `ui_state=2`; all else ignored.
- `ui_tick(double now)`:
  - Always set `wg.refresh_enabled = (ui_state==2 || ui_state==3) ? 1 : 0;` first (so closing the panel/editor clears a stale flag). If `(ui_state>=2 && ui_state<=4) || wg_is_busy(&wg)`, call `wg_tick(&wg, now)` (so an in-flight command still completes if the panel was closed with Esc).
  - Clamp `wg_sel`/`wg_top` after tick (and when nonzero peers exist clamp `wg_sel` to `0..npeers-1` and `wg_top` to `0..max(0,npeers-6)`); if state 3 and `npeers==0` → state 2.
  - Add `#include "keymap.h"` in `ui.h` (KEY_* come from `<linux/input.h>` in `scene.c`; keymap not used until Task 4 but include now).
- `scene.c`: add `ui_tick(mono());` immediately after `term_pump();` (line 903). No other scene changes.
- `genlabels.py`: set `WORDS = ["MUSIC", "WIREGUARD", "TERMINAL"]`; run `python genlabels.py`; commit regenerated `labels_data.h` (labels remain `labels[3]`, 2x-scaled pixel art).
- Draw state 2 (panel):
  - Title `WIREGUARD` at `(tx,ty)`, `sc*1.6f`, color `(0.9,0.95,1.0)`.
  - Right-aligned state word at `(px+pw-0.25f-ui_w(word,sc), ty)`: `wg_state_word(&wg)` if non-empty (amber `1.0,0.85,0.55`), else `UP` green `(0.55,1.0,0.6)` or `DOWN` dim `(0.6,0.65,0.75)`.
  - Interface row at `y=ty-0.42f` (3.63): `"%s %s udp/%s"` with `WG_IFACE`, address or `-`, listen port or `-`, color `(0.8,0.9,1.0)`.
  - Public-key row at `y=ty-0.68f` (3.37) only when `wg.model.pubkey[0]`: `"PUBLIC KEY %s"`, `sc*0.9f`, color `(0.72,0.82,0.92)`.
  - Peer rows: up to **6** visible rows starting `y=3.05f`, spacing `0.26f`; window starts at `wg_top` (follow selection: if `wg_sel<wg_top` `wg_top=wg_sel`; if `wg_sel>=wg_top+6` `wg_top=wg_sel-5`). If `npeers==0` draw `(no peers)` dim on the first row. Each row:
    `"%c %-10.10s %-16.16s %-11.11s %s / %s"` = marker (`>` or space), peer label (`name` else `wg_short_key(pubkey)`), allowed or `-`, `wg_fmt_ago(handshake,time(NULL))`, `wg_fmt_bytes(rx)`, `wg_fmt_bytes(tx)`. Selected color `(1.0,0.85,0.55)`, others `(0.78,0.82,0.90)`.
  - Status line at `y=0.90f`, `sc*0.9f`, `"%.78s"` of `wg.status` when non-empty; error color `(1.0,0.45,0.4)` if `wg.status_err` else warn `(1.0,0.85,0.55)`.
  - Hints at `y=0.62f`, `sc*0.9f`, color `(0.6,0.65,0.75)`: `UP/DN PEER  ENTER DETAILS  T TOGGLE  ESC CLOSE` (Task 4 changes this to include `E EDIT`).
- Draw state 3 (peer detail):
  - Title = `ui_peer_label(peer)` at `(tx,ty)`, `sc*1.4f`, color `(0.9,0.95,1.0)`; if no peer fall back to `PEER`.
  - Rows start `y=ty-0.42f` (3.63), spacing `0.26f`, labels at `tx` dim `(0.65,0.72,0.85)`, values at `tx+1.05f` light `(0.9,0.95,1.0)`:
    - `PUBLIC KEY` full 44-char key.
    - `ALLOWED IPS` value or `-`, wrapped at 66 chars per row (continuation rows blank label, same value x).
    - `ENDPOINT` value or `(none)`.
    - `HANDSHAKE` `wg_fmt_ago(handshake,time(NULL))`.
    - `TRANSFER` `"rx <wg_fmt_bytes(rx)> / tx <wg_fmt_bytes(tx)>"`.
    - `KEEPALIVE` `"off"` if 0 else `"%ds"`.
    - `PRESHARED` `"set"` if `psk_set` else `"none"`.
  - Hints at `y=0.62f`, `sc*0.9f`, color `(0.6,0.65,0.75)`: `ENTER/BACKSPACE BACK   ESC BACK`.
  - Never draw any private or preshared key value; no new fields on `WgPeer`.
- [ ] **Step 1: Regenerate the WIREGUARD desktop label**

Edit `genlabels.py` to `WORDS = ["MUSIC", "WIREGUARD", "TERMINAL"]`, run `python genlabels.py` on the host, and verify `labels_data.h` contains the `WIREGUARD` texture and `labels[3]`.

- [ ] **Step 2: Implement `ui.h` changes and the `scene.c` tick hook**

Rewrite `ui.h` for states 2/3 as specified and add `ui_tick(mono());` after `term_pump();` in `scene.c`.

- [ ] **Step 3: Build on the Pi and review offscreen captures (run as root because `wg0.conf` is 0600)**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" scene.c ui.h wg.h wgctl.h labels_data.h carl@10.0.0.224:~/src/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil && sudo systemctl stop y2k-desktop; sudo /tmp/scene720 --open 2 --frames 80 --fps_ms 5 >/tmp/wg_panel.log 2>&1; sudo cp /tmp/scene.ppm /tmp/wg_panel.ppm; sudo /tmp/scene720 --open 3 --frames 80 --fps_ms 5 >/tmp/wg_detail.log 2>&1; sudo cp /tmp/scene.ppm /tmp/wg_detail.ppm; sudo /tmp/scene720 --frames 30 --fps_ms 0 >/tmp/desk.log 2>&1; sudo cp /tmp/scene.ppm /tmp/desk.ppm; sudo systemctl start y2k-desktop"
```
Copy the three PPMs to `%TEMP%\opencode`, convert to PNG, view: panel shows green `UP`, `wg0 10.6.0.1/24 udp/443`, public key, `phone`/`laptop` rows with handshake/transfer; detail shows full key + endpoint/handshake/transfer/keepalive/preshared; desktop label reads `WIREGUARD` without overlapping MUSIC/TERMINAL; no GL errors in logs.

- [ ] **Step 4: Commit**

```bash
git add ui.h scene.c genlabels.py labels_data.h
git commit -m "feat: replace mail with WireGuard panel and peer detail"
```

---

### Task 4: Raw config editor UI (state 4)

**Files:**
- Modify: `ui.h`

**Interfaces:**
- Consumes: Task 1 editor ops (`wg_ed_*`), Task 2 (`wg.ed`, `wg_editor_open`, `wg_editor_close`, `wg_editor_save`, `wg_is_busy`, `wg_state_word`), `keymap.h` (`KmState`, `KmEvent`, `km_init`, `km_translate`, `KM_*`).
- Produces:
  - `static KmState ui_km;`
  - `static void ui_editor_key(int code, int value);`
  - `ui_state==4`; `ui_force` accepts `0..4`; `--open 4` opens straight into the editor.

Behavior pinned:
- Opening: from state 2, `KEY_E` with `value==1`: call `wg_editor_open(&wg)`; on `1` set `ui_state=4`, `km_init(&ui_km)`; on failure stay in state 2 (controller status shows the error). Main-panel hints become `UP/DN PEER  ENTER DETAILS  T TOGGLE  E EDIT  ESC CLOSE`.
- `ui_init` for `--open 4`: after `wg_init`/`wg_open`, call `wg_editor_open(&wg)`; success → state 4 + `km_init(&ui_km)`; failure → state 2.
- Key routing: at the top of `ui_key`: `if(ui_state==4){ ui_editor_key(code,value); return; }` **before** the `if(!value)return;` guard, so modifier releases reach the keymap.
- `ui_editor_key`:
  1. Always call `KmEvent e = km_translate(&ui_km, code, value);` first (even when busy, so modifier releases cannot stick and later leak into typing), then if `wg_is_busy(&wg)` return (save in flight ignores all actions).
  2. `e.kind==KM_NONE` → return.
  3. Plain `KM_KEY` with `e.key==KM_K_ESCAPE` and neither Ctrl nor Alt held (`!(e.mods & (KM_MOD_CTRL|KM_MOD_ALT))`): `if(wg_ed_escape(&wg.ed)){ wg_editor_close(&wg); ui_state=2; } return;`.
  4. Any other non-NONE event: `wg_ed_clear_armed(&wg.ed)`. If `e.mods & (KM_MOD_CTRL|KM_MOD_ALT)`: only Ctrl+S (with no Alt) does anything — `e.kind==KM_CHAR && (e.mods&KM_MOD_CTRL) && !(e.mods&KM_MOD_ALT) && (e.ch=='s'||e.ch=='S')` → `wg_editor_save(&wg); return;`; every other Ctrl/Alt combo (chars or special keys) returns ignored.
  5. Plain `KM_CHAR` (no Ctrl/Alt) → `wg_ed_insert(&wg.ed, (char)e.ch)`.
  6. Plain `KM_KEY` (no Ctrl/Alt): `e.key==KM_K_ENTER` → `wg_ed_newline`; `KM_K_BACKSPACE` → `wg_ed_backspace`; `KM_K_DEL` → `wg_ed_delete`; `KM_K_LEFT/RIGHT/UP/DOWN/HOME/END/PGUP/PGDN` → `wg_ed_move(&wg.ed, WG_ED_LEFT/RIGHT/UP/DOWN/HOME/END/PGUP/PGDN, 10)`; `KM_K_TAB`, `KM_K_INS`, `KM_K_F1..KM_K_F12` no-op.
  7. After the handled char/move cases (`KM_CHAR`/`KM_KEY` without Ctrl/Alt) call `wg_ed_fit(&wg.ed, 10, 80)` (Ctrl+S returns earlier).
  - Typing repeats (`value==2`) go through `km_translate` like presses; releases emit `KM_NONE` except modifier keys (which only update `KmState` and emit `KM_NONE`).
- Draw state 4 (same panel/backdrop geometry):
  - Title at `(tx,ty)` `sc*1.3f`: `"EDIT %s%s"` with `WG_CONF_FILE` and `" *"` when `wg.ed.dirty`; color `(0.9,0.95,1.0)`. If `wg_state_word(&wg)` non-empty, right-align it at `sc*0.9f`, amber `(1.0,0.85,0.55)`.
  - Call `wg_ed_fit(&wg.ed, 10, 80)`; text viewport is 10 rows starting at `y=ty-0.40f`, row spacing `0.25f`, x=`tx`, 80 chars max, color `(0.85,0.9,0.95)` (render each row from `ed.line[ed.top+r]+ed.left`, clipped to 80 chars, clipped to line length; skip empty).
  - Caret: if row `ed.cy` is visible and `ed.cx` in `[ed.left, ed.left+80)`, draw an amber block `(1.0f,0.85f,0.4f)` covering one cell (`adv=FONT_CW*0.62f*sc`, `ch=FONT_CH*sc`, from `row_y-ch` to `row_y`) at a z just below the text plane, then draw the character under the caret (if `ed.cx < len[cy]`) in dark `(0.08,0.08,0.12)` on top; exclude that cell from the light row text so the glyph is not double-drawn. Caret at EOL/empty line shows an amber blank block.
  - Status line at `y=0.90f`, `sc*0.9f`: if `wg.ed.discard_armed`, draw `UNSAVED - ESC AGAIN TO DISCARD` in red `(1.0,0.45,0.4)`; else if `wg.status[0]`, draw `"%.78s"` in red if `status_err` else warn `(1.0,0.85,0.55)`.
  - Hints at `y=0.62f`, `sc*0.9f`, color `(0.6,0.65,0.75)`: `TYPE  ENTER  PGUP/PGDN  CTRL+S SAVE  ESC BACK`.
- [ ] **Step 1: Implement the editor UI in `ui.h`**

Implement the state 4 behavior/drawing specified above (E key from panel, `ui_force` 0..4, `--open 4` init path, `ui_editor_key`, caret/status/hint rendering).

- [ ] **Step 2: Verify offscreen capture on the Pi**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" ui.h carl@10.0.0.224:~/src/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil && sudo systemctl stop y2k-desktop; sudo /tmp/scene720 --open 4 --frames 30 --fps_ms 5 >/tmp/wg_editor.log 2>&1; sudo cp /tmp/scene.ppm /tmp/wg_editor.ppm; sudo systemctl start y2k-desktop"
```
Copy to `%TEMP%\opencode`, convert/view: title `EDIT /etc/wireguard/wg0.conf`, 10+ rows of ASCII config text, amber caret block on the first character, hints and no error; do not save/modify config during capture (run as root so it can read the 0600 config).

- [ ] **Step 3: Commit**

```bash
git add ui.h
git commit -m "feat: add raw WireGuard config editor panel"
```

---

### Task 5: Document, deploy, and hand off playtest (DDT gate)

**Files:**
- Modify: `README.md`
- Deploy to Pi (binary + source only; service file unchanged)

- [ ] **Step 1: Update `README.md`**

- Layout table: add `wg.h` (pure WireGuard config/dump model + editor buffer), `wgctl.h` (POSIX controller: toggle/refresh/atomic save/apply/rollback), update `ui.h` description, tests row (host `wg_test`, Pi `wgctl_smoke`, later render smoke). Note `labels_data.h` labels are MUSIC/WIREGUARD/TERMINAL.
- Add a **WireGuard** section: middle desktop orb (formerly MAIL); Enter opens panel with tunnel state, interface address/port, public key, peers (name from `#` comment in each `[Peer]`, allowed IPs, handshake, rx/tx); Up/Down select, Enter details, T toggles persistent `wg-quick@wg0` (enable+restart / disable --now), E opens raw editor of `/etc/wireguard/wg0.conf`, Esc closes. Detail view shows full public key, allowed IPs, endpoint, handshake, transfer, keepalive, preshared set/none; private/preshared values never shown. Editor keys: type (US QWERTY), Enter newline, Backspace/Delete, arrows/Home/End/PgUp/PgDn, Ctrl+S validate+save+apply, Esc back (dirty requires second Esc to discard), Tab no-op; caps 128 lines × 159 chars × 16 KiB; backup `wg0.conf.bak`, temp `.wg0.tmp.conf`, mode 0600; while UP save restarts and rolls back on failure, while DOWN saves and starts on next UP; `--open 2/3/4` renders panel/detail/editor offscreen.

- [ ] **Step 2: Deploy and restart the service**

```powershell
scp -i "$env:USERPROFILE\.ssh\pi_zero" scene.c ui.h wg.h wgctl.h keymap.h labels_data.h font_data.h carl@10.0.0.224:~/src/
ssh -i "$env:USERPROFILE\.ssh\pi_zero" carl@10.0.0.224 "cd ~/src && gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil && sudo install -m 755 /tmp/scene720 /usr/local/bin/scene720 && sudo systemctl restart y2k-desktop && sleep 3 && systemctl is-active y2k-desktop && journalctl -u y2k-desktop -n 20 --no-pager"
```
Expected: `active`, normal scanout lines, no GL/crash errors; `/etc/wireguard/wg0.conf` and `wg-quick@wg0` untouched.

- [ ] **Step 3: Commit docs**

```bash
git add README.md
git commit -m "docs: document WireGuard app and controls"
```

- [ ] **Step 4: Hand off playtest to the user (do not write lock-in tests yet)**

Give these steps and ask the user to confirm each (record any behavior changes for Task 6):
1. Desktop: MUSIC/WIREGUARD/TERMINAL labels readable; Left/Right still selects; middle orb highlighted and Enter opens the WireGuard panel (`--select 1`); MUSIC and TERMINAL still work; `journalctl -u y2k-desktop -f` `perf` line still ~30 fps.
2. Panel: shows green `UP`, `wg0 10.6.0.1/24 udp/443`, public key `6YvHv...`, peers `phone` and `laptop` with allowed IPs, `never`, `0 B / 0 B`.
3. Peer detail: Enter on `phone` shows full public key, allowed IP/s, endpoint `(none)`, handshake `never`, transfer rx/tx, keepalive `off`, preshared `none`; Enter, Backspace and Esc all return to the panel; Up/Down selection in panel works.
4. Toggle OFF: press T → `STOPPING...` then DOWN; `wg show wg0` fails with no interface and `systemctl is-enabled wg-quick@wg0` reports `disabled` (server side; can check via SSH). Toggle ON: `STARTING...` then UP; `systemctl is-enabled` reports `enabled`, `wg show wg0` works; persistence across reboot is via `enabled`.
5. Save/edit while DOWN and UP: E opens editor showing `/etc/wireguard/wg0.conf` with caret. Move with arrows/Home/End/PageUp/PageDown, type shifted symbols, Enter/Backspace/Delete. Change `ListenPort = 443` to `444`, Ctrl+S → `SAVED (STARTS ON UP)`, dirty `*` clears; Esc back; T up → `wg show wg0 listen-port` is 444 and panel port updates. E, change 444 back to 443, Ctrl+S while UP → `SAVING...`/`APPLYING...` then `SAVED + APPLIED`; `wg show` port is 443; `sudo ls -l /etc/wireguard/` shows `wg0.conf.bak` root:root 0600 and no `.wg0.tmp.conf`.
6. Invalid config: E, add `SaveConfig = maybe` inside `[Interface]`, Ctrl+S → `CONFIG INVALID: ...`, remains in editor with `*`, on-disk config unchanged; remove the bad line. Dirty Esc flow: make a change, Esc once → `UNSAVED - ESC AGAIN TO DISCARD`, Esc again returns to panel without saving; Esc once then another key clears the warning.
7. Apply failure rollback (recommended, brief tunnel blip): with tunnel UP, E, change `PrivateKey = ...` to `PrivateKey = notakey`, Ctrl+S → after `APPLYING...`/`REVERTING...` shows `APPLY FAILED - REVERTED: ...`, editor stays dirty (`*`), `/etc/wireguard/wg0.conf` is restored to the original key, and `wg show wg0` is up again; Esc twice to discard the bad buffer. Confirm the panel shows UP and peers again.
8. Long-line scroll/caret: in the editor, add a long comment line (over 80 chars) with horizontal scrolling keeping the caret visible; caret is an amber inverted cell; Tab does nothing; Save is ignored while an action is already in flight.

Stop here and wait for the user's confirmation. If the user reports a problem, fix the implementation first, redeploy, and re-playtest. Do not write lock-in tests until the user confirms the behavior is right.

---

### Task 6: Lock-in tests after playtest confirmation (DDT)

**Files:**
- Create: `tests/wg_render_smoke.sh`
- Create: `tests/check_wg_ppm.py`
- Modify: `tests/wg_test.c` and/or `tests/wgctl_smoke.c` only if playtest confirmed a different behavior than currently asserted.

- [ ] **Step 1: Write `tests/wg_render_smoke.sh` and `tests/check_wg_ppm.py`**

`tests/wg_render_smoke.sh` (run from `~/src` on Pi; uses `sudo` because `wg0.conf` is 0600, and always restarts the service via `trap`):
```sh
#!/bin/sh
set -e
cd "$(dirname "$0")/.."
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil
sudo systemctl stop y2k-desktop || true
trap 'sudo systemctl start y2k-desktop || true' EXIT
sudo /tmp/scene720 --open 2 --frames 80 --fps_ms 5 >/tmp/wg_panel.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_panel.ppm
sudo /tmp/scene720 --open 3 --frames 80 --fps_ms 5 >/tmp/wg_detail.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_detail.ppm
sudo /tmp/scene720 --open 4 --frames 30 --fps_ms 5 >/tmp/wg_editor.log 2>&1
sudo cp /tmp/scene.ppm /tmp/wg_editor.ppm
python3 tests/check_wg_ppm.py /tmp/wg_panel.ppm panel
python3 tests/check_wg_ppm.py /tmp/wg_detail.ppm detail
python3 tests/check_wg_ppm.py /tmp/wg_editor.ppm editor
echo "wg_render_smoke OK"
```
`tests/check_wg_ppm.py <ppm> <panel|detail|editor>`: parse P6 (same reader pattern as `tests/check_ppm.py`), assert 1280x720; locate the central panel region and assert it contains real UI ink (bright text pixels above threshold) and dark panel face in all modes; `panel` additionally requires enough bright text pixels in the title/status bands and peer-row region (enough for UP + two peer rows with the confirmed Pi config); `detail` requires bright text rows through the detail block; `editor` requires ink in all 10 editor row bands (config has ≥10 lines) plus the title/hint bands. Calibrate thresholds from the confirmed captures, not tighter than needed for layout/regression; print `wg ppm OK`.

- [ ] **Step 2: Verify only confirmed behavior is encoded**

Compare assertions with the user's confirmed playtest (including any wording/scroll/layout tweaks made after the handoff). Do not encode unconfirmed guesses; if the playtest changed a behavior, update the implementation-facing test to the confirmed version.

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
Expected: `wgctl_smoke OK`, `wg ppm OK` ×3, `wg_render_smoke OK`; service `y2k-desktop` active afterwards; `/etc/wireguard/wg0.conf` unchanged and no temp/backup artifacts from tests (smoke uses `/tmp/wgsmoke`).

- [ ] **Step 4: Commit**

```bash
git add tests/wg_test.c tests/wgctl_smoke.c tests/wg_render_smoke.sh tests/check_wg_ppm.py
git commit -m "test: lock in confirmed WireGuard app behavior"
```
