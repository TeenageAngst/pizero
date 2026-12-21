/*
 * scene.c - Bryce/Y2K desktop for Pi Zero W (vc4 / GLES2 raster). FAST build.
 * Speed strategy (console-style): the expensive sky/clouds/sun are BAKED once
 * on the CPU into an equirect texture; sky, chrome, crystal and water all do a
 * single texture fetch per fragment instead of a per-pixel noise loop. Only
 * marble/rock objects keep a cheap 2-octave fbm. No framebuffer post chain
 * (that was the old blob source); grade is applied per-fragment.
 * Live: KMS page-flip scanout (--scanout) + /dev/input keyboard selectors.
 *
 * Build (desktop 1080p): gcc -I/usr/include/libdrm -DW=1920 -DH=1080 scene.c -o scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm
 * Run: --scanout --nosetcrtc borrows fbcon's active CRTC/plane and presents via
 * SetPlane (plane-only atomic: no modeset, format change RG16->XR24 allowed).
 * Plain --scanout does drmModeSetCrtc, which on kernel 6.18+rpt parks the HDMI
 * pixel clock (tmds_char_rate collapses) - do not use while fbcon owns the CRTC.
 * Build (quick offscreen test): same without -D flags (640x360 defaults)
 * Run:   ./scene [--frames N] [--select N] [--scanout]
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <gbm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include "labels_data.h"
#include "ui.h"
#include "term.h"

#ifndef W
#define W 640
#endif
#ifndef H
#define H 360
#endif
#define MAXV 12288
#define MAXI 12288
#define ENVW 512
#define ENVH 256
#ifndef EGL_PLATFORM_GBM_MESA
#define EGL_PLATFORM_GBM_MESA 0x3141
#endif

typedef struct { float v[MAXV*6]; uint16_t idx[MAXI]; int nv; int ni; } Mesh;
static Mesh m_pyr, m_orb, m_orbS, m_water, m_box, m_torus, m_col, m_stat, m_wire;

/* A4: the builders above write into fixed MAXV/MAXI arrays and index with uint16_t,
   and the Mesh objects are adjacent in BSS - so any segment bump overflows silently
   into the next mesh instead of failing. Guard every emitted primitive and stop;
   mesh_check() then reports the result at startup rather than at draw time.
   VROOM allows 36 floats (6 verts x 6 floats), the most any one iteration writes. */
#define VROOM(vi)  ((vi)+36<=(MAXV*6))
#define IROOM(ii)  ((ii)+6<=(MAXI))
/* Tripwire: set when any builder hits a capacity guard, so mesh_check() can fail
   loudly at startup instead of drawing a silently truncated mesh. */
static int mesh_trunc=0;

/* ---- CPU-side bake of the environment (sky+clouds+sun+ground) ---- */
static float cfr(float x){return x-floorf(x);}
static float chash(float x,float y){return cfr(sinf(x*127.1f+y*311.7f)*43758.5453f);}
static float cvn(float x,float y){
    float ix=floorf(x),iy=floorf(y),fx=x-ix,fy=y-iy;
    fx=fx*fx*(3-2*fx);fy=fy*fy*(3-2*fy);
    float a=chash(ix,iy),b=chash(ix+1,iy),c=chash(ix,iy+1),d=chash(ix+1,iy+1);
    return (a+(b-a)*fx)+((c+(d-c)*fx)-(a+(b-a)*fx))*fy;
}
static float cfbm(float x,float y){float a=0.5f,s=0;for(int i=0;i<3;i++){s+=a*cvn(x,y);x*=2.03f;y*=2.03f;a*=0.5f;}return s;}
static float csm(float a,float b,float x){float t=(x-a)/(b-a);if(t<0)t=0;if(t>1)t=1;return t*t*(3-2*t);}
static float ccl(float x,float a,float b){return x<a?a:(x>b?b:x);}
static unsigned char*bake_env(int sil){
    unsigned char*img=malloc(ENVW*ENVH*4);
    float s0=0.45f,s1=0.30f,s2=-0.80f,sl=sqrtf(s0*s0+s1*s1+s2*s2);s0/=sl;s1/=sl;s2/=sl;
    for(int j=0;j<ENVH;j++){
        float v=(j+0.5f)/ENVH,phi=(v-0.5f)*(float)M_PI,cp=cosf(phi),sp=sinf(phi);
        for(int i=0;i<ENVW;i++){
            float u=(i+0.5f)/ENVW,th=(u-0.5f)*2*(float)M_PI;
            float dx=cp*cosf(th),dy=sp,dz=cp*sinf(th),h=dy,r,g,b;
            float t=ccl(h*1.25f,0,1);
            r=1.0f+(0.06f-1.0f)*t;g=0.45f+(0.22f-0.45f)*t;b=0.15f+(0.75f-0.15f)*t;
            float vt=ccl(h-0.35f,0,1)*0.7f;
            r+=(0.25f-r)*vt;g+=(0.30f-g)*vt;b+=(0.62f-b)*vt;
            float hz=powf(1.0f-fabsf(h),8.0f)*0.35f;r+=hz;g+=0.5f*hz;b+=0.2f*hz;
            float sd=ccl(dx*s0+dy*s1+dz*s2,0,1);
            float disc=powf(sd,600.0f)*2.2f,halo=powf(sd,6.0f)*0.9f;
            r+=disc+halo;g+=0.85f*disc+0.55f*halo;b+=0.6f*disc+0.22f*halo;
            float band=expf(-(h-0.10f)*(h-0.10f)*30.0f)*0.4f;r+=band;g+=0.95f*band;b+=0.9f*band;
            if(h>0.0f){
                float cx=dx/(h+0.12f)*0.5f,cz=dz/(h+0.12f)*0.5f;
                float c=csm(0.44f,0.60f,cfbm(cx*2.2f,cz*2.2f));
                float c2=csm(0.48f,0.68f,cfbm(cx*3.6f+7.0f,cz*3.6f+7.0f));
                float k=c*0.92f*ccl(h*4.0f,0,1);
                r+=(1.0f-r)*k;g+=(0.93f-g)*k;b+=(0.88f-b)*k;
                float k2=c2*0.45f*ccl(h*3.0f,0,1);
                r+=(1.0f-r)*k2;g+=(0.88f-g)*k2;b+=(0.82f-b)*k2;
            }else{
                float gt=ccl(-h*2.0f,0,1);
                r=0.30f+(0.03f-0.30f)*gt;g=0.26f+(0.04f-0.26f)*gt;b=0.30f+(0.08f-0.30f)*gt;
            }
            /* static scene silhouettes at their horizon azimuths: the camera
               never moves, so baked probes stay consistent and chrome surfaces
               reflect the surroundings for free */
            if(sil){
                static const float OB[6][7]={
                    /* th     h     wth   wh    r    g    b */
                    { 2.12f,0.10f,0.10f,0.16f,0.92f,0.93f,0.95f}, /* column L  */
                    { 1.57f,0.02f,0.09f,0.10f,0.85f,0.45f,0.15f}, /* copper orb */
                    { 1.02f,0.06f,0.10f,0.12f,0.30f,0.30f,0.36f}, /* cube       */
                    {-1.35f,0.12f,0.12f,0.18f,0.90f,0.91f,0.94f}, /* statue     */
                    {-1.57f,0.05f,0.35f,0.08f,0.80f,0.85f,0.90f}, /* staircase  */
                    { 0.00f,0.03f,0.20f,0.06f,0.55f,0.62f,0.70f}};/* water band */
                for(int ob=0;ob<6;ob++){
                    float dth=th-OB[ob][0];
                    if(dth>M_PI)dth-=2*(float)M_PI;if(dth<-M_PI)dth+=2*(float)M_PI;
                    float a=dth/OB[ob][2],b2=(h-OB[ob][1])/OB[ob][3];
                    float w=expf(-(a*a+b2*b2))*0.85f;
                    r+=(OB[ob][4]-r)*w;g+=(OB[ob][5]-g)*w;b+=(OB[ob][6]-b)*w;
                }
            }
            unsigned char*o=&img[(j*ENVW+i)*4];
            o[0]=(unsigned char)(ccl(r,0,1)*255);o[1]=(unsigned char)(ccl(g,0,1)*255);
            o[2]=(unsigned char)(ccl(b,0,1)*255);o[3]=255;
        }
    }
    return img;
}

/* T6: CPU-bake a cubemap from an equirect env image so fragment lookups
   become hardware textureCube instead of per-pixel atan/asin. Same UV
   formula as the shader's envS(), same row convention as bake_env (row 0 =
   v=0 = bottom). Bilinear; U wraps, V clamps. Note: -ffast-math makes this
   bake's float behavior build-dependent - note it in A/B comparisons. */
static void eq_sample(const unsigned char*eq,int eqw,int eqh,float u,float v,unsigned char*out4){
    float x=u*(float)eqw-0.5f,y=v*(float)eqh-0.5f;
    int i0=(int)floorf(x),j0=(int)floorf(y);
    float fx=x-(float)i0,fy=y-(float)j0;
    i0%=eqw;if(i0<0)i0+=eqw;int i1=(i0+1)%eqw;
    j0=j0<0?0:(j0>eqh-1?eqh-1:j0);int j1=j0+1>eqh-1?eqh-1:j0+1;
    for(int c=0;c<4;c++){
        float p00=eq[((size_t)j0*eqw+i0)*4+c],p10=eq[((size_t)j0*eqw+i1)*4+c];
        float p01=eq[((size_t)j1*eqw+i0)*4+c],p11=eq[((size_t)j1*eqw+i1)*4+c];
        float a=p00+(p10-p00)*fx,b=p01+(p11-p01)*fx;
        out4[c]=(unsigned char)ccl(a+(b-a)*fy,0,255);
    }
}
static void bake_cubemap(const unsigned char*eq,int eqw,int eqh,int face,GLuint*out){
    static const GLenum FT[6]={GL_TEXTURE_CUBE_MAP_POSITIVE_X,GL_TEXTURE_CUBE_MAP_NEGATIVE_X,
        GL_TEXTURE_CUBE_MAP_POSITIVE_Y,GL_TEXTURE_CUBE_MAP_NEGATIVE_Y,
        GL_TEXTURE_CUBE_MAP_POSITIVE_Z,GL_TEXTURE_CUBE_MAP_NEGATIVE_Z};
    unsigned char*fb=malloc((size_t)face*face*4);
    glGenTextures(1,out);glBindTexture(GL_TEXTURE_CUBE_MAP,*out);
    for(int f=0;f<6;f++){
        for(int y=0;y<face;y++)for(int x=0;x<face;x++){
            /* face-direction table per PERF_PLAN step 4 (GL cube-map convention) */
            float s=2.0f*(x+0.5f)/face-1.0f,t=2.0f*(y+0.5f)/face-1.0f;
            float dx,dy,dz;
            switch(f){
            case 0:dx= 1;dy=-t;dz=-s;break;
            case 1:dx=-1;dy=-t;dz= s;break;
            case 2:dx= s;dy= 1;dz= t;break;
            case 3:dx= s;dy=-1;dz=-t;break;
            case 4:dx= s;dy=-t;dz= 1;break;
            default:dx=-s;dy=-t;dz=-1;break;
            }
            float il=1.0f/sqrtf(dx*dx+dy*dy+dz*dz);dx*=il;dy*=il;dz*=il;
            float u=atan2f(dz,dx)/6.2831853f+0.5f;
            float v=asin(ccl(dy,-1.0f,1.0f))/3.1415926f+0.5f;
            eq_sample(eq,eqw,eqh,u,v,&fb[((size_t)y*face+x)*4]);
        }
        glTexImage2D(FT[f],0,GL_RGBA,face,face,0,GL_RGBA,GL_UNSIGNED_BYTE,fb);
    }
    free(fb);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
}

static unsigned char*bake_marble(void){
    unsigned char*img=malloc(64*64*4);
    for(int j=0;j<64;j++)for(int i=0;i<64;i++){
        float x=(float)i/64*8,y=(float)j/64*8;
        float v=cfbm(x*0.9,y*0.9);
        float vein=csm(0.35f,0.65f,cfbm(x*0.35f+v*1.2,y*0.35f+v*1.2));
        float g=0.90f+0.10f*v;
        float r=g+(0.48f-g)*vein*0.5f,gg=g+(0.53f-g)*vein*0.5f,b=g+(0.72f-g)*vein*0.5f;
        unsigned char*o=&img[(j*64+i)*4];
        o[0]=(unsigned char)(ccl(r,0,1)*255);o[1]=(unsigned char)(ccl(gg,0,1)*255);
        o[2]=(unsigned char)(ccl(b,0,1)*255);o[3]=255;
    }
    return img;
}

