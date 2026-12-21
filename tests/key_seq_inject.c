/* key_seq_inject: hold a virtual keyboard and play a key sequence.
 * usage: key_seq_inject <press_after_ms> <spec>
 *   spec = comma-separated tokens, 100 ms apart:
 *     esc      KEY_ESC press+release
 *     enter    KEY_ENTER press+release
 *     escrep   KEY_ESC autorepeat (value 2, press only)
 *     enterrep KEY_ENTER autorepeat (value 2, press only)
 * The device stays alive 10 s after the sequence so a scene process started
 * after this can open the new /dev/input/eventN fd and drain the events.
 * Used by tests/exit_enter_smoke.sh to lock in the exit-confirm dialog. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <linux/uinput.h>

static void send_ev(int fd,int type,int code,int val){
    struct input_event ev;memset(&ev,0,sizeof(ev));
    ev.type=type;ev.code=code;ev.value=val;
    if(write(fd,&ev,sizeof(ev))!=(ssize_t)sizeof(ev))perror("write ev");
}
static void press(int fd,int code){send_ev(fd,EV_KEY,code,1);send_ev(fd,EV_SYN,0,0);}
static void release(int fd,int code){send_ev(fd,EV_KEY,code,0);send_ev(fd,EV_SYN,0,0);}
static void rep(int fd,int code){send_ev(fd,EV_KEY,code,2);send_ev(fd,EV_SYN,0,0);}
int main(int argc,char**argv){
    if(argc<3){fprintf(stderr,"usage: key_seq_inject <press_after_ms> <spec>\n");return 1;}
    int delay=atoi(argv[1]);
    const char*spec=argv[2];
    int fd=open("/dev/uinput",O_WRONLY|O_NONBLOCK);
    if(fd<0){perror("open /dev/uinput");return 1;}
    ioctl(fd,UI_SET_EVBIT,EV_KEY);
    ioctl(fd,UI_SET_EVBIT,EV_SYN);
    ioctl(fd,UI_SET_KEYBIT,KEY_ESC);
    ioctl(fd,UI_SET_KEYBIT,KEY_ENTER);
    struct uinput_setup us;memset(&us,0,sizeof(us));
    strcpy(us.name,"key-seq-injector");
    us.id.bustype=BUS_VIRTUAL;
    if(ioctl(fd,UI_DEV_SETUP,&us)<0){perror("UI_DEV_SETUP");return 1;}
    if(ioctl(fd,UI_DEV_CREATE)<0){perror("UI_DEV_CREATE");return 1;}
    usleep((useconds_t)delay*1000);
    char buf[128];strncpy(buf,spec,sizeof buf-1);buf[sizeof buf-1]=0;
    for(char*t=strtok(buf,",");t;t=strtok(NULL,",")){
        if(!strcmp(t,"esc")){press(fd,KEY_ESC);usleep(100000);release(fd,KEY_ESC);}
        else if(!strcmp(t,"enter")){press(fd,KEY_ENTER);usleep(100000);release(fd,KEY_ENTER);}
        else if(!strcmp(t,"escrep"))rep(fd,KEY_ESC);
        else if(!strcmp(t,"enterrep"))rep(fd,KEY_ENTER);
        else fprintf(stderr,"unknown token %s\n",t);
        usleep(100000);
    }
    usleep(10000000);/* keep the device alive while the scene run finishes */
    ioctl(fd,UI_DEV_DESTROY);close(fd);
    printf("injected [%s] after %d ms\n",spec,delay);
    return 0;
}
