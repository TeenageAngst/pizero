/*
 * egltest.c - Headless EGL + GLES2 de-risk test for Raspberry Pi Zero W
 * GPU: Broadcom VideoCore IV (vc4 / v3d), OpenGL ES 2.0, KMS/DRM.
 *
 * Uses the GBM platform (the canonical headless KMS path on Pi):
 *   gbm_create_device(card0) -> eglGetPlatformDisplayEXT(EGL_PLATFORM_GBM_MESA)
 *   -> GBM surface -> GLES2 context -> shader gradient -> glReadPixels -> PPM.
 *
 * If this runs, KMS -> GBM -> EGL -> GLES2 -> vc4 -> shaders -> readback is
 * proven end to end, which is the exact pipeline the desktop will use.
 *
 * Build: gcc egltest.c -o egltest -lEGL -lGLESv2 -lgbm
 * Run:   ./egltest
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <gbm.h>
#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

#define SIZE 256

#ifndef EGL_PLATFORM_GBM_MESA
#define EGL_PLATFORM_GBM_MESA 0x3141
#endif

static const char *VS_SRC =
    "attribute vec2 pos;"
    "void main() { gl_Position = vec4(pos, 0.0, 1.0); }";

static const char *FS_SRC =
    "precision mediump float;"
    "void main() {"
    "  vec2 uv = gl_FragCoord.xy / 256.0;"
    "  gl_FragColor = vec4(uv.x, uv.y, 0.5 + 0.5 * uv.x, 1.0);"
    "}";

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        printf("SHADER COMPILE FAIL: %s\n", log);
    }
    return s;
}

int main(void) {
    int fd = open("/dev/dri/card0", O_RDWR);
    if (fd < 0) { perror("open /dev/dri/card0"); return 1; }
    printf("Opened /dev/dri/card0 (fd=%d)\n", fd);

    struct gbm_device *gbm_dev = gbm_create_device(fd);
    if (!gbm_dev) { printf("FAIL: gbm_create_device\n"); return 1; }
    printf("GBM device created\n");

    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplay =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (!getPlatformDisplay) { printf("FAIL: no eglGetPlatformDisplayEXT\n"); return 1; }

    EGLDisplay dpy = getPlatformDisplay(EGL_PLATFORM_GBM_MESA, (void *)gbm_dev, NULL);
    if (dpy == EGL_NO_DISPLAY) { printf("FAIL: getPlatformDisplay(GBM) 0x%x\n", eglGetError()); return 1; }

    EGLint maj, min;
    if (!eglInitialize(dpy, &maj, &min)) { printf("FAIL: eglInitialize 0x%x\n", eglGetError()); return 1; }
    printf("EGL %d.%d | vendor=%s | clientApis=%s\n", maj, min,
           eglQueryString(dpy, EGL_VENDOR), eglQueryString(dpy, EGL_CLIENT_APIS));
    const char *exts = eglQueryString(dpy, EGL_EXTENSIONS);
    printf("EGL_EXTENSIONS: %s\n", exts ? exts : "(none)");

    if (!eglBindAPI(EGL_OPENGL_ES_API)) { printf("FAIL: bindAPI 0x%x\n", eglGetError()); return 1; }

    EGLint ca[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg; EGLint n = 0;
    if (!eglChooseConfig(dpy, ca, &cfg, 1, &n) || n == 0) {
        printf("FAIL: chooseConfig 0x%x\n", eglGetError()); return 1;
    }

    EGLint ctxa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxa);
    if (ctx == EGL_NO_CONTEXT) { printf("FAIL: createContext 0x%x\n", eglGetError()); return 1; }

    struct gbm_surface *gs =
        gbm_surface_create(gbm_dev, SIZE, SIZE, GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING);
    if (!gs) { printf("FAIL: gbm_surface_create\n"); return 1; }

    PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC createWinSurf =
        (PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC)eglGetProcAddress("eglCreatePlatformWindowSurfaceEXT");
    if (!createWinSurf) { printf("FAIL: no eglCreatePlatformWindowSurfaceEXT\n"); return 1; }

    EGLSurface surf = createWinSurf(dpy, cfg, (void *)gs, NULL);
    if (surf == EGL_NO_SURFACE) { printf("FAIL: createPlatformWindowSurface 0x%x\n", eglGetError()); return 1; }

    if (!eglMakeCurrent(dpy, surf, surf, ctx)) { printf("FAIL: makeCurrent 0x%x\n", eglGetError()); return 1; }

    printf("GL_VENDOR      = %s\n", glGetString(GL_VENDOR));
    printf("GL_RENDERER    = %s\n", glGetString(GL_RENDERER));
    printf("GL_VERSION     = %s\n", glGetString(GL_VERSION));
    printf("GL_SL_VERSION  = %s\n", glGetString(GL_SHADING_LANGUAGE_VERSION));

    GLuint vs = compile(GL_VERTEX_SHADER, VS_SRC);
    GLuint fs = compile(GL_FRAGMENT_SHADER, FS_SRC);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "pos");
    glLinkProgram(prog);
    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        printf("LINK FAIL: %s\n", log);
        return 1;
    }
    glUseProgram(prog);

    GLfloat verts[] = { -1, -1,  1, -1,  -1, 1,  1, 1 };
    GLuint vbo;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)0);

    glViewport(0, 0, SIZE, SIZE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();

    GLenum err = glGetError();
    if (err) printf("GL ERROR after draw: 0x%x\n", err);

    static unsigned char px[SIZE * SIZE * 4];
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, px);

    printf("px(bottom-left    0,0) RGBA = %3d %3d %3d %3d\n",
           px[0], px[1], px[2], px[3]);
    printf("px(center       128,128) RGBA = %3d %3d %3d %3d\n",
           px[(128 * SIZE + 128) * 4], px[(128 * SIZE + 128) * 4 + 1],
           px[(128 * SIZE + 128) * 4 + 2], px[(128 * SIZE + 128) * 4 + 3]);
    printf("px(top-right    255,255) RGBA = %3d %3d %3d %3d\n",
           px[(255 * SIZE + 255) * 4], px[(255 * SIZE + 255) * 4 + 1],
           px[(255 * SIZE + 255) * 4 + 2], px[(255 * SIZE + 255) * 4 + 3]);

    FILE *f = fopen("/tmp/egltest.ppm", "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", SIZE, SIZE);
        for (int y = SIZE - 1; y >= 0; y--) {
            for (int x = 0; x < SIZE; x++) {
                unsigned char *q = &px[(y * SIZE + x) * 4];
                fputc(q[0], f); fputc(q[1], f); fputc(q[2], f);
            }
        }
        fclose(f);
        printf("Wrote /tmp/egltest.ppm\n");
    } else {
        perror("fopen /tmp/egltest.ppm");
    }

    int tr_r = px[(255 * SIZE + 255) * 4];
    int bl_b = px[(0 * SIZE + 0) * 4 + 2];
    printf("RESULT: %s\n",
           (tr_r > 128 && bl_b > 64) ? "GL RENDER OK (gradient verified)"
                                     : "UNEXPECTED PIXELS - inspect above");

    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglTerminate(dpy);
    gbm_surface_destroy(gs);
    gbm_device_destroy(gbm_dev);
    close(fd);
    return 0;
}