/* ---- meshes ---- */
static void mesh_pyramid(Mesh*m,float half,float h){int vi=0,ii=0;
    float b[4][3]={{-half,0,-half},{half,0,-half},{half,0,half},{-half,0,half}};float ap[3]={0,h,0};
    for(int f=0;f<4;f++){if(!VROOM(vi)||!IROOM(ii)){mesh_trunc=1;break;}
        float*a=b[f],*c=b[(f+1)%4];
        float e1[3]={c[0]-a[0],c[1]-a[1],c[2]-a[2]},e2[3]={ap[0]-a[0],ap[1]-a[1],ap[2]-a[2]};
        float nx=e1[2]*e2[1]-e1[1]*e2[2],ny=e1[0]*e2[2]-e1[2]*e2[0],nz=e1[1]*e2[0]-e1[0]*e2[1];
        float nl=sqrtf(nx*nx+ny*ny+nz*nz);nx/=nl;ny/=nl;nz/=nl;int base=vi/6;float*tri[3]={a,ap,c};
        for(int k=0;k<3;k++){m->v[vi++]=tri[k][0];m->v[vi++]=tri[k][1];m->v[vi++]=tri[k][2];
                             m->v[vi++]=nx;m->v[vi++]=ny;m->v[vi++]=nz;}
        m->idx[ii++]=base;m->idx[ii++]=base+1;m->idx[ii++]=base+2;}
    m->nv=vi/6;m->ni=ii;}
static void mesh_sphere(Mesh*m,int segs,int rings,float r){int vi=0,ii=0;
    for(int i=0;i<rings;i++)for(int j=0;j<segs;j++){if(!VROOM(vi)||!IROOM(ii)){mesh_trunc=1;break;}
        float t0=(float)i/rings*(float)M_PI,t1=(float)(i+1)/rings*(float)M_PI;
        float p0=(float)j/segs*2*(float)M_PI,p1=(float)(j+1)/segs*2*(float)M_PI;
        float v[4][3];
        v[0][0]=sinf(t0)*cosf(p0)*r;v[0][1]=cosf(t0)*r;v[0][2]=sinf(t0)*sinf(p0)*r;
        v[1][0]=sinf(t0)*cosf(p1)*r;v[1][1]=cosf(t0)*r;v[1][2]=sinf(t0)*sinf(p1)*r;
        v[2][0]=sinf(t1)*cosf(p0)*r;v[2][1]=cosf(t1)*r;v[2][2]=sinf(t1)*sinf(p0)*r;
        v[3][0]=sinf(t1)*cosf(p1)*r;v[3][1]=cosf(t1)*r;v[3][2]=sinf(t1)*sinf(p1)*r;
        float e1[3]={v[1][0]-v[0][0],v[1][1]-v[0][1],v[1][2]-v[0][2]};
        float e2[3]={v[2][0]-v[0][0],v[2][1]-v[0][1],v[2][2]-v[0][2]};
        float nx=e1[1]*e2[2]-e1[2]*e2[1],ny=e1[2]*e2[0]-e1[0]*e2[2],nz=e1[0]*e2[1]-e1[1]*e2[0];
        float nl=sqrtf(nx*nx+ny*ny+nz*nz)+1e-9f;nx/=nl;ny/=nl;nz/=nl;
        int base=vi/6;
        float*tv[6]={v[0],v[2],v[1],v[1],v[2],v[3]};
        for(int k=0;k<6;k++){m->v[vi++]=tv[k][0];m->v[vi++]=tv[k][1];m->v[vi++]=tv[k][2];
                             m->v[vi++]=nx;m->v[vi++]=ny;m->v[vi++]=nz;}
        /* T7: audit found these inward-wound (normal e1xe2 is outward-facing,
           winding e1xe2's reverse); swap so culling keeps the outside faces */
        m->idx[ii++]=base;m->idx[ii++]=base+2;m->idx[ii++]=base+1;
        m->idx[ii++]=base+3;m->idx[ii++]=base+5;m->idx[ii++]=base+4;}
    m->nv=vi/6;m->ni=ii;}
static void mesh_water(Mesh*m,int n,float size){int vi=0;float step=size/(float)n;unsigned seed=1;
    for(int i=0;i<n;i++)for(int j=0;j<n;j++){if(!VROOM(vi)){mesh_trunc=1;break;}
        float x0=-size/2+j*step,z0=-size/2+i*step,x1=x0+step,z1=z0+step;
        float tr[6][3]={{x0,0,z0},{x0,0,z1},{x1,0,z0},{x1,0,z0},{x0,0,z1},{x1,0,z1}};
        for(int k=0;k<6;k++){seed=seed*1103515245u+12345u;float s=(float)((seed>>16)&0x7fff)/32767.0f;
            m->v[vi++]=tr[k][0];m->v[vi++]=0;m->v[vi++]=tr[k][2];m->v[vi++]=s;m->v[vi++]=0;m->v[vi++]=0;}}
    m->nv=vi/6;m->ni=0;}
static void mesh_box(Mesh*m,float s){static const float nr[6][3]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    int vi=0,ii=0;
    for(int f=0;f<6;f++){if(!VROOM(vi)||!IROOM(ii)){mesh_trunc=1;break;}
        float nx=nr[f][0],ny=nr[f][1],nz=nr[f][2],ux,uy,uz,vx,vy,vz;
        if(fabsf(nx)>0.5){ux=0;uy=1;uz=0;vx=0;vy=0;vz=1;}
        else if(fabsf(ny)>0.5){ux=1;uy=0;uz=0;vx=0;vy=0;vz=1;}
        else{ux=1;uy=0;uz=0;vx=0;vy=1;vz=0;}
        int base=vi/6;
        float c[4][3]={{nx+ux+vx,ny+uy+vy,nz+uz+vz},{nx-ux+vx,ny-uy+vy,nz-uz+vz},
                       {nx-ux-vx,ny-uy-vy,nz-uz-vz},{nx+ux-vx,ny+uy-vy,nz+uz-vz}};
        for(int k=0;k<4;k++){m->v[vi++]=c[k][0]*s;m->v[vi++]=c[k][1]*s;m->v[vi++]=c[k][2]*s;
                             m->v[vi++]=nx;m->v[vi++]=ny;m->v[vi++]=nz;}
        /* T7: audit found the two triangles of every face wound OPPOSITE to
           each other, and half the faces inward overall. Compute u x v vs the
           face normal and emit consistently outward for any face. */
        float wx=uy*vz-uz*vy,wy=uz*vx-ux*vz,wz=ux*vy-uy*vx;
        if(wx*nx+wy*ny+wz*nz>=0){
            m->idx[ii++]=base;m->idx[ii++]=base+1;m->idx[ii++]=base+2;
            m->idx[ii++]=base;m->idx[ii++]=base+2;m->idx[ii++]=base+3;
        }else{
            m->idx[ii++]=base;m->idx[ii++]=base+2;m->idx[ii++]=base+1;
            m->idx[ii++]=base;m->idx[ii++]=base+3;m->idx[ii++]=base+2;
        }}
    m->nv=vi/6;m->ni=ii;}
static void mesh_torus(Mesh*m,int su,int sv,float R,float r){int vi=0,ii=0;
    for(int i=0;i<=su;i++){if(!VROOM(vi)){mesh_trunc=1;break;}
        float u=(float)i/su*2*(float)M_PI,cu=cosf(u),su_=sinf(u);
        for(int j=0;j<=sv;j++){float v=(float)j/sv*2*(float)M_PI,cv=cosf(v),sv_=sinf(v);
            m->v[vi++]=(R+r*cv)*cu;m->v[vi++]=(R+r*cv)*su_;m->v[vi++]=r*sv_;
            m->v[vi++]=cv*cu;m->v[vi++]=cv*su_;m->v[vi++]=sv_;}}
    for(int i=0;i<su;i++)for(int j=0;j<sv;j++){if(!IROOM(ii)){mesh_trunc=1;break;}
        int a=i*(sv+1)+j,b=a+sv+1;
        m->idx[ii++]=a;m->idx[ii++]=b;m->idx[ii++]=a+1;m->idx[ii++]=b;m->idx[ii++]=b+1;m->idx[ii++]=a+1;}
    m->nv=vi/6;m->ni=ii;}/* was (su+1)*(sv+1): reported a full count even if the guard truncated */
static void mesh_lathe(Mesh*m,const float*prof,int np,int segs){int vi=0,ii=0;
    /* A1: np is a POINT count (each point is 2 floats), not a byte count. Callers
       that passed sizeof()/2 read far past the profile into adjacent rodata. */
    if(!m||!prof||np<2||segs<1){fprintf(stderr,"mesh_lathe: bad args m=%p prof=%p np=%d segs=%d\n",(void*)m,(const void*)prof,np,segs);mesh_trunc=1;return;}
    for(int i=0;i<np-1;i++)for(int j=0;j<segs;j++){if(!VROOM(vi)||!IROOM(ii)){mesh_trunc=1;break;}
        float a0=prof[i*2],y0=prof[i*2+1],a1=prof[i*2+2],y1=prof[i*2+3];
        float p0=(float)j/segs*2*(float)M_PI,p1=(float)(j+1)/segs*2*(float)M_PI;
        float c0=cosf(p0),s0=sinf(p0),c1=cosf(p1),s1=sinf(p1);
        float v0[3]={a0*c0,y0,a0*s0},v1[3]={a0*c1,y0,a0*s1},v2[3]={a1*c0,y1,a1*s0},v3[3]={a1*c1,y1,a1*s1};
        float e1[3]={v1[0]-v0[0],v1[1]-v0[1],v1[2]-v0[2]};
        float e2[3]={v2[0]-v0[0],v2[1]-v0[1],v2[2]-v0[2]};
        float nx=e2[1]*e1[2]-e2[2]*e1[1],ny=e2[2]*e1[0]-e2[0]*e1[2],nz=e2[0]*e1[1]-e2[1]*e1[0];
        float nl=sqrtf(nx*nx+ny*ny+nz*nz)+1e-9f;nx/=nl;ny/=nl;nz/=nl;
        int base=vi/6;
        float*tv[6]={v0,v1,v2,v1,v3,v2};
        for(int k=0;k<6;k++){m->v[vi++]=tv[k][0];m->v[vi++]=tv[k][1];m->v[vi++]=tv[k][2];
                             m->v[vi++]=nx;m->v[vi++]=ny;m->v[vi++]=nz;}
        /* T7: inward-wound like the sphere; swap both triangles */
        m->idx[ii++]=base;m->idx[ii++]=base+2;m->idx[ii++]=base+1;
        m->idx[ii++]=base+3;m->idx[ii++]=base+5;m->idx[ii++]=base+4;}
    m->nv=vi/6;m->ni=ii;}
static void mesh_wire(Mesh*m,int su,int sv,float R,float r){int vi=0;
    for(int i=0;i<su;i++){if(!VROOM(vi)){mesh_trunc=1;break;}
        float u0=(float)i/su*2*(float)M_PI,u1=(float)(i+1)/su*2*(float)M_PI;
        for(int j=0;j<sv;j++){float v0=(float)j/sv*2*(float)M_PI,v1=(float)(j+1)/sv*2*(float)M_PI;
            float uv[4][2]={{u0,v0},{u0,v1},{u1,v0},{u1,v1}},pt[4][3];
            for(int k=0;k<4;k++){float cu=cosf(uv[k][0]),su_=sinf(uv[k][0]),cv=cosf(uv[k][1]),sv_=sinf(uv[k][1]);
                pt[k][0]=(R+r*cv)*cu;pt[k][1]=r*sv_;pt[k][2]=(R+r*cv)*su_;}
            int seg[2][2]={{0,2},{0,1}};
            for(int k=0;k<2;k++)for(int e=0;e<2;e++){
                m->v[vi++]=pt[seg[k][e]][0];m->v[vi++]=pt[seg[k][e]][1];m->v[vi++]=pt[seg[k][e]][2];
                m->v[vi++]=0;m->v[vi++]=1;m->v[vi++]=0;}}}
    m->nv=vi/6;m->ni=0;}

