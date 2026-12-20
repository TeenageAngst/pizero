#ifndef WG_H
#define WG_H

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WG_MAX_PEERS 32
#define WG_MAX_LINES 128
#define WG_MAX_COLS 160
#define WG_TEXT_MAX 16384
#define WG_NAME_MAX 32
#define WG_KEY_MAX 45

typedef struct {
    char pubkey[WG_KEY_MAX];
    char name[WG_NAME_MAX];
    char allowed[256];
    char endpoint[64];
    int keepalive;
    int psk_set;
    int runtime;
    int in_config;
    long long handshake;
    long long rx;
    long long tx;
} WgPeer;

typedef struct {
    char address[64];
    char listen_port[16];
    char pubkey[WG_KEY_MAX];
    WgPeer peers[WG_MAX_PEERS];
    int npeers;
    int truncated;
} WgModel;

typedef struct {
    char line[WG_MAX_LINES][WG_MAX_COLS];
    int len[WG_MAX_LINES];
    int nlines;
    int cx;
    int cy;
    int top;
    int left;
    int dirty;
    int discard_armed;
} WgEditor;

/* ---- small parsing helpers ---- */

static void wg_trim_span(const char **p, size_t *n) {
    const char *s = *p;
    size_t len = *n;
    while (len > 0 && isspace((unsigned char)s[0])) { s++; len--; }
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    *p = s;
    *n = len;
}

static int wg_span_eq(const char *p, size_t n, const char *lit) {
    size_t l = strlen(lit);
    return n == l && memcmp(p, lit, l) == 0;
}

static int wg_copy_span(char *dst, size_t cap, const char *src, size_t n) {
    int over = 0;
    size_t take;
    if (cap == 0) return 1;
    if (n > cap - 1) { n = cap - 1; over = 1; }
    take = n;
    if (take > 0) memcpy(dst, src, take);
    dst[take] = '\0';
    return over;
}

static long long wg_parse_ll(const char *s) {
    char *end = NULL;
    long long v;
    while (isspace((unsigned char)*s)) s++;
    v = strtoll(s, &end, 10);
    if (end == s) return 0;
    return v;
}

static int wg_parse_int(const char *s) {
    long long v = wg_parse_ll(s);
    if (v < 0) return 0;
    if (v > 2147483647LL) return 2147483647;
    return (int)v;
}

/* ---- config parsing ---- */

static void wg_model_clear(WgModel *m) {
    memset(m, 0, sizeof *m);
}

