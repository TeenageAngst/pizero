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
