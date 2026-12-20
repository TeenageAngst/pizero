#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define WG_IFACE "wgt0"
#define WG_CONF_DIR "/tmp/wgsmoke"
static int fake_up = 0;
#define WG_IFACE_UP() (fake_up)

#include "wgctl.h"

static int failures = 0;

#define CHECK(c) do { \
    if (!(c)) { \
        failures++; \
        printf("FAIL %d: %s\n", __LINE__, #c); \
    } \
} while (0)

#define DIR "/tmp/wgsmoke"
#define LOG_FILE DIR "/log"

static int write_file_mode(const char *path, const char *data, size_t len, int mode) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    if (len > 0 && fwrite(data, 1, len, f) != len) { fclose(f); return 0; }
    if (fclose(f) != 0) return 0;
    chmod(path, (mode_t)mode);
    return 1;
}

static int write_text(const char *path, const char *text) {
    return write_file_mode(path, text, strlen(text), 0600);
}

static int read_text(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    size_t n = 0;
    int c;
    if (!f) { if (cap) buf[0] = '\0'; return -1; }
    while (n + 1 < cap && (c = fgetc(f)) != EOF) buf[n++] = (char)c;
    if (cap) buf[n] = '\0';
    fclose(f);
    return (int)n;
}

static int file_equals(const char *path, const char *data, size_t len) {
    char *buf = (char *)malloc(len + 1);
    int n, ok;
    if (!buf) exit(2);
    n = read_text(path, buf, len + 1);
    ok = (n == (int)len && memcmp(buf, data, len) == 0);
    free(buf);
    return ok;
}

static void setup_harness(void) {
    static const char *sysctl =
        "#!/bin/sh\n"
        "echo \"systemctl $*\" >> \"$TESTDIR/log\"\n"
        "if [ \"$1\" = \"restart\" ]; then\n"
        "  if [ -f \"$TESTDIR/fail_restart_always\" ]; then\n"
        "    echo \"restart exploded\" >&2\n"
        "    exit 1\n"
        "  fi\n"
        "  if [ -f \"$TESTDIR/fail_restart\" ]; then\n"
        "    rm -f \"$TESTDIR/fail_restart\"\n"
        "    echo \"restart exploded\" >&2\n"
        "    exit 1\n"
        "  fi\n"
        "fi\n"
        "exit 0\n";
    static const char *wgquick =
        "#!/bin/sh\n"
        "echo \"wg-quick $*\" >> \"$TESTDIR/log\"\n"
        "if [ \"$1\" = \"strip\" ]; then\n"
        "  if grep -q BROKEN \"$2\" 2>/dev/null; then\n"
        "    echo \"Line unrecognized: BROKEN\" >&2\n"
        "    exit 1\n"
        "  fi\n"
        "fi\n"
        "exit 0\n";
    static const char *wg =
        "#!/bin/sh\n"
        "echo \"wg $*\" >> \"$TESTDIR/log\"\n"
        "if [ -f \"$TESTDIR/dump\" ]; then cat \"$TESTDIR/dump\"; fi\n"
        "exit 0\n";
    const char *oldpath;
    char newpath[4096];

    if (system("rm -rf " DIR " && mkdir -p " DIR "/bin") != 0) {
        printf("harness setup failed\n");
        exit(2);
    }
    write_file_mode(DIR "/bin/systemctl", sysctl, strlen(sysctl), 0755);
    write_file_mode(DIR "/bin/wg-quick", wgquick, strlen(wgquick), 0755);
    write_file_mode(DIR "/bin/wg", wg, strlen(wg), 0755);
    oldpath = getenv("PATH");
    snprintf(newpath, sizeof newpath, DIR "/bin:%s", oldpath ? oldpath : "/usr/bin:/bin");
    setenv("PATH", newpath, 1);
    setenv("TESTDIR", DIR, 1);
}

static void log_clear(void) {
    FILE *f = fopen(LOG_FILE, "w");
    if (f) fclose(f);
}

