/*
 * ui.h - in-scene keyboard-driven UI for the Y2K desktop.
 * States: 0=scene, 1=music window, 2=mail inbox, 3=mail view, 4=terminal.
 * Esc closes/backs out everywhere; every panel shows its own key hints.
 * Text = Consolas atlas (font_data.h) drawn as cutout quads; panels = flat quads.
 */
#ifndef UI_H
#define UI_H
#include <strings.h>
#include "font_data.h"

static int ui_state=0;
static int mm_sel=0, ml_sel=0, mv_msg=-1, mt_sel=0, mvol=7;
static char mtracks[24][48]; static int ntracks=0;
static const char* mtitles[3]={"READ ME FIRST","WELCOME TO THE GRID","RE: DESKTOP ORB"};
static const char* mfrom[3]={"grid","mom","orb daemon"};
static const char* mbox[3][5]={
    {"the marble orb is live on the tv.","arrows pick. enter opens.","esc closes.","- grid"},
    {"saw the new desktop tonight.","the copper sphere is very shiny.","good work. - mom"},
    {"reflection pass skipped 4 meshes.","you are welcome. - orb daemon"}};
static char tbuf[18][77]; static int trow=0,tcol=0;

static GLuint ui_prog=0, ui_font=0, ui_vbo=0;
static int ui_lblU=0, ui_colU=0, ui_pU=0, ui_vU=0;
static int ui_lTex=0, ui_lCol=0, ui_lP=0, ui_lV=0;
static float ui_z=6.05f;
static float ui_alpha=1.0f;
#define UI_VF (1600*6*5)

static void ui_quad(float x0,float y0,float x1,float y1,float z,
                    float r,float g,float b,float*vb,int*vi){
    float v[6][5]={{x0,y0,z,0,0},{x1,y0,z,0,0},{x0,y1,z,0,0},
                   {x0,y1,z,0,0},{x1,y0,z,0,0},{x1,y1,z,0,0}};
    for(int k=0;k<6;k++){vb[*vi+0]=v[k][0];vb[*vi+1]=v[k][1];vb[*vi+2]=v[k][2];(*vi)+=3;}
}
static void ui_text(const char*s,float x,float y,float sc,
                    float r,float g,float b,float*proj,float*view,float*vb,int*vi,GLuint lblP){
    if(!s)return;
    int n=0;
    for(const char*p=s;*p&&n<250;p++){
        if(*vi+30>UI_VF)break;
        unsigned char c=(unsigned char)*p; if(c<32||c>126)continue;
        int gi=c-32, gx=(gi%FONT_COLS)*FONT_CW, gy=(gi/FONT_COLS)*FONT_CH;
        float u0=(float)gx/FONT_W, v0=(float)gy/FONT_H;
        float u1=(float)(gx+FONT_CW)/FONT_W, v1=(float)(gy+FONT_CH)/FONT_H;
        float px=x+n*FONT_CW*0.62f*sc, py=y;
        float cw=FONT_CW*0.62f*sc, ch=FONT_CH*sc;
        float q[6][5]={{px,py,ui_z,u0,v0},{px,py-ch,ui_z,u0,v1},{px+cw,py,ui_z,u1,v0},
                       {px,py-ch,ui_z,u0,v1},{px+cw,py-ch,ui_z,u1,v1},{px+cw,py,ui_z,u1,v0}};
        for(int k=0;k<6;k++){vb[*vi+0]=q[k][0];vb[*vi+1]=q[k][1];vb[*vi+2]=q[k][2];
                             vb[*vi+3]=q[k][3];vb[*vi+4]=q[k][4];(*vi)+=5;}
        n++;
    }
    if(!n)return;
    glUseProgram(lblP);
    glUniformMatrix4fv(ui_lP,1,GL_FALSE,proj);
    glUniformMatrix4fv(ui_lV,1,GL_FALSE,view);
    glUniform3f(ui_lCol,r,g,b);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,ui_font);
    glBindBuffer(GL_ARRAY_BUFFER,ui_vbo);
    glBufferSubData(GL_ARRAY_BUFFER,0,(size_t)n*6*5*sizeof(float),vb);
    glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,20,(void*)0);
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,20,(void*)(12));
    glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
    glDrawArrays(GL_TRIANGLES,0,n*6);
    *vi=0;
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
/* A2: tbuf is [18][77] and sits among other file-scope globals. The old
   ui_term_put wrote tbuf[trow][tcol++] BEFORE the trow>=18 scroll check, so a
   printable char on the last row wrapped trow to 18 and wrote past tbuf into
   whatever follows it in BSS. Scroll first, then write. */