static int wg_conf_parse(const char *text, WgModel *m) {
    const char *p = text;
    int section = 0; /* 0 none, 1 interface, 2 peer, 3 other */
    int cur = -1;
    int name_set = 0;
    int truncated = 0;

    wg_model_clear(m);

    while (*p) {
        const char *e = strchr(p, '\n');
        const char *lp = p;
        size_t ln = e ? (size_t)(e - p) : strlen(p);

        wg_trim_span(&lp, &ln);

        if (ln == 0) {
            /* blank line */
        } else if (lp[0] == '[') {
            if (wg_span_eq(lp, ln, "[Interface]")) {
                section = 1;
                cur = -1;
            } else if (wg_span_eq(lp, ln, "[Peer]")) {
                section = 2;
                name_set = 0;
                if (m->npeers >= WG_MAX_PEERS) {
                    truncated = 1;
                    cur = -1;
                } else {
                    cur = m->npeers++;
                    memset(&m->peers[cur], 0, sizeof m->peers[cur]);
                    m->peers[cur].in_config = 1;
                }
            } else {
                section = 3;
                cur = -1;
            }
        } else if (lp[0] == '#' || lp[0] == ';') {
            if (section == 2 && cur >= 0 && !name_set) {
                const char *np = lp + 1;
                size_t nn = ln - 1;
                wg_trim_span(&np, &nn);
                if (wg_copy_span(m->peers[cur].name, WG_NAME_MAX, np, nn))
                    truncated = 1;
                name_set = 1;
            }
        } else {
            const char *eq = memchr(lp, '=', ln);
            if (eq) {
                const char *kp = lp;
                size_t kn = (size_t)(eq - lp);
                const char *vp = eq + 1;
                size_t vn = ln - (size_t)(eq + 1 - lp);
                wg_trim_span(&kp, &kn);
                wg_trim_span(&vp, &vn);

                if (section == 1) {
                    if (wg_span_eq(kp, kn, "Address")) {
                        if (wg_copy_span(m->address, sizeof m->address, vp, vn))
                            truncated = 1;
                    } else if (wg_span_eq(kp, kn, "ListenPort")) {
                        if (wg_copy_span(m->listen_port, sizeof m->listen_port, vp, vn))
                            truncated = 1;
                    }
                } else if (section == 2 && cur >= 0) {
                    WgPeer *peer = &m->peers[cur];
                    if (wg_span_eq(kp, kn, "PublicKey")) {
                        if (wg_copy_span(peer->pubkey, sizeof peer->pubkey, vp, vn))
                            truncated = 1;
                    } else if (wg_span_eq(kp, kn, "AllowedIPs")) {
                        if (wg_copy_span(peer->allowed, sizeof peer->allowed, vp, vn))
                            truncated = 1;
                    } else if (wg_span_eq(kp, kn, "Endpoint")) {
                        if (wg_copy_span(peer->endpoint, sizeof peer->endpoint, vp, vn))
                            truncated = 1;
                    } else if (wg_span_eq(kp, kn, "PersistentKeepalive")) {
                        if (wg_span_eq(vp, vn, "off"))
                            peer->keepalive = 0;
                        else {
                            char tmp[32];
                            if (wg_copy_span(tmp, sizeof tmp, vp, vn)) truncated = 1;
                            peer->keepalive = wg_parse_int(tmp);
                        }
                    } else if (wg_span_eq(kp, kn, "PresharedKey")) {
                        if (vn > 0) peer->psk_set = 1;
                    }
                }
            }
        }

        if (!e) break;
        p = e + 1;
    }

    m->truncated = truncated;
    return truncated ? 0 : 1;
}

/* ---- runtime dump merge ---- */

typedef struct {
    const char *p;
    size_t n;
} WgSpan;

static int wg_split_ws(const char *line, size_t len, WgSpan *out, int maxf) {
    int nf = 0;
    size_t i = 0;
    while (i < len) {
        while (i < len && isspace((unsigned char)line[i])) i++;
        if (i >= len) break;
        {
            size_t start = i;
            while (i < len && !isspace((unsigned char)line[i])) i++;
            if (nf < maxf) {
                out[nf].p = line + start;
                out[nf].n = i - start;
            }
            nf++;
        }
    }
    return nf;
}

static void wg_span_copy(char *dst, size_t cap, WgSpan s) {
    if (cap == 0) return;
    if (s.n > cap - 1) s.n = cap - 1;
    if (s.n > 0) memcpy(dst, s.p, s.n);
    dst[s.n] = '\0';
}

static int wg_span_matches(WgSpan s, const char *lit) {
    size_t l = strlen(lit);
    return s.n == l && memcmp(s.p, lit, l) == 0;
}