/* A4: report every mesh at startup and fail loudly if a builder hit its capacity
   guard or produced nothing. Runs before any GL/DRM work, so a bad segment count
   is a startup error with a named mesh, not corrupt geometry at draw time. */
static int mesh_check(const char*tag,const Mesh*m){
    int ok=m->nv>0&&m->nv<=MAXV&&m->ni>=0&&m->ni<=MAXI;
    printf("mesh %-6s nv=%-6d ni=%-6d %s\n",tag,m->nv,m->ni,ok?"ok":"BAD");
    if(!ok)fprintf(stderr,"mesh_check: %s out of range (nv=%d ni=%d, caps MAXV=%d MAXI=%d)\n",
                   tag,m->nv,m->ni,MAXV,MAXI);
    return ok;
}

static void m_persp(float*o,float fovy,float asp,float ne,float fa){float f=1.0f/tanf(fovy*0.5f);memset(o,0,64);
    o[0]=f/asp;o[5]=f;o[10]=(fa+ne)/(ne-fa);o[11]=-1;o[14]=(2*fa*ne)/(ne-fa);}
static void m_lookat(float*o,float*e,float*c,float*up){float z[3],x[3],y[3];
    z[0]=e[0]-c[0];z[1]=e[1]-c[1];z[2]=e[2]-c[2];
    float zl=sqrtf(z[0]*z[0]+z[1]*z[1]+z[2]*z[2]);z[0]/=zl;z[1]/=zl;z[2]/=zl;
    x[0]=up[1]*z[2]-up[2]*z[1];x[1]=up[2]*z[0]-up[0]*z[2];x[2]=up[0]*z[1]-up[1]*z[0];
    float xl=sqrtf(x[0]*x[0]+x[1]*x[1]+x[2]*x[2]);x[0]/=xl;x[1]/=xl;x[2]/=xl;
    y[0]=z[1]*x[2]-z[2]*x[1];y[1]=z[2]*x[0]-z[0]*x[2];y[2]=z[0]*x[1]-z[1]*x[0];
    o[0]=x[0];o[1]=y[0];o[2]=z[0];o[3]=0;o[4]=x[1];o[5]=y[1];o[6]=z[1];o[7]=0;
    o[8]=x[2];o[9]=y[2];o[10]=z[2];o[11]=0;
    o[12]=-(x[0]*e[0]+x[1]*e[1]+x[2]*e[2]);o[13]=-(y[0]*e[0]+y[1]*e[1]+y[2]*e[2]);
    o[14]=-(z[0]*e[0]+z[1]*e[1]+z[2]*e[2]);o[15]=1;}
static void m_model(float*o,float tx,float ty,float tz,float ry,float rx,float sx,float sy,float sz){
    float c=cosf(ry),s=sinf(ry),cx=cosf(rx),sx_=sinf(rx);memset(o,0,64);
    o[0]=c;o[1]=0;o[2]=-s;o[4]=s*sx_;o[5]=cx;o[6]=c*sx_;o[8]=s*cx;o[9]=-sx_;o[10]=c*cx;
    o[0]*=sx;o[1]*=sx;o[2]*=sx;o[4]*=sy;o[5]*=sy;o[6]*=sy;o[8]*=sz;o[9]*=sz;o[10]*=sz;
    o[12]=tx;o[13]=ty;o[14]=tz;o[15]=1;}
static void m_mirror(float*o){o[1]=-o[1];o[5]=-o[5];o[9]=-o[9];o[13]=-o[13];}

#define NOISE2 \
    "float hash(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}\n" \
    "float vnoise(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);\n" \
    " return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+vec2(1,1)),f.x),f.y);}\n" \
    "float fbm(vec2 p){float a=0.5,s=0.0;for(int i=0;i<2;i++){s+=a*vnoise(p);p*=2.03;a*=0.5;}return s;}\n"
#define ENVSAMP \
    "uniform samplerCube uEnv;\n" \
    "vec3 envS(vec3 r){return textureCube(uEnv,r).rgb;}\n"
#define GRADE \
    "uniform float u_grade;\n" \
    "vec3 grade(vec3 c){float l=dot(c,vec3(0.299,0.587,0.114));c=mix(vec3(l),c,1.45);" \
    " c=clamp((c-0.5)*1.25+0.5,0.0,1.0);" \
    " float fx=mod(gl_FragCoord.x,2.0),fy=mod(gl_FragCoord.y,2.0);" \
    " float bay=mod(3.0*fx+2.0*fy+4.0*fx*fy,4.0);" \
    " c+=(bay*0.25-0.375)*(2.0/255.0);" \
    " return c;}\n"

static const char*SKY_VS="attribute vec2 pos;varying vec2 vUv;void main(){vUv=pos;gl_Position=vec4(pos,0.999,1.0);}";
static const char*SKY_FS=
    "precision mediump float;uniform vec3 u_fwd,u_right,u_up;varying vec2 vUv;"
    ENVSAMP GRADE
    "void main(){vec3 rd=normalize(u_fwd+u_right*vUv.x+u_up*vUv.y);vec3 col=envS(rd);"
    " if(rd.y<0.0){vec3 sea=mix(vec3(0.50,0.55,0.62),vec3(0.05,0.20,0.30),clamp(-rd.y*3.0,0.0,1.0));"
    "  col=mix(col,sea,clamp(-rd.y*25.0,0.0,1.0));}"
    " gl_FragColor=vec4(u_grade>0.5?grade(col):col,1.0);}";

static const char*SCENE_VS=
    "attribute vec3 aPos;attribute vec3 aNormal;uniform mat4 uProj,uView,uModel;uniform float u_refl,u_time,u_mat,u_sel,u_obj;uniform vec3 u_cam;"
    "varying highp vec3 vWorld;varying vec3 vCol;varying highp vec3 vNrm;varying vec2 vUvM;"
    NOISE2 ENVSAMP
    "void main(){vec4 w=uModel*vec4(aPos,1.0);if(u_refl>0.5)w.x+=0.22*sin(w.y*2.7+u_time*2.0);vWorld=w.xyz;"
    " vec3 N=normalize(aNormal);vec3 V=normalize(u_cam-w.xyz);vNrm=N;"
    " vec3 sd=normalize(vec3(0.45,0.30,-0.80));float lam=max(dot(N,sd),0.0);"
    " float fill=max(dot(N,normalize(vec3(-0.4,0.3,0.85))),0.0);vec3 col;"
    " if(u_mat<0.5){vec3 R=reflect(-V,N);float fr=pow(1.0-max(dot(N,V),0.0),2.5);vec3 e=envS(R);float el=dot(e,vec3(0.33));"
    "  vec3 sil=vec3(0.82,0.86,0.95)*el*1.2;col=mix(e,sil,0.55)*(0.85+0.35*fr);"
    "  if(u_obj==u_sel){vec3 cu=vec3(0.95,0.55,0.25)*el*1.6+vec3(0.25,0.08,0.02);"
    "   col=mix(col,cu*(0.85+0.35*fr),0.75);"
    "   col+=vec3(1.0,0.6,0.25)*pow(fr,2.0)*(0.25+0.15*sin(u_time*5.0));}"
    " }else if(u_mat<1.5){col=vec3(1.0);vUvM=vec2(vWorld.x*0.25+vWorld.z*0.13+0.5,vWorld.y*0.25+vWorld.x*0.11+0.5);"
    " }else if(u_mat<2.5){float n=fbm(vWorld.xz*3.0+vWorld.y*2.0);"
    "  float ft=0.85+0.30*fract(sin(dot(floor(N*8.0),vec3(12.9,78.2,37.7)))*43758.5);"
    "  vec3 base=mix(vec3(0.45,0.36,0.30),vec3(0.72,0.62,0.52),n)*ft;col=base*(0.62+0.50*lam+0.25*fill);"
    " }else if(u_mat<3.5){vec3 R=reflect(-V,N);float fr=pow(1.0-max(dot(N,V),0.0),2.0);"
    "  col=envS(R)*(0.65+0.65*fr)+vec3(0.35,0.60,0.95)*(0.25+0.65*pow(fr,2.0))+vec3(1.0,0.95,0.85)*pow(lam,8.0)*0.8;"
    " }else{col=vec3(0.25,1.0,0.35)*(0.80+0.20*sin(u_time*3.0));}"
    " vCol=col;gl_Position=uProj*uView*w;}";
static const char*SCENE_FS=
    "precision mediump float;uniform highp float u_refl;uniform highp vec3 u_cam;uniform highp float u_mat;varying highp vec3 vWorld;varying vec3 vCol;varying highp vec3 vNrm;varying vec2 vUvM;uniform sampler2D uTexM;"
    NOISE2 ENVSAMP GRADE
    "void main(){vec3 col=vCol;"
    " if(u_mat>0.5&&u_mat<1.5){vec3 N=normalize(vNrm);vec3 V=normalize(u_cam-vWorld);"
    "  vec3 R=reflect(-V,N);float fr=pow(1.0-max(dot(N,V),0.0),2.0);"
    "  col=vec3(0.90,0.92,0.97)*0.85+envS(R)*0.25+vec3(1.0)*pow(fr,3.0)*0.30;}"
    " if(u_refl>0.5){float f=clamp(1.0+vWorld.y*0.20,0.0,1.0);col=mix(vec3(0.22,0.42,0.60),col*0.50,0.55*f);}"
    " gl_FragColor=vec4(u_grade>0.5?grade(col):col,1.0);}";

static const char*WATER_VS=
    "attribute vec3 aPos;attribute vec3 aNormal;uniform mat4 uProj,uView;uniform float u_time;"
    "varying vec3 vWorld;varying vec3 vN;varying float vSeed;"
    "void main(){vec3 p=aPos;vSeed=aNormal.x;"
    " p.y+=0.12*sin(p.x*0.8+u_time*1.2)+0.10*sin(p.z*1.1+u_time*0.9)+0.06*sin((p.x+p.z)*1.7+u_time*1.5);"
    " float dx=0.12*0.8*cos(p.x*0.8+u_time*1.2)+0.06*1.7*cos((p.x+p.z)*1.7+u_time*1.5);"
    " float dz=0.10*1.1*cos(p.z*1.1+u_time*0.9)+0.06*1.7*cos((p.x+p.z)*1.7+u_time*1.5);"
    " vN=normalize(vec3(-dx,1.0,-dz));vWorld=p;gl_Position=uProj*uView*vec4(p,1.0);}";
static const char*WATER_FS=
    "precision mediump float;uniform vec3 u_cam;uniform float u_time;varying vec3 vWorld;varying vec3 vN;varying float vSeed;"
    ENVSAMP GRADE
    "void main(){vec3 N=normalize(vN+(vSeed-0.5)*0.18);vec3 V=normalize(u_cam-vWorld);vec3 R=reflect(-V,N);"
    " float fr=pow(1.0-max(dot(N,V),0.0),2.0);vec3 sky=envS(R);"
    " vec3 sd=normalize(vec3(0.45,0.30,-0.80));vec3 Rs=normalize(vec3(R.x,R.y*0.22,R.z));"
    " float st=pow(max(dot(Rs,sd),0.0),80.0)*0.9;"
    " vec3 col=mix(vec3(0.02,0.12,0.24),sky*0.65,0.20+0.40*fr);col+=vec3(1.0,0.85,0.6)*st;"
    " gl_FragColor=vec4(u_grade>0.5?grade(col):col,1.0);}";

static const char*LBL_VS="attribute vec3 aPos;attribute vec2 aUV;uniform mat4 uProj,uView;varying vec2 vUv;void main(){vUv=aUV;gl_Position=uProj*uView*vec4(aPos,1.0);}";
static const char*LBL_FS="precision lowp float;uniform sampler2D uTex;uniform vec3 u_col;varying vec2 vUv;void main(){vec4 c=texture2D(uTex,vUv);if(c.a<0.5)discard;gl_FragColor=vec4(u_col,1.0);}";

static GLuint compile(GLenum t,const char*s){GLuint sh=glCreateShader(t);glShaderSource(sh,1,&s,NULL);glCompileShader(sh);
    GLint ok=0;glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);if(!ok){char l[1024];glGetShaderInfoLog(sh,1024,NULL,l);printf("SHFAIL %s\n",l);}return sh;}
