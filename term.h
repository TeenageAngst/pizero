/*
 * term.h - PTY + libvterm terminal core (no GL dependency).
 * Assumes KEY_* constants are already defined (<linux/input.h> in scene.c and
 * tests/term_smoke.c).
 */
#ifndef TERM_H
#define TERM_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <grp.h>
#include <pty.h>
#include <sys/wait.h>
#include <stdint.h>
#include <vterm.h>
#include "keymap.h"

#define TERM_ROWS 24
#define TERM_COLS 80

static VTerm *term_vt;
static VTermState *term_state;
static VTermScreen *term_screen;
static int term_dirty = 1;
static int term_fd = -1;
static pid_t term_pid = -1;
static int term_dead = 0;
static int term_cursor_visible = 1;
static int term_cursor_shape = VTERM_PROP_CURSORSHAPE_BLOCK;
static unsigned char term_outbuf[65536];
static size_t term_outlen = 0;
static KmState term_km;
static int term_fail_logged = 0;

static int term_is_open(void) { return term_fd >= 0; }
static int term_is_dead(void) { return term_dead; }

/* ---- ordered output to the pty master (libvterm -> program) ---- */

static void term_out_append(const char *s, size_t len)
{
    size_t room;
    if (term_outlen >= sizeof term_outbuf) return;
    room = sizeof term_outbuf - term_outlen;
    if (len > room) len = room;
    memcpy(term_outbuf + term_outlen, s, len);
    term_outlen += len;
}

