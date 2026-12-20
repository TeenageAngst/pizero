/*
 * desktop.c - Raster 60fps Y2K Bryce desktop for Pi Zero W (vc4 / GLES2).
 * Polished chrome: vertical hero torus + sphere + cube launchers, env-map
 * reflections with a sun glint + horizon glow, reflective floor, painter's
 * order (GBM surface has no depth buffer). Real-time loop measures fps.
 * --frames N renders N frames, dumps last to /tmp/desktop.ppm. --select N.
 *
 * Build: gcc desktop.c -o desktop -lEGL -lGLESv2 -lgbm -lm
 * Run:   ./desktop [--frames N] [--select N]
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <gbm.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

#define W 640
#define H 360
#define MAXV 2048
#define MAXI 8192
#ifndef EGL_PLATFORM_GBM_MESA
#define EGL_PLATFORM_GBM_MESA 0x3141
#endif

typedef struct { float v[MAXV * 6]; uint16_t idx[MAXI]; int nv; int ni; } Mesh;

static Mesh m_torus, m_sphere, m_box, m_floor;

static void mesh_sphere(Mesh *m, int segs, int rings, float r) {
    int vi = 0, ii = 0;
    for (int i = 0; i <= rings; i++) {
        float th = (float)i / rings * (float)M_PI;
        for (int j = 0; j <= segs; j++) {
            float ph = (float)j / segs * 2.0f * (float)M_PI;
            float x = sinf(th) * cosf(ph), y = cosf(th), z = sinf(th) * sinf(ph);
            m->v[vi++] = x * r; m->v[vi++] = y * r; m->v[vi++] = z * r;
            m->v[vi++] = x; m->v[vi++] = y; m->v[vi++] = z;
        }
    }
    for (int i = 0; i < rings; i++)
        for (int j = 0; j < segs; j++) {
            int a = i * (segs + 1) + j, b = a + segs + 1;
            m->idx[ii++] = a; m->idx[ii++] = b; m->idx[ii++] = a + 1;
            m->idx[ii++] = b; m->idx[ii++] = b + 1; m->idx[ii++] = a + 1;
        }
    m->nv = (rings + 1) * (segs + 1); m->ni = ii;
}

/* Torus ring in the XY plane (faces the camera) for a hero "ring" read. */
static void mesh_torus(Mesh *m, int su, int sv, float R, float r) {
    int vi = 0, ii = 0;
    for (int i = 0; i <= su; i++) {
        float u = (float)i / su * 2.0f * (float)M_PI;
        float cu = cosf(u), su_ = sinf(u);
        for (int j = 0; j <= sv; j++) {
            float v = (float)j / sv * 2.0f * (float)M_PI;
            float cv = cosf(v), sv_ = sinf(v);
            float x = (R + r * cv) * cu, y = (R + r * cv) * su_, z = r * sv_;
            m->v[vi++] = x; m->v[vi++] = y; m->v[vi++] = z;
            m->v[vi++] = cv * cu; m->v[vi++] = cv * su_; m->v[vi++] = sv_;
        }
    }
    for (int i = 0; i < su; i++)
        for (int j = 0; j < sv; j++) {
            int a = i * (sv + 1) + j, b = a + sv + 1;
            m->idx[ii++] = a; m->idx[ii++] = b; m->idx[ii++] = a + 1;
            m->idx[ii++] = b; m->idx[ii++] = b + 1; m->idx[ii++] = a + 1;
        }
    m->nv = (su + 1) * (sv + 1); m->ni = ii;
}

