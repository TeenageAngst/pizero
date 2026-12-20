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

    /* Ctrl+C interrupts a long foreground command; marker "share" is not in
       the typed text, so it can only come from the shell executing ls. */
    if (term_open() != 0) { printf("FAIL reopen\n"); return 1; }
    pump_until(NULL, 300);
    type("sleep 30");
    press(KEY_ENTER);
    pump_until(NULL, 300);
    term_key(KEY_LEFTCTRL, 1);
    press(KEY_C);
    term_key(KEY_LEFTCTRL, 0);
    type("ls /usr");
    press(KEY_ENTER);
    if (!pump_until("share", 5000)) { printf("FAIL ctrl-c\n"); return 1; }

    /* Ctrl+D at an empty prompt exits the shell and marks the session dead. */
    term_key(KEY_LEFTCTRL, 1);
    press(KEY_D);
    term_key(KEY_LEFTCTRL, 0);
    if (!pump_until(NULL, 5000)) { printf("FAIL ctrl-d\n"); return 1; }
    printf("term_smoke OK\n");
    return 0;
}
