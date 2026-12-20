#ifndef WGCTL_H
#define WGCTL_H

#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "wg.h"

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

#define WG_PROC_OUT 32768

typedef enum {
    WG_ACT_IDLE = 0,
    WG_ACT_ENABLE,
    WG_ACT_START,
    WG_ACT_STOP,
    WG_ACT_STRIP,
    WG_ACT_APPLY,
    WG_ACT_ROLLBACK,
    WG_ACT_REFRESH,
    WG_ACT_PUBLICIP
} WgAct;

typedef struct {
    pid_t pid;
    int fd;
    char out[WG_PROC_OUT];
    int status;
} WgProc;

typedef struct {
    WgModel model;
    WgEditor ed;
    int up;
    int editor_open;
    int refresh_enabled;
    int refresh_due;
    WgAct act;
    WgProc proc;
    char prev[WG_TEXT_MAX + 1];
    size_t prev_len;
    char apply_err[128];
    char status[160];
    int status_err;
    char pubip[48];
    int pubip_pending;
    int pubip_wanted;
    double last_pubip;
    double last_refresh;
} WgApp;

/* ---- status helpers ---- */

static void wg_set_status(WgApp *wg, int err, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(wg->status, sizeof wg->status, fmt, ap);
    va_end(ap);
    wg->status_err = err ? 1 : 0;
}

static void wg_clear_status(WgApp *wg) {
    wg->status[0] = '\0';
    wg->status_err = 0;
}

/* ---- file helpers ---- */

/* Returns byte count (>=0), -1 on open/read error, -2 if larger than cap-1. */
static int wg_read_file(const char *path, char *buf, size_t cap) {
    int fd;
    size_t total = 0;
    if (cap == 0) return -2;
    buf[0] = '\0';
    do {
        fd = open(path, O_RDONLY);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return -1;

    while (total < cap - 1) {
        ssize_t n = read(fd, buf + total, cap - 1 - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            buf[0] = '\0';
            return -1;
        }
        if (n == 0) {
            buf[total] = '\0';
            close(fd);
            return (int)total;
        }
        total += (size_t)n;
    }

    for (;;) {
        char extra;
        ssize_t n = read(fd, &extra, 1);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            buf[0] = '\0';
            return -1;
        }
        if (n == 0) {
            buf[total] = '\0';
            close(fd);
            return (int)total;
        }
        close(fd);
        buf[0] = '\0';
        return -2;
    }
}

