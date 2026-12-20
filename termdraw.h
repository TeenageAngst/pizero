/*
 * termdraw.h - GL renderer for the libvterm 80x24 grid on the TERMINAL cube.
 * Single shader / single dynamic VBO / one draw call per frame. Requires
 * compile()/linkP() from scene.c and term.h + ui.h to be included already.
 */
#ifndef TERMDRAW_H
#define TERMDRAW_H

#define TD_CX 2.8f
#define TD_CY 1.7f
#define TD_FRAME_Z 5.105f
#define TD_SCREEN_Z 5.11f
#define TD_TEXT_Z 5.12f
#define TD_FRAME_W 1.00f
#define TD_SCREEN_W 0.90f
#define TD_TEXT_W 0.86f
#define TD_ADV (TD_TEXT_W/(float)TERM_COLS)
#define TD_CELLH (TD_ADV*20.0f/12.0f)
#define TD_X0 (TD_CX-TD_TEXT_W*0.5f)
#define TD_YTOP (TD_CY+(float)TERM_ROWS*TD_CELLH*0.5f)
#define TD_VF ((((TERM_ROWS*TERM_COLS)*3)+64)*6*8)

static const char *TD_VS =
    "attribute vec3 aPos;attribute vec2 aUV;attribute vec3 aCol;"
    "uniform mat4 uProj,uView;varying vec2 vUv;varying vec3 vCol;"
    "void main(){vUv=aUV;vCol=aCol;gl_Position=uProj*uView*vec4(aPos,1.0);}";
static const char *TD_FS =
    "precision mediump float;uniform sampler2D uTex;varying vec2 vUv;varying vec3 vCol;"
    "void main(){vec4 c=(vUv.x<0.0)?vec4(1.0):texture2D(uTex,vUv);if(c.a<0.5)discard;gl_FragColor=vec4(vCol,1.0);}";

static GLuint td_prog = 0, td_vbo = 0, td_font = 0;
static GLint td_pU = -1, td_pV = -1, td_pT = -1;
static float td_v[TD_VF];
static int td_n = 0, td_dirty = 1, td_blink_on = 0;

/* one quad: (x0,y0) bottom-left, (x1,y1) top-right; UV top-left (u0,v0),
   bottom-right (u1,v1) - same orientation as ui_text. UV (-1,-1) = solid. */
static void td_emit(float x0, float y0, float x1, float y1, float z,
                    float u0, float v0, float u1, float v1,
                    float r, float g, float b)
{
    float *p;
    if (td_n + 48 > TD_VF) return;
    p = td_v + td_n;
    p[0] = x0; p[1] = y0; p[2] = z; p[3] = u0; p[4] = v1; p[5] = r; p[6] = g; p[7] = b;
    p[8] = x1; p[9] = y0; p[10] = z; p[11] = u1; p[12] = v1; p[13] = r; p[14] = g; p[15] = b;
    p[16] = x0; p[17] = y1; p[18] = z; p[19] = u0; p[20] = v0; p[21] = r; p[22] = g; p[23] = b;
    p[24] = x0; p[25] = y1; p[26] = z; p[27] = u0; p[28] = v0; p[29] = r; p[30] = g; p[31] = b;
    p[32] = x1; p[33] = y0; p[34] = z; p[35] = u1; p[36] = v1; p[37] = r; p[38] = g; p[39] = b;
    p[40] = x1; p[41] = y1; p[42] = z; p[43] = u1; p[44] = v0; p[45] = r; p[46] = g; p[47] = b;
    td_n += 48;
}

static int td_gi(uint32_t cp)
{
    if (cp >= 32 && cp <= 126) return (int)cp - 32;
    if (cp >= 0x2500 && cp <= 0x257F) return 95 + (int)(cp - 0x2500);
    if (cp >= 0x2580 && cp <= 0x259F) return 223 + (int)(cp - 0x2580);
    return -1;
}

static void td_resolve_colors(const VTermScreenCell *cell,
                              float *fr, float *fg, float *fb,
                              float *br, float *bg, float *bb)
{
    VTermColor f = cell->fg, k = cell->bg;
    float a, b, c, d, e, h;
    vterm_screen_convert_color_to_rgb(term_screen, &f);
    vterm_screen_convert_color_to_rgb(term_screen, &k);
    a = f.rgb.red / 255.0f; b = f.rgb.green / 255.0f; c = f.rgb.blue / 255.0f;
    d = k.rgb.red / 255.0f; e = k.rgb.green / 255.0f; h = k.rgb.blue / 255.0f;
    if (cell->attrs.reverse) {
        float t;
        t = a; a = d; d = t;
        t = b; b = e; e = t;
        t = c; c = h; h = t;
    }
    if (cell->attrs.bold) {
        a *= 1.25f; if (a > 1.0f) a = 1.0f;
        b *= 1.25f; if (b > 1.0f) b = 1.0f;
        c *= 1.25f; if (c > 1.0f) c = 1.0f;
    }
    *fr = a; *fg = b; *fb = c;
    *br = d; *bg = e; *bb = h;
}

static void td_glyph(float cx, float cy, uint32_t cp, float r, float g, float b)
{
    int gi, gx, gy;
    if (cp == 32) return;
    gi = td_gi(cp);
    if (gi < 0) return;
    gx = (gi % FONT_COLS) * FONT_CW;
    gy = (gi / FONT_COLS) * FONT_CH;
    td_emit(cx, cy, cx + TD_ADV, cy + TD_CELLH, TD_TEXT_Z,
            (float)gx / FONT_W, (float)gy / FONT_H,
            (float)(gx + FONT_CW) / FONT_W, (float)(gy + FONT_CH) / FONT_H,
            r, g, b);
}

