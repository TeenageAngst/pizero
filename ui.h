/*
 * ui.h - in-scene keyboard-driven UI for the Y2K desktop.
 * States: 0=scene, 1=music window, 2=WireGuard panel, 3=peer detail, 4=editor,
 * 5=exit-to-terminal confirm (Esc from the bare scene; Enter quits to console).
 * Esc closes/backs out everywhere; every panel shows its own key hints.
 * Text = Consolas atlas (font_data.h) cutout quads, accumulated per frame and
 * drawn in ONE per-vertex-color batch (ui_text_flush); panels = flat quads.
 */
#ifndef UI_H
#define UI_H
#include <strings.h>
#include <time.h>
#include <math.h>
#include "font_data.h"
#include "keymap.h"
#include "wgctl.h"

static int ui_state=0;
static int ui_quit=0;/* exit-confirm dialog: scene.c breaks its loop, exits 0 */
static int mm_sel=0, mt_sel=0, mvol=7;
static char mtracks[24][48]; static int ntracks=0;

static WgApp wg;
static int wg_sel=0, wg_top=0, wg_on_exit=0, wg_exit_ask=0;
static KmState ui_km;

static GLuint ui_prog=0, ui_tex_prog=0, ui_fill_prog=0, ui_font=0, ui_vbo=0, ui_tvbo=0, ui_cvbo=0;
static int ui_colU=0, ui_pU=0, ui_vU=0;
static int ui_tP=0, ui_tV=0, ui_tTex=0;
static int ui_fP=0, ui_fV=0;
static float ui_z=6.05f;
static float ui_alpha=1.0f;
#define UI_VF (1600*6*5)
/* one text batch per frame: 8 floats per vertex (x,y,z,u,v,r,g,b) */
#define UI_MAX_GLYPHS 1600
#define UI_TVF (UI_MAX_GLYPHS*6*8)
static float ui_tbuf[UI_TVF];
static int ui_tn=0;
/* EXIT cone: 48 side triangles, 6 floats per vertex (x,y,z,r,g,b) */
#define UI_CONE_SEG 48
static float ui_cone_v[UI_CONE_SEG*3*6];

static void ui_quad(float x0,float y0,float x1,float y1,float z,
                    float r,float g,float b,float*vb,int*vi){
    float v[6][5]={{x0,y0,z,0,0},{x1,y0,z,0,0},{x0,y1,z,0,0},
                   {x0,y1,z,0,0},{x1,y0,z,0,0},{x1,y1,z,0,0}};
    for(int k=0;k<6;k++){vb[*vi+0]=v[k][0];vb[*vi+1]=v[k][1];vb[*vi+2]=v[k][2];(*vi)+=3;}
}
/* accumulate glyph quads into the frame's text batch (no GL calls) */
static void ui_text(const char*s,float x,float y,float sc,float r,float g,float b){
    if(!s)return;
    int n=0;
    for(const char*p=s;*p;p++){
        if(ui_tn+48>UI_TVF)break;
        unsigned char c=(unsigned char)*p; if(c<32||c>126)continue;
        int gi=c-32, gx=(gi%FONT_COLS)*FONT_CW, gy=(gi/FONT_COLS)*FONT_CH;
        float u0=(float)gx/FONT_W, v0=(float)gy/FONT_H;
        float u1=(float)(gx+FONT_CW)/FONT_W, v1=(float)(gy+FONT_CH)/FONT_H;
        float px=x+n*FONT_CW*0.62f*sc, py=y;
        float cw=FONT_CW*0.62f*sc, ch=FONT_CH*sc;
        float q[6][8]={{px,py,ui_z,u0,v0,r,g,b},{px,py-ch,ui_z,u0,v1,r,g,b},{px+cw,py,ui_z,u1,v0,r,g,b},
                       {px,py-ch,ui_z,u0,v1,r,g,b},{px+cw,py-ch,ui_z,u1,v1,r,g,b},{px+cw,py,ui_z,u1,v0,r,g,b}};
        for(int k=0;k<6;k++){for(int m=0;m<8;m++)ui_tbuf[ui_tn+m]=q[k][m];ui_tn+=8;}
        n++;
    }
}
/* one textured draw for the whole frame's text */
static void ui_text_flush(float*proj,float*view){
    if(!ui_tn)return;
    glUseProgram(ui_tex_prog);
    glUniformMatrix4fv(ui_tP,1,GL_FALSE,proj);
    glUniformMatrix4fv(ui_tV,1,GL_FALSE,view);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,ui_font);
    glBindBuffer(GL_ARRAY_BUFFER,ui_tvbo);
    glBufferSubData(GL_ARRAY_BUFFER,0,(size_t)ui_tn*sizeof(float),ui_tbuf);
    glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,32,(void*)0);
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,32,(void*)(12));
    glVertexAttribPointer(2,3,GL_FLOAT,GL_FALSE,32,(void*)(20));
    glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);glEnableVertexAttribArray(2);
    glDrawArrays(GL_TRIANGLES,0,ui_tn/8);
    ui_tn=0;
    glDisableVertexAttribArray(2);
}
/* rotate local (x,y,z): spin about y (ang), tilt about z (TAU), precess about
   y (psi) - the tilt+precession is the cone's gentle axial wobble */