static long log_read(char *buf, size_t cap) {
    return read_text(LOG_FILE, buf, cap);
}

static int log_equals(const char *expected) {
    char buf[65536];
    int n = read_text(LOG_FILE, buf, sizeof buf);
    if (n < 0) return 0;
    return strcmp(buf, expected) == 0;
}

static int log_contains(const char *needle) {
    char buf[65536];
    int n = read_text(LOG_FILE, buf, sizeof buf);
    if (n < 0) return 0;
    return strstr(buf, needle) != NULL;
}

static int log_count(const char *needle) {
    char buf[65536];
    const char *p;
    int n = read_text(LOG_FILE, buf, sizeof buf);
    int count = 0;
    size_t nl = strlen(needle);
    if (n < 0 || nl == 0) return 0;
    p = buf;
    while ((p = strstr(p, needle)) != NULL) {
        count++;
        p += nl;
    }
    return count;
}

static int log_last_line_is(const char *expected) {
    char buf[65536];
    int n = read_text(LOG_FILE, buf, sizeof buf);
    char *end, *start;
    if (n <= 0) return 0;
    end = buf + n;
    while (end > buf && (end[-1] == '\n' || end[-1] == '\r')) end--;
    *end = '\0';
    start = strrchr(buf, '\n');
    start = start ? start + 1 : buf;
    return strcmp(start, expected) == 0;
}

static int log_pos(const char *needle) {
    char buf[65536];
    const char *p;
    int n = read_text(LOG_FILE, buf, sizeof buf);
    if (n < 0) return -1;
    p = strstr(buf, needle);
    return p ? (int)(p - buf) : -1;
}

static void tick(WgApp *wg, double *t) {
    wg_tick(wg, *t);
    *t += 0.01;
}

static void settle(WgApp *wg, double *t) {
    int i;
    for (i = 0; i < 2000 && wg_is_busy(wg); i++) {
        wg_tick(wg, *t);
        *t += 0.01;
        usleep(1000);
    }
    CHECK(!wg_is_busy(wg));
}

static void insert_str(WgEditor *ed, const char *s) {
    for (; *s; s++) {
        if (*s == '\n') CHECK(wg_ed_newline(ed));
        else CHECK(wg_ed_insert(ed, *s));
    }
}

static int editor_contains(const WgEditor *ed, const char *needle) {
    int i;
    for (i = 0; i < ed->nlines; i++)
        if (strstr(ed->line[i], needle) != NULL) return 1;
    return 0;
}