static int wg_dump_apply(WgModel *m, const char *dump) {
    const char *p = dump;
    int have_iface = 0;
    char new_pub[WG_KEY_MAX];
    char new_port[16];
    int merged = 0;

    new_pub[0] = '\0';
    new_port[0] = '\0';

    while (*p) {
        const char *e = strchr(p, '\n');
        size_t ln = e ? (size_t)(e - p) : strlen(p);
        WgSpan f[10];
        int nf;
        const char *lp = p;
        size_t llen = ln;

        wg_trim_span(&lp, &llen);
        nf = wg_split_ws(lp, llen, f, 10);
        if (nf == 0) {
            /* skip blank */
        } else if (!have_iface) {
            if (nf != 5) return -1;
            if (wg_span_matches(f[2], "(none)")) new_pub[0] = '\0';
            else wg_span_copy(new_pub, sizeof new_pub, f[2]);
            wg_span_copy(new_port, sizeof new_port, f[3]);
            have_iface = 1;
        }

        if (!e) break;
        p = e + 1;
    }

    if (!have_iface) return -1;

    /* Interface is valid; mutate. field[1] (private key) is never stored. */
    {
        int i, out = 0;
        for (i = 0; i < m->npeers; i++) {
            if (m->peers[i].in_config == 0) continue;
            m->peers[i].runtime = 0;
            if (out != i) m->peers[out] = m->peers[i];
            out++;
        }
        m->npeers = out;
    }
    memcpy(m->pubkey, new_pub, sizeof m->pubkey);
    memcpy(m->listen_port, new_port, sizeof m->listen_port);

    p = dump;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t ln = e ? (size_t)(e - p) : strlen(p);
        WgSpan f[10];
        int nf;
        const char *lp = p;
        size_t llen = ln;

        wg_trim_span(&lp, &llen);
        nf = wg_split_ws(lp, llen, f, 10);
        if (nf == 9) {
            char key[WG_KEY_MAX], endpoint[64], allowed[256];
            int psk_set = !wg_span_matches(f[2], "(none)");
            long long handshake, rx, tx;
            int keepalive;
            int found = -1;
            int i;
            char num[64];

            wg_span_copy(key, sizeof key, f[1]);
            if (wg_span_matches(f[3], "(none)")) endpoint[0] = '\0';
            else wg_span_copy(endpoint, sizeof endpoint, f[3]);
            wg_span_copy(allowed, sizeof allowed, f[4]);

            wg_span_copy(num, sizeof num, f[5]);
            handshake = wg_parse_ll(num);
            wg_span_copy(num, sizeof num, f[6]);
            rx = wg_parse_ll(num);
            wg_span_copy(num, sizeof num, f[7]);
            tx = wg_parse_ll(num);
            if (wg_span_matches(f[8], "off")) keepalive = 0;
            else {
                wg_span_copy(num, sizeof num, f[8]);
                keepalive = wg_parse_int(num);
            }

            for (i = 0; i < m->npeers; i++) {
                if (strcmp(m->peers[i].pubkey, key) == 0) {
                    found = i;
                    break;
                }
            }

            if (found >= 0) {
                WgPeer *peer = &m->peers[found];
                memcpy(peer->endpoint, endpoint, sizeof peer->endpoint);
                peer->psk_set = psk_set;
                peer->handshake = handshake;
                peer->rx = rx;
                peer->tx = tx;
                peer->keepalive = keepalive;
                peer->runtime = 1;
                merged++;
            } else if (m->npeers < WG_MAX_PEERS) {
                WgPeer *peer = &m->peers[m->npeers++];
                memset(peer, 0, sizeof *peer);
                memcpy(peer->pubkey, key, sizeof peer->pubkey);
                peer->name[0] = '\0';
                memcpy(peer->allowed, allowed, sizeof peer->allowed);
                memcpy(peer->endpoint, endpoint, sizeof peer->endpoint);
                peer->psk_set = psk_set;
                peer->handshake = handshake;
                peer->rx = rx;
                peer->tx = tx;
                peer->keepalive = keepalive;
                peer->runtime = 1;
                peer->in_config = 0;
                merged++;
            }
        }

        if (!e) break;
        p = e + 1;
    }

    return merged;
}

/* ---- formatters ---- */

static void wg_short_key(const char *key, char *out, size_t cap) {
    if (cap == 0) return;
    if (strlen(key) > 8) snprintf(out, cap, "%.8s..", key);
    else snprintf(out, cap, "%s", key);
}

