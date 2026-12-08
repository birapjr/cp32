"""Exercise the standard-stream callbacks and the FS side of the interruptible TTY poll."""
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tests'))
from test_idle_handoff import extract_function

kernel=root/'src/kernel/application.c'
parts=[extract_function(root/'src/fs/fproc.c','cp32_fproc_handle')]
parts.extend(extract_function(kernel,n) for n in ('application_read_fd','application_read','application_file','application_span','application_output'))
parts.append(extract_function(root/'src/kernel/cp32-shell.c','cp32_shell_app_poll'))
pre=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "fproc.h"
#include "abi.h"
#define CP32_IRAM_EXT
enum {OK=0,APP_READ=2006,APP_FILE=2007,MM_PROC_NR=0,FS_PROC_NR=1,TTY_PROC_NR=-9,DEV_READ=3,TASK_REPLY=68,SUSPEND=-998,O_NONBLOCK=4,CP32_READ_PENDING=-1001};
typedef struct {int m_type,m_source,m1_i1,m1_i2,m1_i3,TTY_LINE,PROC_NR,COUNT,TTY_FLAGS,REP_PROC_NR,REP_STATUS;char *m1_p1,*ADDRESS;} message;
static char window[300];
#define CP32_APP_DATA ((uintptr_t)window)
#define CP32_APP_TOP ((uintptr_t)(window+sizeof(window)))
static struct cp32_fproc cp32_app_state={.pid=4,.fds=CP32_STANDARD_FDS};
struct proc {struct cp32_fproc *p_files;};
static struct proc app={&cp32_app_state},*current_proc=&app;
static int nonblocking,device_result,device_fault,requests,service,fs_writes,short_at,file_read_error,file_write_error,terminal_bytes;
static unsigned written;
static struct cp32_fproc *cp32_shell_app_files_current(void){return &cp32_app_state;}
static int cp32_runtime_is_app(struct proc *p){return p==&app;}
static message last;
static int _sendrec(int dest,message *m){
 requests++;last=*m;service=dest;m->m_source=dest;
 if(dest!=TTY_PROC_NR){m->m_type=42;return OK;}
 assert(last.m_type==DEV_READ && m->PROC_NR==FS_PROC_NR && m->TTY_FLAGS==O_NONBLOCK);
 assert((uintptr_t)m->ADDRESS<CP32_APP_DATA || (uintptr_t)m->ADDRESS>=CP32_APP_TOP);
 if(device_fault)return -5;
 m->m_type=TASK_REPLY;m->REP_PROC_NR=FS_PROC_NR;m->REP_STATUS=device_result;
 if(device_result>0 && device_result<=m->COUNT)memset(m->ADDRESS,'t',device_result);
 return OK;
}
static void cp32_shell_flush(void){}
int cp32_fd_read(int fd,char *out,unsigned count){
 assert(fd==3);if(file_read_error)return -CP32_FILE_BAD_FD;
 memset(out,'f',count);return (int)count;
}
int cp32_fs_errno(int r){assert(r==-CP32_FILE_BAD_FD);return -9;}
int cp32_fproc_flags(struct cp32_fproc *p,int fd,int cmd,unsigned value){
 assert(p==&cp32_app_state && cp32_fproc_handle(p,fd)==CP32_TTY_INPUT && cmd==CP32_F_GETFL && !value);
 return nonblocking ? CP32_O_NONBLOCK:0;
}
static void tty_write(const char *p,unsigned n){assert(p==window);terminal_bytes+=(int)n;}
typedef void (*cp32_app_output)(const char *,unsigned);
static int cp32_shell_app_file(unsigned op,int fd,void *data,unsigned count){
 assert(op==CP32_APP_WRITE && fd==1 && cp32_app_state.fds[1]==4 && count<=64);
 assert(data==window+written || (!count && !data));fs_writes++;
 if(file_write_error && fs_writes==2)return -5;
 if(short_at==fs_writes)count/=2;
 written+=count;return (int)count;
}
'''
test=r'''
int main(void){
 cp32_app_state.fds[6]=CP32_TTY_INPUT;
 assert(application_file(CP32_APP_READ,6,window,4)==42 && service==MM_PROC_NR && last.m_type==APP_READ && last.m1_i2==6 && last.m1_i1==4 && last.m1_p1==window);
 assert(application_read(window,4)==42 && last.m1_i2==0);
 int before=requests;
 assert(application_file(CP32_APP_READ,6,window,65)==-22 && requests==before);
 cp32_app_state.fds[3]=4;assert(application_file(CP32_APP_READ,3,window,4)==42 && service==FS_PROC_NR && last.m_type==APP_FILE);
 device_result=-11;window[0]='q';
 assert(cp32_shell_app_poll(6,window,4)==CP32_READ_PENDING && window[0]=='q');
 nonblocking=1;assert(cp32_shell_app_poll(6,window,4)==-11 && window[0]=='q');
 device_result=2;assert(cp32_shell_app_poll(6,window,4)==2 && !memcmp(window,"tt",2));
 device_result=0;assert(!cp32_shell_app_poll(6,window,4));
 device_result=SUSPEND;assert(cp32_shell_app_poll(6,window,4)==-5);
 device_fault=1;assert(cp32_shell_app_poll(6,window,4)==-5);
 before=requests;assert(!cp32_shell_app_poll(6,0,0) && requests==before);
 assert(cp32_shell_app_poll(2,0,0)==-9 && cp32_shell_app_poll(5,0,0)==-9 && requests==before);
 assert(cp32_shell_app_poll(3,window,4)==4 && !memcmp(window,"ffff",4));
 file_read_error=1;assert(cp32_shell_app_poll(3,window,4)==-9 && cp32_shell_app_poll(3,0,0)==-9);
 cp32_app_state.fds[5]=CP32_TTY_ERROR;
 assert(application_output(5,window,3,64,tty_write)==3 && terminal_bytes==3);
 assert(application_output(6,window,1,64,tty_write)==-9);
 assert(application_output(7,0,0,64,tty_write)==-9);
 assert(application_output(5,window+299,2,64,tty_write)==-14);
 assert(application_output(5,window,65,64,tty_write)==-22 && terminal_bytes==3);
 cp32_app_state.fds[1]=4;
 assert(application_output(1,window,190,256,tty_write)==190 && written==190 && fs_writes==3);
 written=0;fs_writes=0;short_at=2;
 assert(application_output(1,window,190,256,tty_write)==96 && written==96 && fs_writes==2);
 written=0;fs_writes=0;short_at=0;file_write_error=1;
 assert(application_output(1,window,190,256,tty_write)==64 && written==64 && fs_writes==2);
 assert(!application_output(1,0,0,256,tty_write) && fs_writes==3);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    source=p/'bridge.c'
    source.write_text(pre+'\n'+'\n'.join(parts)+'\n'+test)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                    '-I'+str(root/'src/fs'),'-I'+str(root/'src/apps/hello'),str(source),'-o',str(p/'bridge')],check=True)
    subprocess.run([str(p/'bridge')],check=True)
