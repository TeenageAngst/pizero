#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "wg.h"

static int passes = 0, fails = 0;

#define CHECK(c) do { \
    if (c) passes++; \
    else { fails++; printf("FAIL %d: %s\n", __LINE__, #c); } \
} while (0)

static int contains(const void *p, size_t n, const char *needle) {
    const char *s = (const char *)p;
    size_t nl = strlen(needle), i;
    if (nl == 0 || n < nl) return 0;
    for (i = 0; i + nl <= n; i++)
        if (memcmp(s + i, needle, nl) == 0) return 1;
    return 0;
}

static void fill_n(char *dst, int n, char ch) {
    int i;
    for (i = 0; i < n; i++) dst[i] = ch;
    dst[n] = 0;
}

static void test_conf_parse(void) {
    const char *conf =
        "[Interface]\n"
        "Address = 10.6.0.1/24\n"
        "ListenPort = 443\n"
        "PrivateKey = SECRET\n"
        "\n"
        "[Peer]\n"
        "# phone\n"
        "PublicKey = PHONEPUB\n"
        "AllowedIPs = 10.6.0.2/32\n"
        "PresharedKey = PSKSECRET\n"
        "\n"
        "[Peer]\n"
        "# laptop\n"
        "PublicKey = LAPTOPPUB\n"
        "AllowedIPs = 10.6.0.3/32, fd00::3/128\n"
        "PersistentKeepalive = 25\n"
        "Endpoint = 198.51.100.9:51820\n";
    WgModel m;
    CHECK(wg_conf_parse(conf, &m) == 1);
    CHECK(strcmp(m.address, "10.6.0.1/24") == 0);
    CHECK(strcmp(m.listen_port, "443") == 0);
    CHECK(m.pubkey[0] == 0);
    CHECK(m.npeers == 2);
    CHECK(m.truncated == 0);
    CHECK(strcmp(m.peers[0].pubkey, "PHONEPUB") == 0);
    CHECK(strcmp(m.peers[0].name, "phone") == 0);
    CHECK(strcmp(m.peers[0].allowed, "10.6.0.2/32") == 0);
    CHECK(m.peers[0].psk_set == 1);
    CHECK(m.peers[0].keepalive == 0);
    CHECK(m.peers[0].endpoint[0] == 0);
    CHECK(m.peers[0].in_config == 1);
    CHECK(m.peers[0].runtime == 0);
    CHECK(strcmp(m.peers[1].pubkey, "LAPTOPPUB") == 0);
    CHECK(strcmp(m.peers[1].name, "laptop") == 0);
    CHECK(strcmp(m.peers[1].allowed, "10.6.0.3/32, fd00::3/128") == 0);
    CHECK(m.peers[1].psk_set == 0);
    CHECK(m.peers[1].keepalive == 25);
    CHECK(strcmp(m.peers[1].endpoint, "198.51.100.9:51820") == 0);
    CHECK(m.peers[1].in_config == 1);
    CHECK(m.peers[1].runtime == 0);
    CHECK(!contains(&m, sizeof m, "SECRET"));
    CHECK(!contains(&m, sizeof m, "PSKSECRET"));
}

static void test_conf_overflow(void) {
    char buf[8192];
    int i, n = 0;
    WgModel m;

    for (i = 0; i < 33; i++)
        n += snprintf(buf + n, sizeof buf - (size_t)n,
                      "[Peer]\n# p%d\nPublicKey = KEY%d\nAllowedIPs = 10.6.0.%d/32\n",
                      i, i, i);
    CHECK(wg_conf_parse(buf, &m) == 0);
    CHECK(m.npeers == 32);
    CHECK(m.truncated == 1);
    CHECK(strcmp(m.peers[0].name, "p0") == 0);
    CHECK(strcmp(m.peers[31].name, "p31") == 0);

    n = snprintf(buf, sizeof buf, "[Interface]\nAddress = 10.6.0.1/24\n[Peer]\n# long\nPublicKey = K\nAllowedIPs = ");
    for (i = 0; i < 300; i++) buf[n++] = 'a';
    buf[n++] = '\n';
    buf[n] = 0;
    CHECK(wg_conf_parse(buf, &m) == 0);
    CHECK(m.npeers == 1);
    CHECK(m.truncated == 1);
    CHECK(strlen(m.peers[0].allowed) == 255);
    CHECK(strcmp(m.peers[0].name, "long") == 0);
}

static void test_dump_apply(void) {
    const char *conf =
        "[Interface]\n"
        "Address = 10.6.0.1/24\n"
        "ListenPort = 443\n"
        "PrivateKey = SECRET\n"
        "[Peer]\n"
        "# phone\n"
        "PublicKey = PHONEPUB\n"
        "AllowedIPs = 10.6.0.2/32\n"
        "[Peer]\n"
        "# laptop\n"
        "PublicKey = LAPTOPPUB\n"
        "AllowedIPs = 10.6.0.3/32\n";
    const char *dump =
        "wg0 SECRET PUB 443 off\n"
        "wg0 LAPTOPPUB PSKSECRET 198.51.100.7:51820 10.6.0.8/32 1700000000 1536 512 25\n"
        "wg0 PUBX (none) (none) 10.6.0.9/32 0 0 0 off\n";
    const char *dump2 =
        "wg0 SECRET PUB 443 off\n"
        "wg0 PHONEPUB (none) (none) 10.6.0.2/32 100 7 8 off\n";
    const char *peer_only =
        "wg0 PUBX (none) (none) 10.6.0.9/32 0 0 0 off\n";
    WgModel m, snap;

    CHECK(wg_conf_parse(conf, &m) == 1);
    CHECK(wg_dump_apply(&m, dump) == 2);
    CHECK(m.npeers == 3);
    CHECK(strcmp(m.pubkey, "PUB") == 0);
    CHECK(strcmp(m.listen_port, "443") == 0);

    CHECK(strcmp(m.peers[0].pubkey, "PHONEPUB") == 0);
    CHECK(strcmp(m.peers[0].name, "phone") == 0);
    CHECK(strcmp(m.peers[0].allowed, "10.6.0.2/32") == 0);
    CHECK(m.peers[0].runtime == 0);
    CHECK(m.peers[0].in_config == 1);
    CHECK(m.peers[0].handshake == 0);
    CHECK(m.peers[0].rx == 0);
    CHECK(m.peers[0].tx == 0);

    CHECK(strcmp(m.peers[1].pubkey, "LAPTOPPUB") == 0);
    CHECK(strcmp(m.peers[1].name, "laptop") == 0);
    CHECK(strcmp(m.peers[1].allowed, "10.6.0.3/32") == 0);
    CHECK(strcmp(m.peers[1].endpoint, "198.51.100.7:51820") == 0);
    CHECK(m.peers[1].psk_set == 1);
    CHECK(m.peers[1].handshake == 1700000000LL);
    CHECK(m.peers[1].rx == 1536);
    CHECK(m.peers[1].tx == 512);
    CHECK(m.peers[1].keepalive == 25);
    CHECK(m.peers[1].runtime == 1);
    CHECK(m.peers[1].in_config == 1);

    CHECK(strcmp(m.peers[2].pubkey, "PUBX") == 0);
    CHECK(strcmp(m.peers[2].name, "") == 0);
    CHECK(strcmp(m.peers[2].allowed, "10.6.0.9/32") == 0);
    CHECK(strcmp(m.peers[2].endpoint, "") == 0);
    CHECK(m.peers[2].psk_set == 0);
    CHECK(m.peers[2].keepalive == 0);
    CHECK(m.peers[2].handshake == 0);
    CHECK(m.peers[2].rx == 0);
    CHECK(m.peers[2].tx == 0);
    CHECK(m.peers[2].runtime == 1);
    CHECK(m.peers[2].in_config == 0);

    CHECK(!contains(&m, sizeof m, "SECRET"));
    CHECK(!contains(&m, sizeof m, "PSKSECRET"));

    CHECK(wg_dump_apply(&m, dump2) == 1);
    CHECK(m.npeers == 2);
    CHECK(strcmp(m.peers[0].pubkey, "PHONEPUB") == 0);
    CHECK(m.peers[0].runtime == 1);
    CHECK(m.peers[0].handshake == 100);
    CHECK(m.peers[0].rx == 7);
    CHECK(m.peers[0].tx == 8);
    CHECK(strcmp(m.peers[1].pubkey, "LAPTOPPUB") == 0);
    CHECK(m.peers[1].runtime == 0);
    CHECK(strcmp(m.peers[1].name, "laptop") == 0);
    CHECK(strcmp(m.peers[1].allowed, "10.6.0.3/32") == 0);

    snap = m;
    CHECK(wg_dump_apply(&m, "garbage\n") == -1);
    CHECK(memcmp(&snap, &m, sizeof m) == 0);
    CHECK(wg_dump_apply(&m, peer_only) == -1);
    CHECK(memcmp(&snap, &m, sizeof m) == 0);
}

static void test_formatters(void) {
    char out[64];

    wg_short_key("O51Lyow4mPZx7hR0OguzDUi22KD+x+bWUbAUltLHXi0=", out, sizeof out);
    CHECK(strcmp(out, "O51Lyow4..") == 0);
    wg_short_key("short", out, sizeof out);
    CHECK(strcmp(out, "short") == 0);
    wg_short_key("", out, sizeof out);
    CHECK(strcmp(out, "") == 0);

    wg_fmt_bytes(0, out, sizeof out);
    CHECK(strcmp(out, "0 B") == 0);
    wg_fmt_bytes(1023, out, sizeof out);
    CHECK(strcmp(out, "1023 B") == 0);
    wg_fmt_bytes(1536, out, sizeof out);
    CHECK(strcmp(out, "1.5 KiB") == 0);
    wg_fmt_bytes(1048576, out, sizeof out);
    CHECK(strcmp(out, "1.0 MiB") == 0);
    wg_fmt_bytes(1024LL * 1024 * 1024, out, sizeof out);
    CHECK(strcmp(out, "1.0 GiB") == 0);
    wg_fmt_bytes(-5, out, sizeof out);
    CHECK(strcmp(out, "0 B") == 0);

    wg_fmt_ago(0, 100000, out, sizeof out);
    CHECK(strcmp(out, "never") == 0);
    wg_fmt_ago(99996, 100000, out, sizeof out);
    CHECK(strcmp(out, "just now") == 0);
    wg_fmt_ago(100001, 100000, out, sizeof out);
    CHECK(strcmp(out, "just now") == 0);
    wg_fmt_ago(99995, 100000, out, sizeof out);
    CHECK(strcmp(out, "5s ago") == 0);
    wg_fmt_ago(99940, 100000, out, sizeof out);
    CHECK(strcmp(out, "1m ago") == 0);
    wg_fmt_ago(96400, 100000, out, sizeof out);
    CHECK(strcmp(out, "1h ago") == 0);
    wg_fmt_ago(13600, 100000, out, sizeof out);
    CHECK(strcmp(out, "1d ago") == 0);
}

static void test_pubip_parse(void) {
    char out[48];
    char longip[47];

    CHECK(wg_parse_pubip("73.212.136.176\n", out, sizeof out) == 1);
    CHECK(strcmp(out, "73.212.136.176") == 0);
    CHECK(wg_parse_pubip("  2001:db8::1  \r\n", out, sizeof out) == 1);
    CHECK(strcmp(out, "2001:db8::1") == 0);
    CHECK(wg_parse_pubip("[2001:db8::1]", out, sizeof out) == 1);
    CHECK(strcmp(out, "2001:db8::1") == 0);
    CHECK(wg_parse_pubip("1.2", out, sizeof out) == 1);
    CHECK(strcmp(out, "1.2") == 0);
    strcpy(out, "keep");
    CHECK(wg_parse_pubip("not an ip", out, sizeof out) == 0);
    CHECK(strcmp(out, "keep") == 0);
    CHECK(wg_parse_pubip("<html><body>403 Forbidden</body></html>", out, sizeof out) == 0);
    CHECK(strcmp(out, "keep") == 0);
    CHECK(wg_parse_pubip("", out, sizeof out) == 0);
    CHECK(wg_parse_pubip(" \t\r\n ", out, sizeof out) == 0);
    CHECK(wg_parse_pubip("12345678", out, sizeof out) == 0); /* digits but no dot/colon */
    memset(longip, '1', 46); longip[46] = '\0';
    CHECK(wg_parse_pubip(longip, out, sizeof out) == 0); /* > 45 chars */
    CHECK(wg_parse_pubip("73.212.136.176", out, 8) == 0); /* does not fit cap */
    CHECK(wg_parse_pubip("1.2.3.4", out, 8) == 1);        /* fits cap exactly */
    CHECK(strcmp(out, "1.2.3.4") == 0);
}

static void test_editor_load(void) {
    WgEditor ed, snap;
    char out[64];
    char small[4];
    char lines[258];
    char line160[161];
    char nulbuf[3] = { 'a', '\0', 'b' };
    char *big;
    int i, k;

    wg_ed_init(&ed);
    CHECK(ed.nlines == 1);
    CHECK(ed.len[0] == 0);
    CHECK(ed.cx == 0 && ed.cy == 0 && ed.top == 0 && ed.left == 0);
    CHECK(ed.dirty == 0 && ed.discard_armed == 0);

    CHECK(wg_ed_load(&ed, "a\nb\n", 4) == 1);
    CHECK(ed.nlines == 3);
    CHECK(ed.len[0] == 1 && ed.len[1] == 1 && ed.len[2] == 0);
    CHECK(strcmp(ed.line[0], "a") == 0);
    CHECK(strcmp(ed.line[1], "b") == 0);
    CHECK(strcmp(ed.line[2], "") == 0);
    CHECK(ed.cx == 0 && ed.cy == 0 && ed.top == 0 && ed.left == 0);
    CHECK(ed.dirty == 0 && ed.discard_armed == 0);
    CHECK(wg_ed_serialize(&ed, out, sizeof out) == 1);
    CHECK(strcmp(out, "a\nb\n") == 0);
    CHECK(wg_ed_serialize(&ed, small, sizeof small) == 0);

    CHECK(wg_ed_load(&ed, "a\r\nb\r\n", 6) == 1);
    CHECK(ed.nlines == 3);
    CHECK(strcmp(ed.line[0], "a") == 0);
    CHECK(strcmp(ed.line[1], "b") == 0);
    CHECK(strcmp(ed.line[2], "") == 0);
    CHECK(wg_ed_serialize(&ed, out, sizeof out) == 1);
    CHECK(strcmp(out, "a\nb\n") == 0);

    CHECK(wg_ed_load(&ed, "", 0) == 1);
    CHECK(ed.nlines == 1);
    CHECK(ed.len[0] == 0);
    CHECK(wg_ed_serialize(&ed, out, sizeof out) == 1);
    CHECK(strcmp(out, "") == 0);

    CHECK(wg_ed_load(&ed, "keep\n", 5) == 1);
    snap = ed;

    k = 0;
    for (i = 0; i < 129; i++) {
        lines[k++] = 'x';
        if (i < 128) lines[k++] = '\n';
    }
    lines[k] = 0;
    CHECK(wg_ed_load(&ed, lines, (size_t)k) == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);

    fill_n(line160, 160, 'a');
    CHECK(wg_ed_load(&ed, line160, 160) == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);

    CHECK(wg_ed_load(&ed, nulbuf, 3) == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);

    big = (char *)malloc(110 * 151 + 1);
    if (!big) { printf("oom\n"); exit(2); }
    k = 0;
    for (i = 0; i < 110; i++) {
        memset(big + k, 'b', 150);
        k += 150;
        if (i < 109) big[k++] = '\n';
    }
    big[k] = 0;
    CHECK(k > WG_TEXT_MAX);
    CHECK(wg_ed_load(&ed, big, (size_t)k) == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);
    free(big);
}

static void test_editor_text_cap(void) {
    WgEditor ed, snap;
    char *buf, *out;
    int i, k;

    /* 128 lines, serialized exactly 16384: 127*127 + 128 content + 127 newlines */
    buf = (char *)malloc(WG_TEXT_MAX + 1);
    out = (char *)malloc(WG_TEXT_MAX + 1);
    if (!buf || !out) { printf("oom\n"); exit(2); }
    k = 0;
    for (i = 0; i < 128; i++) {
        int n = (i < 127) ? 127 : 128;
        memset(buf + k, 'a', (size_t)n);
        k += n;
        if (i < 127) buf[k++] = '\n';
    }
    buf[k] = 0;
    CHECK(k == WG_TEXT_MAX);
    wg_ed_init(&ed);
    CHECK(wg_ed_load(&ed, buf, (size_t)k) == 1);
    CHECK(ed.nlines == 128);
    CHECK(wg_ed_serialize(&ed, out, WG_TEXT_MAX + 1) == 1);
    CHECK((int)strlen(out) == WG_TEXT_MAX);
    snap = ed;
    CHECK(wg_ed_insert(&ed, 'x') == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);
    CHECK(ed.dirty == 0);

    /* 103 lines, serialized exactly 16384: 102*159 + 64 content + 102 newlines */
    k = 0;
    for (i = 0; i < 103; i++) {
        int n = (i < 102) ? 159 : 64;
        memset(buf + k, 'b', (size_t)n);
        k += n;
        if (i < 102) buf[k++] = '\n';
    }
    buf[k] = 0;
    CHECK(k == WG_TEXT_MAX);
    wg_ed_init(&ed);
    CHECK(wg_ed_load(&ed, buf, (size_t)k) == 1);
    CHECK(ed.nlines == 103);
    for (i = 0; i < 102; i++) wg_ed_move(&ed, WG_ED_DOWN, 10);
    CHECK(ed.cy == 102);
    wg_ed_move(&ed, WG_ED_HOME, 10);
    CHECK(ed.cx == 0);
    snap = ed;
    CHECK(wg_ed_newline(&ed) == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);
    CHECK(ed.dirty == 0);
    free(buf);
    free(out);
}

static void test_editor_edits(void) {
    WgEditor ed, snap;
    char line[161];
    char lines[300];
    int i, k;

    wg_ed_init(&ed);
    CHECK(wg_ed_insert(&ed, 'a') == 1);
    CHECK(wg_ed_insert(&ed, 'b') == 1);
    CHECK(wg_ed_insert(&ed, 'c') == 1);
    CHECK(ed.nlines == 1 && ed.len[0] == 3 && ed.cx == 3);
    CHECK(strcmp(ed.line[0], "abc") == 0);
    CHECK(ed.dirty == 1);
    CHECK(wg_ed_insert(&ed, '\n') == 0);
    CHECK(ed.dirty == 1 && ed.len[0] == 3);
    CHECK(wg_ed_insert(&ed, 127) == 0);

    wg_ed_move(&ed, WG_ED_LEFT, 10);
    wg_ed_move(&ed, WG_ED_LEFT, 10);
    CHECK(ed.cx == 1);
    CHECK(wg_ed_newline(&ed) == 1);
    CHECK(ed.nlines == 2 && ed.cy == 1 && ed.cx == 0);
    CHECK(strcmp(ed.line[0], "a") == 0);
    CHECK(strcmp(ed.line[1], "bc") == 0);

    CHECK(wg_ed_backspace(&ed) == 1);
    CHECK(ed.nlines == 1 && ed.cy == 0 && ed.cx == 1);
    CHECK(strcmp(ed.line[0], "abc") == 0);

    wg_ed_move(&ed, WG_ED_END, 10);
    CHECK(wg_ed_newline(&ed) == 1);
    CHECK(wg_ed_insert(&ed, 'd') == 1);
    CHECK(wg_ed_insert(&ed, 'e') == 1);
    CHECK(ed.nlines == 2 && ed.cy == 1 && ed.cx == 2);
    wg_ed_move(&ed, WG_ED_UP, 10);
    CHECK(ed.cy == 0 && ed.cx == 2);
    wg_ed_move(&ed, WG_ED_END, 10);
    CHECK(ed.cx == 3);
    CHECK(wg_ed_delete(&ed) == 1);
    CHECK(ed.nlines == 1 && ed.cy == 0 && ed.cx == 3);
    CHECK(strcmp(ed.line[0], "abcde") == 0);

    /* no-op edits do not dirty a clean buffer */
    wg_ed_init(&ed);
    CHECK(wg_ed_load(&ed, "abc", 3) == 1);
    CHECK(wg_ed_backspace(&ed) == 0);
    CHECK(ed.dirty == 0);
    wg_ed_move(&ed, WG_ED_END, 10);
    CHECK(wg_ed_delete(&ed) == 0);
    CHECK(ed.dirty == 0);

    /* 159-char line cap */
    fill_n(line, 159, 'a');
    wg_ed_init(&ed);
    CHECK(wg_ed_load(&ed, line, 159) == 1);
    wg_ed_move(&ed, WG_ED_END, 10);
    CHECK(ed.cx == 159);
    snap = ed;
    CHECK(wg_ed_insert(&ed, 'b') == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);
    CHECK(ed.dirty == 0);

    /* 128-line cap */
    k = 0;
    for (i = 0; i < 128; i++) {
        lines[k++] = 'z';
        if (i < 127) lines[k++] = '\n';
    }
    lines[k] = 0;
    wg_ed_init(&ed);
    CHECK(wg_ed_load(&ed, lines, (size_t)k) == 1);
    CHECK(ed.nlines == 128);
    for (i = 0; i < 127; i++) wg_ed_move(&ed, WG_ED_DOWN, 10);
    wg_ed_move(&ed, WG_ED_END, 10);
    snap = ed;
    CHECK(wg_ed_newline(&ed) == 0);
    CHECK(memcmp(&snap, &ed, sizeof ed) == 0);
    CHECK(ed.dirty == 0);

    /* movement and fit */
    fill_n(line, 120, 'c');
    wg_ed_init(&ed);
    CHECK(wg_ed_load(&ed, line, 120) == 1);
    wg_ed_move(&ed, WG_ED_END, 10);
    CHECK(ed.cx == 120);
    wg_ed_fit(&ed, 10, 80);
    CHECK(ed.left == 41);
    wg_ed_move(&ed, WG_ED_HOME, 10);
    CHECK(ed.cx == 0);
    wg_ed_fit(&ed, 10, 80);
    CHECK(ed.left == 0);

    /* escape / discard arming */
    wg_ed_init(&ed);
    CHECK(wg_ed_load(&ed, "abc", 3) == 1);
    CHECK(wg_ed_escape(&ed) == 1);
    CHECK(wg_ed_insert(&ed, 'x') == 1);
    CHECK(wg_ed_escape(&ed) == 0);
    CHECK(ed.discard_armed == 1);
    wg_ed_clear_armed(&ed);
    CHECK(ed.discard_armed == 0);
    CHECK(wg_ed_escape(&ed) == 0);
    CHECK(ed.discard_armed == 1);
    CHECK(wg_ed_escape(&ed) == 1);
}

int main(void) {
    test_conf_parse();
    test_conf_overflow();
    test_dump_apply();
    test_formatters();
    test_pubip_parse();
    test_editor_load();
    test_editor_text_cap();
    test_editor_edits();
    printf("wg_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