static void wg_fmt_bytes(long long n, char *out, size_t cap) {
    if (cap == 0) return;
    if (n < 0) n = 0;
    if (n < 1024LL)
        snprintf(out, cap, "%lld B", n);
    else if (n < 1024LL * 1024LL)
        snprintf(out, cap, "%.1f KiB", (double)n / 1024.0);
    else if (n < 1024LL * 1024LL * 1024LL)
        snprintf(out, cap, "%.1f MiB", (double)n / (1024.0 * 1024.0));
    else
        snprintf(out, cap, "%.1f GiB", (double)n / (1024.0 * 1024.0 * 1024.0));
}

static void wg_fmt_ago(long long handshake, long long now, char *out, size_t cap) {
    long long d;
    if (cap == 0) return;
    if (handshake <= 0) {
        snprintf(out, cap, "never");
        return;
    }
    d = now - handshake;
    if (d < 5) snprintf(out, cap, "just now");
    else if (d < 60) snprintf(out, cap, "%llds ago", d);
    else if (d < 3600) snprintf(out, cap, "%lldm ago", d / 60);
    else if (d < 86400) snprintf(out, cap, "%lldh ago", d / 3600);
    else snprintf(out, cap, "%lldd ago", d / 86400);
}

/* Validate a plain-text public-IP echo reply: trim whitespace, strip one pair
   of surrounding brackets, require at least one digit and one '.' or ':' and
   only IP-ish characters, max 45 chars. *out is untouched on failure. */
static int wg_parse_pubip(const char *s, char *out, size_t cap) {
    size_t n, i;
    int digits = 0, sep = 0;
    if (!s || !out || cap == 0) return 0;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    n = strlen(s);
    while (n > 0 && (s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r'||s[n-1]=='\n')) n--;
    if (n >= 2 && s[0] == '[' && s[n-1] == ']') { s++; n -= 2; }
    if (n == 0 || n > 45) return 0;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') digits = 1;
        else if (c == '.' || c == ':') sep = 1;
        else if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) { /* IPv6 hex */ }
        else return 0;
    }
    if (!digits || !sep) return 0;
    if (n + 1 > cap) return 0;
    memcpy(out, s, n);
    out[n] = '\0';
    return 1;
}

/* ---- editor buffer ---- */

enum {
    WG_ED_LEFT = 1,
    WG_ED_RIGHT,
    WG_ED_UP,
    WG_ED_DOWN,
    WG_ED_HOME,
    WG_ED_END,
    WG_ED_PGUP,
    WG_ED_PGDN
};

static long wg_ed_text_size(const WgEditor *ed) {
    long total = 0;
    int i;
    for (i = 0; i < ed->nlines; i++) total += ed->len[i];
    if (ed->nlines > 1) total += ed->nlines - 1;
    return total;
}

static void wg_ed_init(WgEditor *ed) {
    memset(ed, 0, sizeof *ed);
    ed->nlines = 1;
    ed->len[0] = 0;
    ed->line[0][0] = '\0';
}

static int wg_ed_load(WgEditor *ed, const char *text, size_t len) {
    WgEditor tmp;
    size_t i, start = 0;
    int li = 0;
    long total = 0;

    memset(&tmp, 0, sizeof tmp);

    for (i = 0; i <= len; i++) {
        if (i < len && text[i] == '\0') return 0;
        if (i == len || text[i] == '\n') {
            size_t end = i;
            size_t llen;
            if (end > start && text[end - 1] == '\r') end--;
            llen = end - start;
            if (llen > WG_MAX_COLS - 1) return 0;
            if (li >= WG_MAX_LINES) return 0;
            if (li > 0) total += 1;
            total += (long)llen;
            if (total > WG_TEXT_MAX) return 0;
            if (llen > 0) memcpy(tmp.line[li], text + start, llen);
            tmp.line[li][llen] = '\0';
            tmp.len[li] = (int)llen;
            li++;
            start = i + 1;
            if (i == len) break;
        }
    }

    if (li == 0) {
        tmp.nlines = 1;
        tmp.len[0] = 0;
        tmp.line[0][0] = '\0';
    } else {
        tmp.nlines = li;
    }
    tmp.cx = tmp.cy = tmp.top = tmp.left = 0;
    tmp.dirty = 0;
    tmp.discard_armed = 0;
    *ed = tmp;
    return 1;
}