static void ui_term_scroll(void){
    if(trow<18)return;
    for(int i=1;i<18;i++)for(int j=0;j<76;j++)tbuf[i-1][j]=tbuf[i][j];
    trow=17;for(int j=0;j<76;j++)tbuf[17][j]=' ';
}
static void ui_term_put(char c){
    if(c=='\n'){trow++;tcol=0;ui_term_scroll();}
    else if(c=='\b'){if(tcol>0)tcol--;}
    else if((unsigned char)c>=32&&(unsigned char)c<=126){
        if(tcol>=76){trow++;tcol=0;}
        ui_term_scroll();/* clamp BEFORE the write - this ordering was the bug */
        if(trow>=0&&trow<18&&tcol>=0&&tcol<77)tbuf[trow][tcol++]=c;
    }
}
static char ui_keychar(int code){
    switch(code){
    case KEY_A:return 'a';case KEY_B:return 'b';case KEY_C:return 'c';case KEY_D:return 'd';
    case KEY_E:return 'e';case KEY_F:return 'f';case KEY_G:return 'g';case KEY_H:return 'h';
    case KEY_I:return 'i';case KEY_J:return 'j';case KEY_K:return 'k';case KEY_L:return 'l';
    case KEY_M:return 'm';case KEY_N:return 'n';case KEY_O:return 'o';case KEY_P:return 'p';
    case KEY_Q:return 'q';case KEY_R:return 'r';case KEY_S:return 's';case KEY_T:return 't';
    case KEY_U:return 'u';case KEY_V:return 'v';case KEY_W:return 'w';case KEY_X:return 'x';
    case KEY_Y:return 'y';case KEY_Z:return 'z';
    case KEY_1:return '1';case KEY_2:return '2';case KEY_3:return '3';case KEY_4:return '4';
    case KEY_5:return '5';case KEY_6:return '6';case KEY_7:return '7';case KEY_8:return '8';
    case KEY_9:return '9';case KEY_0:return '0';
    case KEY_SPACE:return ' ';case KEY_MINUS:return '-';case KEY_EQUAL:return '=';
    case KEY_LEFTBRACE:return '[';case KEY_RIGHTBRACE:return ']';case KEY_SEMICOLON:return ';';
    case KEY_APOSTROPHE:return '\'';case KEY_GRAVE:return '`';case KEY_BACKSLASH:return '\\';
    case KEY_COMMA:return ',';case KEY_DOT:return '.';case KEY_SLASH:return '/';
    }
    return 0;
}
static void ui_force(int u){ui_state=u;}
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
}
static void ui_key(int code,int value,int*sel){
    if(!value)return;
    if(ui_state==0){
        if(code==KEY_LEFT)*sel=(*sel+2)%3;
        else if(code==KEY_RIGHT)*sel=(*sel+1)%3;
        else if(code==KEY_ENTER||code==KEY_SPACE)
            ui_state=(*sel==0)?1:((*sel==1)?2:4);
        return;
    }
    if(code==KEY_ESC){ui_state=0;return;}
    if(ui_state==1){
        if(code==KEY_UP&&mt_sel>0)mt_sel--;
        if(code==KEY_DOWN&&mt_sel<ntracks-1)mt_sel++;
        if(code==KEY_LEFT&&mvol>0)mvol--;
        if(code==KEY_RIGHT&&mvol<10)mvol++;
        return;
    }
    if(ui_state==2){
        if(code==KEY_UP&&ml_sel>0)ml_sel--;
        if(code==KEY_DOWN&&ml_sel<2)ml_sel++;
        if(code==KEY_ENTER)mv_msg=ml_sel;
        return;
    }
    if(ui_state==3){
        if(code==KEY_ENTER||code==KEY_BACKSPACE)mv_msg=-1;
        return;
    }
    if(ui_state==4){
        if(code==KEY_ENTER)ui_term_put('\n');
        else if(code==KEY_BACKSPACE)ui_term_put('\b');
        else{char c=ui_keychar(code);if(c)ui_term_put(c);}
        return;
    }
}
static void ui_draw(float*proj,float*view,GLuint lblP){
    if(ui_state==0)return;
    float vb[UI_VF];int vi=0;
    const float z=6.0f, px=-3.3f, py=0.3f, pw=6.6f, ph=4.0f;
    ui_z=z+0.05f;
    /* dim backdrop (blended) */
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    ui_alpha=0.72f;
    ui_quad(-6,-1,6,7,z-0.3f,0.02f,0.02f,0.05f,vb,&vi);
    ui_flush(proj,view,&vi,0.02f,0.02f,0.05f,ui_prog,vb);
    glDisable(GL_BLEND);ui_alpha=1.0f;
    ui_panel(px,py,px+pw,py+ph,z,0.75f,0.78f,0.85f,proj,view,vb,&vi);
    float sc=0.010f, tx=px+0.25f, ty=py+ph-0.25f;
    char line[128];
    if(ui_state==1){
        ui_text("MUSIC",tx,ty,sc*1.6f,0.9f,0.95f,1.0f,proj,view,vb,&vi,lblP);
        ty-=0.35f;
        for(int i=0;i<ntracks;i++){
            snprintf(line,128,"%s%s",i==mt_sel?"> ":"  ",mtracks[i]);
            ui_text(line,tx,ty,sc,i==mt_sel?1.0f:0.75f,i==mt_sel?0.85f:0.78f,i==mt_sel?0.55f:0.85f,proj,view,vb,&vi,lblP);
            ty-=0.26f;
        }
        ty-=0.1f;
        snprintf(line,128,"NOW PLAYING: %s",ntracks>0?mtracks[mt_sel]:"-");
        ui_text(line,tx,ty,sc,0.8f,0.9f,1.0f,proj,view,vb,&vi,lblP);ty-=0.26f;
        char bars[32];int bi=0;for(int i=0;i<10;i++)bars[bi++]=i<mvol?'#':'.';bars[bi]=0;
        snprintf(line,128,"VOL [%s] %d/10",bars,mvol);
        ui_text(line,tx,ty,sc,0.8f,0.9f,1.0f,proj,view,vb,&vi,lblP);ty-=0.4f;
        ui_text("UP/DN SELECT   L/R VOLUME   ESC CLOSE",tx,ty,sc*0.9f,0.6f,0.65f,0.75f,proj,view,vb,&vi,lblP);
        return;
    }
    if(ui_state==2){
        ui_text("INBOX",tx,ty,sc*1.6f,0.9f,0.95f,1.0f,proj,view,vb,&vi,lblP);ty-=0.35f;
        for(int i=0;i<3;i++){
            snprintf(line,128,"%s%d. %s  [%s]",i==ml_sel?"> ":"  ",i+1,mtitles[i],mfrom[i]);
            ui_text(line,tx,ty,sc,i==ml_sel?1.0f:0.75f,i==ml_sel?0.85f:0.78f,i==ml_sel?0.55f:0.85f,proj,view,vb,&vi,lblP);
            ty-=0.26f;
        }
        ty-=0.3f;
        ui_text("UP/DN SELECT   ENTER READ   ESC CLOSE",tx,ty,sc*0.9f,0.6f,0.65f,0.75f,proj,view,vb,&vi,lblP);
        return;
    }
    if(ui_state==3){
        ui_text(mtitles[mv_msg<0?0:mv_msg],tx,ty,sc*1.4f,0.9f,0.95f,1.0f,proj,view,vb,&vi,lblP);
        ty-=0.3f;
        snprintf(line,128,"from: %s",mfrom[mv_msg<0?0:mv_msg]);
        ui_text(line,tx,ty,sc*0.9f,0.7f,0.75f,0.85f,proj,view,vb,&vi,lblP);ty-=0.3f;
        for(int i=0;i<5;i++){
            ui_text(mbox[mv_msg<0?0:mv_msg][i],tx,ty,sc,0.85f,0.88f,0.95f,proj,view,vb,&vi,lblP);
            ty-=0.24f;
        }
        ty-=0.2f;
        ui_text("ENTER/BACKSPACE BACK   ESC CLOSE",tx,ty,sc*0.9f,0.6f,0.65f,0.75f,proj,view,vb,&vi,lblP);
        return;
    }
    if(ui_state==4){
        ui_text("TERMINAL  /bin/sh",tx,ty,sc*1.4f,0.9f,0.95f,1.0f,proj,view,vb,&vi,lblP);
        float y0=ty-0.3f;ty=y0;
        for(int i=0;i<16;i++){
            tbuf[i][76]=0;
            ui_text(tbuf[i],tx,ty,sc*0.9f,0.75f,0.85f,0.8f,proj,view,vb,&vi,lblP);
            ty-=0.19f;
        }
        int cr=trow>15?15:trow;
        ui_text("_",tx+tcol*FONT_CW*0.62f*sc*0.9f,y0-cr*0.19f,
                sc*0.9f,0.9f,0.95f,1.0f,proj,view,vb,&vi,lblP);
        ui_text("TYPE TO ECHO   ESC CLOSE (pty shell: stage 2)",tx,py+0.35f,sc*0.9f,0.6f,0.65f,0.75f,proj,view,vb,&vi,lblP);
        return;
    }
}
#endif
