/*
 * keymap.h - pure US-QWERTY evdev -> terminal key translation.
 * Assumes KEY_* constants are defined by the includer (<linux/input.h> on the
 * Pi, tests/host_keycodes.h on the host). No libvterm dependency.
 */
#ifndef KEYMAP_H
#define KEYMAP_H
#include <stdint.h>

enum { KM_NONE = 0, KM_CHAR = 1, KM_KEY = 2 };
/* bit values intentionally equal VTERM_MOD_SHIFT/ALT/CTRL */
enum { KM_MOD_SHIFT = 1, KM_MOD_ALT = 2, KM_MOD_CTRL = 4 };

enum {
    KM_K_ENTER = 1, KM_K_TAB, KM_K_BACKSPACE, KM_K_ESCAPE,
    KM_K_UP, KM_K_DOWN, KM_K_LEFT, KM_K_RIGHT,
    KM_K_INS, KM_K_DEL, KM_K_HOME, KM_K_END, KM_K_PGUP, KM_K_PGDN,
    KM_K_F1, KM_K_F2, KM_K_F3, KM_K_F4, KM_K_F5, KM_K_F6,
    KM_K_F7, KM_K_F8, KM_K_F9, KM_K_F10, KM_K_F11, KM_K_F12
};

typedef struct { int shift, ctrl, alt; } KmState;
typedef struct { int kind; uint32_t ch; int key; int mods; } KmEvent;

static void km_init(KmState *st) {
    st->shift = 0;
    st->ctrl = 0;
    st->alt = 0;
}

static KmEvent km_translate(KmState *st, int code, int value) {
    static const struct { int code; unsigned char un, sh; } printable[] = {
        { KEY_GRAVE, '`', '~' },
        { KEY_1, '1', '!' }, { KEY_2, '2', '@' }, { KEY_3, '3', '#' },
        { KEY_4, '4', '$' }, { KEY_5, '5', '%' }, { KEY_6, '6', '^' },
        { KEY_7, '7', '&' }, { KEY_8, '8', '*' }, { KEY_9, '9', '(' },
        { KEY_0, '0', ')' },
        { KEY_MINUS, '-', '_' }, { KEY_EQUAL, '=', '+' },
        { KEY_LEFTBRACE, '[', '{' }, { KEY_RIGHTBRACE, ']', '}' },
        { KEY_BACKSLASH, '\\', '|' }, { KEY_SEMICOLON, ';', ':' },
        { KEY_APOSTROPHE, '\'', '"' }, { KEY_COMMA, ',', '<' },
        { KEY_DOT, '.', '>' }, { KEY_SLASH, '/', '?' },
        { KEY_SPACE, ' ', ' ' },
        { KEY_A, 'a', 'A' }, { KEY_B, 'b', 'B' }, { KEY_C, 'c', 'C' },
        { KEY_D, 'd', 'D' }, { KEY_E, 'e', 'E' }, { KEY_F, 'f', 'F' },
        { KEY_G, 'g', 'G' }, { KEY_H, 'h', 'H' }, { KEY_I, 'i', 'I' },
        { KEY_J, 'j', 'J' }, { KEY_K, 'k', 'K' }, { KEY_L, 'l', 'L' },
        { KEY_M, 'm', 'M' }, { KEY_N, 'n', 'N' }, { KEY_O, 'o', 'O' },
        { KEY_P, 'p', 'P' }, { KEY_Q, 'q', 'Q' }, { KEY_R, 'r', 'R' },
        { KEY_S, 's', 'S' }, { KEY_T, 't', 'T' }, { KEY_U, 'u', 'U' },
        { KEY_V, 'v', 'V' }, { KEY_W, 'w', 'W' }, { KEY_X, 'x', 'X' },
        { KEY_Y, 'y', 'Y' }, { KEY_Z, 'z', 'Z' },
        { KEY_KP0, '0', '0' }, { KEY_KP1, '1', '1' }, { KEY_KP2, '2', '2' },
        { KEY_KP3, '3', '3' }, { KEY_KP4, '4', '4' }, { KEY_KP5, '5', '5' },
        { KEY_KP6, '6', '6' }, { KEY_KP7, '7', '7' }, { KEY_KP8, '8', '8' },
        { KEY_KP9, '9', '9' }, { KEY_KPDOT, '.', '.' },
        { KEY_KPMINUS, '-', '-' }, { KEY_KPPLUS, '+', '+' },
        { KEY_KPASTERISK, '*', '*' }, { KEY_KPSLASH, '/', '/' },
    };
    static const struct { int code; int key; } special[] = {
        { KEY_ENTER, KM_K_ENTER }, { KEY_KPENTER, KM_K_ENTER },
        { KEY_TAB, KM_K_TAB }, { KEY_BACKSPACE, KM_K_BACKSPACE },
        { KEY_ESC, KM_K_ESCAPE },
        { KEY_UP, KM_K_UP }, { KEY_DOWN, KM_K_DOWN },
        { KEY_LEFT, KM_K_LEFT }, { KEY_RIGHT, KM_K_RIGHT },
        { KEY_HOME, KM_K_HOME }, { KEY_END, KM_K_END },
        { KEY_PAGEUP, KM_K_PGUP }, { KEY_PAGEDOWN, KM_K_PGDN },
        { KEY_INSERT, KM_K_INS }, { KEY_DELETE, KM_K_DEL },
        { KEY_F1, KM_K_F1 }, { KEY_F2, KM_K_F2 }, { KEY_F3, KM_K_F3 },
        { KEY_F4, KM_K_F4 }, { KEY_F5, KM_K_F5 }, { KEY_F6, KM_K_F6 },
        { KEY_F7, KM_K_F7 }, { KEY_F8, KM_K_F8 }, { KEY_F9, KM_K_F9 },
        { KEY_F10, KM_K_F10 }, { KEY_F11, KM_K_F11 }, { KEY_F12, KM_K_F12 },
    };
    KmEvent ev;
    int mods, i;

    ev.kind = KM_NONE; ev.ch = 0; ev.key = 0; ev.mods = 0;

    /* modifiers: value 1 sets, value 0 clears, value 2 (repeat) ignored */
    switch (code) {
    case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT:
        if (value == 1) st->shift = 1; else if (value == 0) st->shift = 0;
        return ev;
    case KEY_LEFTCTRL: case KEY_RIGHTCTRL:
        if (value == 1) st->ctrl = 1; else if (value == 0) st->ctrl = 0;
        return ev;
    case KEY_LEFTALT: case KEY_RIGHTALT:
        if (value == 1) st->alt = 1; else if (value == 0) st->alt = 0;
        return ev;
    default:
        break;
    }
    /* releases emit nothing; repeats (2) translate like presses */
    if (value != 1 && value != 2) return ev;

    mods = (st->shift ? KM_MOD_SHIFT : 0) | (st->ctrl ? KM_MOD_CTRL : 0) |
           (st->alt ? KM_MOD_ALT : 0);

    for (i = 0; i < (int)(sizeof printable / sizeof printable[0]); i++) {
        if (printable[i].code == code) {
            ev.kind = KM_CHAR;
            ev.ch = (uint32_t)(st->shift ? printable[i].sh : printable[i].un);
            ev.mods = mods;
            return ev;
        }
    }
    for (i = 0; i < (int)(sizeof special / sizeof special[0]); i++) {
        if (special[i].code == code) {
            ev.kind = KM_KEY;
            ev.key = special[i].key;
            ev.mods = mods;
            return ev;
        }
    }
    return ev;
}
#endif