static GLuint linkP(const char*vs,const char*fs){GLuint p=glCreateProgram();
    GLuint v=compile(GL_VERTEX_SHADER,vs),f=compile(GL_FRAGMENT_SHADER,fs);
    glBindAttribLocation(v,0,"pos");glBindAttribLocation(v,0,"aPos");glBindAttribLocation(v,1,"aNormal");glBindAttribLocation(v,1,"aUV");
    glBindAttribLocation(v,2,"aCol");
    glAttachShader(p,v);glAttachShader(p,f);glLinkProgram(p);GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){char l[1024];glGetProgramInfoLog(p,1024,NULL,l);printf("LKFAIL %s\n",l);}return p;}
#include "termdraw.h"

typedef struct{float z;int kind;int idx;}Item;
static int cmp(const void*a,const void*b){float d=((const Item*)a)->z-((const Item*)b)->z;return d<0?-1:d>0?1:0;}
/* ---- terminal zoom presentation state ---- */
enum { PM_DESK=0, PM_ZOOM_IN=1, PM_TERM=2, PM_ZOOM_OUT=3 };
static int pmode=PM_DESK;
static double zoom_t0=0;
static float zoom_ry0=0, zoom_target_ry=0, zoom_ly0=1.7f;
static float zoom_out_ry0=0, zoom_out_rx0=0, zoom_out_ly0=1.7f, zoom_out_koff=0;
static float zoom_out_eye[3]={0,0,0}, zoom_out_ctr[3]={0,0,0};
static int zoom_pose_on=0;
static float zoom_pose_ry=0, zoom_pose_rx=0, zoom_pose_ly=1.7f;
static const float SEAT_EYE[3]={0.0f,2.6f,11.0f}, SEAT_CTR[3]={0.0f,1.8f,0.0f};
static const float TERM_EYE[3]={2.8f,1.7f,5.74f}, TERM_CTR[3]={2.8f,1.7f,4.6f};
#define ZOOM_SECS 0.45f
#define ZOOM_TAU (2.0f*(float)M_PI)

#define N_STEPS 40
static int imodel(const Item*it,float t,float*m,float*mat,float*obj){
    *obj=-1.0f;
    switch(it->kind){
    case 0:{int i=it->idx;float a=i*0.28f+t*0.15f,y=0.15f+i*0.115f;
        m_model(m,3.1f*cosf(a),y,-3.4f+3.1f*sinf(a),-a,0,1.30f,0.13f,0.80f);*mat=3;return 3;}
    case 1:m_model(m,0,0,0,0,0,1,1,1);*mat=2;return 0;
    case 2:m_model(m,0,2.95f,0,0,0,1,1,1);*mat=1;return 1;
    case 3:{int i=it->idx;float x=(i==0)?-4.4f:4.4f;m_model(m,x,0,-1.5f,0,0,1,1,1);*mat=1;return 5;}
    case 4:m_model(m,5.6f,0,0.8f,0.6f,0,1.15f,1.15f,1.15f);*mat=1;return 6;
    case 5:{int i=it->idx;float lx=(i-1)*2.8f,ly=1.7f+0.08f*sinf(t*1.5f+i);
        float ry=t*0.6f+i*0.7f,tilt=(i==2)?0.45f:((i==0)?0.30f:0);
        if(i==2&&zoom_pose_on){ly=zoom_pose_ly;ry=zoom_pose_ry;tilt=zoom_pose_rx;}
        m_model(m,lx,ly,4.6f,ry,tilt,1,1,1);
        *mat=0;*obj=(float)i;return (i==0)?4:((i==1)?2:3);}
    case 6:m_model(m,0,4.6f,-8.5f,t*0.25f,0.9f,4.2f,4.2f,4.2f);*mat=4;return 7;
    }
    *mat=0;return 0;
}

/* B6: wall-clock seconds. The old fps readout used clock(), which is CPU time -
   it excludes sleep and GPU wait, so the number it printed was not a frame rate.
   time.h is already included. */
static double mono(void){
    struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);
    return (double)ts.tv_sec+1e-9*(double)ts.tv_nsec;
}
static float smooth01(float u){
    if(u<0.0f)u=0.0f; if(u>1.0f)u=1.0f;
    return u*u*(3.0f-2.0f*u);
}
static void input_grab(int *fds,int n,int on){
    for(int i=0;i<n;i++){
        if(ioctl(fds[i],EVIOCGRAB,(void*)(intptr_t)(on?1:0))<0&&on)
            fprintf(stderr,"EVIOCGRAB fd %d failed: %s\n",fds[i],strerror(errno));
    }
}
static void zoom_in_begin(float t,int *fds,int n){
    float live_ry=t*0.6f+1.4f, live_ly=1.7f+0.08f*sinf(1.5f*t+2.0f);
    pmode=PM_ZOOM_IN;
    zoom_t0=mono();
    zoom_ry0=live_ry;
    zoom_target_ry=roundf(live_ry/((float)M_PI*0.5f))*((float)M_PI*0.5f);
    zoom_ly0=live_ly;
    zoom_pose_on=1;
    zoom_pose_ry=live_ry;
    zoom_pose_rx=0.45f;
    zoom_pose_ly=live_ly;
    term_reset_mods();
    input_grab(fds,n,1);
}
static void zoom_out_begin(const float *eye0,const float *ctr0,float t){
    float live_ry=t*0.6f+1.4f;
    pmode=PM_ZOOM_OUT;
    zoom_t0=mono();
    for(int k=0;k<3;k++){zoom_out_eye[k]=eye0[k];zoom_out_ctr[k]=ctr0[k];}
    zoom_out_ry0=zoom_pose_ry;
    zoom_out_rx0=zoom_pose_rx;
    zoom_out_ly0=zoom_pose_ly;
    zoom_out_koff=roundf((zoom_pose_ry-live_ry)/ZOOM_TAU)*ZOOM_TAU;
    zoom_pose_on=1;
    term_reset_mods();
}
/* T9: evdev timestamps on this kernel (6.18/rpt) are CLOCK_REALTIME, not
   MONOTONIC (verified: event sec ~ epoch). Latency must use the same clock
   on both ends; realtime deltas over a few seconds are indistinguishable
   from monotonic ones for this purpose. */
static double rtmono(void){
    struct timespec ts;clock_gettime(CLOCK_REALTIME,&ts);
    return (double)ts.tv_sec+1e-9*(double)ts.tv_nsec;
}

/* T1 (Phase 7.0): per-frame instrumentation. Rings hold the last NRING
   samples; stats sort the ring on report (p95 = index floor(0.95*n)). */
#define NRING 120
static int cmp_d(const void*a,const void*b){
    double x=*(const double*)a,y=*(const double*)b;
    return x<y?-1:(x>y?1:0);
}
/* min/avg/p95/max of the last min(rn,NRING) samples of a ring, seconds */
static void ring_stat(const double*ring,int rn,double*mn,double*avg,double*p95,double*mx){
    double tmp[NRING],s=0;int n=rn<NRING?rn:NRING;
    if(n<=0){*mn=*avg=*p95=*mx=0;return;}
    for(int q=0;q<n;q++)tmp[q]=ring[(rn-n+q)%NRING];
    qsort(tmp,n,sizeof(double),cmp_d);
    for(int q=0;q<n;q++)s+=tmp[q];
    int i95=(int)(0.95*(double)n);if(i95>=n)i95=n-1;
    *mn=tmp[0];*avg=s/n;*p95=tmp[i95];*mx=tmp[n-1];
}

/* T1 --pass-time: attribution for the 7 render passes (render-only
   profiling; glFinish-serialized, so absolute fps in this mode is
   meaningless - attribution only).
   Pass indices: 0 sky, 1 water, 2 refl, 3 scene, 4 lbl, 5 ui, 6 blit */
#define NPASS 7
static double pt_s[NPASS],pring[NPASS][NRING];
static int prn[NPASS];
#define PT_B(i) if(pass_time){glFinish();pt_s[i]=mono();}
#define PT_E(i) if(pass_time){glFinish();double _e=mono()-pt_s[i];pring[i][prn[i]%NRING]=_e;prn[i]++;}

/* T2: pass toggles (measurement only): 1 = draw, 0 = skip */
static int tg_sky=1,tg_water=1,tg_refl=1,tg_ui=1,tg_grade=1;/* T3: tg_blit retired with the blit */

/* App-mode live pacing: block until a key arrives (or timeout), so idle app
   frames cost a 10 ms poll instead of a full render+present spin. */
static void ui_input_wait(int *fds,int n,int timeout_ms){
    struct pollfd pf[8];
    if(timeout_ms<1)timeout_ms=1;
    if(n>8)n=8;
    for(int i=0;i<n;i++){pf[i].fd=fds[i];pf[i].events=POLLIN;pf[i].revents=0;}
    poll(pf,n,timeout_ms);
}
/* UI-visible snapshot for redraw-on-demand (peer detail / editor states).
   Zeroed first so padding stays deterministic for memcmp. */
typedef struct {
    int ui_state,wg_sel,wg_top,up,act,status_err;
    char status[160];
    WgModel model;
    WgEditor ed;
    long long sec;
} UiSnap;
static void ui_snap_take(UiSnap *s,long long sec){
    memset(s,0,sizeof *s);
    s->ui_state=ui_state;s->wg_sel=wg_sel;s->wg_top=wg_top;
    s->up=wg.up;s->act=(int)wg.act;s->status_err=wg.status_err;
    snprintf(s->status,sizeof s->status,"%s",wg.status);
    s->model=wg.model;s->ed=wg.ed;s->sec=sec;
}
static int ui_snap_eq(const UiSnap *a,const UiSnap *b){return memcmp(a,b,sizeof *a)==0;}