int main(void) {
    static WgApp wg;
    double t = 0.0;
    char conf_before[WG_TEXT_MAX + 1];
    char buf[65536];
    char big[17001];
    int conf_before_len = 0;
    int n, i;
    struct stat st;

    setup_harness();

    {
        const char *conf =
            "[Interface]\n"
            "Address = 10.6.0.1/24\n"
            "ListenPort = 443\n"
            "PrivateKey = SECRETKEY\n"
            "\n"
            "[Peer]\n"
            "# phone\n"
            "PublicKey = PHONEPUB\n"
            "AllowedIPs = 10.6.0.2/32\n";
        write_text(WG_CONF_FILE, conf);
    }

    /* 1. init and toggle ON with busy double press */
    fake_up = 0;
    log_clear();
    wg_init(&wg);
    CHECK(strcmp(wg.model.address, "10.6.0.1/24") == 0);
    CHECK(strcmp(wg.model.listen_port, "443") == 0);
    CHECK(wg.model.npeers == 1);
    CHECK(strcmp(wg.model.peers[0].name, "phone") == 0);
    CHECK(wg.up == 0);
    CHECK(wg_toggle(&wg) == 1);
    CHECK(wg_toggle(&wg) == 0);
    CHECK(strcmp(wg.status, "BUSY") == 0);
    CHECK(strcmp(wg_state_word(&wg), "STARTING...") == 0);
    settle(&wg, &t);
    CHECK(log_equals("systemctl enable wg-quick@wgt0\n"
                     "systemctl restart wg-quick@wgt0\n"));
    CHECK(!wg_is_busy(&wg));
    CHECK(wg.status_err == 0);

    /* 2. refresh */
    log_clear();
    fake_up = 1;
    tick(&wg, &t);
    CHECK(wg.up == 1);
    {
        const char *dump =
            "other OTHERPRIV OTHERPUB 51820 off\n"
            "other OTHERPEER (none) (none) 10.9.0.2/32 1700000000 999 999 off\n"
            "wgt0 SECRETKEY PUBKEY 443 off\n"
            "wgt0 PHONEPUB (none) 198.51.100.5:51820 10.6.0.2/32 1700000000 2048 1024 off\n";
        write_text(DIR "/dump", dump);
    }
    wg.refresh_enabled = 1;
    wg.refresh_due = 1;
    tick(&wg, &t);
    settle(&wg, &t);
    CHECK(log_contains("wg show all dump"));
    CHECK(strcmp(wg.model.pubkey, "PUBKEY") == 0);
    CHECK(wg.model.npeers == 1);
    CHECK(strcmp(wg.model.peers[0].endpoint, "198.51.100.5:51820") == 0);
    CHECK(wg.model.peers[0].rx == 2048);
    CHECK(wg.model.peers[0].tx == 1024);
    CHECK(wg.model.peers[0].handshake == 1700000000LL);
    wg.refresh_enabled = 0;

    /* 3. save while UP */
    log_clear();
    conf_before_len = read_text(WG_CONF_FILE, conf_before, sizeof conf_before);
    CHECK(conf_before_len > 0);
    CHECK(wg_editor_open(&wg) == 1);
    insert_str(&wg.ed, "# edited\n");
    wg.refresh_enabled = 1;
    CHECK(wg_editor_save(&wg) == 1);
    settle(&wg, &t);
    CHECK(wg.status_err == 0);
    CHECK(strcmp(wg.status, "SAVED + APPLIED") == 0);
    CHECK(wg.ed.dirty == 0);
    CHECK(wg.editor_open == 1);
    CHECK(access(WG_CONF_TMP, F_OK) != 0);
    CHECK(file_equals(WG_CONF_BAK, conf_before, (size_t)conf_before_len));
    n = read_text(WG_CONF_FILE, buf, sizeof buf);
    CHECK(n > 0 && strstr(buf, "# edited\n") != NULL);
    CHECK(stat(WG_CONF_FILE, &st) == 0 && (st.st_mode & 0777) == 0600);
    CHECK(log_contains("wg-quick strip /tmp/wgsmoke/.wgt0.tmp.conf"));
    CHECK(log_contains("systemctl restart wg-quick@wgt0"));
    CHECK(log_contains("wg show all dump"));
    CHECK(log_pos("wg-quick strip") >= 0);
    CHECK(log_pos("systemctl restart wg-quick@wgt0") > log_pos("wg-quick strip"));
    CHECK(log_pos("wg show all dump") > log_pos("systemctl restart wg-quick@wgt0"));

    /* 4. busy save */
    insert_str(&wg.ed, "# busy\n");
    {
        WgEditor snap = wg.ed;
        log_clear();
        CHECK(wg_editor_save(&wg) == 1);
        CHECK(wg_editor_open(&wg) == 0);
        CHECK(strcmp(wg.status, "BUSY") == 0);
        CHECK(wg_toggle(&wg) == 0);
        CHECK(strcmp(wg.status, "BUSY") == 0);
        CHECK(wg.editor_open == 1);
        CHECK(memcmp(&snap, &wg.ed, sizeof snap) == 0);
        settle(&wg, &t);
        CHECK(strcmp(wg.status, "SAVED + APPLIED") == 0);
        CHECK(wg.status_err == 0);
        CHECK(wg.ed.dirty == 0);
        CHECK(log_count("wg-quick strip") == 1);
        CHECK(log_count("systemctl restart wg-quick@wgt0") == 1);
        n = read_text(WG_CONF_FILE, buf, sizeof buf);
        CHECK(n > 0 && strstr(buf, "# busy\n") != NULL);
    }

    /* 5. apply failure rollback */
    write_text(DIR "/fail_restart", "");
    insert_str(&wg.ed, "# rollback\n");
    conf_before_len = read_text(WG_CONF_FILE, conf_before, sizeof conf_before);
    CHECK(conf_before_len > 0);
    log_clear();
    CHECK(wg_editor_save(&wg) == 1);
    settle(&wg, &t);
    CHECK(file_equals(WG_CONF_FILE, conf_before, (size_t)conf_before_len));
    CHECK(strncmp(wg.status, "APPLY FAILED - REVERTED:", 24) == 0);
    CHECK(strstr(wg.status, "restart exploded") != NULL);
    CHECK(wg.status_err == 1);
    CHECK(wg.ed.dirty == 1);
    CHECK(wg.editor_open == 1);
    CHECK(log_contains("wg-quick strip"));
    CHECK(log_count("systemctl restart wg-quick@wgt0") == 2);
    CHECK(log_pos("systemctl restart wg-quick@wgt0") > log_pos("wg-quick strip"));

    /* 5b. rollback failure */
    write_text(DIR "/fail_restart_always", "");
    insert_str(&wg.ed, "# failroll\n");
    conf_before_len = read_text(WG_CONF_FILE, conf_before, sizeof conf_before);
    CHECK(conf_before_len > 0);
    log_clear();
    CHECK(wg_editor_save(&wg) == 1);
    settle(&wg, &t);
    CHECK(file_equals(WG_CONF_FILE, conf_before, (size_t)conf_before_len));
    CHECK(strncmp(wg.status, "REVERT FAILED", 13) == 0);
    CHECK(wg.status_err == 1);
    CHECK(wg.ed.dirty == 1);
    CHECK(wg.editor_open == 1);
    CHECK(log_contains("wg-quick strip"));
    CHECK(log_count("systemctl restart wg-quick@wgt0") == 2);
    unlink(DIR "/fail_restart_always");

    /* 6. invalid config */
    insert_str(&wg.ed, "BROKEN");
    conf_before_len = read_text(WG_CONF_FILE, conf_before, sizeof conf_before);
    CHECK(conf_before_len > 0);
    log_clear();
    CHECK(wg_editor_save(&wg) == 1);
    settle(&wg, &t);
    CHECK(strncmp(wg.status, "CONFIG INVALID:", 15) == 0);
    CHECK(strstr(wg.status, "Line unrecognized: BROKEN") != NULL);
    CHECK(wg.status_err == 1);
    CHECK(wg.ed.dirty == 1);
    CHECK(wg.editor_open == 1);
    CHECK(file_equals(WG_CONF_FILE, conf_before, (size_t)conf_before_len));
    CHECK(access(WG_CONF_TMP, F_OK) != 0);
    CHECK(log_count("systemctl restart wg-quick@wgt0") == 0);

    /* 7. oversized file: 110 lines of 150 chars = 16609 bytes */
    {
        int pos = 0;
        for (i = 0; i < 110; i++) {
            int k;
            for (k = 0; k < 150; k++) big[pos++] = 'b';
            if (i < 109) big[pos++] = '\n';
        }
        big[pos] = '\0';
    }
    write_file_mode(WG_CONF_FILE, big, strlen(big), 0600);
    wg_editor_close(&wg);
    CHECK(wg_editor_open(&wg) == 0);
    CHECK(strcmp(wg.status, "CONFIG TOO LARGE") == 0);
    CHECK(wg.status_err == 1);
    CHECK(wg.editor_open == 0);
    wg_open(&wg);
    CHECK(strcmp(wg.status, "CONFIG TOO LARGE") == 0);
    CHECK(wg.status_err == 1);
    CHECK(wg.model.npeers == 0);
    CHECK(file_equals(WG_CONF_FILE, big, strlen(big)));

    /* 7b. missing config */
    unlink(WG_CONF_FILE);
    CHECK(wg_editor_open(&wg) == 0);
    CHECK(strcmp(wg.status, "CANNOT READ CONFIG") == 0);
    CHECK(wg.status_err == 1);
    CHECK(wg.editor_open == 0);
    wg_open(&wg);
    CHECK(strcmp(wg.status, "CANNOT READ CONFIG") == 0);
    CHECK(wg.status_err == 1);
    CHECK(wg.model.npeers == 0);

    /* 8. save while DOWN */
    fake_up = 0;
    tick(&wg, &t);
    CHECK(wg.up == 0);
    {
        const char *conf =
            "[Interface]\n"
            "Address = 10.6.0.1/24\n"
            "ListenPort = 443\n"
            "PrivateKey = SECRETKEY\n"
            "[Peer]\n"
            "# phone\n"
            "PublicKey = PHONEPUB\n"
            "AllowedIPs = 10.6.0.2/32\n";
        write_text(WG_CONF_FILE, conf);
    }
    CHECK(wg_editor_open(&wg) == 1);
    insert_str(&wg.ed, "# down\n");
    conf_before_len = read_text(WG_CONF_FILE, conf_before, sizeof conf_before);
    CHECK(conf_before_len > 0);
    log_clear();
    CHECK(wg_editor_save(&wg) == 1);
    settle(&wg, &t);
    CHECK(strcmp(wg.status, "SAVED (STARTS ON UP)") == 0);
    CHECK(wg.status_err == 0);
    CHECK(wg.ed.dirty == 0);
    CHECK(wg.editor_open == 1);
    CHECK(file_equals(WG_CONF_BAK, conf_before, (size_t)conf_before_len));
    n = read_text(WG_CONF_FILE, buf, sizeof buf);
    CHECK(n > 0 && strstr(buf, "# down\n") != NULL);
    CHECK(log_count("systemctl restart wg-quick@wgt0") == 0);
    log_read(buf, sizeof buf);
    wg.refresh_enabled = 1;
    tick(&wg, &t);
    CHECK(log_equals(buf));

    /* 9. external up flip with dirty editor and refresh */
    insert_str(&wg.ed, "# keep");
    CHECK(wg.ed.dirty == 1);
    {
        const char *dump =
            "wgt0 SECRETKEY PUBKEY 443 off\n"
            "wgt0 PHONEPUB (none) 198.51.100.5:51820 10.6.0.2/32 1700000000 2048 1024 off\n";
        write_text(DIR "/dump", dump);
    }
    log_clear();
    fake_up = 1;
    wg.refresh_enabled = 1;
    tick(&wg, &t);
    CHECK(wg.up == 1);
    CHECK(wg.model.npeers == 1);
    CHECK(strcmp(wg.model.peers[0].name, "phone") == 0);
    CHECK(wg_is_busy(&wg));
    settle(&wg, &t);
    CHECK(log_contains("wg show all dump"));
    CHECK(editor_contains(&wg.ed, "# keep"));
    CHECK(wg.ed.dirty == 1);
    CHECK(wg.editor_open == 1);
    CHECK(wg.model.npeers == 1);
    CHECK(strcmp(wg.model.peers[0].name, "phone") == 0);
    wg.refresh_enabled = 0;

    /* 10. toggle OFF while up */
    wg_editor_close(&wg);
    CHECK(wg.editor_open == 0);
    log_clear();
    CHECK(wg_toggle(&wg) == 1);
    settle(&wg, &t);
    CHECK(log_last_line_is("systemctl disable --now wg-quick@wgt0"));
    CHECK(wg.status_err == 0);
    fake_up = 0;
    tick(&wg, &t);
    CHECK(wg.up == 0);

    if (failures) {
        printf("wgctl_smoke: %d failure(s)\n", failures);
        return 1;
    }
    printf("wgctl_smoke OK\n");
    return 0;
}
