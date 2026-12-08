"""Run application ioctl through the real FS broker and MINIX TTY routines."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tests'))
from test_idle_handoff import extract_function

tty=(root/'src/kernel/tty.c').read_text()
# These K&R definitions have declarations between the signature and opening brace.
def tty_function(name):
    match=re.search(r'^CP32_IRAM_EXT PRIVATE void '+name+r'\([^)]*\)\n.*?^\}',tty,re.M|re.S)
    assert match,name
    return match.group()

init=re.search(r'PRIVATE struct termios termios_defaults = \{.*?^\};',tty,re.M|re.S).group()
winsize=re.search(r'PRIVATE const struct winsize winsize_defaults.*?^\};',tty,re.M|re.S).group()
bodies=[init,winsize]+[tty_function(n) for n in ('setattr','do_ioctl','tty_init','do_close')]
bodies+=[extract_function(root/'src/fs/fproc.c',n) for n in ('cp32_fproc_handle','cp32_fproc_tty')]
bodies+=[extract_function(root/'src/kernel/application.c',n) for n in ('application_span','application_ioctl')]
bodies+=[extract_function(root/'src/apps/hello/hello.c','terminal_test')]

preamble=r'''
#include <assert.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "io.h"
#include "fproc.h"
#include "display.h"
#include "sys/termios.h"
#include "sys/ioctl.h"
#define PRIVATE static
#define EXTERN
#define NR_CONS 1
#define NR_RS_LINES 0
#define NR_PTYS 1
#define tty_addr(n) (tty_table+(n))
#define MACHINE 7
#define IBM_PC 1
#define ATARI 2
#define LOG_MINOR 15
#define TRUE 1
#define FALSE 0
#define vir2phys(p) ((uintptr_t)(p))
typedef uintptr_t vir_bytes;
typedef uintptr_t phys_bytes;
typedef unsigned short u16_t;
typedef long clock_t;
struct tty;
#include "tty.h"
enum {OK=0,EIO=-5,EFAULT=-14,EINVAL=-22,ENOTTY=-25,SUSPEND=-998,
      FS_PROC_NR=1,TTY_PROC_NR=-9,TASK_REPLY=68,DEV_IOCTL=5,SIGHUP=1};
typedef struct {int m_source,m_type,TTY_LINE,PROC_NR,REP_PROC_NR,REP_STATUS;unsigned TTY_REQUEST,REQUEST;char *ADDRESS;} message;
static uintptr_t low,high;
#define CP32_APP_DATA low
#define CP32_APP_TOP high
static struct cp32_fproc files={.pid=1,.fds=CP32_STANDARD_FDS},other={.pid=2,.fds=CP32_STANDARD_FDS};
static struct cp32_fproc *selected=&files;
static struct cp32_fproc *cp32_shell_app_files_current(void){return selected;}
static int _sendrec(int,message *);
static int calls,device_calls,fault,map_fault,pin,driver_status;
static message *request;
static void *caller_buffer;
static unsigned char arena[128];
static void tty_devnop(tty_t *tp){(void)tp;}
#define rs_init(tp) ((void)(tp))
#define pty_init(tp) ((void)(tp))
#define scr_init(tp) ((void)(tp))
static void tty_icancel(tty_t *tp){(void)tp;}
static void settimer(tty_t *tp,int on){(void)tp;assert(!on);}
static void lock(void){}
static void unlock(void){}
static void sigchar(tty_t *tp,int signo){(void)tp;(void)signo;assert(!"unexpected hangup");}
static void apply(tty_t *tp){assert(tp==tty_table);device_calls++;}
static void phys_copy(phys_bytes from,phys_bytes to,unsigned n){memcpy((void*)to,(void*)from,n);}
static phys_bytes numap(int endpoint,vir_bytes address,unsigned n){
 assert(request && pin && endpoint==FS_PROC_NR && address==(uintptr_t)request->ADDRESS);
 assert((char *)address!=caller_buffer && !(address%_Alignof(struct termios)));
 assert(n==(request->TTY_REQUEST==TIOCGWINSZ?sizeof(struct winsize):sizeof(struct termios)));
 return map_fault?0:address;
}
static void tty_reply(int kind,int target,int owner,int status){
 assert(kind==TASK_REPLY && target==FS_PROC_NR && owner==FS_PROC_NR);
 request->m_source=TTY_PROC_NR;request->m_type=kind;request->REP_PROC_NR=owner;request->REP_STATUS=status;
}
#define SAME_FIELD(pub,nat,f) _Static_assert(offsetof(struct pub,f)==offsetof(struct nat,f) && \
 sizeof(((struct pub *)0)->f)==sizeof(((struct nat *)0)->f),#f)
SAME_FIELD(cp32_termios,termios,c_iflag);
SAME_FIELD(cp32_termios,termios,c_oflag);
SAME_FIELD(cp32_termios,termios,c_cflag);
SAME_FIELD(cp32_termios,termios,c_lflag);
SAME_FIELD(cp32_termios,termios,c_ispeed);
SAME_FIELD(cp32_termios,termios,c_ospeed);
SAME_FIELD(cp32_termios,termios,c_cc);
SAME_FIELD(cp32_winsize,winsize,ws_row);
SAME_FIELD(cp32_winsize,winsize,ws_col);
SAME_FIELD(cp32_winsize,winsize,ws_xpixel);
SAME_FIELD(cp32_winsize,winsize,ws_ypixel);
_Static_assert(sizeof(struct cp32_termios)==sizeof(struct termios) && sizeof(struct termios)==40,"termios");
_Static_assert(sizeof(struct cp32_winsize)==sizeof(struct winsize) && sizeof(struct winsize)==8,"winsize");
_Static_assert(_Alignof(struct cp32_termios)==_Alignof(struct termios) &&
 _Alignof(struct cp32_winsize)==_Alignof(struct winsize),"record alignment");
_Static_assert(CP32_TCGETS==TCGETS && CP32_TCSETS==TCSETS && CP32_TIOCGWINSZ==TIOCGWINSZ,"request numbers");
'''
test=r'''
static int _sendrec(int endpoint,message *m){
 assert(pin && endpoint==TTY_PROC_NR && m->m_type==DEV_IOCTL && !m->TTY_LINE && m->PROC_NR==FS_PROC_NR);
 request=m;calls++;m->m_source=FS_PROC_NR;
 if(fault==1)return -1;
 do_ioctl(tty_table,m);
 if(fault==2)m->m_source=FS_PROC_NR;
 if(fault==3)m->m_type=0;
 if(fault==4)m->REP_PROC_NR=TTY_PROC_NR;
 if(fault==5)m->REP_STATUS=SUSPEND;
 if(fault==6)m->REP_STATUS=1;
 if(driver_status)m->REP_STATUS=driver_status;
 return OK;
}
static int checked(int fd,unsigned op,void *buf){
 caller_buffer=buf;return application_ioctl(fd,op,buf);
}
static unsigned printed;
static char output[128];
static int put(const char *p,unsigned n){assert(printed+n<sizeof(output));memcpy(output+printed,p,n);printed+=n;return n;}
static int input(char *p,unsigned n){(void)p;(void)n;return -5;}
static int file(unsigned op,int fd,void *p,unsigned n){
 if(op==CP32_APP_FD_CAPS)return -38;
 if(op==CP32_APP_IOCTL)return checked(fd,n,p);
 if(op==CP32_APP_OPEN){assert(!strcmp(p,"/readme") && !selected->fds[3]);selected->fds[3]=1;return 3;}
 assert(op==CP32_APP_CLOSE && fd==3 && selected->fds[3]);selected->fds[3]=0;return 0;
}
int main(void){
 static const struct cp32_app_services api={.version=37,.read=input,.write=put,.file=file};
 unsigned char saved[sizeof(arena)];
 struct cp32_termios attrs;
 struct cp32_winsize w;
 message m={.m_source=FS_PROC_NR,.PROC_NR=FS_PROC_NR};
 tty_t *tp=tty_table;
 low=(uintptr_t)arena; high=(uintptr_t)(arena+sizeof(arena));pin=1;
 tty_init(tp);tty_init(tp+1);
 assert(!(tp+1)->tty_winsize.ws_row && !(tp+1)->tty_winsize.ws_ypixel);
 tp->tty_ioctl=apply;
 assert(!checked(0,CP32_TCGETS,arena+1));
 memcpy(&attrs,arena+1,sizeof(attrs));
 assert(attrs.c_lflag==TLOCAL_DEF && attrs.c_ispeed==TSPEED_DEF && attrs.c_cc[VERASE]==TERASE_DEF);
 assert(arena[0]==0 && arena[1+sizeof(attrs)]==0);
 assert(!checked(1,CP32_TIOCGWINSZ,arena+sizeof(arena)-sizeof(w)));
 memcpy(&w,arena+sizeof(arena)-sizeof(w),sizeof(w));
 assert(w.ws_row==12 && w.ws_col==16 && w.ws_xpixel==240 && w.ws_ypixel==135);
 attrs.c_lflag&=~(ECHO|ICANON);attrs.c_cc[VMIN]=2;memcpy(arena,&attrs,sizeof(attrs));
 assert(!checked(2,CP32_TCSETS,arena) && device_calls==1 && tp->tty_min==2 && !(tp->tty_termios.c_lflag&ECHO));
 memset(arena,0,sizeof(arena));assert(!checked(1,CP32_TCGETS,arena));
 assert(!memcmp(arena,&attrs,sizeof(attrs)));
 /* Each file table is selected by the broker pin. Errors precede pointer access. */
 int previous=calls;
 files.fds[0]=2;files.fds[3]=1;files.fds[4]=2;
 assert(checked(0,CP32_TCGETS,0)==-25 && checked(3,CP32_TCGETS,0)==-25 && checked(4,CP32_TCGETS,0)==-25);
 assert(checked(5,0,0)==-9 && checked(7,CP32_TCGETS,0)==-9 && checked(-1,0,0)==-9);
 selected=&other;
 assert(checked(3,CP32_TCGETS,0)==-9 && checked(0,CP32_TCGETS,0)==-14);
 assert(checked(1,TCSETSW,0)==-25 && checked(1,TIOCSWINSZ,0)==-25 && checked(0,0xffffffffU,0)==-25);
 assert(checked(1,CP32_TCSETS,(void *)(low-1))==-14 && checked(2,CP32_TCGETS,(void*)UINTPTR_MAX)==-14);
 assert(checked(2,CP32_TCGETS,arena+sizeof(arena)-sizeof(attrs)+1)==-14);
 assert(checked(1,CP32_TIOCGWINSZ,arena+sizeof(arena)-sizeof(w)+1)==-14 && calls==previous);
 memset(arena,0xa5,sizeof(arena));memcpy(saved,arena,sizeof(arena));
 for(fault=1;fault<=6;fault++){
  assert(checked(1,CP32_TCGETS,arena+1)==-5 && !memcmp(saved,arena,sizeof(arena)));
 }
 fault=0;map_fault=1;assert(checked(1,CP32_TIOCGWINSZ,arena)==-14 && !memcmp(saved,arena,sizeof(arena)));
 map_fault=0;driver_status=-22;assert(checked(1,CP32_TCGETS,arena)==-22 && !memcmp(saved,arena,sizeof(arena)));
 driver_status=0;
 /* Final close resets the specific terminal to its original geometry. */
 request=&m;tp->tty_openct=1;tp->tty_winsize.ws_row=1;do_close(tp,&m);
 assert(tp->tty_winsize.ws_row==12 && tp->tty_winsize.ws_col==16 && tp->tty_termios.c_lflag==TLOCAL_DEF);
 m.m_source=FS_PROC_NR;(tp+1)->tty_openct=1;(tp+1)->tty_winsize.ws_row=1;do_close(tp+1,&m);
 assert(!(tp+1)->tty_winsize.ws_row);
 /* Run hello's physical acceptance command with and without redirected stdin. */
 low=0;high=UINTPTR_MAX;
 assert(!cp32_io_init(&api) && !terminal_test() && !strcmp(output,"TTY OK 16x12 240x135\n"));
 printed=0;other.fds[0]=1;
 assert(!terminal_test() && !strcmp(output,"stdin file\nTTY OK 16x12 240x135\n"));
 assert(!other.fds[3]);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    source=p/'ioctl.c'
    source.write_text(preamble+'\n'+'\n'.join(bodies)+'\n'+test)
    # Quoted kernel headers use this tree; host libc stays on its native search path.
    subprocess.run(['cc','-std=c11','-Wno-deprecated-non-prototype',
                    '-idirafter',str(root/'src/include'),'-iquote',str(root/'src/include'),'-iquote',str(root/'src/kernel'),
                    '-iquote',str(root/'src/fs'),'-iquote',str(root/'src/apps/lib'),
                    str(source),str(root/'src/apps/lib/io.c'),'-o',str(p/'ioctl')],check=True)
    subprocess.run([str(p/'ioctl')],check=True)
print('Application TTY ioctl, native layout, caller bounds, replies and terminal geometry passed')