static void ui_rot3(float x,float y,float z,
                    float ca,float sa,float ct,float st,float cp,float sp,float*o){
    float x1= ca*x+sa*z,      y1=y,           z1=-sa*x+ca*z;/* spin */
    float x2= ct*x1-st*y1,    y2=st*x1+ct*y1, z2=z1;        /* tilt */
    o[0]=cp*x2+sp*z2; o[1]=y2; o[2]=-sp*x2+cp*z2;           /* precess */
}
/* low-poly shaded cone for the EXIT button: UI_CONE_SEG side triangles, one draw call */
static void ui_cone(float cx,float by,float cz,float radius,float height,float ang,float r,float g,float b){
    const float lx=-0.60f,ly=0.50f,lz=0.35f;/* fixed side-top light: reads volume */
    const float ll=sqrtf(lx*lx+ly*ly+lz*lz);
    const float dx=lx/ll,dy=ly/ll,dz=lz/ll;
    const float step=6.2831853f/(float)UI_CONE_SEG;
    const float TAU=0.22f;/* gentle axial tilt: the apex traces a small circle */
    const float ct=cosf(TAU), st=sinf(TAU);
    const float psi=0.35f*ang;/* the tilt direction precesses more slowly */
    const float cp=cosf(psi), sp=sinf(psi);
    const float ca=cosf(ang), sa=sinf(ang);
    for(int i=0;i<UI_CONE_SEG;i++){
        float a0=(float)i*step, a1=(float)(i+1)*step;
        float am=((float)i+0.5f)*step;
        float nx=height*cosf(am), ny=radius, nz=height*sinf(am);/* outward face normal (local) */
        float nr=sqrtf(nx*nx+ny*ny+nz*nz);
        float rn[3];ui_rot3(nx/nr,ny/nr,nz/nr,ca,sa,ct,st,cp,sp,rn);
        float d=rn[0]*dx+rn[1]*dy+rn[2]*dz; if(d<0.0f)d=0.0f;
        float lit=0.32f+0.68f*d;
        float bv[3][3]={{radius*cosf(a0),0.0f,radius*sinf(a0)},/* base, base, apex */
                        {radius*cosf(a1),0.0f,radius*sinf(a1)},
                        {0.0f,height,0.0f}};
        for(int k=0;k<3;k++){
            float w[3];ui_rot3(bv[k][0],bv[k][1],bv[k][2],ca,sa,ct,st,cp,sp,w);
            ui_cone_v[i*18+k*6+0]=cx+w[0];ui_cone_v[i*18+k*6+1]=by+w[1];ui_cone_v[i*18+k*6+2]=cz+w[2];
            ui_cone_v[i*18+k*6+3]=r*lit;  ui_cone_v[i*18+k*6+4]=g*lit;  ui_cone_v[i*18+k*6+5]=b*lit;
        }
    }
    glUseProgram(ui_fill_prog);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER,ui_cvbo);
    glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(ui_cone_v),ui_cone_v);
    glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,24,(void*)0);
    glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,24,(void*)(12));
    glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDrawArrays(GL_TRIANGLES,0,UI_CONE_SEG*3);
}
static void ui_flush(float*proj,float*view,int*vi,float r,float g,float b,GLuint prog,float*vb){
    if(!*vi)return;
    glUseProgram(prog);
    glUniformMatrix4fv(ui_pU,1,GL_FALSE,proj);
    glUniformMatrix4fv(ui_vU,1,GL_FALSE,view);
    glUniform4f(ui_colU,r,g,b,ui_alpha);
    glBindBuffer(GL_ARRAY_BUFFER,ui_vbo);
    glBufferSubData(GL_ARRAY_BUFFER,0,(size_t)*vi*sizeof(float),vb);
    glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,12,(void*)0);
    glEnableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDrawArrays(GL_TRIANGLES,0,*vi/3);
    *vi=0;
}
static void ui_panel(float x0,float y0,float x1,float y1,float z,
                     float r,float g,float b,float*proj,float*view,float*vb,int*vi){
    /* dark frame, then inset face */
    ui_quad(x0,y0,x1,y1,z,r,g,b,vb,vi);
    ui_flush(proj,view,vi,r,g,b,ui_prog,vb);
    ui_quad(x0+0.04f,y0+0.04f,x1-0.04f,y1-0.04f,z+0.01f,r*0.10f,g*0.12f,b*0.20f,vb,vi);
    ui_flush(proj,view,vi,r*0.10f,g*0.12f,b*0.20f,ui_prog,vb);
}
static float ui_w(const char*s,float sc){return (float)strlen(s)*FONT_CW*0.62f*sc;}
static const WgPeer *ui_cur_peer(void){
    int n=wg.model.npeers;
    if(n<=0)return NULL;
    int i=wg_sel;
    if(i<0)i=0;
    if(i>=n)i=n-1;
    return &wg.model.peers[i];
}
static const char *ui_peer_label(const WgPeer*p){
    static char buf[WG_KEY_MAX];
    if(!p)return "";
    if(p->name[0])return p->name;
    wg_short_key(p->pubkey,buf,sizeof buf);
    return buf;
}
static void ui_force(int u){ui_state=(u>=0&&u<=5)?u:0;}
static void ui_tick(double now){
    wg.refresh_enabled=(ui_state==2||ui_state==3)?1:0;
    wg.pubip_wanted=(ui_state==2)?1:0;
    if((ui_state>=2&&ui_state<=4)||wg_is_busy(&wg)) wg_tick(&wg,now);
    int n=wg.model.npeers;
    if(n<=0){
        /* EXIT is the only item and stays selected across refreshes */
        wg_sel=0; wg_top=0; wg_on_exit=1;
    }else{
        if(wg_sel<0)wg_sel=0;
        if(wg_sel>n-1)wg_sel=n-1;
        int maxtop=n-6; if(maxtop<0)maxtop=0;
        if(wg_top<0)wg_top=0;
        if(wg_top>maxtop)wg_top=maxtop;
        /* wg_on_exit preserved: EXIT stays selected when the count changes */
    }
    if(ui_state==3&&n==0) ui_state=2;
}
static void ui_init(void){
    /* flat-color panel program */
    const char*vs="attribute vec3 aPos;uniform mat4 uProj,uView;"
        "void main(){gl_Position=uProj*uView*vec4(aPos,1.0);}";
    const char*fs="precision mediump float;uniform vec4 u_col;"
        "void main(){gl_FragColor=u_col;}";
    GLuint v=glCreateShader(GL_VERTEX_SHADER);glShaderSource(v,1,&vs,NULL);glCompileShader(v);
    GLuint f=glCreateShader(GL_FRAGMENT_SHADER);glShaderSource(f,1,&fs,NULL);glCompileShader(f);
    ui_prog=glCreateProgram();glBindAttribLocation(v,0,"aPos");
    glAttachShader(ui_prog,v);glAttachShader(ui_prog,f);glLinkProgram(ui_prog);
    ui_colU=glGetUniformLocation(ui_prog,"u_col");ui_pU=glGetUniformLocation(ui_prog,"uProj");
    ui_vU=glGetUniformLocation(ui_prog,"uView");
    glGenTextures(1,&ui_font);glBindTexture(GL_TEXTURE_2D,ui_font);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,GL_ALPHA,FONT_W,FONT_H,0,GL_ALPHA,GL_UNSIGNED_BYTE,font_rgba);
    glGenBuffers(1,&ui_vbo);glBindBuffer(GL_ARRAY_BUFFER,ui_vbo);
    glBufferData(GL_ARRAY_BUFFER,UI_VF*sizeof(float),NULL,GL_DYNAMIC_DRAW);
    /* batched per-vertex-color text program (aPos/aUv/aCol) */
    {
        const char*tvs="attribute vec3 aPos;attribute vec2 aUv;attribute vec3 aCol;"
            "uniform mat4 uProj,uView;varying vec2 vUv;varying vec3 vCol;"
            "void main(){vUv=aUv;vCol=aCol;gl_Position=uProj*uView*vec4(aPos,1.0);}";
        const char*tfs="precision mediump float;uniform sampler2D uTex;varying vec2 vUv;varying vec3 vCol;"
            "void main(){vec4 c=texture2D(uTex,vUv);if(c.a<0.5)discard;gl_FragColor=vec4(vCol,1.0);}";
        GLuint tv=glCreateShader(GL_VERTEX_SHADER);glShaderSource(tv,1,&tvs,NULL);glCompileShader(tv);
        GLuint tf=glCreateShader(GL_FRAGMENT_SHADER);glShaderSource(tf,1,&tfs,NULL);glCompileShader(tf);
        ui_tex_prog=glCreateProgram();
        glBindAttribLocation(tv,0,"aPos");glBindAttribLocation(tv,1,"aUv");glBindAttribLocation(tv,2,"aCol");
        glAttachShader(ui_tex_prog,tv);glAttachShader(ui_tex_prog,tf);glLinkProgram(ui_tex_prog);
        ui_tP=glGetUniformLocation(ui_tex_prog,"uProj");ui_tV=glGetUniformLocation(ui_tex_prog,"uView");
        ui_tTex=glGetUniformLocation(ui_tex_prog,"uTex");
        glUseProgram(ui_tex_prog);glUniform1i(ui_tTex,0);
    }
    glGenBuffers(1,&ui_tvbo);glBindBuffer(GL_ARRAY_BUFFER,ui_tvbo);
    glBufferData(GL_ARRAY_BUFFER,UI_TVF*sizeof(float),NULL,GL_DYNAMIC_DRAW);
    /* vertex-color fill program for the EXIT cone (aPos/aCol) */
    {
        const char*fvs="attribute vec3 aPos;attribute vec3 aCol;uniform mat4 uProj,uView;"
            "varying vec3 vCol;void main(){vCol=aCol;gl_Position=uProj*uView*vec4(aPos,1.0);}";
        const char*ffs="precision mediump float;varying vec3 vCol;"
            "void main(){gl_FragColor=vec4(vCol,1.0);}";
        GLuint fv=glCreateShader(GL_VERTEX_SHADER);glShaderSource(fv,1,&fvs,NULL);glCompileShader(fv);
        GLuint ff=glCreateShader(GL_FRAGMENT_SHADER);glShaderSource(ff,1,&ffs,NULL);glCompileShader(ff);
        ui_fill_prog=glCreateProgram();
        glBindAttribLocation(fv,0,"aPos");glBindAttribLocation(fv,1,"aCol");
        glAttachShader(ui_fill_prog,fv);glAttachShader(ui_fill_prog,ff);glLinkProgram(ui_fill_prog);
        ui_fP=glGetUniformLocation(ui_fill_prog,"uProj");ui_fV=glGetUniformLocation(ui_fill_prog,"uView");
    }
    glGenBuffers(1,&ui_cvbo);glBindBuffer(GL_ARRAY_BUFFER,ui_cvbo);
    glBufferData(GL_ARRAY_BUFFER,sizeof(ui_cone_v),NULL,GL_DYNAMIC_DRAW);
    /* scan ~/music */
    DIR*d=opendir("/home/carl/music");
    if(d){struct dirent*e;
        while((e=readdir(d))&&ntracks<24){
            const char*n=e->d_name;size_t l=strlen(n);
            if(l>4){const char*x=n+l-4;
                if(!strcasecmp(x,".mp3")||!strcasecmp(x,".wav")||!strcasecmp(x,".ogg")||
                   !strcasecmp(x,".mod")){strncpy(mtracks[ntracks],n,47);ntracks++;}}
        }
        closedir(d);
    }
    if(ntracks==0){strncpy(mtracks[0],"(no tracks in ~/music)",47);ntracks=1;}
    wg_init(&wg);
    if(ui_state==2){
        wg_open(&wg);
    }else if(ui_state==3){
        wg_open(&wg);
        if(wg.model.npeers==0)ui_state=2;
    }else if(ui_state==4){
        wg_open(&wg);
        if(wg_editor_open(&wg)){ui_state=4;km_init(&ui_km);}
        else ui_state=2;
    }
}
static void ui_editor_key(int code,int value){
    KmEvent e=km_translate(&ui_km,code,value);
    if(wg_is_busy(&wg))return;
    if(e.kind==KM_NONE)return;
    if(e.kind==KM_KEY&&e.key==KM_K_ESCAPE&&!(e.mods&(KM_MOD_CTRL|KM_MOD_ALT))){
        if(wg_ed_escape(&wg.ed)){wg_editor_close(&wg);ui_state=2;}
        return;
    }
    wg_ed_clear_armed(&wg.ed);
    if(e.mods&(KM_MOD_CTRL|KM_MOD_ALT)){
        if(e.kind==KM_CHAR&&(e.mods&KM_MOD_CTRL)&&!(e.mods&KM_MOD_ALT)&&(e.ch=='s'||e.ch=='S'))
            wg_editor_save(&wg);
        return;
    }
    if(e.kind==KM_CHAR){
        wg_ed_insert(&wg.ed,(char)e.ch);
    }else if(e.kind==KM_KEY){
        switch(e.key){
        case KM_K_ENTER: wg_ed_newline(&wg.ed); break;
        case KM_K_BACKSPACE: wg_ed_backspace(&wg.ed); break;
        case KM_K_DEL: wg_ed_delete(&wg.ed); break;
        case KM_K_LEFT: wg_ed_move(&wg.ed,WG_ED_LEFT,10); break;
        case KM_K_RIGHT: wg_ed_move(&wg.ed,WG_ED_RIGHT,10); break;
        case KM_K_UP: wg_ed_move(&wg.ed,WG_ED_UP,10); break;
        case KM_K_DOWN: wg_ed_move(&wg.ed,WG_ED_DOWN,10); break;
        case KM_K_HOME: wg_ed_move(&wg.ed,WG_ED_HOME,10); break;
        case KM_K_END: wg_ed_move(&wg.ed,WG_ED_END,10); break;
        case KM_K_PGUP: wg_ed_move(&wg.ed,WG_ED_PGUP,10); break;
        case KM_K_PGDN: wg_ed_move(&wg.ed,WG_ED_PGDN,10); break;
        default: break;
        }
    }
    wg_ed_fit(&wg.ed,10,80);
}
static void ui_key(int code,int value,int*sel){
    if(ui_state==4){ui_editor_key(code,value);return;}
    if(!value)return;
    if(ui_state==0){
        if(code==KEY_LEFT)*sel=(*sel+2)%3;
        else if(code==KEY_RIGHT)*sel=(*sel+1)%3;
        else if(code==KEY_ENTER||code==KEY_SPACE){
            if(*sel==0)ui_state=1;
            else if(*sel==1){wg_sel=0;wg_top=0;wg_on_exit=0;wg_exit_ask=0;wg_open(&wg);ui_state=2;}
        }
        else if(code==KEY_ESC&&value==1)ui_state=5;/* exit-to-terminal confirm */
        return;
    }
    if(ui_state==5){
        /* exit-confirm: Enter quits to the console, Esc cancels. Press-only
           (value==1) so autorepeat can't flicker 5->0->5 while held. */
        if(value!=1)return;
        if(code==KEY_ENTER)ui_quit=1;
        else if(code==KEY_ESC)ui_state=0;
        return;
    }
    if(ui_state==1){
        if(code==KEY_ESC){ui_state=0;return;}
        if(code==KEY_UP&&mt_sel>0)mt_sel--;
        if(code==KEY_DOWN&&mt_sel<ntracks-1)mt_sel++;
        if(code==KEY_LEFT&&mvol>0)mvol--;
        if(code==KEY_RIGHT&&mvol<10)mvol++;
        return;
    }
    if(ui_state==2){
        int n=wg.model.npeers;
        if(wg_exit_ask){/* Esc exit confirmation: Enter exits, Esc cancels,
                           any other key cancels without acting */
            if(value!=1)return;
            if(code==KEY_ENTER){wg_exit_ask=0;ui_state=0;return;}
            wg_exit_ask=0;return;
        }
        if((code==KEY_UP||code==KEY_DOWN)&&(value==1||value==2)){
            if(n<=0)return; /* EXIT only: already selected */
            if(wg_on_exit){
                if(code==KEY_UP){wg_on_exit=0;wg_sel=n-1;}
                /* Down stays on EXIT */
            }else if(code==KEY_UP){
                if(wg_sel>0)wg_sel--;
            }else{
                if(wg_sel<n-1)wg_sel++;
                else wg_on_exit=1;
            }
            if(!wg_on_exit){
                if(wg_sel<wg_top)wg_top=wg_sel;
                if(wg_sel>=wg_top+6)wg_top=wg_sel-5;
            }
            return;
        }
        if(value!=1)return;
        if(code==KEY_ESC){wg_exit_ask=1;return;}
        if(code==KEY_ENTER){if(wg_on_exit||n==0){wg_exit_ask=0;ui_state=0;}else ui_state=3;return;}
        if(code==KEY_T){wg_toggle(&wg);return;}
        if(code==KEY_E){
            if(wg_editor_open(&wg)){ui_state=4;km_init(&ui_km);}
            return;
        }
        return;
    }
    if(ui_state==3){
        if(value==1&&(code==KEY_ENTER||code==KEY_ESC||code==KEY_BACKSPACE))ui_state=2;
        return;
    }
}
static void ui_draw(float*proj,float*view,float t){
    if(ui_state==0)return;
    float vb[UI_VF];int vi=0;
    const float z=6.0f, px=-3.3f, py=0.3f, pw=6.6f, ph=4.0f;
    ui_z=z+0.05f;
    /* dim backdrop (blended): MUSIC and the exit confirm - WireGuard app states
       2-4 run over scene.c's dark navy clear with no dim quad */
    if(ui_state==1||ui_state==5){
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    ui_alpha=0.72f;
    ui_quad(-6,-1,6,7,z-0.3f,0.02f,0.02f,0.05f,vb,&vi);
    ui_flush(proj,view,&vi,0.02f,0.02f,0.05f,ui_prog,vb);
    glDisable(GL_BLEND);ui_alpha=1.0f;
    }
    ui_panel(px,py,px+pw,py+ph,z,0.75f,0.78f,0.85f,proj,view,vb,&vi);
    float sc=0.010f, tx=px+0.25f, ty=py+ph-0.25f;
    char line[160];
    if(ui_state==1){
        ui_text("MUSIC",tx,ty,sc*1.6f,0.9f,0.95f,1.0f);
        ty-=0.35f;
        for(int i=0;i<ntracks;i++){
            snprintf(line,sizeof line,"%s%s",i==mt_sel?"> ":"  ",mtracks[i]);
            ui_text(line,tx,ty,sc,i==mt_sel?1.0f:0.75f,i==mt_sel?0.85f:0.78f,i==mt_sel?0.55f:0.85f);
            ty-=0.26f;
        }
        ty-=0.1f;
        snprintf(line,sizeof line,"NOW PLAYING: %s",ntracks>0?mtracks[mt_sel]:"-");
        ui_text(line,tx,ty,sc,0.8f,0.9f,1.0f);ty-=0.26f;
        char bars[32];int bi=0;for(int i=0;i<10;i++)bars[bi++]=i<mvol?'#':'.';bars[bi]=0;
        snprintf(line,sizeof line,"VOL [%s] %d/10",bars,mvol);
        ui_text(line,tx,ty,sc,0.8f,0.9f,1.0f);ty-=0.4f;
        ui_text("UP/DN SELECT   L/R VOLUME   ESC CLOSE",tx,ty,sc*0.9f,0.6f,0.65f,0.75f);
        ui_text_flush(proj,view);
        return;
    }
    if(ui_state==5){
        /* exit-confirm dialog: same amber as the WG EXIT confirm (ui_state==2) */
        ui_text("EXIT TO TERMINAL?",tx,ty,sc*1.3f,1.0f,0.85f,0.55f);
        ui_text("ENTER EXIT   ESC CANCEL",tx,ty-0.42f,sc*0.9f,1.0f,0.85f,0.55f);
        ui_text_flush(proj,view);
        return;
    }
    if(ui_state==2){
        ui_text("WIREGUARD",tx,ty,sc*1.6f,0.9f,0.95f,1.0f);
        const char*sw=wg_state_word(&wg);
        if(sw&&sw[0]){
            ui_text(sw,px+pw-0.25f-ui_w(sw,sc),ty,sc,1.0f,0.85f,0.55f);
        }else{
            const char*st=wg.up?"UP":"DOWN";
            ui_text(st,px+pw-0.25f-ui_w(st,sc),ty,sc,
                    wg.up?0.55f:0.6f,wg.up?1.0f:0.65f,wg.up?0.6f:0.75f);
        }
        snprintf(line,sizeof line,"%s %s udp/%s",WG_IFACE,
                 wg.model.address[0]?wg.model.address:"-",
                 wg.model.listen_port[0]?wg.model.listen_port:"-");
        ui_text(line,tx,ty-0.42f,sc,0.8f,0.9f,1.0f);
        /* endpoint clients paste into their config: public IP + listen port */
        if(wg.pubip_pending)
            snprintf(line,sizeof line,"ENDPOINT (querying...)");
        else if(wg.pubip[0]&&wg.model.listen_port[0])
            snprintf(line,sizeof line,"ENDPOINT %s:%s",wg.pubip,wg.model.listen_port);
        else if(wg.pubip[0])
            snprintf(line,sizeof line,"ENDPOINT %s",wg.pubip);
        else
            snprintf(line,sizeof line,"ENDPOINT (unknown)");
        ui_text(line,tx,ty-0.64f,sc,0.8f,0.9f,1.0f);
        if(wg.model.pubkey[0]){
            snprintf(line,sizeof line,"PUBLIC KEY %s",wg.model.pubkey);
            ui_text(line,tx,ty-0.86f,sc*0.9f,0.72f,0.82f,0.92f);
        }
        int n=wg.model.npeers;
        int exit_sel=wg_on_exit||n==0; /* selection/scroll clamps live in ui_tick */
        float ry=2.94f;
        if(n==0){
            ui_text("(no peers)",tx,ry,sc,0.6f,0.65f,0.75f);
        }else{
            for(int i=wg_top;i<n&&i<wg_top+6;i++){
                const WgPeer*p=&wg.model.peers[i];
                char label[WG_KEY_MAX],ago[32],rx[32],txs[32];
                if(p->name[0])snprintf(label,sizeof label,"%s",p->name);
                else wg_short_key(p->pubkey,label,sizeof label);
                wg_fmt_ago(p->handshake,(long long)time(NULL),ago,sizeof ago);
                wg_fmt_bytes(p->rx,rx,sizeof rx);
                wg_fmt_bytes(p->tx,txs,sizeof txs);
                snprintf(line,sizeof line,"%c %-10.10s %-16.16s %-11.11s %s / %s",
                         i==wg_sel&&!exit_sel?'>':' ',label,
                         p->allowed[0]?p->allowed:"-",ago,rx,txs);
                int sel=i==wg_sel&&!exit_sel;
                ui_text(line,tx,ry,sc,sel?1.0f:0.78f,sel?0.85f:0.82f,sel?0.55f:0.90f);
                ry-=0.25f;
            }
        }
        /* EXIT button: marker + spinning mint cone with the label written over
           it (z bumped in front of the cone), bottom band */
        ui_text(exit_sel?"> ":"  ",tx,1.20f,sc,
                exit_sel?1.0f:0.78f,exit_sel?0.85f:0.82f,exit_sel?0.55f:0.90f);
        glUseProgram(ui_fill_prog);
        glUniformMatrix4fv(ui_fP,1,GL_FALSE,proj);
        glUniformMatrix4fv(ui_fV,1,GL_FALSE,view);
        ui_cone(tx+0.42f,1.03f,ui_z+0.25f,0.13f,0.36f,0.6f*t,0.45f,1.0f,0.72f);
        {float lz=ui_z;ui_z+=0.42f;/* label in front of the cone's full swing */
         /* parallax: the label sits 0.17 nearer the camera than the cone, so
            scale its x/y toward the view axis to stay centered over the cone */
         float exx=-view[12],eyy=-view[13],eyz=-view[14];
         float f=(eyz-ui_z)/(eyz-(ui_z-0.17f));
         float lcx=exx+((tx+0.42f)-exx)*f;
         float lcy=eyy+((1.03f+0.36f*0.42f)-eyy)*f;/* cone visual centre */
         ui_text("EXIT",lcx-ui_w("EXIT",sc)*0.5f,lcy+FONT_CH*sc*0.5f,sc,0.93f,0.97f,1.0f);
         ui_z=lz;}
        if(wg_exit_ask){
            /* Esc exit confirmation dialog (status band) */
            ui_text("EXIT WIREGUARD?",tx,0.90f,sc*0.9f,1.0f,0.85f,0.55f);
            ui_text("ENTER EXIT   ESC STAY",tx,0.62f,sc*0.9f,1.0f,0.85f,0.55f);
        }else{
        if(wg.status[0]){
            snprintf(line,sizeof line,"%.78s",wg.status);
            ui_text(line,tx,0.90f,sc*0.9f,
                    wg.status_err?1.0f:1.0f,wg.status_err?0.45f:0.85f,wg.status_err?0.4f:0.55f);
        }
        ui_text("UP/DN SELECT  ENTER OPEN  T TOGGLE  E EDIT  ESC CLOSE",tx,0.62f,sc*0.9f,0.6f,0.65f,0.75f);
        }
        ui_text_flush(proj,view);
        return;
    }
    if(ui_state==3){
        const WgPeer*p=ui_cur_peer();
        ui_text(p?ui_peer_label(p):"PEER",tx,ty,sc*1.4f,0.9f,0.95f,1.0f);
        float y=ty-0.42f;
        const float vx=tx+1.05f;
        if(p){
            char val[512],ago[32],rx[32],txs[32],ka[16];
            ui_text("PUBLIC KEY",tx,y,sc,0.65f,0.72f,0.85f);
            ui_text(p->pubkey[0]?p->pubkey:"-",vx,y,sc,0.9f,0.95f,1.0f);
            y-=0.26f;
            const char*al=p->allowed[0]?p->allowed:"-";
            size_t alen=strlen(al),off=0;
            int first=1;
            do{
                char seg[67];
                size_t chunk=alen-off;
                if(chunk>66)chunk=66;
                memcpy(seg,al+off,chunk);seg[chunk]='\0';
                if(first)ui_text("ALLOWED IPS",tx,y,sc,0.65f,0.72f,0.85f);
                ui_text(seg,vx,y,sc,0.9f,0.95f,1.0f);
                y-=0.26f;
                off+=chunk;
                first=0;
            }while(off<alen);
            ui_text("ENDPOINT",tx,y,sc,0.65f,0.72f,0.85f);
            ui_text(p->endpoint[0]?p->endpoint:"(none)",vx,y,sc,0.9f,0.95f,1.0f);
            y-=0.26f;
            wg_fmt_ago(p->handshake,(long long)time(NULL),ago,sizeof ago);
            ui_text("HANDSHAKE",tx,y,sc,0.65f,0.72f,0.85f);
            ui_text(ago,vx,y,sc,0.9f,0.95f,1.0f);
            y-=0.26f;
            wg_fmt_bytes(p->rx,rx,sizeof rx);
            wg_fmt_bytes(p->tx,txs,sizeof txs);
            snprintf(val,sizeof val,"rx %s / tx %s",rx,txs);
            ui_text("TRANSFER",tx,y,sc,0.65f,0.72f,0.85f);
            ui_text(val,vx,y,sc,0.9f,0.95f,1.0f);
            y-=0.26f;
            if(p->keepalive>0)snprintf(ka,sizeof ka,"%ds",p->keepalive);
            else snprintf(ka,sizeof ka,"off");
            ui_text("KEEPALIVE",tx,y,sc,0.65f,0.72f,0.85f);
            ui_text(ka,vx,y,sc,0.9f,0.95f,1.0f);
            y-=0.26f;
            ui_text("PRESHARED",tx,y,sc,0.65f,0.72f,0.85f);
            ui_text(p->psk_set?"set":"none",vx,y,sc,0.9f,0.95f,1.0f);
            y-=0.26f;
        }
        ui_text("ENTER/BACKSPACE BACK   ESC BACK",tx,0.62f,sc*0.9f,0.6f,0.65f,0.75f);
        ui_text_flush(proj,view);
        return;
    }
    if(ui_state==4){
        snprintf(line,sizeof line,"EDIT %s%s",WG_CONF_FILE,wg.ed.dirty?" *":"");
        ui_text(line,tx,ty,sc*1.3f,0.9f,0.95f,1.0f);
        const char*sw=wg_state_word(&wg);
        if(sw&&sw[0])
            ui_text(sw,px+pw-0.25f-ui_w(sw,sc*0.9f),ty,sc*0.9f,1.0f,0.85f,0.55f);
        wg_ed_fit(&wg.ed,10,80);
        const float row0=ty-0.40f,rowstep=0.25f,adv=FONT_CW*0.62f*sc,chh=FONT_CH*sc;
        int caret_col=-1;
        if(wg.ed.cy>=wg.ed.top&&wg.ed.cy<wg.ed.top+10&&wg.ed.cx>=wg.ed.left&&wg.ed.cx<wg.ed.left+80)
            caret_col=wg.ed.cx-wg.ed.left;
        char tmp[96];
        for(int r=0;r<10;r++){
            int li=wg.ed.top+r;
            if(li>=wg.ed.nlines)break;
            int len=wg.ed.len[li];
            if(wg.ed.left>=len)continue;
            int nvis=len-wg.ed.left;
            if(nvis>80)nvis=80;
            float row_y=row0-(float)r*rowstep;
            int cc=(li==wg.ed.cy)?caret_col:-1;
            if(cc>=0&&cc<nvis){
                if(cc>0){
                    memcpy(tmp,wg.ed.line[li]+wg.ed.left,(size_t)cc);
                    tmp[cc]='\0';
                    ui_text(tmp,tx,row_y,sc,0.85f,0.9f,0.95f);
                }
                if(cc+1<nvis){
                    int k=nvis-cc-1;
                    memcpy(tmp,wg.ed.line[li]+wg.ed.left+cc+1,(size_t)k);
                    tmp[k]='\0';
                    ui_text(tmp,tx+(float)(cc+1)*adv,row_y,sc,0.85f,0.9f,0.95f);
                }
            }else{
                memcpy(tmp,wg.ed.line[li]+wg.ed.left,(size_t)nvis);
                tmp[nvis]='\0';
                ui_text(tmp,tx,row_y,sc,0.85f,0.9f,0.95f);
            }
        }
        if(caret_col>=0){
            int cr=wg.ed.cy-wg.ed.top;
            float row_y=row0-(float)cr*rowstep;
            float cx0=tx+(float)caret_col*adv;
            ui_quad(cx0,row_y-chh,cx0+adv,row_y,ui_z-0.005f,1.0f,0.85f,0.4f,vb,&vi);
            ui_flush(proj,view,&vi,1.0f,0.85f,0.4f,ui_prog,vb);
            if(wg.ed.cx<wg.ed.len[wg.ed.cy]){
                char g[2]={wg.ed.line[wg.ed.cy][wg.ed.cx],'\0'};
                ui_text(g,cx0,row_y,sc,0.08f,0.08f,0.12f);
            }
        }
        if(wg.ed.discard_armed){
            ui_text("UNSAVED - ESC AGAIN TO DISCARD",tx,0.90f,sc*0.9f,1.0f,0.45f,0.4f);
        }else if(wg.status[0]){
            snprintf(line,sizeof line,"%.78s",wg.status);
            ui_text(line,tx,0.90f,sc*0.9f,
                    wg.status_err?1.0f:1.0f,wg.status_err?0.45f:0.85f,wg.status_err?0.4f:0.55f);
        }
        ui_text("TYPE  ENTER  PGUP/PGDN  CTRL+S SAVE  ESC BACK",tx,0.62f,sc*0.9f,0.6f,0.65f,0.75f);
        ui_text_flush(proj,view);
        return;
    }
}
#endif