static int wg_ed_serialize(const WgEditor *ed, char *out, size_t cap) {
    long total = wg_ed_text_size(ed);
    size_t pos = 0;
    int i;
    if (total < 0) return 0;
    if ((size_t)total + 1 > cap) return 0;
    for (i = 0; i < ed->nlines; i++) {
        if (i > 0) out[pos++] = '\n';
        if (ed->len[i] > 0) {
            memcpy(out + pos, ed->line[i], (size_t)ed->len[i]);
            pos += (size_t)ed->len[i];
        }
    }
    out[pos] = '\0';
    return 1;
}

static int wg_ed_insert(WgEditor *ed, char ch) {
    int l;
    unsigned char uc = (unsigned char)ch;
    if (uc < 32 || uc > 126) return 0;
    if (ed->cy < 0 || ed->cy >= ed->nlines) return 0;
    if (ed->cx < 0 || ed->cx > ed->len[ed->cy]) return 0;
    l = ed->len[ed->cy];
    if (l >= WG_MAX_COLS - 1) return 0;
    if (wg_ed_text_size(ed) + 1 > WG_TEXT_MAX) return 0;
    memmove(ed->line[ed->cy] + ed->cx + 1, ed->line[ed->cy] + ed->cx,
            (size_t)(l - ed->cx + 1));
    ed->line[ed->cy][ed->cx] = ch;
    ed->len[ed->cy]++;
    ed->cx++;
    ed->dirty = 1;
    return 1;
}

static int wg_ed_newline(WgEditor *ed) {
    int l, suffix, k;
    if (ed->cy < 0 || ed->cy >= ed->nlines) return 0;
    if (ed->cx < 0 || ed->cx > ed->len[ed->cy]) return 0;
    if (ed->nlines >= WG_MAX_LINES) return 0;
    if (wg_ed_text_size(ed) + 1 > WG_TEXT_MAX) return 0;

    l = ed->len[ed->cy];
    suffix = l - ed->cx;
    for (k = ed->nlines - 1; k >= ed->cy + 1; k--) {
        memcpy(ed->line[k + 1], ed->line[k], (size_t)ed->len[k] + 1);
        ed->len[k + 1] = ed->len[k];
    }
    memcpy(ed->line[ed->cy + 1], ed->line[ed->cy] + ed->cx, (size_t)suffix + 1);
    ed->len[ed->cy + 1] = suffix;
    ed->line[ed->cy][ed->cx] = '\0';
    ed->len[ed->cy] = ed->cx;
    ed->nlines++;
    ed->cy++;
    ed->cx = 0;
    ed->dirty = 1;
    return 1;
}

static int wg_ed_backspace(WgEditor *ed) {
    int l, k;
    if (ed->cy < 0 || ed->cy >= ed->nlines) return 0;
    if (ed->cx < 0 || ed->cx > ed->len[ed->cy]) return 0;

    if (ed->cx > 0) {
        l = ed->len[ed->cy];
        memmove(ed->line[ed->cy] + ed->cx - 1, ed->line[ed->cy] + ed->cx,
                (size_t)(l - ed->cx + 1));
        ed->len[ed->cy]--;
        ed->cx--;
        ed->dirty = 1;
        return 1;
    }
    if (ed->cy == 0) return 0;

    l = ed->len[ed->cy - 1] + ed->len[ed->cy];
    if (l > WG_MAX_COLS - 1) return 0;

    {
        int prev = ed->cy - 1;
        int cur = ed->cy;
        int curlen = ed->len[cur];
        memcpy(ed->line[prev] + ed->len[prev], ed->line[cur], (size_t)curlen + 1);
        ed->len[prev] += curlen;
        for (k = cur; k + 1 < ed->nlines; k++) {
            memcpy(ed->line[k], ed->line[k + 1], (size_t)ed->len[k + 1] + 1);
            ed->len[k] = ed->len[k + 1];
        }
        ed->nlines--;
        ed->cy = prev;
        ed->cx = ed->len[prev] - curlen;
        ed->dirty = 1;
    }
    return 1;
}