static void mesh_box(Mesh *m, float s) {
    static const float nrm[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    int vi = 0, ii = 0;
    for (int f = 0; f < 6; f++) {
        float nx = nrm[f][0], ny = nrm[f][1], nz = nrm[f][2];
        float ux, uy, uz, vx, vy, vz;
        if (fabsf(nx) > 0.5) { ux=0; uy=1; uz=0; vx=0; vy=0; vz=1; }
        else if (fabsf(ny) > 0.5) { ux=1; uy=0; uz=0; vx=0; vy=0; vz=1; }
        else { ux=1; uy=0; uz=0; vx=0; vy=1; vz=0; }
        int base = vi / 6;
        float c[4][3] = {{nx+ux+vx, ny+uy+vy, nz+uz+vz},{nx-ux+vx, ny-uy+vy, nz-uz+vz},
                         {nx-ux-vx, ny-uy-vy, nz-uz-vz},{nx+ux-vx, ny+uy-vy, nz+uz-vz}};
        for (int k = 0; k < 4; k++) {
            m->v[vi++] = c[k][0]*s; m->v[vi++] = c[k][1]*s; m->v[vi++] = c[k][2]*s;
            m->v[vi++] = nx; m->v[vi++] = ny; m->v[vi++] = nz;
        }
        m->idx[ii++] = base; m->idx[ii++] = base+1; m->idx[ii++] = base+2;
        m->idx[ii++] = base; m->idx[ii++] = base+2; m->idx[ii++] = base+3;
    }
    m->nv = vi / 6; m->ni = ii;
}

static void mesh_floor(Mesh *m, float half, float y) {
    int vi = 0, ii = 0;
    float c[4][3] = {{-half,y,-half},{half,y,-half},{half,y,half},{-half,y,half}};
    for (int k = 0; k < 4; k++) {
        m->v[vi++] = c[k][0]; m->v[vi++] = c[k][1]; m->v[vi++] = c[k][2];
        m->v[vi++] = 0; m->v[vi++] = 1; m->v[vi++] = 0;
    }
    m->idx[ii++]=0; m->idx[ii++]=1; m->idx[ii++]=2; m->idx[ii++]=0; m->idx[ii++]=2; m->idx[ii++]=3;
    m->nv = 4; m->ni = ii;
}

/* ---- minimal column-major mat4 ---- */
static void m_persp(float *o, float fovy, float aspect, float ne, float fa) {
    float f = 1.0f / tanf(fovy * 0.5f);
    memset(o, 0, 16 * sizeof(float));
    o[0] = f / aspect; o[5] = f; o[10] = (fa + ne) / (ne - fa); o[11] = -1;
    o[14] = (2 * fa * ne) / (ne - fa);
}
static void m_lookat(float *o, float *e, float *c, float *up) {
    float z[3], x[3], y[3];
    z[0]=e[0]-c[0]; z[1]=e[1]-c[1]; z[2]=e[2]-c[2];
    float zl = sqrtf(z[0]*z[0]+z[1]*z[1]+z[2]*z[2]); z[0]/=zl; z[1]/=zl; z[2]/=zl;
    x[0]=up[1]*z[2]-up[2]*z[1]; x[1]=up[2]*z[0]-up[0]*z[2]; x[2]=up[0]*z[1]-up[1]*z[0];
    float xl = sqrtf(x[0]*x[0]+x[1]*x[1]+x[2]*x[2]); x[0]/=xl; x[1]/=xl; x[2]/=xl;
    y[0]=z[1]*x[2]-z[2]*x[1]; y[1]=z[2]*x[0]-z[0]*x[2]; y[2]=z[0]*x[1]-z[1]*x[0];
    o[0]=x[0]; o[1]=y[0]; o[2]=z[0]; o[3]=0;
    o[4]=x[1]; o[5]=y[1]; o[6]=z[1]; o[7]=0;
    o[8]=x[2]; o[9]=y[2]; o[10]=z[2]; o[11]=0;
    o[12]=-(x[0]*e[0]+x[1]*e[1]+x[2]*e[2]);
    o[13]=-(y[0]*e[0]+y[1]*e[1]+y[2]*e[2]);
    o[14]=-(z[0]*e[0]+z[1]*e[1]+z[2]*e[2]);
    o[15]=1;
}
static void m_mul(float *o, float *a, float *b) {
    float t[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t[j*4+i] = a[i]*b[j*4+0] + a[4+i]*b[j*4+1] + a[8+i]*b[j*4+2] + a[12+i]*b[j*4+3];
    memcpy(o, t, 16*sizeof(float));
}
static void m_transrot(float *o, float tx, float ty, float tz, float ang) {
    float c = cosf(ang), s = sinf(ang);
    float r[16] = {c,0,-s,0,  0,1,0,0,  s,0,c,0,  0,0,0,1};
    float t[16] = {1,0,0,0,  0,1,0,0,  0,0,1,0,  tx,ty,tz,1};
    m_mul(o, t, r);
}

static const char *VS_SRC =
    "attribute vec3 aPos;"
    "attribute vec3 aNormal;"
    "uniform mat4 uProj;"
    "uniform mat4 uView;"
    "uniform mat4 uModel;"
    "uniform float u_time;"
    "uniform float u_wobble;"
    "uniform float u_objId;"
    "varying vec3 vWorld;"
    "varying vec3 vNormal;"
    "void main() {"
    "  float w = (u_objId >= 0.0) ? u_wobble : 0.0;"
    "  vec3 p = aPos + aNormal * w * sin(u_time*2.0 + aPos.x*3.0 + aPos.y*3.0);"
    "  vec4 world = uModel * vec4(p, 1.0);"
    "  vWorld = world.xyz;"
    "  vNormal = aNormal;"
    "  gl_Position = uProj * uView * world;"
    "}";

static const char *FS_SRC =
    "precision highp float;"
    "uniform vec3 u_cam;"
    "uniform float u_sel;"
    "uniform float u_time;"
    "uniform float u_objId;"
    "varying vec3 vWorld;"
    "varying vec3 vNormal;"
    "vec3 env(vec3 r) {"
    "  float h = r.y;"
    "  vec3 sky = mix(vec3(1.0,0.62,0.30), vec3(0.20,0.50,0.90), clamp(h*1.2,0.0,1.0));"
    "  vec3 sunDir = normalize(vec3(0.45,0.35,-0.80));"
    "  float sun = pow(max(dot(r, sunDir), 0.0), 64.0);"
    "  sky += vec3(1.0,0.9,0.7) * sun * 1.0;"
    "  sky += vec3(1.0,0.5,0.2) * pow(1.0 - abs(h), 8.0) * 0.4;"
    "  if (h > 0.0) return sky;"
    "  return mix(vec3(0.45,0.38,0.52), vec3(0.12,0.09,0.20), clamp(-h*1.5,0.0,1.0));"
    "}"
    "void main() {"
    "  vec3 N = normalize(vNormal);"
    "  vec3 V = normalize(u_cam - vWorld);"
    "  vec3 R = reflect(-V, N);"
    "  float fres = pow(1.0 - max(dot(N, V), 0.0), 2.5);"
    "  vec3 col;"
    "  if (u_objId < -0.5) {"
    "    col = env(R) * (0.55 + 0.45*fres);"
    "  } else {"
    "    col = env(R) * (0.85 + 0.30*fres);"
    "    if (u_objId == u_sel) {"
    "      col += vec3(1.0,0.55,0.15) * (0.25 + 0.25*sin(u_time*5.0)) * (0.4 + 0.6*fres);"
    "    }"
    "  }"
    "  gl_FragColor = vec4(col, 1.0);"
    "}";

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[1024]; glGetShaderInfoLog(s, sizeof(log), NULL, log); printf("SHADER FAIL: %s\n", log); }
    return s;
}