int main(int argc,char**argv){
    int frames=60,sel=0,scanout=0,fps_ms=16,noflip=0,nosetcrtc=0,serial=0,pass_time=0,term_test=0;
    double tfix=-1.0;/* T1: >=0 pins animation time t (deterministic A/B captures) */
    for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--frames")&&i+1<argc)frames=atoi(argv[++i]);
        if(!strcmp(argv[i],"--select")&&i+1<argc)sel=atoi(argv[++i]);
        if(!strcmp(argv[i],"--open")&&i+1<argc)ui_force(atoi(argv[++i]));
        if(!strcmp(argv[i],"--fps_ms")&&i+1<argc)fps_ms=atoi(argv[++i]);
        if(!strcmp(argv[i],"--scanout"))scanout=1;
        if(!strcmp(argv[i],"--noflip"))noflip=1;
        if(!strcmp(argv[i],"--nosetcrtc"))nosetcrtc=1;
        if(!strcmp(argv[i],"--tfix")&&i+1<argc)tfix=atof(argv[++i]);
        if(!strcmp(argv[i],"--serial"))serial=1;
        if(!strcmp(argv[i],"--pass-time"))pass_time=1;
        if(!strcmp(argv[i],"--term"))term_test=1;
        if(!strcmp(argv[i],"--no-sky"))tg_sky=0;
        if(!strcmp(argv[i],"--no-water"))tg_water=0;
        if(!strcmp(argv[i],"--no-refl"))tg_refl=0;
        if(!strcmp(argv[i],"--no-ui"))tg_ui=0;
        if(!strcmp(argv[i],"--no-grade"))tg_grade=0;}
    /* B6: the pacing sleep used to be built as {0, fps_ms*1000000}, so any
       --fps_ms >= 1000 made tv_nsec invalid and nanosleep returned EINVAL
       immediately - the "pacing" sleep became a busy loop. Negative values did
       the same. Reject both here; the sleep site now splits sec/nsec properly.
       0 is valid and means "no pacing": measured fastest (720p 9.8 -> 19.0 fps,
       loadavg unchanged), not an error. */
    if(fps_ms<0){fprintf(stderr,"--fps_ms %d negative; clamping to 0 (no pacing)\n",fps_ms);fps_ms=0;}
    if(scanout)frames=1000000;
    setvbuf(stdout,NULL,_IONBF,0);/* journal must see progress live, not at exit */

    mesh_pyramid(&m_pyr,1.6f,2.4f);
    mesh_sphere(&m_orb,24,16,0.6f);
    mesh_sphere(&m_orbS,16,10,0.5f);
    mesh_water(&m_water,32,60.0f);
    mesh_box(&m_box,0.5f);
    mesh_torus(&m_torus,28,14,0.5f,0.19f);
    static const float colP[]={0,0, .44,0, .44,.14, .34,.22, .30,.40, .29,1.2, .27,2.2, .26,2.55, .34,2.68, .44,2.78, .46,2.95, .46,3.05, 0,3.05};
    mesh_lathe(&m_col,colP,sizeof(colP)/(2*sizeof(float)),14);/* pts, not bytes/2: colP is 26 floats = 13 (angle,height) pairs */
    static const float statP[]={0,0, .55,0, .55,.18, .38,.30, .30,.55, .33,1.1, .46,1.45, .50,1.65, .42,1.85, .26,1.98, .30,2.1, .33,2.25, .27,2.42, .14,2.52, 0,2.55};
    mesh_lathe(&m_stat,statP,sizeof(statP)/(2*sizeof(float)),16);/* statP is 30 floats = 15 points */
    mesh_wire(&m_wire,40,12,1.0f,0.35f);

    /* A4: validate before touching DRM/EGL, so a capacity problem is a named
       startup failure rather than garbage geometry on the TV. */
    {
        const struct{const char*t;const Mesh*m;}mesh_tab[]={
            {"pyr",&m_pyr},{"orb",&m_orb},{"orbS",&m_orbS},{"water",&m_water},{"box",&m_box},
            {"torus",&m_torus},{"col",&m_col},{"stat",&m_stat},{"wire",&m_wire}};
        int mesh_bad=0;
        for(unsigned i=0;i<sizeof(mesh_tab)/sizeof(mesh_tab[0]);i++)
            if(!mesh_check(mesh_tab[i].t,mesh_tab[i].m))mesh_bad=1;
        if(mesh_trunc){
            fprintf(stderr,"mesh_check: a builder hit its MAXV/MAXI capacity guard - geometry is truncated.\n"
                           "  Lower the segment counts, or raise MAXV/MAXI in scene.c.\n");
            mesh_bad=1;
        }
        if(mesh_bad){fprintf(stderr,"mesh_check: refusing to start with bad meshes\n");return 1;}
    }

    int fd=open("/dev/dri/card0",O_RDWR);if(fd<0){perror("card0");return 1;}
    drmSetClientCap(fd,DRM_CLIENT_CAP_UNIVERSAL_PLANES,1);/* enumerate primary+cursor planes, not just overlays - needed to find fbcon's plane */
    if(drmSetMaster(fd))fprintf(stderr,"note: drmSetMaster failed errno=%d (continuing; SetPlane will verdict)\n",errno);
    fprintf(stderr,"S1 card\n");
    struct gbm_device*gbm=gbm_create_device(fd);
    fprintf(stderr,"S2 gbm\n");
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd=(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy=gpd(EGL_PLATFORM_GBM_MESA,(void*)gbm,NULL);
    fprintf(stderr,"S3 dpy=%p\n",(void*)dpy);
    EGLint ma,mi;eglInitialize(dpy,&ma,&mi);eglBindAPI(EGL_OPENGL_ES_API);
    fprintf(stderr,"S4 init\n");
    /* T3 step 1: request surface depth so the GBM surface can be the render
       target directly (drops the FBO+blit full-screen pass). Ladder per plan:
       depth 16 -> depth 24 -> pre-T3 config (FBO path keeps working). */
    EGLint ca[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_DEPTH_SIZE,16,EGL_NONE};
    EGLConfig cfg;EGLint n=0;eglChooseConfig(dpy,ca,&cfg,1,&n);
    EGLint depth_bits=0,vid=0;
    if(n>0){eglGetConfigAttrib(dpy,cfg,EGL_DEPTH_SIZE,&depth_bits);eglGetConfigAttrib(dpy,cfg,EGL_NATIVE_VISUAL_ID,&vid);}
    fprintf(stderr,"T3 egl config: n=%d depth=%d native_visual=0x%x\n",n,depth_bits,vid);
    if(n>0&&depth_bits<16){
        EGLint ca24[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_DEPTH_SIZE,24,EGL_NONE};
        n=0;eglChooseConfig(dpy,ca24,&cfg,1,&n);depth_bits=0;vid=0;
        if(n>0){eglGetConfigAttrib(dpy,cfg,EGL_DEPTH_SIZE,&depth_bits);eglGetConfigAttrib(dpy,cfg,EGL_NATIVE_VISUAL_ID,&vid);}
        fprintf(stderr,"T3 egl config retry24: n=%d depth=%d native_visual=0x%x\n",n,depth_bits,vid);
    }
    /* compatible native visual = XRGB8888 (what gbm_surface_create asks for) or ARGB8888 */
    int surf_depth=(n>0&&depth_bits>=16&&(vid==GBM_FORMAT_XRGB8888||vid==GBM_FORMAT_ARGB8888));
    if(!surf_depth){
        EGLint ca0[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
        n=0;eglChooseConfig(dpy,ca0,&cfg,1,&n);
        fprintf(stderr,"T3: surface depth unsupported (n=%d depth=%d vid=0x%x) - keep FBO path\n",n,depth_bits,vid);
    }else
        fprintf(stderr,"T3: surface depth OK depth=%d vid=0x%x\n",depth_bits,vid);
    fprintf(stderr,"S5 cfg n=%d\n",n);
    if(!surf_depth){fprintf(stderr,"T3 FATAL: direct render requires surface depth (T3 dropped the FBO path)\n");return 1;}
    EGLint xa[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    EGLContext ctx=eglCreateContext(dpy,cfg,EGL_NO_CONTEXT,xa);
    fprintf(stderr,"S6 ctx=%p\n",(void*)ctx);
    struct gbm_surface*gs=gbm_surface_create(gbm,W,H,GBM_FORMAT_XRGB8888,GBM_BO_USE_RENDERING);
    fprintf(stderr,"S7 gs=%p W=%d H=%d\n",(void*)gs,W,H);
    PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC cws=(PFNEGLCREATEPLATFORMWINDOWSURFACEEXTPROC)eglGetProcAddress("eglCreatePlatformWindowSurfaceEXT");
    EGLSurface surf=cws(dpy,cfg,(void*)gs,NULL);
    fprintf(stderr,"S8 surf=%p\n",(void*)surf);
    eglMakeCurrent(dpy,surf,surf,ctx);
    fprintf(stderr,"S9 current\n");
    printf("GL_RENDERER = %s\n",glGetString(GL_RENDERER));

    uint32_t kms_crtc=0,kms_conn=0,kms_plane=0;drmModeModeInfo kms_mode={0};int kms_set=0,kms_fails=0,flip_fails=0,sp_ok=0;
    /* Destination size for SetPlane. Defaults to the render size; on the borrow
       path it is overwritten with the CRTC's ACTIVE mode (see below). */
    uint32_t present_w=(uint32_t)W,present_h=(uint32_t)H;
    if(scanout){
        drmModeRes*res=drmModeGetResources(fd);
        if(res){for(int c=0;c<res->count_connectors&&!kms_conn;c++){
            drmModeConnector*cn=drmModeGetConnector(fd,res->connectors[c]);
            if(cn&&cn->connection==DRM_MODE_CONNECTED){
                kms_conn=cn->connector_id;kms_mode.hdisplay=0;
                for(int mm=0;mm<cn->count_modes;mm++)
                    if(cn->modes[mm].hdisplay==(uint32_t)W&&cn->modes[mm].vdisplay==(uint32_t)H){kms_mode=cn->modes[mm];break;}
                if(kms_mode.hdisplay==0)for(int mm=0;mm<cn->count_modes;mm++){
                    if(cn->modes[mm].type&DRM_MODE_TYPE_PREFERRED){kms_mode=cn->modes[mm];break;}
                    if(mm==0)kms_mode=cn->modes[mm];}
                drmModeEncoder*en=drmModeGetEncoder(fd,cn->encoder_id);
                if(en){kms_crtc=en->crtc_id;
                    if(!kms_crtc)for(int i=0;i<res->count_crtcs;i++)/* no active CRTC to borrow: first compatible one */
                        if(en->possible_crtcs&(1u<<i)){kms_crtc=res->crtcs[i];break;}
                    drmModeFreeEncoder(en);}
            }
            drmModeFreeConnector(cn);}
            drmModeFreeResources(res);}
        printf("scanout: conn=%u crtc=%u %ux%u\n",kms_conn,kms_crtc,kms_mode.hdisplay,kms_mode.vdisplay);
        if(!kms_conn||!kms_crtc||!kms_mode.hdisplay){
            fprintf(stderr,"scanout: no usable display - exiting so systemd retries (hotplug-safe)\n");
            exit(1);}
        if(nosetcrtc&&kms_crtc){/* fliponly: find the plane bound to the borrowed crtc -
            legacy PageFlip refuses format changes (fbcon runs RG16, we render XR24),
            but a plane-only atomic update (SetPlane) allows it and never modesets */
            drmModePlaneRes*pr=drmModeGetPlaneResources(fd);
            if(pr){for(unsigned pi=0;pr&&pi<pr->count_planes&&!kms_plane;pi++){
                drmModePlane*pl=drmModeGetPlane(fd,pr->planes[pi]);
                if(pl){if(pl->crtc_id==kms_crtc)kms_plane=pr->planes[pi];drmModeFreePlane(pl);}}
            drmModeFreePlaneResources(pr);}
            if(!kms_plane){fprintf(stderr,"fliponly: no plane bound to crtc=%u - exiting for systemd retry\n",kms_crtc);exit(1);}
            fprintf(stderr,"fliponly: primary plane=%u on crtc=%u\n",kms_plane,kms_crtc);
            /* Ruling: on the borrow path the CRTC is still running fbcon's mode,
               which is NOT necessarily W x H. kms_mode above was picked by matching
               W x H against the connector's mode LIST, so a 720p build on a 1080p
               panel selects the connector's 1280x720 entry, not the live 1920x1080.
               Using kms_mode (or W,H) as crtc_w/h would present a 720p box in the
               corner of a 1080p screen instead of scaling to fill it. The
               destination size must be the CRTC's ACTIVE mode. */
            {
                drmModeCrtc*cur=drmModeGetCrtc(fd,kms_crtc);
                if(cur){
                    if(cur->width&&cur->height){present_w=cur->width;present_h=cur->height;}
                    fprintf(stderr,"borrow: crtc=%u active %ux%u, render %ux%u -> %s\n",
                            kms_crtc,cur->width,cur->height,W,H,
                            (present_w!=(uint32_t)W||present_h!=(uint32_t)H)?"PLANE SCALES":"1:1");
                } else
                    fprintf(stderr,"borrow: drmModeGetCrtc(%u) failed errno=%d - falling back to render size %ux%u\n",
                            kms_crtc,errno,W,H);
                drmModeFreeCrtc(cur);
            }
        }
    }

    GLuint skyP=linkP(SKY_VS,SKY_FS),sceneP=linkP(SCENE_VS,SCENE_FS),waterP=linkP(WATER_VS,WATER_FS),lblP=linkP(LBL_VS,LBL_FS);
    printf("progs sky=%d scene=%d water=%d lbl=%d\n",
        (int)glIsProgram(skyP),(int)glIsProgram(sceneP),(int)glIsProgram(waterP),(int)glIsProgram(lblP));

    unsigned char*envImg=bake_env(0);
    unsigned char*envImgS=bake_env(1);
    /* T6: cubemap env (hardware textureCube) instead of equirect + per-pixel
       atan/asin. 128 per face; LINEAR + CLAMP_TO_EDGE (GLES2 has no seamless
       cube filtering - check face seams in reflections). */
    GLuint envTex,envTexS;
    bake_cubemap(envImg,ENVW,ENVH,128,&envTex);
    bake_cubemap(envImgS,ENVW,ENVH,128,&envTexS);
    free(envImg);free(envImgS);
    GLuint marbleTex;glGenTextures(1,&marbleTex);glBindTexture(GL_TEXTURE_2D,marbleTex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    unsigned char*mImg=bake_marble();
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,mImg);
    free(mImg);
    glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,marbleTex);glActiveTexture(GL_TEXTURE0);

    GLuint lblTex[3],lblVbo[3];
    for(int i=0;i<3;i++){glGenTextures(1,&lblTex[i]);glBindTexture(GL_TEXTURE_2D,lblTex[i]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,labels[i].w,labels[i].h,0,GL_RGBA,GL_UNSIGNED_BYTE,labels[i].rgba);
        glGenBuffers(1,&lblVbo[i]);glBindBuffer(GL_ARRAY_BUFFER,lblVbo[i]);glBufferData(GL_ARRAY_BUFFER,128,NULL,GL_DYNAMIC_DRAW);}

    GLuint skyVbo;float quad[]={-1,-1,1,-1,-1,1,1,1};
    glGenBuffers(1,&skyVbo);glBindBuffer(GL_ARRAY_BUFFER,skyVbo);glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
    /* T3: the offscreen FBO + full-screen blit are gone - the scene renders
       directly into the GBM surface (FB 0), which now carries real depth
       (EGL_DEPTH_SIZE, verified at config time). skyVbo stays: the sky quad
       and (later, T4) the baked-sky replay use it. */
    ui_init();
    termdraw_init(ui_font);

    const Mesh*meshes[8]={&m_pyr,&m_orb,&m_orbS,&m_box,&m_torus,&m_col,&m_stat,&m_wire};
    GLuint vbo[9],ibo[9];
    glGenBuffers(1,&vbo[8]);glBindBuffer(GL_ARRAY_BUFFER,vbo[8]);glBufferData(GL_ARRAY_BUFFER,m_water.nv*6*sizeof(float),m_water.v,GL_STATIC_DRAW);
    for(int i=0;i<8;i++){glGenBuffers(1,&vbo[i]);glBindBuffer(GL_ARRAY_BUFFER,vbo[i]);
        glBufferData(GL_ARRAY_BUFFER,meshes[i]->nv*6*sizeof(float),meshes[i]->v,GL_STATIC_DRAW);
        glGenBuffers(1,&ibo[i]);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo[i]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,meshes[i]->ni*sizeof(uint16_t),meshes[i]->idx,GL_STATIC_DRAW);}
    /* T10: the 40 spiral boxes become ONE dynamic VBO (CPU-transformed per
       frame) + one static merged IBO. Positions transformed on the CPU;
       normals pass through unchanged because the shader lights with raw
       (unrotated) normals - keeps output pixel-identical to per-item draws. */
    GLuint spiralVbo,spiralIbo;
    static float spv[N_STEPS*24*6];
    static const float s_ident[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    {uint16_t*spi=malloc(N_STEPS*36*sizeof(uint16_t));
     for(int b=0;b<N_STEPS;b++)for(int k=0;k<m_box.ni;k++)spi[b*m_box.ni+k]=m_box.idx[k]+(uint16_t)(b*24);
     glGenBuffers(1,&spiralIbo);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,spiralIbo);
     glBufferData(GL_ELEMENT_ARRAY_BUFFER,N_STEPS*m_box.ni*sizeof(uint16_t),spi,GL_STATIC_DRAW);free(spi);
     glGenBuffers(1,&spiralVbo);glBindBuffer(GL_ARRAY_BUFFER,spiralVbo);
     glBufferData(GL_ARRAY_BUFFER,sizeof(spv),NULL,GL_DYNAMIC_DRAW);}

    GLint su_f=glGetUniformLocation(skyP,"u_fwd"),su_r=glGetUniformLocation(skyP,"u_right"),su_u=glGetUniformLocation(skyP,"u_up"),su_e=glGetUniformLocation(skyP,"uEnv");
    GLint wu_p=glGetUniformLocation(waterP,"uProj"),wu_v=glGetUniformLocation(waterP,"uView"),wu_t=glGetUniformLocation(waterP,"u_time"),wu_c=glGetUniformLocation(waterP,"u_cam"),wu_e=glGetUniformLocation(waterP,"uEnv");
    GLint s_p=glGetUniformLocation(sceneP,"uProj"),s_v=glGetUniformLocation(sceneP,"uView"),s_m=glGetUniformLocation(sceneP,"uModel"),
          s_c=glGetUniformLocation(sceneP,"u_cam"),s_t=glGetUniformLocation(sceneP,"u_time"),s_mat=glGetUniformLocation(sceneP,"u_mat"),
          s_sel=glGetUniformLocation(sceneP,"u_sel"),s_obj=glGetUniformLocation(sceneP,"u_obj"),s_refl=glGetUniformLocation(sceneP,"u_refl"),s_e=glGetUniformLocation(sceneP,"uEnv");
    GLint l_p=glGetUniformLocation(lblP,"uProj"),l_v=glGetUniformLocation(lblP,"uView"),l_tex=glGetUniformLocation(lblP,"uTex"),l_col=glGetUniformLocation(lblP,"u_col");
    glUniform1i(su_e,0);glUniform1i(wu_e,0);glUniform1i(s_e,0);glUniform1i(l_tex,0);
    GLint s_tm=glGetUniformLocation(sceneP,"uTexM");glUniform1i(s_tm,1);
    /* T2: grade uniform, set once per program (persists in program state) */
    {
        GLint su_g=glGetUniformLocation(skyP,"u_grade"),sw_g=glGetUniformLocation(waterP,"u_grade"),sg_g=glGetUniformLocation(sceneP,"u_grade");
        float gv=tg_grade?1.0f:0.0f;
        glUseProgram(skyP);glUniform1f(su_g,gv);
        glUseProgram(waterP);glUniform1f(sw_g,gv);
        glUseProgram(sceneP);glUniform1f(sg_g,gv);
    }

    float proj[16],view[16],model[16];
    float eye[3]={0,2.6,11},ctr[3]={0,1.8,0},up[3]={0,1,0};
    m_persp(proj,55.0f*(float)M_PI/180,(float)W/(float)H,0.1f,200.0f);
    m_lookat(view,eye,ctr,up);
    /* app-mode camera: straight-on at the UI plane (panel centre 0,2.3 at
       z=6) so app views are undistorted rectangles instead of the tilted
       desktop perspective; framed so the 6.6x4.0 panel fills the height */
    float app_proj[16],app_view[16];
    {float ae[3]={0.0f,2.3f,9.85f},ac[3]={0.0f,2.3f,0.0f};
     m_persp(app_proj,55.0f*(float)M_PI/180,(float)W/(float)H,0.1f,200.0f);
     m_lookat(app_view,ae,ac,up);}
    float fwd[3]={ctr[0]-eye[0],ctr[1]-eye[1],ctr[2]-eye[2]};
    float fl=sqrtf(fwd[0]*fwd[0]+fwd[1]*fwd[1]+fwd[2]*fwd[2]);fwd[0]/=fl;fwd[1]/=fl;fwd[2]/=fl;
    float rgt[3]={fwd[1]*up[2]-fwd[2]*up[1],fwd[2]*up[0]-fwd[0]*up[2],fwd[0]*up[1]-fwd[1]*up[0]};
    float rl=sqrtf(rgt[0]*rgt[0]+rgt[1]*rgt[1]+rgt[2]*rgt[2]);rgt[0]/=rl;rgt[1]/=rl;rgt[2]/=rl;
    float upv[3]={rgt[1]*fwd[2]-rgt[2]*fwd[1],rgt[2]*fwd[0]-rgt[0]*fwd[2],rgt[0]*fwd[1]-rgt[1]*fwd[0]};
    float tf=tanf(27.5f*(float)M_PI/180),asp=(float)W/(float)H;
    float rs[3]={rgt[0]*tf*asp,rgt[1]*tf*asp,rgt[2]*tf*asp};
    float us[3]={upv[0]*tf,upv[1]*tf,upv[2]*tf};
    if(term_test){ term_open(); pmode=PM_TERM; zoom_pose_on=1; zoom_pose_ry=0; zoom_pose_rx=0; zoom_pose_ly=1.7f; for(int k=0;k<3;k++){eye[k]=TERM_EYE[k];ctr[k]=TERM_CTR[k];} m_lookat(view,eye,ctr,up); }

    /* T4: bake the static sky once at startup. The camera never moves and the
       sky shader has no u_time, so the sky image is identical every frame;
       per frame it is now one textured quad (bakeP + the replay in the loop).
       RGBA8 per the merge-note caution: RGB565 bands and defeats the baked
       dither. Rendered with skyP exactly as the per-frame pass used to (grade
       included, so the dither is baked in). */
    GLuint skyBakeTex=0,bakeP=0;
    {
        const char*bvs="attribute vec2 pos;varying vec2 uv;void main(){uv=pos*0.5+0.5;gl_Position=vec4(pos,1.0,1.0);}";/* T5: far plane; replay uses LEQUAL+mask-off */
        const char*bfs="precision mediump float;varying vec2 uv;uniform sampler2D uTex;void main(){gl_FragColor=texture2D(uTex,uv);}";/* T4 DEBUG bisect2: sample again */
        bakeP=glCreateProgram();
        GLuint bv=compile(GL_VERTEX_SHADER,bvs),bf=compile(GL_FRAGMENT_SHADER,bfs);
        glBindAttribLocation(bv,0,"pos");
        glAttachShader(bakeP,bv);glAttachShader(bakeP,bf);glLinkProgram(bakeP);
        {GLint lks=0;glGetProgramiv(bakeP,GL_LINK_STATUS,&lks);printf("bakeP link=%d\n",lks);}
        GLint bt=glGetUniformLocation(bakeP,"uTex");glUniform1i(bt,0);

        GLuint tfbo=0,ttex=0;
        glGenTextures(1,&ttex);glBindTexture(GL_TEXTURE_2D,ttex);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,W,H,0,GL_RGBA,GL_UNSIGNED_BYTE,0);
        glGenFramebuffers(1,&tfbo);glBindFramebuffer(GL_FRAMEBUFFER,tfbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,ttex,0);
        printf("T4 bake fbo status 0x%x\n",glCheckFramebufferStatus(GL_FRAMEBUFFER));
        glViewport(0,0,W,H);
        glDisable(GL_DEPTH_TEST);
        glUseProgram(skyP);
        glUniform3f(su_f,fwd[0],fwd[1],fwd[2]);glUniform3f(su_r,rs[0],rs[1],rs[2]);glUniform3f(su_u,us[0],us[1],us[2]);
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_CUBE_MAP,envTex);
        glBindBuffer(GL_ARRAY_BUFFER,skyVbo);glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        glFinish();
        /* T4: this vc4/Mesa stack samples a texture that was an FBO color
           attachment as black (bake readback sees the sky, the sampler sees
           zeros - bisected in T4). glCopyTexSubImage2D is the driver-internal
           read-back path and yields a clean sampleable texture. */
        GLuint cpy=0;
        glGenTextures(1,&cpy);glBindTexture(GL_TEXTURE_2D,cpy);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,W,H,0,GL_RGBA,GL_UNSIGNED_BYTE,0);
        glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,W,H);
        glFinish();
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glDeleteFramebuffers(1,&tfbo);
        glDeleteTextures(1,&ttex);
        skyBakeTex=cpy;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        printf("T4 sky baked %dx%d\n",W,H);
    }

    glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);
    Item items[N_STEPS+9];
    struct{struct gbm_bo*b;uint32_t fb;}fbc[4];int fbn=0;
    struct gbm_bo*prev=0,*old=0;
    /* T9: input-latency instrumentation. ev.time is CLOCK_MONOTONIC (same
       clock as mono()), so latency = mono() after present - evStamp is a
       direct subtraction. Only fresh presses (age < 2 s) count. */
    static double flirt[128];long fli=0;double evStamp=0;
    long nKeyEv=0,nStamp=0,nStale=0;/* T9 debug counters */
    int inFD[8];int inN=0;
    for(int d=0;d<10&&inN<8;d++){char path[64];sprintf(path,"/dev/input/event%d",d);
        int f=open(path,O_RDONLY|O_NONBLOCK);if(f>=0)inFD[inN++]=f;}
    printf("input devices: %d\n",inN);

    double t0=mono(),tPrev=t0,tLast=t0,fMin=1e9,fMax=0;
    /* T1 rings: frame wall time, derived CPU, swap, setplane, sleep */
    static double frt[NRING],fcpu[NRING],fswap[NRING],fsetp[NRING],fslep[NRING];
    int rn=0,verdict_done=0;
    /* app-mode live pacing state */
    static UiSnap last_snap;
    static int last_valid=0;
    static double next_draw=0;
    long rframes=0;/* rendered frames (skip iterations excluded from perf) */
    for(int f=0;f<frames;f++){
        /* T1: wall-clock animation time. The old 1+f*0.016 tied scene speed to
           frame rate (0.32x at 19 fps); now real-time regardless of fps.
           --tfix F pins t=F for deterministic visual A/B captures. */
        float t=(tfix>=0.0)?(float)tfix:(1.0f+(float)(mono()-t0));
        double tswap=0,tsp=0,tslp=0;/* T1: this frame's component times */
        int had_input=0;/* any EV_KEY this iteration forces an app-mode draw */
        for(int q=0;q<inN;q++){struct input_event ev;
            while(read(inFD[q],&ev,sizeof(ev))==sizeof(ev)){
                if(ev.type==EV_KEY){/* T9: remember the freshest key-press event time.
                   input_event_sec/usec are the portable accessors (the raw member
                   is timeval or __sec/__usec depending on time-bits config);
                   the timestamps are CLOCK_REALTIME on this kernel (see rtmono). */
                    nKeyEv++;
                    double now=rtmono(),et=(double)ev.input_event_sec+(double)ev.input_event_usec*1e-6;
                    if(ev.value==1&&now-et>=0.0&&now-et<2.0){evStamp=et;nStamp++;}
                    else if(ev.value==1)nStale++;}
                if(ev.type==EV_KEY){
                    had_input=1;
                    if(pmode==PM_TERM){
                        if(ev.value==1&&(ev.code==KEY_LEFTMETA||ev.code==KEY_RIGHTMETA))zoom_out_begin(eye,ctr,t);
                        else if(term_key(ev.code,ev.value))zoom_out_begin(eye,ctr,t);
                    } else if(pmode==PM_DESK){
                        if(ui_state==0&&sel==2&&ev.value==1&&(ev.code==KEY_ENTER||ev.code==KEY_SPACE)){
                            if(term_is_open()||term_open()==0)zoom_in_begin(t,inFD,inN);
                        } else ui_key(ev.code,ev.value,&sel);
                    }
                    /* PM_ZOOM_IN / PM_ZOOM_OUT: ignore keys */
                }
              }}
        term_pump();
        ui_tick(mono());
        if(ui_quit)break;/* exit-confirm: fall through to normal cleanup, exit 0 */
        if((pmode==PM_TERM||pmode==PM_ZOOM_IN)&&term_is_dead()) zoom_out_begin(eye,ctr,t);
        if(pmode==PM_ZOOM_IN||pmode==PM_ZOOM_OUT){
            float u=(float)((mono()-zoom_t0)/ZOOM_SECS);
            float p;
            if(u<0.0f)u=0.0f; if(u>1.0f)u=1.0f;
            p=smooth01(u);
            if(pmode==PM_ZOOM_IN){
                for(int k=0;k<3;k++){eye[k]=SEAT_EYE[k]+(TERM_EYE[k]-SEAT_EYE[k])*p;ctr[k]=SEAT_CTR[k]+(TERM_CTR[k]-SEAT_CTR[k])*p;}
                zoom_pose_ry=zoom_ry0+(zoom_target_ry-zoom_ry0)*p;
                zoom_pose_rx=0.45f*(1.0f-p);
                zoom_pose_ly=zoom_ly0+(1.7f-zoom_ly0)*p;
                if(u>=1.0f)pmode=PM_TERM;
            } else {
                float live_ry=t*0.6f+1.4f, live_ly=1.7f+0.08f*sinf(1.5f*t+2.0f);
                for(int k=0;k<3;k++){eye[k]=zoom_out_eye[k]+(SEAT_EYE[k]-zoom_out_eye[k])*p;ctr[k]=zoom_out_ctr[k]+(SEAT_CTR[k]-zoom_out_ctr[k])*p;}
                zoom_pose_ry=zoom_out_ry0+((live_ry+zoom_out_koff)-zoom_out_ry0)*p;
                zoom_pose_rx=zoom_out_rx0+(0.45f-zoom_out_rx0)*p;
                zoom_pose_ly=zoom_out_ly0+(live_ly-zoom_out_ly0)*p;
                if(u>=1.0f){pmode=PM_DESK;zoom_pose_on=0;input_grab(inFD,inN,0);}
            }
            m_lookat(view,eye,ctr,up);
        }
        /* live app-mode pacing: the panel redraws continuously (~30 fps, the EXIT
           cone spins); detail/editor redraw only when the UI-visible snapshot
           changes. Idle iterations poll input and skip the frame entirely.
           Offscreen runs (scanout==0) always render every frame. */
        int app=(pmode==PM_DESK&&ui_state>=2&&ui_state<=4);
        if(scanout&&app){
            int need=1,pto=10;
            if(ui_state==2){
                double nowm=mono();
                if(last_valid&&last_snap.ui_state==2&&!had_input&&nowm<next_draw){
                    need=0;
                    pto=(int)((next_draw-nowm)*1000.0+0.999);
                    if(pto<1)pto=1;
                }
            }else{
                UiSnap cur;ui_snap_take(&cur,(long long)time(NULL));
                if(!had_input&&last_valid&&ui_snap_eq(&cur,&last_snap))need=0;
            }
            if(!need){ui_input_wait(inFD,inN,pto);tPrev=mono();continue;}
            if(ui_state==2)next_draw=mono()+1.0/30.0;
        }
        PT_B(0);
        glBindFramebuffer(GL_FRAMEBUFFER,0);glEnable(GL_DEPTH_TEST);/* T3: direct to surface */
        /* full-screen app mode: WireGuard states 2-4 skip the 3D scene and draw
           the panel over a dark navy clear (like TERMINAL, but without the zoom) */
        if(app)glClearColor(0.02f,0.02f,0.05f,1.0f);
        else glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        PT_E(0);/* T5: sky replay moved to after the opaque pass (PT_B(6) below) */

        if(app){
            glDisable(GL_CULL_FACE);
            if(tg_ui){/* T2: --no-ui skips ui_draw */
            PT_B(5);
            ui_draw(app_proj,app_view,t);
            PT_E(5);
            }
        } else if(pmode!=PM_TERM){
        glEnable(GL_CULL_FACE);glCullFace(GL_BACK);/* T7: opaque culling; refl flips to FRONT */
        PT_B(1);
        if(tg_water){
        glUseProgram(waterP);
        glUniformMatrix4fv(wu_p,1,GL_FALSE,proj);glUniformMatrix4fv(wu_v,1,GL_FALSE,view);
        glUniform1f(wu_t,t);glUniform3f(wu_c,eye[0],eye[1],eye[2]);
        glBindTexture(GL_TEXTURE_CUBE_MAP,envTex);
        glBindBuffer(GL_ARRAY_BUFFER,vbo[8]);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,24,(void*)0);glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,24,(void*)(12));
        glEnableVertexAttribArray(1);glDrawArrays(GL_TRIANGLES,0,m_water.nv);
        }
        PT_E(1);

        int ni=0;
        for(int i=0;i<N_STEPS;i++){float a=i*0.28f+t*0.15f;items[ni].z=-3.4f+3.1f*sinf(a);items[ni].kind=0;items[ni].idx=i;ni++;}
        items[ni].z=-8.5f;items[ni].kind=6;items[ni].idx=0;ni++;
        items[ni].z=-1.5f;items[ni].kind=3;items[ni].idx=0;ni++;
        items[ni].z=-1.5f;items[ni].kind=3;items[ni].idx=1;ni++;
        items[ni].z=0.8f;items[ni].kind=4;items[ni].idx=0;ni++;
        items[ni].z=0.0f;items[ni].kind=1;items[ni].idx=0;ni++;
        items[ni].z=0.01f;items[ni].kind=2;items[ni].idx=0;ni++;
        items[ni].z=4.6f;items[ni].kind=5;items[ni].idx=0;ni++;
        items[ni].z=4.6f;items[ni].kind=5;items[ni].idx=1;ni++;
        items[ni].z=4.6f;items[ni].kind=5;items[ni].idx=2;ni++;
        qsort(items,ni,sizeof(Item),cmp);

        glUseProgram(sceneP);
        glUniformMatrix4fv(s_p,1,GL_FALSE,proj);glUniformMatrix4fv(s_v,1,GL_FALSE,view);
        glUniform3f(s_c,eye[0],eye[1],eye[2]);glUniform1f(s_t,t);glUniform1f(s_sel,(pmode==PM_DESK)?(float)sel:-1.0f);
        /* scene materials reflect the silhouetted env; sky/water keep the clean one */
        glBindTexture(GL_TEXTURE_CUBE_MAP,envTexS);
        glUniform1f(s_refl,1.0f);
        /* reflections: mirrored copies paint onto the water surface itself,
           so they bypass depth (real objects drawn after re-occlude them) */
        PT_B(2);
        if(tg_refl){
        glCullFace(GL_FRONT);/* T7: m_mirror flips winding */
        glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);
        for(int k=0;k<ni;k++){if(items[k].kind==6)continue;
            if(items[k].kind==0||items[k].kind==3||items[k].kind==4)continue; // skip small-object reflections
            float mat,obj;int mi2=imodel(&items[k],t,model,&mat,&obj);m_mirror(model);
            glUniformMatrix4fv(s_m,1,GL_FALSE,model);glUniform1f(s_mat,mat);glUniform1f(s_obj,obj);
            glBindBuffer(GL_ARRAY_BUFFER,vbo[mi2]);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo[mi2]);
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,24,(void*)0);glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,24,(void*)(12));
            glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
            glDrawElements(GL_TRIANGLES,meshes[mi2]->ni,GL_UNSIGNED_SHORT,0);}
        glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glCullFace(GL_BACK);
        }
        PT_E(2);
        PT_B(3);
        glUniform1f(s_refl,0.0f);
        /* T10: rebuild the merged spiral VBO (positions only - see setup) */
        {float*sp=spv;
         for(int i=0;i<N_STEPS;i++){
             float a=i*0.28f+t*0.15f,c=cosf(-a),s=sinf(-a);
             float tx=3.1f*cosf(a),ty=0.15f+i*0.115f,tz=-3.4f+3.1f*sinf(a);
             for(int v=0;v<24*6;v+=6){
                 float px=m_box.v[v]*1.30f,py=m_box.v[v+1]*0.13f,pz=m_box.v[v+2]*0.80f;
                 /* matches m_model column-major layout: x'=c*px+s*pz, z'=-s*px+c*pz */
                 sp[v]=c*px+s*pz+tx;sp[v+1]=py+ty;sp[v+2]=-s*px+c*pz+tz;
                 sp[v+3]=m_box.v[v+3];sp[v+4]=m_box.v[v+4];sp[v+5]=m_box.v[v+5];}
             sp+=24*6;}
         glBindBuffer(GL_ARRAY_BUFFER,spiralVbo);
         glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(spv),spv);}
        for(int k=0;k<ni;k++){
            if(items[k].kind==0)continue;/* T10: spiral drawn once, merged */
            float mat,obj;int mi2=imodel(&items[k],t,model,&mat,&obj);
            glUniformMatrix4fv(s_m,1,GL_FALSE,model);glUniform1f(s_mat,mat);glUniform1f(s_obj,obj);
            glBindBuffer(GL_ARRAY_BUFFER,vbo[mi2]);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo[mi2]);
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,24,(void*)0);glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,24,(void*)(12));
            glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
            if(mi2==7)glDrawArrays(GL_LINES,0,m_wire.nv);
            else glDrawElements(GL_TRIANGLES,meshes[mi2]->ni,GL_UNSIGNED_SHORT,0);}
        /* T10: the whole spiral in one draw call */
        glUniformMatrix4fv(s_m,1,GL_FALSE,s_ident);glUniform1f(s_mat,3);glUniform1f(s_obj,-1.0f);
        glBindBuffer(GL_ARRAY_BUFFER,spiralVbo);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,spiralIbo);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,24,(void*)0);glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,24,(void*)(12));
        glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
        glDrawElements(GL_TRIANGLES,N_STEPS*m_box.ni,GL_UNSIGNED_SHORT,0);
        PT_E(3);
        glDisable(GL_CULL_FACE);/* T7: sky/labels/ui need no culling */

        if(tg_sky){/* T5: sky last at far depth - LEQUAL + depth-mask off so the
                      quad only paints background pixels (clear depth 1.0); water
                      and objects keep their depth, reflections survive. */
        PT_B(6);
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_FALSE);
        glUseProgram(bakeP);
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,skyBakeTex);
        glBindBuffer(GL_ARRAY_BUFFER,skyVbo);glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        glDepthMask(GL_TRUE);glDepthFunc(GL_LESS);
        PT_E(6);
        }

        if(tg_ui){/* T2: --no-ui skips labels AND ui_draw */
        PT_B(4);
        glUseProgram(lblP);
        glUniformMatrix4fv(l_p,1,GL_FALSE,proj);glUniformMatrix4fv(l_v,1,GL_FALSE,view);
        for(int i=0;i<3;i++){const LabelTex*L=&labels[i];
            float lx=(i-1)*2.8f,ly=1.7f+0.08f*sinf(t*1.5f+i);
            float hh=0.17f,hw=hh*(float)L->w/(float)L->h,cy=ly-1.15f,cz=4.55f;
            float vt[20]={lx-hw,cy+hh,cz,0,0, lx-hw,cy-hh,cz,0,1, lx+hw,cy+hh,cz,1,0, lx+hw,cy-hh,cz,1,1};
            glBindBuffer(GL_ARRAY_BUFFER,lblVbo[i]);glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(vt),vt);
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,20,(void*)0);glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,20,(void*)(12));
            glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
            glBindTexture(GL_TEXTURE_2D,lblTex[i]);
            if(i==sel)glUniform3f(l_col,1.0f,0.55f+0.20f*sinf(t*5.0f),0.15f);else glUniform3f(l_col,0.95f,0.95f,1.0f);
            glDrawArrays(GL_TRIANGLE_STRIP,0,4);}
        PT_E(4);
        PT_B(5);
        if(pmode==PM_DESK) ui_draw(proj,view,t);
        PT_E(5);
        }
        }
        if(pmode==PM_TERM) termdraw_draw(proj,view,mono()-t0);
        /* T3: no blit - FB 0 (the surface) already holds the finished frame.
           Present-time state cleanup as the blit used to do. */
        glDisable(GL_DEPTH_TEST);glDisableVertexAttribArray(1);
        if(rframes==0){GLenum e;int n=0;while((e=glGetError())!=GL_NO_ERROR&&n<8){printf("GLERR 0x%x\n",e);n++;}}
        if(!scanout)glFinish();
        if(scanout){
            if(serial)glFinish();/* T1 --serial: serialize before present so runs are comparable */
            double ts0=mono();eglSwapBuffers(dpy,surf);tswap=mono()-ts0;/* T1 */
            struct gbm_bo*bo=gbm_surface_lock_front_buffer(gs);
            if(bo){uint32_t fb=0;int found=0;
                for(int q=0;q<fbn;q++)if(fbc[q].b==bo){fb=fbc[q].fb;found=1;break;}
                if(!found){uint32_t h=gbm_bo_get_handle(bo).u32,stride=gbm_bo_get_stride(bo),
                    off=gbm_bo_get_offset(bo,0),fmt=gbm_bo_get_format(bo);
                    uint32_t hs[4]={h,0,0,0},st[4]={stride,0,0,0},of[4]={off,0,0,0};
                    if(drmModeAddFB2(fd,W,H,fmt,hs,st,of,&fb,0)==0&&fbn<4){fbc[fbn].b=bo;fbc[fbn].fb=fb;fbn++;}}
                if(fb){if(!kms_set){
                        if(nosetcrtc&&kms_crtc){kms_set=1;fprintf(stderr,"fliponly: borrowing active crtc=%u conn=%u\n",kms_crtc,kms_conn);}
                        else{int r=drmModeSetCrtc(fd,kms_crtc,fb,0,0,&kms_conn,1,&kms_mode);
                        if(r==0){kms_set=1;fprintf(stderr,"setcrtc ok conn=%u crtc=%u %ux%u\n",kms_conn,kms_crtc,kms_mode.hdisplay,kms_mode.vdisplay);}
                        else if(++kms_fails<=5||kms_fails%100==0)
                            fprintf(stderr,"setcrtc FAILED r=%d errno=%d conn=%u crtc=%u %ux%u\n",r,errno,kms_conn,kms_crtc,kms_mode.hdisplay,kms_mode.vdisplay);
                        if(kms_fails>=20){fprintf(stderr,"setcrtc failing persistently - exiting for systemd retry\n");exit(1);}}}
                      else if(!noflip){/* SetPlane: crtc_w/h (present_w/h) are the DESTINATION
                          size on the CRTC, src_w/h are the SOURCE (framebuffer) size in 16.16.
                          present_w/h come from the CRTC's ACTIVE mode on the borrow path, so a
                          720p build scales up to fill a 1080p panel instead of landing as a
                          1280x720 box in the corner. Identical to the old W,H behaviour when
                          the render size equals the active mode. */
                          double tp0=mono();/* T1 */
                          int r=nosetcrtc?drmModeSetPlane(fd,kms_plane,kms_crtc,fb,0,0,0,present_w,present_h,0,0,(uint32_t)W<<16,(uint32_t)H<<16):drmModePageFlip(fd,kms_crtc,fb,0,NULL);
                          tsp=mono()-tp0;
                            if(r==0&&nosetcrtc&&!sp_ok){sp_ok=1;fprintf(stderr,"setplane ok - presenting into borrowed crtc=%u plane=%u\n",kms_crtc,kms_plane);}
                            else if(r&&r!=-EBUSY&&++flip_fails<=5)fprintf(stderr,"%s FAILED r=%d errno=%d\n",nosetcrtc?"setplane":"pageflip",r,errno);}}
                old=prev;prev=bo;}
            /* B6: split sec/nsec so any non-negative --fps_ms is valid; the old
               {0, fps_ms*1000000} form EINVAL'd at >=1000 and busy-looped. */
            double tl0=mono();/* T1 */
            struct timespec ts={(time_t)(fps_ms/1000),(long)(fps_ms%1000)*1000000};nanosleep(&ts,NULL);
            tslp=mono()-tl0;
            /* release the buffer two generations back: it stopped being
               scanned out when the last flip latched at vblank */
            if(old){gbm_surface_release_buffer(gs,old);old=0;}
        }
        /* redraw-on-demand bookkeeping: remember what this frame drew */
        if(app){ui_snap_take(&last_snap,(long long)time(NULL));last_valid=1;}
        else last_valid=0;
        /* T9: latency sample = post-present wall time - press event time
           (both CLOCK_REALTIME - see rtmono) */
        if(evStamp>0){flirt[fli%128]=rtmono()-evStamp;fli++;evStamp=0;}
        /* B6: real frame period, measured end to end (render + swap + present +
           sleep). Reported on a wall-clock interval because scanout runs
           1,000,000 frames and never reaches the summary line.
           T1: samples pushed to rings; component avg/p95 + the present
           verdict print every NRING frames; perf line gains avg/p95. */
        {
            rframes++;
            double tn=mono();
            double dt=tn-tPrev;tPrev=tn;
            if(rframes>1){
                if(dt<fMin)fMin=dt;if(dt>fMax)fMax=dt;
                frt[rn%NRING]=dt;fswap[rn%NRING]=tswap;fsetp[rn%NRING]=tsp;fslep[rn%NRING]=tslp;
                fcpu[rn%NRING]=dt-tswap-tsp-tslp;rn++;
            }
            if(rn>0&&rn%NRING==0){
                double cmn,cav,cp9,cmx,smn,sav,sp9,smx,pmn,pav,pp9,pmx,lmn,lav,lp9,lmx;
                ring_stat(fcpu,rn,&cmn,&cav,&cp9,&cmx);
                ring_stat(fswap,rn,&smn,&sav,&sp9,&smx);
                ring_stat(fsetp,rn,&pmn,&pav,&pp9,&pmx);
                ring_stat(fslep,rn,&lmn,&lav,&lp9,&lmx);
                fprintf(stderr,"timing %df avg/p95 ms: cpu %.2f/%.2f swap %.2f/%.2f setplane %.2f/%.2f sleep %.2f/%.2f\n",
                        NRING,cav*1000,cp9*1000,sav*1000,sp9*1000,pav*1000,pp9*1000,lav*1000,lp9*1000);
                if(fli>0){/* T9: input latency avg/p95 over the last <=128 samples */
                    static double lb[128];int n=(fli<128)?(int)fli:128;
                    for(int i=0;i<n;i++)lb[i]=flirt[(fli-n+i)%128];
                    qsort(lb,n,sizeof(double),cmp_d);
                    double s2=0;for(int i=0;i<n;i++)s2+=lb[i];
                    int i95=(int)(n*0.95);if(i95>n-1)i95=n-1;
                    fprintf(stderr,"input latency avg/p95 %.1f/%.1f ms (%d samples; keyev %ld stamp %ld stale %ld)\n",
                            s2/n*1000,lb[i95]*1000,n,nKeyEv,nStamp,nStale);
                }
                if(pass_time){
                    static const char*nm[NPASS]={"clear","water","refl","scene","lbl","ui","sky"};
                    char buf[256];int off=0;
                    for(int q=0;q<NPASS;q++){double m2,a2,p2,x2;
                        ring_stat(pring[q],prn[q],&m2,&a2,&p2,&x2);
                        off+=snprintf(buf+off,sizeof(buf)-off,"%s %.1f/%.1f ",nm[q],a2*1000,p2*1000);}
                    fprintf(stderr,"passes %df avg/p95 ms: %s\n",NRING,buf);
                }
                if(scanout&&!verdict_done){
                    verdict_done=1;
                    double sw[NRING],sp[NRING];
                    memcpy(sw,fswap,sizeof(sw));memcpy(sp,fsetp,sizeof(sp));
                    qsort(sw,NRING,sizeof(double),cmp_d);qsort(sp,NRING,sizeof(double),cmp_d);
                    /* med >= 8 ms => the call waits on vblank (16.7 ms grid);
                       non-blocking presents come back in well under 1 ms */
                    fprintf(stderr,"present verdict: swap_blocks=%s setplane_blocks=%s (swap med %.1f ms, setplane med %.1f ms, vblank ~16.7 ms)\n",
                            sw[NRING/2]*1000>=8.0?"yes":"no",sp[NRING/2]*1000>=8.0?"yes":"no",
                            sw[NRING/2]*1000,sp[NRING/2]*1000);
                }
            }
            if(tn-tLast>=5.0){
                tLast=tn;
                if(fMin<1e8){
                    double mn,av,p9,mx;
                    ring_stat(frt,rn,&mn,&av,&p9,&mx);
                    fprintf(stderr,"perf %ld frames %.1fs = %.1f fps wall | frame min/avg/p95/max %.1f/%.1f/%.1f/%.1f ms\n",
                            rframes,tn-t0,rframes/(tn-t0),fMin*1000.0,av*1000,p9*1000,fMax*1000.0);
                }else
                    fprintf(stderr,"perf %ld frames %.1fs = %.1f fps wall\n",
                            rframes,tn-t0,rframes/(tn-t0));
            }
        }
    }
    double t1=mono();
    printf("Rendered %ld frames in %.3fs -> %.1f fps (wall clock)\n",rframes,t1-t0,rframes/(t1-t0));
    if(rframes>1&&fMin<1e8)
        printf("frame time min/avg/max: %.1f / %.1f / %.1f ms\n",
               fMin*1000.0,(t1-t0)/(rframes-1)*1000.0,fMax*1000.0);

    static unsigned char px[W*H*4];
    glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,px);
    FILE*fp=fopen("/tmp/scene.ppm","wb");
    if(fp){fprintf(fp,"P6\n%d %d\n255\n",W,H);
        for(int y=H-1;y>=0;y--)for(int x=0;x<W;x++){unsigned char*q=&px[(y*W+x)*4];fputc(q[0],fp);fputc(q[1],fp);fputc(q[2],fp);}
        fclose(fp);printf("Wrote /tmp/scene.ppm\n");}
    eglMakeCurrent(dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    eglTerminate(dpy);gbm_surface_destroy(gs);gbm_device_destroy(gbm);close(fd);
    return 0;
}