static int wg_ed_delete(WgEditor *ed) {
    int l, k;
    if (ed->cy < 0 || ed->cy >= ed->nlines) return 0;
    if (ed->cx < 0 || ed->cx > ed->len[ed->cy]) return 0;

    if (ed->cx < ed->len[ed->cy]) {
        l = ed->len[ed->cy];
        memmove(ed->line[ed->cy] + ed->cx, ed->line[ed->cy] + ed->cx + 1,
                (size_t)(l - ed->cx));
        ed->len[ed->cy]--;
        ed->dirty = 1;
        return 1;
    }
    if (ed->cy + 1 >= ed->nlines) return 0;

    l = ed->len[ed->cy] + ed->len[ed->cy + 1];
    if (l > WG_MAX_COLS - 1) return 0;

    {
        int cur = ed->cy;
        int nextlen = ed->len[cur + 1];
        memcpy(ed->line[cur] + ed->len[cur], ed->line[cur + 1], (size_t)nextlen + 1);
        ed->len[cur] += nextlen;
        for (k = cur + 1; k + 1 < ed->nlines; k++) {
            memcpy(ed->line[k], ed->line[k + 1], (size_t)ed->len[k + 1] + 1);
            ed->len[k] = ed->len[k + 1];
        }
        ed->nlines--;
        ed->dirty = 1;
    }
    return 1;
}

static void wg_ed_move(WgEditor *ed, int mv, int page) {
    int l;
    if (ed->nlines <= 0) return;
    if (ed->cy < 0) ed->cy = 0;
    if (ed->cy >= ed->nlines) ed->cy = ed->nlines - 1;
    if (ed->cx < 0) ed->cx = 0;
    if (ed->cx > ed->len[ed->cy]) ed->cx = ed->len[ed->cy];

    switch (mv) {
    case WG_ED_LEFT:
        if (ed->cx > 0) ed->cx--;
        break;
    case WG_ED_RIGHT:
        if (ed->cx < ed->len[ed->cy]) ed->cx++;
        break;
    case WG_ED_UP:
        if (ed->cy > 0) ed->cy--;
        break;
    case WG_ED_DOWN:
        if (ed->cy + 1 < ed->nlines) ed->cy++;
        break;
    case WG_ED_HOME:
        ed->cx = 0;
        break;
    case WG_ED_END:
        ed->cx = ed->len[ed->cy];
        break;
    case WG_ED_PGUP:
        if (page < 1) page = 1;
        ed->cy -= page;
        if (ed->cy < 0) ed->cy = 0;
        break;
    case WG_ED_PGDN:
        if (page < 1) page = 1;
        ed->cy += page;
        if (ed->cy >= ed->nlines) ed->cy = ed->nlines - 1;
        break;
    default:
        break;
    }
    l = ed->len[ed->cy];
    if (ed->cx > l) ed->cx = l;
    if (ed->cx < 0) ed->cx = 0;
}

static void wg_ed_fit(WgEditor *ed, int rows, int cols) {
    if (rows < 1) rows = 1;
    if (cols < 1) cols = 1;
    if (ed->cy < ed->top) ed->top = ed->cy;
    else if (ed->cy >= ed->top + rows) ed->top = ed->cy - rows + 1;
    if (ed->top < 0) ed->top = 0;

    if (ed->cx < ed->left) ed->left = ed->cx;
    else if (ed->cx >= ed->left + cols) ed->left = ed->cx - cols + 1;
    if (ed->left < 0) ed->left = 0;
}

static int wg_ed_escape(WgEditor *ed) {
    if (!ed->dirty) {
        ed->discard_armed = 0;
        return 1;
    }
    if (!ed->discard_armed) {
        ed->discard_armed = 1;
        return 0;
    }
    return 1;
}

static void wg_ed_clear_armed(WgEditor *ed) {
    ed->discard_armed = 0;
}

#endif