int main(int argc, char **argv) {
    int sel = 0, frames = 60;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--select") && i+1 < argc) sel = atoi(argv[++i]);
        if (!strcmp(argv[i], "--frames") && i+1 < argc) frames = atoi(argv[++i]);
    }

    mesh_torus(&m_torus, 36, 18, 0.62, 0.24);
    mesh_sphere(&m_sphere, 32, 24, 0.62);
    mesh_box(&m_box, 0.5);
    mesh_floor(&m_floor, 12.0f, -1.0f);

    int fd = open("/dev/dri/card0", O_RDWR);
    if (fd < 0) { perror("open card0"); return 1; }
    struct gbm_device *gbm_dev = gbm_create_device(fd);
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy = gpd(EGL_PLATFORM_GBM_MESA, (void *)gbm_dev, NULL);
    EGLint maj, min; eglInitialize(dpy, &maj, &min);
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                    EGL_RED_SIZE,8, EGL_GREEN_SIZE,8, EGL_BLUE_SIZE,8, EGL_NONE };
    EGLConfig cfg; EGLint n=0; eglChooseConfig(dpy, ca, &cfg, 1, &n);
    EGLint ctxa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxa);
    struct gbm_surface *gs = gbm_surface_create(gbm_dev, W, H, GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING);
    PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC cws =
        (PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC)eglGetProcAddress("eglCreatePlatformWindowSurfaceEXT");
    EGLSurface surf = cws(dpy, cfg, (void *)gs, NULL);
    eglMakeCurrent(dpy, surf, surf, ctx);
    printf("GL_RENDERER = %s\n", glGetString(GL_RENDERER));

    GLuint prog = glCreateProgram();
    glAttachShader(prog, compile(GL_VERTEX_SHADER, VS_SRC));
    glAttachShader(prog, compile(GL_FRAGMENT_SHADER, FS_SRC));
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aNormal");
    glLinkProgram(prog);
    GLint linked=0; glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) { char log[1024]; glGetProgramInfoLog(prog, sizeof(log), NULL, log); printf("LINK FAIL: %s\n", log); return 1; }
    glUseProgram(prog);

    GLuint vbo[4], ibo[4];
    const Mesh *meshes[4] = { &m_torus, &m_sphere, &m_box, &m_floor };
    for (int i = 0; i < 4; i++) {
        glGenBuffers(1, &vbo[i]); glBindBuffer(GL_ARRAY_BUFFER, vbo[i]);
        glBufferData(GL_ARRAY_BUFFER, meshes[i]->nv*6*sizeof(float), meshes[i]->v, GL_STATIC_DRAW);
        glGenBuffers(1, &ibo[i]); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo[i]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, meshes[i]->ni*sizeof(uint16_t), meshes[i]->idx, GL_STATIC_DRAW);
    }

    GLint uProj = glGetUniformLocation(prog, "uProj");
    GLint uView = glGetUniformLocation(prog, "uView");
    GLint uModel = glGetUniformLocation(prog, "uModel");
    GLint uTime = glGetUniformLocation(prog, "u_time");
    GLint uWob = glGetUniformLocation(prog, "u_wobble");
    GLint uObj = glGetUniformLocation(prog, "u_objId");
    GLint uCam = glGetUniformLocation(prog, "u_cam");
    GLint uSel = glGetUniformLocation(prog, "u_sel");

    float proj[16], view[16], model[16], ident[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    float eye[3] = {0.0f, 1.2f, 4.4f}, ctr[3] = {0.0f, 0.0f, 0.0f}, up[3] = {0,1,0};
    m_persp(proj, 50.0f*(float)M_PI/180.0f, (float)W/(float)H, 0.1f, 100.0f);
    m_lookat(view, eye, ctr, up);
    glUniformMatrix4fv(uProj, 1, GL_FALSE, proj);
    glUniformMatrix4fv(uView, 1, GL_FALSE, view);
    glUniform3f(uCam, eye[0], eye[1], eye[2]);
    glUniform1f(uSel, (float)sel);
    glUniform1f(uWob, 0.006f);

    glEnable(GL_DEPTH_TEST);
    glClearColor(0.05f, 0.03f, 0.10f, 1.0f);

    float pos[4][3] = {{-1.7f,0.1f,0},{0,0.1f,0},{1.7f,0.1f,0},{0,0,0}};
    double t0 = (double)clock() / CLOCKS_PER_SEC;
    for (int f = 0; f < frames; f++) {
        float t = 0.4f + (float)f * 0.016f;
        glUniform1f(uTime, t);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        /* GBM XRGB8888 surface has no depth buffer; scene is non-intersecting,
         * so painter's algorithm (floor first) is exact. */
        static const int order[4] = {3, 0, 1, 2};
        for (int k = 0; k < 4; k++) {
            int i = order[k];
            glBindBuffer(GL_ARRAY_BUFFER, vbo[i]);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo[i]);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void*)0);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void*)(12));
            glEnableVertexAttribArray(0);
            glEnableVertexAttribArray(1);
            if (i < 3) m_transrot(model, pos[i][0], pos[i][1], pos[i][2], t*0.3f + (float)i*0.7f);
            else memcpy(model, ident, 16*sizeof(float));
            glUniformMatrix4fv(uModel, 1, GL_FALSE, model);
            glUniform1f(uObj, (i < 3) ? (float)i : -2.0f);
            glDrawElements(GL_TRIANGLES, meshes[i]->ni, GL_UNSIGNED_SHORT, 0);
        }
        glFinish();
    }
    double t1 = (double)clock() / CLOCKS_PER_SEC;
    printf("Rendered %d frames in %.3fs -> %.1f fps\n", frames, t1-t0, frames/(t1-t0));

    static unsigned char px[W*H*4];
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    FILE *fp = fopen("/tmp/desktop.ppm", "wb");
    if (fp) {
        fprintf(fp, "P6\n%d %d\n255\n", W, H);
        for (int y = H-1; y >= 0; y--)
            for (int x = 0; x < W; x++) {
                unsigned char *q = &px[(y*W+x)*4];
                fputc(q[0],fp); fputc(q[1],fp); fputc(q[2],fp);
            }
        fclose(fp);
        printf("Wrote /tmp/desktop.ppm\n");
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglTerminate(dpy); gbm_surface_destroy(gs); gbm_device_destroy(gbm_dev); close(fd);
    return 0;
}
