/*
 * raytest.c - Bryce/Y2K scene test for Pi Zero W (vc4 / GLES2).
 * Bright high-key raymarched SDF scene: mirror-chrome torus + floating fluid
 * metaball blobs, glossy reflective floor, bright sky/horizon environment.
 * Headless via GBM/EGL. Render one frame, read back, dump PPM.
 *
 * Build: gcc raytest.c -o raytest -lEGL -lGLESv2 -lgbm
 * Run:   ./raytest
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <gbm.h>
#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

#define SIZE 256
#ifndef EGL_PLATFORM_GBM_MESA
#define EGL_PLATFORM_GBM_MESA 0x3141
#endif

static const char *VS_SRC =
    "attribute vec2 pos;"
    "void main() { gl_Position = vec4(pos, 0.0, 1.0); }";

static const char *FS_SRC =
    "precision highp float;"
    "uniform float u_time;"
    "uniform vec2 u_res;"
    "float sdTorus(vec3 p, vec2 t) {"
    "  vec2 q = vec2(length(p.xz) - t.x, p.y);"
    "  return length(q) - t.y;"
    "}"
    "float sdSphere(vec3 p, float r) { return length(p) - r; }"
    "float smin(float a, float b, float k) {"
    "  float h = clamp(0.5 + 0.5*(b-a)/k, 0.0, 1.0);"
    "  return mix(b, a, h) - k*h*(1.0-h);"
    "}"
    "float map(vec3 p) {"
    "  float c = cos(u_time*0.5), s = sin(u_time*0.5);"
    "  vec3 rp = vec3(c*p.x + s*p.z, p.y, -s*p.x + c*p.z);"
    "  float d = sdTorus(rp, vec2(1.0, 0.35));"
    "  vec3 b1 = vec3(sin(u_time)*1.9, 0.9 + 0.3*cos(u_time*1.3), cos(u_time)*1.9);"
    "  d = smin(d, sdSphere(p - b1, 0.45), 0.35);"
    "  vec3 b2 = vec3(cos(u_time*0.8)*1.8, 0.2 + 0.5*sin(u_time*1.1), sin(u_time*0.6)*1.8);"
    "  d = smin(d, sdSphere(p - b2, 0.38), 0.35);"
    "  d = min(d, p.y + 1.0);"
    "  return d;"
    "}"
    "vec3 calcNormal(vec3 p) {"
    "  vec2 e = vec2(0.002, 0.0);"
    "  return normalize(vec3("
    "    map(p+e.xyy)-map(p-e.xyy),"
    "    map(p+e.yxy)-map(p-e.yxy),"
    "    map(p+e.yyx)-map(p-e.yyx)));"
    "}"
    "vec3 env(vec3 r) {"
    "  float h = r.y;"
    "  if (h > 0.0) {"
    "    return mix(vec3(1.0,0.75,0.45), vec3(0.35,0.75,1.0), clamp(h*1.4,0.0,1.0));"
    "  }"
    "  return mix(vec3(0.35,0.30,0.45), vec3(0.06,0.03,0.10), clamp(-h*2.0,0.0,1.0));"
    "}"
    "void main() {"
    "  vec2 uv = (gl_FragCoord.xy - 0.5*u_res) / u_res.y;"
    "  vec3 ro = vec3(0.0, 2.1, 4.8);"
    "  vec3 ta = vec3(0.0, -0.3, 0.0);"
    "  vec3 fw = normalize(ta - ro);"
    "  vec3 rt = normalize(cross(fw, vec3(0.0, 1.0, 0.0)));"
    "  vec3 up = cross(rt, fw);"
    "  vec3 rd = normalize(fw*1.2 + rt*uv.x + up*uv.y);"
    "  float t = 0.0;"
    "  bool hit = false;"
    "  for (int i = 0; i < 80; i++) {"
    "    vec3 p = ro + rd*t;"
    "    float d = map(p);"
    "    if (d < 0.002) { hit = true; break; }"
    "    t += d;"
    "    if (t > 25.0) break;"
    "  }"
    "  vec3 col;"
    "  if (hit) {"
    "    vec3 p = ro + rd*t;"
    "    vec3 n = calcNormal(p);"
    "    vec3 r = reflect(rd, n);"
    "    float fres = pow(1.0 - max(dot(n, -rd), 0.0), 2.5);"
    "    if (p.y < -0.99) {"
    "      col = env(r) * (0.55 + 0.45*fres);"
    "    } else {"
    "      col = env(r) * (0.80 + 0.20*fres);"
    "    }"
    "  } else {"
    "    col = env(rd);"
    "  }"
    "  gl_FragColor = vec4(col, 1.0);"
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
    if (fd < 0) { perror("open card0"); return 1; }
    struct gbm_device *gbm_dev = gbm_create_device(fd);
    if (!gbm_dev) { printf("FAIL: gbm_create_device\n"); return 1; }

    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplay =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = getPlatformDisplay(EGL_PLATFORM_GBM_MESA, (void *)gbm_dev, NULL);
    if (dpy == EGL_NO_DISPLAY) { printf("FAIL: getPlatformDisplay 0x%x\n", eglGetError()); return 1; }
    EGLint maj, min;
    if (!eglInitialize(dpy, &maj, &min)) { printf("FAIL: eglInitialize 0x%x\n", eglGetError()); return 1; }
    eglBindAPI(EGL_OPENGL_ES_API);

    EGLint ca[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                    EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    EGLConfig cfg; EGLint n = 0;
    if (!eglChooseConfig(dpy, ca, &cfg, 1, &n) || n == 0) { printf("FAIL: chooseConfig 0x%x\n", eglGetError()); return 1; }
    EGLint ctxa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxa);
    if (ctx == EGL_NO_CONTEXT) { printf("FAIL: ctx 0x%x\n", eglGetError()); return 1; }
    struct gbm_surface *gs = gbm_surface_create(gbm_dev, SIZE, SIZE, GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING);
    if (!gs) { printf("FAIL: gbm_surface_create\n"); return 1; }
    PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC createWinSurf =
        (PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC)eglGetProcAddress("eglCreatePlatformWindowSurfaceEXT");
    EGLSurface surf = createWinSurf(dpy, cfg, (void *)gs, NULL);
    if (surf == EGL_NO_SURFACE) { printf("FAIL: window surface 0x%x\n", eglGetError()); return 1; }
    if (!eglMakeCurrent(dpy, surf, surf, ctx)) { printf("FAIL: makeCurrent 0x%x\n", eglGetError()); return 1; }

    printf("GL_RENDERER = %s\n", glGetString(GL_RENDERER));

    GLuint vs = compile(GL_VERTEX_SHADER, VS_SRC);
    GLuint fs = compile(GL_FRAGMENT_SHADER, FS_SRC);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "pos");
    glLinkProgram(prog);
    GLint linked = 0; glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) { char log[1024]; glGetProgramInfoLog(prog, sizeof(log), NULL, log); printf("LINK FAIL: %s\n", log); return 1; }
    glUseProgram(prog);

    GLint u_time = glGetUniformLocation(prog, "u_time");
    GLint u_res = glGetUniformLocation(prog, "u_res");
    glUniform1f(u_time, 1.0f);
    glUniform2f(u_res, (float)SIZE, (float)SIZE);

    GLfloat verts[] = { -1, -1,  1, -1,  -1, 1,  1, 1 };
    GLuint vbo; glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)0);

    glViewport(0, 0, SIZE, SIZE);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    GLenum err = glGetError();
    if (err) printf("GL ERROR: 0x%x\n", err);

    static unsigned char px[SIZE * SIZE * 4];
    glReadPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE, px);
    FILE *f = fopen("/tmp/raytest.ppm", "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", SIZE, SIZE);
        for (int y = SIZE - 1; y >= 0; y--)
            for (int x = 0; x < SIZE; x++) {
                unsigned char *q = &px[(y * SIZE + x) * 4];
                fputc(q[0], f); fputc(q[1], f); fputc(q[2], f);
            }
        fclose(f);
        printf("Wrote /tmp/raytest.ppm\n");
    }
    int lit = 0;
    for (int i = 0; i < SIZE * SIZE; i++) {
        unsigned char *q = &px[i * 4];
        if (q[0] > 40 || q[1] > 40 || q[2] > 60) lit++;
    }
    printf("Lit coverage: %d / %d px (%.1f%%)\n", lit, SIZE * SIZE, 100.0 * lit / (SIZE * SIZE));

    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglTerminate(dpy); gbm_surface_destroy(gs); gbm_device_destroy(gbm_dev); close(fd);
    return 0;
}