static int wg_write_file(const char *path, const char *data, size_t len) {
    int fd;
    size_t off = 0;

    do {
        fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return 0;

    if (fchmod(fd, 0600) != 0) {
        close(fd);
        return 0;
    }

    while (off < len) {
        ssize_t n = write(fd, data + off, len - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return 0;
        }
        if (n == 0) {
            close(fd);
            return 0;
        }
        off += (size_t)n;
    }

    if (close(fd) != 0) return 0;
    return 1;
}

/* ---- child process runner ---- */

static void wg_proc_init(WgProc *p) {
    memset(p, 0, sizeof *p);
    p->pid = -1;
    p->fd = -1;
    p->out[0] = '\0';
}

static int wg_proc_running(const WgProc *p) {
    return p->pid > 0;
}

static void wg_proc_append(WgProc *p, const char *data, size_t n) {
    const size_t max = WG_PROC_OUT - 1;
    size_t len = strlen(p->out);

    if (len + n > max) {
        size_t drop = len + n - max;
        memmove(p->out, p->out + drop, len - drop);
        len -= drop;
    }
    if (n > 0) memcpy(p->out + len, data, n);
    p->out[len + n] = '\0';
}

static void wg_proc_drain(WgProc *p) {
    char buf[2048];
    if (p->fd < 0) return;
    for (;;) {
        ssize_t n = read(p->fd, buf, sizeof buf);
        if (n > 0) {
            wg_proc_append(p, buf, (size_t)n);
            continue;
        }
        if (n == 0) {
            close(p->fd);
            p->fd = -1;
            return;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return;
        close(p->fd);
        p->fd = -1;
        return;
    }
}

static int wg_proc_start(WgProc *p, char *const argv[]) {
    int fds[2];
    int fl;
    pid_t pid;

    if (wg_proc_running(p)) return 0;
    if (p->fd >= 0) {
        close(p->fd);
        p->fd = -1;
    }
    if (pipe(fds) != 0) return 0;

    fl = fcntl(fds[0], F_GETFL, 0);
    if (fl < 0 || fcntl(fds[0], F_SETFL, fl | O_NONBLOCK) < 0) {
        close(fds[0]);
        close(fds[1]);
        return 0;
    }

    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return 0;
    }
    if (pid == 0) {
        close(fds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0) _exit(127);
        if (dup2(fds[1], STDERR_FILENO) < 0) _exit(127);
        if (fds[1] != STDOUT_FILENO && fds[1] != STDERR_FILENO)
            close(fds[1]);
        execvp(argv[0], argv);
        _exit(127);
    }

    close(fds[1]);
    p->pid = pid;
    p->fd = fds[0];
    p->out[0] = '\0';
    p->status = 0;
    return 1;
}

/* 0 = still running; 1 = child reaped and pipe drained/closed. */
static int wg_proc_poll(WgProc *p) {
    int st;
    pid_t r;

    if (p->pid <= 0) return 1;

    wg_proc_drain(p);
    do {
        r = waitpid(p->pid, &st, WNOHANG);
    } while (r < 0 && errno == EINTR);

    if (r == 0) return 0;
    if (r > 0) p->status = st;
    else p->status = 1 << 8;
    p->pid = -1;

    wg_proc_drain(p);
    if (p->fd >= 0) {
        close(p->fd);
        p->fd = -1;
    }
    return 1;
}

static int wg_proc_ok(const WgProc *p) {
    if (wg_proc_running(p)) return 0;
    return WIFEXITED(p->status) && WEXITSTATUS(p->status) == 0;
}

static const char *wg_proc_lastline(WgProc *p) {
    char *s = p->out;
    size_t i = 0;
    size_t best_start = 0, best_len = 0;

    while (s[i]) {
        size_t ls = i;
        size_t le, ts, te;
        while (s[i] && s[i] != '\n') i++;
        le = i;
        ts = ls;
        te = le;
        while (ts < te && isspace((unsigned char)s[ts])) ts++;
        while (te > ts && isspace((unsigned char)s[te - 1])) te--;
        if (te > ts) {
            best_start = ts;
            best_len = te - ts;
        }
        if (s[i] == '\n') i++;
    }
    if (best_len == 0) {
        p->out[0] = '\0';
        return p->out;
    }
    p->out[best_start + best_len] = '\0';
    return p->out + best_start;
}

static void wg_copy_lastline(WgProc *p, char *dst, size_t cap) {
    const char *s = wg_proc_lastline(p);
    if (cap == 0) return;
    snprintf(dst, cap, "%s", s ? s : "");
}

/* ---- app lifecycle ---- */

static int wg_reload_model(WgApp *wg) {
    char buf[WG_TEXT_MAX + 1];
    int r = wg_read_file(WG_CONF_FILE, buf, sizeof buf);
    if (r < 0) {
        memset(&wg->model, 0, sizeof wg->model);
        return r;
    }
    (void)wg_conf_parse(buf, &wg->model);
    return 1;
}

static void wg_init(WgApp *wg) {
    memset(wg, 0, sizeof *wg);
    wg_proc_init(&wg->proc);
    wg_ed_init(&wg->ed);
    wg->up = WG_IFACE_UP() ? 1 : 0;
    (void)wg_reload_model(wg);
    wg->last_refresh = -1e9;
    wg->refresh_due = 1;
}

static void wg_open(WgApp *wg) {
    int r;
    wg_clear_status(wg);
    r = wg_reload_model(wg);
    if (r == -1) wg_set_status(wg, 1, "CANNOT READ CONFIG");
    else if (r == -2) wg_set_status(wg, 1, "CONFIG TOO LARGE");
    wg->refresh_due = 1;
}

static int wg_is_busy(const WgApp *wg) {
    return wg->act != WG_ACT_IDLE;
}

static const char *wg_state_word(const WgApp *wg) {
    switch (wg->act) {
    case WG_ACT_ENABLE:
    case WG_ACT_START:
        return "STARTING...";
    case WG_ACT_STOP:
        return "STOPPING...";
    case WG_ACT_STRIP:
        return "SAVING...";
    case WG_ACT_APPLY:
        return "APPLYING...";
    case WG_ACT_ROLLBACK:
        return "REVERTING...";
    default:
        return "";
    }
}

static int wg_launch(WgApp *wg, WgAct act, char *const argv[]) {
    if (!wg_proc_start(&wg->proc, argv)) return 0;
    wg->act = act;
    return 1;
}

/* Public IP of this Pi (what client devices need as the tunnel endpoint):
   ask an echo service over plain HTTP; the panel shows the result. */
static int wg_pubip_query(WgApp *wg, double now) {
    char *argv[] = { "curl", "-s", "-m", "5", "http://api.ipify.org", NULL };
    if (wg_is_busy(wg) || wg->pubip_pending) return 0;
    if (!wg_launch(wg, WG_ACT_PUBLICIP, argv)) return 0;
    wg->pubip_pending = 1;
    wg->last_pubip = now;
    return 1;
}

static void wg_set_cmd_error(WgApp *wg, const char *last, const char *fallback) {
    if (last && last[0]) wg_set_status(wg, 1, "%s", last);
    else wg_set_status(wg, 1, "%s", fallback);
}

/* ---- toggle ---- */

static void wg_toggle_done(WgApp *wg, WgAct done) {
    char last[160];
    wg_copy_lastline(&wg->proc, last, sizeof last);

    if (done == WG_ACT_ENABLE) {
        if (wg_proc_ok(&wg->proc)) {
            char *argv[] = { "systemctl", "restart", "wg-quick@" WG_IFACE, NULL };
            wg_clear_status(wg);
            if (!wg_launch(wg, WG_ACT_START, argv))
                wg_set_status(wg, 1, "COMMAND FAILED");
        } else {
            wg_set_cmd_error(wg, last, "COMMAND FAILED");
        }
    } else if (done == WG_ACT_START) {
        if (wg_proc_ok(&wg->proc)) {
            wg->refresh_due = 1;
            wg_clear_status(wg);
        } else {
            wg_set_cmd_error(wg, last, "COMMAND FAILED");
        }
    } else if (done == WG_ACT_STOP) {
        if (wg_proc_ok(&wg->proc)) {
            wg->refresh_due = 1;
            wg_clear_status(wg);
        } else {
            wg_set_cmd_error(wg, last, "COMMAND FAILED");
        }
    }
}

static int wg_toggle(WgApp *wg) {
    if (wg_is_busy(wg)) {
        wg_set_status(wg, 1, "BUSY");
        return 0;
    }
    wg_clear_status(wg);
    if (!wg->up) {
        char *argv[] = { "systemctl", "enable", "wg-quick@" WG_IFACE, NULL };
        if (!wg_launch(wg, WG_ACT_ENABLE, argv)) {
            wg_set_status(wg, 1, "COMMAND FAILED");
            return 0;
        }
    } else {
        char *argv[] = { "systemctl", "disable", "--now", "wg-quick@" WG_IFACE, NULL };
        if (!wg_launch(wg, WG_ACT_STOP, argv)) {
            wg_set_status(wg, 1, "COMMAND FAILED");
            return 0;
        }
    }
    return 1;
}

/* ---- editor actions ---- */

static int wg_editor_open(WgApp *wg) {
    char buf[WG_TEXT_MAX + 1];
    int r;
    WgEditor ed;

    if (wg_is_busy(wg)) {
        wg_set_status(wg, 1, "BUSY");
        return 0;
    }
    r = wg_read_file(WG_CONF_FILE, buf, sizeof buf);
    if (r == -1) {
        wg_set_status(wg, 1, "CANNOT READ CONFIG");
        return 0;
    }
    if (r == -2) {
        wg_set_status(wg, 1, "CONFIG TOO LARGE");
        return 0;
    }
    wg_ed_init(&ed);
    if (!wg_ed_load(&ed, buf, (size_t)r)) {
        wg_set_status(wg, 1, "CONFIG TOO LARGE");
        return 0;
    }
    wg->ed = ed;
    wg->editor_open = 1;
    wg_clear_status(wg);
    return 1;
}

static void wg_editor_close(WgApp *wg) {
    if (wg_is_busy(wg)) return;
    wg->editor_open = 0;
    wg_ed_clear_armed(&wg->ed);
}

static int wg_editor_save(WgApp *wg) {
    char cand[WG_TEXT_MAX + 1];
    int r;
    size_t cand_len;

    if (wg_is_busy(wg)) {
        wg_set_status(wg, 1, "BUSY");
        return 0;
    }
    if (!wg->editor_open) {
        wg_set_status(wg, 1, "NO EDITOR");
        return 0;
    }
    if (!wg->ed.dirty) {
        wg_set_status(wg, 0, "NO CHANGES");
        return 0;
    }

    wg_clear_status(wg);
    wg->prev_len = 0;
    r = wg_read_file(WG_CONF_FILE, wg->prev, sizeof wg->prev);
    if (r < 0) {
        wg_set_status(wg, 1, "CANNOT READ CONFIG");
        return 0;
    }
    wg->prev_len = (size_t)r;

    if (!wg_ed_serialize(&wg->ed, cand, sizeof cand)) {
        wg_set_status(wg, 1, "CONFIG TOO LARGE");
        return 0;
    }
    cand_len = strlen(cand);

    if (!wg_write_file(WG_CONF_TMP, cand, cand_len)) {
        unlink(WG_CONF_TMP);
        wg_set_status(wg, 1, "WRITE FAILED");
        return 0;
    }

    {
        char *argv[] = { "wg-quick", "strip", WG_CONF_TMP, NULL };
        if (!wg_launch(wg, WG_ACT_STRIP, argv)) {
            unlink(WG_CONF_TMP);
            wg_set_status(wg, 1, "COMMAND FAILED");
            return 0;
        }
    }
    return 1;
}

static void wg_apply_failed(WgApp *wg, const char *last) {
    int ok;
    const char *msg = (last && last[0]) ? last : "RESTART FAILED";

    snprintf(wg->apply_err, sizeof wg->apply_err, "%s", msg);

    ok = wg_write_file(WG_CONF_TMP, wg->prev, wg->prev_len);
    if (ok) {
        if (rename(WG_CONF_TMP, WG_CONF_FILE) != 0) {
            unlink(WG_CONF_TMP);
            ok = 0;
        }
    } else {
        unlink(WG_CONF_TMP);
    }
    if (!ok) {
        wg_set_status(wg, 1, "REVERT FAILED");
        return;
    }

    {
        char *argv[] = { "systemctl", "restart", "wg-quick@" WG_IFACE, NULL };
        if (!wg_launch(wg, WG_ACT_ROLLBACK, argv)) {
            wg_set_status(wg, 1, "REVERT FAILED");
            (void)wg_reload_model(wg);
            wg->refresh_due = 1;
        }
    }
}

static void wg_strip_done(WgApp *wg) {
    char last[160];
    wg_copy_lastline(&wg->proc, last, sizeof last);

    if (!wg_proc_ok(&wg->proc)) {
        unlink(WG_CONF_TMP);
        wg_set_status(wg, 1, "CONFIG INVALID: %s", last);
        return;
    }

    if (!wg_write_file(WG_CONF_BAK, wg->prev, wg->prev_len)) {
        unlink(WG_CONF_TMP);
        wg_set_status(wg, 1, "WRITE FAILED");
        return;
    }
    if (rename(WG_CONF_TMP, WG_CONF_FILE) != 0) {
        unlink(WG_CONF_TMP);
        wg_set_status(wg, 1, "WRITE FAILED");
        return;
    }

    if (!wg->up) {
        wg->ed.dirty = 0;
        wg_ed_clear_armed(&wg->ed);
        wg_set_status(wg, 0, "SAVED (STARTS ON UP)");
        (void)wg_reload_model(wg);
        wg->refresh_due = 1;
        return;
    }

    {
        char *argv[] = { "systemctl", "restart", "wg-quick@" WG_IFACE, NULL };
        if (!wg_launch(wg, WG_ACT_APPLY, argv))
            wg_apply_failed(wg, "");
    }
}

static void wg_apply_done(WgApp *wg) {
    if (wg_proc_ok(&wg->proc)) {
        wg->ed.dirty = 0;
        wg_ed_clear_armed(&wg->ed);
        wg_set_status(wg, 0, "SAVED + APPLIED");
        (void)wg_reload_model(wg);
        wg->refresh_due = 1;
    } else {
        char last[160];
        wg_copy_lastline(&wg->proc, last, sizeof last);
        wg_apply_failed(wg, last);
    }
}

static void wg_rollback_done(WgApp *wg) {
    char last[160];
    wg_copy_lastline(&wg->proc, last, sizeof last);

    if (wg_proc_ok(&wg->proc)) {
        wg_set_status(wg, 1, "APPLY FAILED - REVERTED: %s", wg->apply_err);
    } else if (last[0]) {
        wg_set_status(wg, 1, "REVERT FAILED: %s", last);
    } else {
        wg_set_status(wg, 1, "REVERT FAILED: %s", wg->apply_err);
    }
    (void)wg_reload_model(wg);
    wg->refresh_due = 1;
}

/* ---- tick / state machine ---- */

/* Keep only dump lines belonging to WG_IFACE (first tab field), in place. */
static void wg_filter_iface(char *out) {
    size_t ifl = strlen(WG_IFACE);
    char *r = out, *w = out;

    while (*r) {
        char *line = r;
        size_t len;
        int keep;
        while (*r && *r != '\n') r++;
        len = (size_t)(r - line);
        keep = (len > ifl && (line[ifl] == '\t' || line[ifl] == ' ') &&
                memcmp(line, WG_IFACE, ifl) == 0);
        if (keep) {
            memmove(w, line, len);
            w += len;
            if (*r == '\n') *w++ = '\n';
        }
        if (*r == '\n') r++;
    }
    *w = '\0';
}

static void wg_handle_done(WgApp *wg, WgAct done) {
    switch (done) {
    case WG_ACT_ENABLE:
    case WG_ACT_START:
    case WG_ACT_STOP:
        wg_toggle_done(wg, done);
        break;
    case WG_ACT_STRIP:
        wg_strip_done(wg);
        break;
    case WG_ACT_APPLY:
        wg_apply_done(wg);
        break;
    case WG_ACT_ROLLBACK:
        wg_rollback_done(wg);
        break;
    case WG_ACT_REFRESH:
        if (wg_proc_ok(&wg->proc)) {
            wg_filter_iface(wg->proc.out);
            (void)wg_dump_apply(&wg->model, wg->proc.out);
        }
        break;
    case WG_ACT_PUBLICIP:
        wg->pubip_pending = 0;
        if (wg_proc_ok(&wg->proc) &&
            !wg_parse_pubip(wg->proc.out, wg->pubip, sizeof wg->pubip))
            wg->pubip[0] = '\0';
        break;
    default:
        break;
    }
}

static void wg_tick(WgApp *wg, double now) {
    if (wg->act != WG_ACT_IDLE) {
        if (wg_proc_poll(&wg->proc)) {
            WgAct done = wg->act;
            wg->act = WG_ACT_IDLE;
            wg_handle_done(wg, done);
        }
    }

    {
        int up = WG_IFACE_UP() ? 1 : 0;
        if (up != wg->up) {
            wg->up = up;
            (void)wg_reload_model(wg);
            wg->refresh_due = 1;
        }
    }

    if (wg->act == WG_ACT_IDLE && wg->up && wg->refresh_enabled &&
        (wg->refresh_due || now - wg->last_refresh >= 2.0)) {
        char *argv[] = { "wg", "show", "all", "dump", NULL };
        wg->refresh_due = 0;
        wg->last_refresh = now;
        if (!wg_launch(wg, WG_ACT_REFRESH, argv)) {
            wg->act = WG_ACT_IDLE;
            wg->last_refresh = now;
        }
    }

    /* keep the panel's endpoint line fresh: retry a failed query after 10 s,
       a good one after 5 min */
    if (wg->pubip_wanted && wg->act == WG_ACT_IDLE && !wg->pubip_pending &&
        now - wg->last_pubip >= (wg->pubip[0] ? 300.0 : 10.0))
        wg_pubip_query(wg, now);
}

#endif