static void term_output(const char *s, size_t len, void *user)
{
    size_t off = 0;
    (void)user;
    if (term_fd < 0 || len == 0) return;
    if (term_outlen > 0) {
        /* never write ahead of already-buffered bytes */
        term_out_append(s, len);
        return;
    }
    while (off < len) {
        ssize_t w = write(term_fd, s + off, len - off);
        if (w > 0) {
            off += (size_t)w;
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            term_out_append(s + off, len - off);
        break;
    }
}

static void term_flush_out(void)
{
    while (term_fd >= 0 && term_outlen > 0) {
        ssize_t w = write(term_fd, term_outbuf, term_outlen);
        if (w > 0) {
            if ((size_t)w >= term_outlen) {
                term_outlen = 0;
            } else {
                memmove(term_outbuf, term_outbuf + w, term_outlen - (size_t)w);
                term_outlen -= (size_t)w;
            }
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        break;
    }
}

/* ---- libvterm screen callbacks ---- */

static int term_cb_damage(VTermRect rect, void *user)
{
    (void)rect; (void)user;
    term_dirty = 1;
    return 1;
}

static int term_cb_moverect(VTermRect dest, VTermRect src, void *user)
{
    (void)dest; (void)src; (void)user;
    term_dirty = 1;
    return 1;
}

static int term_cb_movecursor(VTermPos pos, VTermPos oldpos, int visible, void *user)
{
    (void)pos; (void)oldpos; (void)visible; (void)user;
    term_dirty = 1;
    return 1;
}

static int term_cb_settermprop(VTermProp prop, VTermValue *val, void *user)
{
    (void)user;
    if (prop == VTERM_PROP_CURSORVISIBLE) {
        term_cursor_visible = val->boolean;
        term_dirty = 1;
        return 1;
    }
    if (prop == VTERM_PROP_CURSORSHAPE) {
        term_cursor_shape = val->number;
        term_dirty = 1;
        return 1;
    }
    return 0;
}

static int term_cb_bell(void *user) { (void)user; return 0; }
static int term_cb_resize(int rows, int cols, void *user)
{
    (void)rows; (void)cols; (void)user;
    return 0;
}
static int term_cb_sb_pushline(int cols, const VTermScreenCell *cells, void *user)
{
    (void)cols; (void)cells; (void)user;
    return 0;
}
static int term_cb_sb_popline(int cols, VTermScreenCell *cells, void *user)
{
    (void)cols; (void)cells; (void)user;
    return 0;
}
static int term_cb_sb_clear(void *user) { (void)user; return 0; }

static void term_vinit(void)
{
    static const unsigned char pal[16][3] = {
        { 10, 12, 18 }, { 255, 95, 86 }, { 126, 231, 135 }, { 255, 209, 102 },
        { 108, 182, 255 }, { 210, 168, 255 }, { 103, 232, 249 }, { 216, 222, 233 },
        { 76, 86, 106 }, { 255, 123, 114 }, { 167, 243, 160 }, { 255, 224, 138 },
        { 158, 203, 255 }, { 226, 184, 255 }, { 165, 243, 252 }, { 255, 255, 255 },
    };
    static const VTermScreenCallbacks cbs = {
        .damage = term_cb_damage,
        .moverect = term_cb_moverect,
        .movecursor = term_cb_movecursor,
        .settermprop = term_cb_settermprop,
        .bell = term_cb_bell,
        .resize = term_cb_resize,
        .sb_pushline = term_cb_sb_pushline,
        .sb_popline = term_cb_sb_popline,
        .sb_clear = term_cb_sb_clear,
    };
    VTermColor fg, bg, c;
    int i;

    term_vt = vterm_new(TERM_ROWS, TERM_COLS);
    if (!term_vt) return;
    vterm_set_utf8(term_vt, 1);
    term_state = vterm_obtain_state(term_vt);
    term_screen = vterm_obtain_screen(term_vt);
    vterm_screen_set_callbacks(term_screen, &cbs, NULL);
    vterm_screen_enable_altscreen(term_screen, 1);
    vterm_screen_set_damage_merge(term_screen, VTERM_DAMAGE_SCREEN);
    vterm_screen_reset(term_screen, 1);

    vterm_color_rgb(&fg, 255, 217, 160);
    vterm_color_rgb(&bg, 5, 7, 13);
    vterm_screen_set_default_colors(term_screen, &fg, &bg);
    for (i = 0; i < 16; i++) {
        vterm_color_rgb(&c, pal[i][0], pal[i][1], pal[i][2]);
        vterm_state_set_palette_color(term_state, i, &c);
    }
    vterm_state_set_bold_highbright(term_state, 1);
    vterm_output_set_callback(term_vt, term_output, NULL);

    term_cursor_visible = 1;
    term_cursor_shape = VTERM_PROP_CURSORSHAPE_BLOCK;
    term_dirty = 1;
}

static int term_open(void)
{
    struct winsize ws;
    char name[128];
    pid_t pid;
    int fl;

    if (term_is_open()) return 0;
    if (!term_vt) {
        term_vinit();
        if (!term_vt) return -1;
    } else {
        /* respawn on the existing vterm */
        vterm_screen_reset(term_screen, 1);
        term_outlen = 0;
        term_cursor_visible = 1;
        term_cursor_shape = VTERM_PROP_CURSORSHAPE_BLOCK;
        term_dirty = 1;
    }

    memset(&ws, 0, sizeof ws);
    ws.ws_row = TERM_ROWS;
    ws.ws_col = TERM_COLS;
    memset(name, 0, sizeof name);
    pid = forkpty(&term_fd, name, NULL, &ws);
    if (pid < 0) {
        if (!term_fail_logged) {
            fprintf(stderr, "term: forkpty failed: %s\n", strerror(errno));
            term_fail_logged = 1;
        }
        term_fd = -1;
        term_pid = -1;
        return -1;
    }
    if (pid == 0) {
        if (geteuid() == 0) {
            if (initgroups("carl", 1000) != 0) _exit(126);
            if (setgid(1000) != 0) _exit(126);
            if (setuid(1000) != 0) _exit(126);
        }
        chdir("/home/carl");
        setenv("HOME", "/home/carl", 1);
        setenv("USER", "carl", 1);
        setenv("LOGNAME", "carl", 1);
        setenv("SHELL", "/bin/bash", 1);
        setenv("TERM", "xterm-256color", 1);
        setenv("LANG", "C.UTF-8", 1);
        setenv("PATH", "/usr/local/bin:/usr/bin:/bin:/usr/local/games:/usr/games", 1);
        execl("/bin/bash", "-bash", (char *)NULL);
        _exit(127);
    }
    if (geteuid() == 0 && name[0]) chown(name, 1000, 1000);
    fl = fcntl(term_fd, F_GETFL, 0);
    if (fl >= 0) fcntl(term_fd, F_SETFL, fl | O_NONBLOCK);
    term_pid = pid;
    term_dead = 0;
    term_dirty = 1;
    term_outlen = 0;
    km_init(&term_km);
    return 0;
}

static void term_pump(void)
{
    if (term_fd < 0) return;
    {
        char buf[16384];
        size_t total = 0;
        int got = 0;
        while (total < 65536) {
            size_t want = sizeof buf;
            ssize_t n;
            if (want > 65536 - total) want = 65536 - total;
            n = read(term_fd, buf, want);
            if (n > 0) {
                vterm_input_write(term_vt, buf, (size_t)n);
                total += (size_t)n;
                got = 1;
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            break; /* EAGAIN, EWOULDBLOCK, 0, EIO or other */
        }
        if (got) vterm_screen_flush_damage(term_screen);
    }
    term_flush_out();
    if (term_pid > 0) {
        int st = 0;
        pid_t r = waitpid(term_pid, &st, WNOHANG);
        if (r == term_pid) {
            close(term_fd);
            term_fd = -1;
            term_pid = -1;
            term_outlen = 0;
            term_dead = 1;
            term_dirty = 1;
        }
    }
}

static VTermKey term_vkey(int key)
{
    if (key >= KM_K_F1 && key <= KM_K_F12)
        return (VTermKey)VTERM_KEY_FUNCTION(key - KM_K_F1 + 1);
    switch (key) {
    case KM_K_ENTER: return VTERM_KEY_ENTER;
    case KM_K_TAB: return VTERM_KEY_TAB;
    case KM_K_BACKSPACE: return VTERM_KEY_BACKSPACE;
    case KM_K_ESCAPE: return VTERM_KEY_ESCAPE;
    case KM_K_UP: return VTERM_KEY_UP;
    case KM_K_DOWN: return VTERM_KEY_DOWN;
    case KM_K_LEFT: return VTERM_KEY_LEFT;
    case KM_K_RIGHT: return VTERM_KEY_RIGHT;
    case KM_K_INS: return VTERM_KEY_INS;
    case KM_K_DEL: return VTERM_KEY_DEL;
    case KM_K_HOME: return VTERM_KEY_HOME;
    case KM_K_END: return VTERM_KEY_END;
    case KM_K_PGUP: return VTERM_KEY_PAGEUP;
    case KM_K_PGDN: return VTERM_KEY_PAGEDOWN;
    default: return VTERM_KEY_NONE;
    }
}

static int term_key(int code, int value)
{
    KmEvent e;
    if (value == 1 && code == KEY_Q && term_km.ctrl && term_km.alt) return 1;
    e = km_translate(&term_km, code, value);
    if (!term_vt || !term_is_open()) return 0;
    if (e.kind == KM_CHAR) {
        vterm_keyboard_unichar(term_vt, e.ch, (VTermModifier)(e.mods & ~KM_MOD_SHIFT));
    } else if (e.kind == KM_KEY) {
        VTermKey k = term_vkey(e.key);
        if (k != VTERM_KEY_NONE)
            vterm_keyboard_key(term_vt, k, (VTermModifier)e.mods);
    }
    return 0;
}

static void term_reset_mods(void)
{
    km_init(&term_km);
}

static void term_cursor(int *row, int *col, int *visible, int *shape)
{
    VTermPos pos;
    pos.row = 0;
    pos.col = 0;
    if (term_vt) vterm_state_get_cursorpos(term_state, &pos);
    if (row) *row = pos.row;
    if (col) *col = pos.col;
    if (visible) *visible = term_cursor_visible;
    if (shape) *shape = term_cursor_shape;
}

#endif
