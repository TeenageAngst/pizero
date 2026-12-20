/* key_inject: hold a virtual keyboard that presses KEY_ESC once.
 * usage: key_inject <press_after_ms>  (device stays alive ~10 s so a scene
 * process started after this can open the new /dev/input/eventN fd)
 * Used by tests/wg_render_smoke.sh to lock in the WireGuard Esc-confirm dialog. */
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
int main(int argc,char**argv){
    int delay=argc>1?atoi(argv[1]):1500;
    int fd=open("/dev/uinput",O_WRONLY|O_NONBLOCK);
    if(fd<0){perror("open /dev/uinput");return 1;}
    ioctl(fd,UI_SET_EVBIT,EV_KEY);
    ioctl(fd,UI_SET_EVBIT,EV_SYN);
    ioctl(fd,UI_SET_KEYBIT,KEY_ESC);
    struct uinput_setup us;memset(&us,0,sizeof(us));
    strcpy(us.name,"wg-confirm-injector");
    us.id.bustype=BUS_VIRTUAL;
    if(ioctl(fd,UI_DEV_SETUP,&us)<0){perror("UI_DEV_SETUP");return 1;}
    if(ioctl(fd,UI_DEV_CREATE)<0){perror("UI_DEV_CREATE");return 1;}
    usleep((useconds_t)delay*1000);
    send_ev(fd,EV_KEY,KEY_ESC,1);send_ev(fd,EV_SYN,0,0);
    usleep(100000);
    send_ev(fd,EV_KEY,KEY_ESC,0);send_ev(fd,EV_SYN,0,0);
    usleep(10000000);/* keep the device alive while the scene run finishes */
    ioctl(fd,UI_DEV_DESTROY);close(fd);
    printf("injected KEY_ESC after %d ms\n",delay);
    return 0;
}