static int td_rebuild(int blink_on)
{
    const float x0 = TD_X0, ytop = TD_YTOP, adv = TD_ADV, cellh = TD_CELLH;
    int row, col, crow, ccol, cvis, cshape;
    td_n = 0;

    /* 1. chrome frame + CRT screen backdrop */
    td_emit(TD_CX - TD_FRAME_W * 0.5f, TD_CY - TD_FRAME_W * 0.5f,
            TD_CX + TD_FRAME_W * 0.5f, TD_CY + TD_FRAME_W * 0.5f, TD_FRAME_Z,
            -1.0f, -1.0f, -1.0f, -1.0f, 0.78f, 0.81f, 0.87f);
    td_emit(TD_CX - TD_SCREEN_W * 0.5f, TD_CY - TD_SCREEN_W * 0.5f,
            TD_CX + TD_SCREEN_W * 0.5f, TD_CY + TD_SCREEN_W * 0.5f, TD_SCREEN_Z,
            -1.0f, -1.0f, -1.0f, -1.0f, 5.0f / 255.0f, 7.0f / 255.0f, 13.0f / 255.0f);

    /* 2. grid */
    for (row = 0; row < TERM_ROWS; row++) {
        for (col = 0; col < TERM_COLS; col++) {
            VTermScreenCell cell;
            VTermPos pos;
            float cx, cy, fr, fg, fb, br, bg, bb;
            pos.row = row;
            pos.col = col;
            if (!vterm_screen_get_cell(term_screen, pos, &cell)) continue;
            if (cell.width == 0) continue;
            cx = x0 + col * adv;
            cy = ytop - (row + 1) * cellh;
            td_resolve_colors(&cell, &fr, &fg, &fb, &br, &bg, &bb);
            if (!VTERM_COLOR_IS_DEFAULT_BG(&cell.bg) || cell.attrs.reverse)
                td_emit(cx, cy, cx + adv, cy + cellh, TD_TEXT_Z,
                        -1.0f, -1.0f, -1.0f, -1.0f, br, bg, bb);
            if (!cell.attrs.conceal)
                td_glyph(cx, cy, cell.chars[0], fr, fg, fb);
            if (cell.attrs.underline)
                td_emit(cx, cy, cx + adv, cy + cellh * 0.08f, TD_TEXT_Z,
                        -1.0f, -1.0f, -1.0f, -1.0f, fr, fg, fb);
        }
    }

    /* 3. cursor */
    term_cursor(&crow, &ccol, &cvis, &cshape);
    if (cvis && blink_on && crow >= 0 && crow < TERM_ROWS && ccol >= 0 && ccol < TERM_COLS) {
        VTermScreenCell cell;
        VTermPos pos;
        float cx, cy, fr, fg, fb, br, bg, bb;
        pos.row = crow;
        pos.col = ccol;
        if (vterm_screen_get_cell(term_screen, pos, &cell) && cell.width != 0) {
            cx = x0 + ccol * adv;
            cy = ytop - (crow + 1) * cellh;
            td_resolve_colors(&cell, &fr, &fg, &fb, &br, &bg, &bb);
            if (cshape == VTERM_PROP_CURSORSHAPE_BLOCK) {
                td_emit(cx, cy, cx + adv, cy + cellh, TD_TEXT_Z,
                        -1.0f, -1.0f, -1.0f, -1.0f, fr, fg, fb);
                if (!cell.attrs.conceal)
                    td_glyph(cx, cy, cell.chars[0], br, bg, bb);
            } else if (cshape == VTERM_PROP_CURSORSHAPE_UNDERLINE) {
                td_emit(cx, cy, cx + adv, cy + cellh * 0.08f, TD_TEXT_Z,
                        -1.0f, -1.0f, -1.0f, -1.0f, fr, fg, fb);
            } else if (cshape == VTERM_PROP_CURSORSHAPE_BAR_LEFT) {
                td_emit(cx, cy, cx + adv * 0.14f, cy + cellh, TD_TEXT_Z,
                        -1.0f, -1.0f, -1.0f, -1.0f, fr, fg, fb);
            }
        }
    }
    return td_n;
}

static void termdraw_init(GLuint fontTex)
{
    td_prog = linkP(TD_VS, TD_FS);
    td_pU = glGetUniformLocation(td_prog, "uProj");
    td_pV = glGetUniformLocation(td_prog, "uView");
    td_pT = glGetUniformLocation(td_prog, "uTex");
    glUseProgram(td_prog);
    glUniform1i(td_pT, 0);
    glGenBuffers(1, &td_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, td_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(td_v), NULL, GL_DYNAMIC_DRAW);
    td_font = fontTex;
    td_dirty = 1;
}

static void termdraw_draw(float *proj, float *view, double now)
{
    int blink_on = (fmod(now, 1.06) < 0.53) ? 1 : 0;
    int need = td_dirty || term_dirty || (blink_on != td_blink_on);
    if (!td_prog) return;
    if (need) {
        td_n = term_screen ? td_rebuild(blink_on) : 0;
        td_dirty = 0;
        term_dirty = 0;
        td_blink_on = blink_on;
        glBindBuffer(GL_ARRAY_BUFFER, td_vbo);
        if (td_n > 0)
            glBufferSubData(GL_ARRAY_BUFFER, 0, (size_t)td_n * sizeof(float), td_v);
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glUseProgram(td_prog);
    glUniformMatrix4fv(td_pU, 1, GL_FALSE, proj);
    glUniformMatrix4fv(td_pV, 1, GL_FALSE, view);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, td_font);
    glBindBuffer(GL_ARRAY_BUFFER, td_vbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, (void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 32, (void *)12);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 32, (void *)20);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    if (td_n > 0) glDrawArrays(GL_TRIANGLES, 0, td_n / 8);
    glDisableVertexAttribArray(2);
}

#endif
