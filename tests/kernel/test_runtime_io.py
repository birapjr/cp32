"""ABI37 standard streams preserve interrupted-I/O errno and short progress."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
source=r'''
#include <assert.h>
#include <stdint.h>
#include "io.h"
static int result=-CP32_EINTR,partial,writes;
static struct cp32_sigaction current,previous;
static int action_cb(unsigned op,int fd,void *buffer,unsigned arg) {
 assert(op==CP32_APP_SIGACTION && fd==CP32_SIGUSR1 && buffer==&current &&
        arg==(unsigned)(uintptr_t)&previous);
 return result;
}
static int access_cb(unsigned op,int fd,void *buffer,unsigned arg) {
 assert(op==CP32_APP_ACCESS && fd==CP32_R_OK && buffer && !arg);
 return result;
}
static int alarm_cb(unsigned op,int fd,void *buffer,unsigned arg) {
 assert(op==CP32_APP_ALARM && !fd && !buffer && arg==~0U);
 return result;
}
static int pause_cb(unsigned op,int fd,void *buffer,unsigned arg) {
 assert(op==CP32_APP_PAUSE && !fd && !buffer && !arg);
 return result;
}
static int suspend_cb(unsigned op,int fd,void *buffer,unsigned arg) {
 if(op==CP32_APP_FD_CAPS)return -22;
 assert(op==CP32_APP_SIGSUSPEND && !fd && buffer && arg==sizeof(unsigned));
 return result;
}
#include <stdint.h>
static void *expected_break;
static int brk_cb(unsigned op,int fd,void *buffer,unsigned arg) {
 assert(op==CP32_APP_BRK && !fd && buffer==expected_break && !arg);
 return result;
}
static int read_cb(char *p,unsigned n){(void)p;(void)n;return result;}
static int write_cb(const char *p,unsigned n){(void)p;(void)n;writes++;return partial && writes==1 ? 2:result;}
int main(void){
 struct cp32_app_services s={.version=37,.read=read_cb,.write=write_cb};char data[8]={0};
 assert(!cp32_io_init(&s));
 assert(cp32_pause()==-1 && cp32_errno==CP32_ENOSYS);
 assert(cp32_alarm(1)==~0U && cp32_errno==CP32_ENOSYS);
 assert(cp32_sigaction(1,0,0)==-1 && cp32_errno==CP32_ENOSYS);
 s.file=action_cb;result=0;assert(!cp32_sigaction(CP32_SIGUSR1,&current,&previous));
 result=-CP32_EFAULT;assert(cp32_sigaction(CP32_SIGUSR1,&current,&previous)==-1 && cp32_errno==CP32_EFAULT);
 s.version=36;assert(cp32_sigaction(1,0,0)==-1 && cp32_errno==CP32_ENOSYS);s.version=37;
 s.file=access_cb;result=0;assert(!cp32_access("/readme",CP32_R_OK));
 result=-CP32_EACCES;assert(cp32_access("/readme",CP32_R_OK)==-1 && cp32_errno==CP32_EACCES);
 assert(cp32_access(0,0)==-1 && cp32_errno==CP32_EFAULT);
 assert(cp32_access("/readme",8)==-1 && cp32_errno==CP32_EINVAL);
 s.version=36;assert(cp32_access("/readme",0)==-1 && cp32_errno==CP32_ENOSYS);s.version=37;
 s.file=alarm_cb;result=37;assert(cp32_alarm(~0U)==37);
 result=-CP32_ENOSYS;assert(cp32_alarm(~0U)==~0U && cp32_errno==CP32_ENOSYS);
 s.version=36;assert(cp32_alarm(0)==~0U && cp32_errno==CP32_ENOSYS);s.version=37;
 result=-CP32_EINTR;s.file=pause_cb;
 assert(cp32_pause()==-1 && cp32_errno==CP32_EINTR);
 result=-CP32_ENOSYS;assert(cp32_pause()==-1 && cp32_errno==CP32_ENOSYS);
 s.file=suspend_cb;unsigned mask=CP32_SIGTERM_MASK;
 assert(cp32_sigsuspend(0)==-1 && cp32_errno==CP32_EFAULT);
 assert(cp32_sigsuspend(&mask)==-1 && cp32_errno==CP32_ENOSYS);
 result=-CP32_EFAULT;assert(cp32_sigsuspend(&mask)==-1 && cp32_errno==CP32_EFAULT);
 result=-CP32_EINTR;assert(cp32_sigsuspend(&mask)==-1 && cp32_errno==CP32_EINTR);
 s.version=36;assert(cp32_sigsuspend(&mask)==-1 && cp32_errno==CP32_ENOSYS);s.version=37;
 assert(cp32_read(0,data,1)==-1 && cp32_errno==CP32_EINTR);
 assert(cp32_write(1,data,1)==-1 && cp32_errno==CP32_EINTR);
 writes=0;partial=1;assert(cp32_write(2,data,4)==2 && writes==2 && cp32_errno==CP32_EINTR);
 partial=0;s.version=36;
 assert(cp32_read(0,data,1)==-1 && cp32_errno==CP32_EIO);
 assert(cp32_write(1,data,1)==-1 && cp32_errno==CP32_EIO);
 s.version=37;result=-CP32_EFAULT;
 assert(cp32_read(0,data,1)==-1 && cp32_errno==CP32_EFAULT);
 result=2;assert(cp32_read(0,data,1)==-1 && cp32_errno==CP32_EIO);
 assert(cp32_write(1,data,1)==-1 && cp32_errno==CP32_EIO);
 result=0;assert(!cp32_read(0,data,1) && !cp32_write(1,data,1));
 s.file=brk_cb;
 expected_break=(void *)(uintptr_t)UINTPTR_MAX;
 result=-CP32_ENOMEM;
 assert(cp32_brk(expected_break)==-1 && cp32_errno==CP32_ENOMEM);
 result=-CP32_EFAULT;assert(cp32_brk(expected_break)==-1 && cp32_errno==CP32_EFAULT);
 result=-CP32_ENOSYS;assert(cp32_brk(expected_break)==-1 && cp32_errno==CP32_ENOSYS);
 result=0;expected_break=(void *)(uintptr_t)0x3fcec001;assert(!cp32_brk(expected_break));
 s.version=36;assert(cp32_brk(expected_break)==-1 && cp32_errno==CP32_ENOSYS);
 s.version=37;s.file=0;result=-CP32_EINTR;
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(source)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-fsanitize=undefined',
  '-I'+str(root/'src/apps/lib'),str(p/'test.c'),str(root/'src/apps/lib/io.c'),
  '-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('runtime I/O: EINTR/error propagation, partial write progress and legacy compatibility PASS')