print('Descriptor I/O bridge passed duplicated blocking and nonblocking input, legacy redirect, zero length and partial writes')
# The fixed probe is the only operation on which EINVAL can mean older firmware.
sdk=r'''
#include <assert.h>
#include "io.h"
static int caps,probes,file_calls,legacy;
static int file(unsigned op,int fd,void *buf,unsigned n){
 if(op==CP32_APP_FD_CAPS){assert(!fd && !buf && !n);probes++;return caps;}
 assert((op==CP32_APP_READ || op==CP32_APP_WRITE) && fd==1 && !buf && !n);
 file_calls++;return -CP32_EINVAL;
}
static int read_cb(char *p,unsigned n){(void)p;(void)n;legacy++;return -CP32_EINTR;}
static int write_cb(const char *p,unsigned n){(void)p;legacy++;return (int)n;}
int main(int argc,char **argv){
 struct cp32_app_services s={.version=37,.read=read_cb,.write=write_cb,.file=file};
 assert(argc==2 && !cp32_io_init(&s));
 if(argv[1][0]=='n'){
  caps=-CP32_EIO;
  assert(cp32_write(1,"a",1)==-1 && cp32_errno==CP32_EIO && probes==1 && !legacy && !file_calls);
  caps=CP32_CAP_STDFD;
  assert(cp32_read(1,0,0)==-1 && cp32_errno==CP32_EINVAL && probes==2 && file_calls==1 && !legacy);
  assert(cp32_write(1,0,0)==-1 && cp32_errno==CP32_EINVAL && probes==2 && file_calls==2 && !legacy);
 }else{
  caps=argv[1][0]=='i' ? -CP32_EINVAL:-CP32_ENOSYS;
  assert(cp32_write(2,"a",1)==1 && probes==1 && !file_calls && legacy==1);
  assert(cp32_read(1,0,0)==-1 && cp32_errno==CP32_EBADF && probes==1 && !file_calls && legacy==1);
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    source=p/'sdk.c'
    source.write_text(sdk)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                    '-I'+str(root/'src/apps/lib'),str(source),str(root/'src/apps/lib/io.c'),'-o',str(p/'sdk')],check=True)
    for mode in ('new','invalid','unsupported'):
        subprocess.run([str(p/'sdk'),mode],check=True)
print('Descriptor capability probe passed older v37 responses, failure retry, and operation-specific EINVAL')
