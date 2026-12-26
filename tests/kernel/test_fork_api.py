"""ABI wrappers: version gating, fork results, wait arguments and errno."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
code=r'''
#include <assert.h>
#include "io.h"
static int result,operation,fd_value;static unsigned options;static void *pointer;
static int rd(char *p,unsigned n){(void)p;(void)n;return 0;}
static int wr(const char *p,unsigned n){(void)p;return n;}
static int file(unsigned op,int fd,void *p,unsigned n){operation=op;fd_value=fd;pointer=p;options=n;return result;}
int main(void){
 struct cp32_app_services s={.version=25,.read=rd,.write=wr,.file=file};int status;
 assert(fork()==-1 && cp32_errno==ENOSYS);
 assert(!io_init(&s));assert(fork()==-1 && cp32_errno==ENOSYS);
 s.version=26;result=0;assert(fork()==0 && operation==APP_FORK && !pointer && !options);
 result=123;assert(fork()==123);
 result=-11;assert(fork()==-1 && cp32_errno==11);
 result=123;assert(waitpid(123,&status,WNOHANG)==123);
 assert(operation==APP_WAITPID && fd_value==123 && pointer==&status && options==1);
 result=124;assert(wait(&status)==124 && operation==APP_WAITPID && fd_value==-1 && pointer==&status && !options);
 result=-10;assert(wait(0)==-1 && cp32_errno==10 && pointer==0);
 result=-10;assert(waitpid(-1,0,0)==-1 && cp32_errno==10);
 assert(getpgrp()==-1 && cp32_errno==ENOSYS);
 s.version=27;result=123;assert(getpgrp()==123 && operation==APP_GETPGRP && !fd_value && !pointer && !options);
 assert(setsid()==123 && operation==APP_SETSID);
 result=-1;assert(setsid()==-1 && cp32_errno==1);
 result=123;assert(waitpid(-123,&status,0)==123 && fd_value==-123);
 struct cp32_app_times t;
 assert(times(&t)==-1 && cp32_errno==ENOSYS);
 s.version=28;result=0;assert(times(&t)==0);
 assert(operation==APP_TIMES && pointer==&t && !fd_value && options==sizeof(t));
 assert(times(0)==-1 && cp32_errno==EFAULT);
 result=-14;assert(times(&t)==-1 && cp32_errno==EFAULT);
 assert(yield()==-1 && cp32_errno==ENOSYS);
 s.version=29;result=0;assert(!yield() && operation==APP_YIELD && !fd_value && !pointer && !options);
 result=-22;assert(yield()==-1 && cp32_errno==EINVAL);
 assert(kill(123,9)==-1 && cp32_errno==ENOSYS);
 s.version=30;result=0;assert(!kill(123,SIGKILL));
 assert(operation==APP_KILL && fd_value==123 && !pointer && options==9);
 result=-3;assert(kill(123,0)==-1 && cp32_errno==3);
 result=-22;assert(kill(-1,-1)==-1 && cp32_errno==22);
 unsigned mask=1U<<14,old=99;
 assert(sigprocmask(0,&mask,&old)==-1 && cp32_errno==ENOSYS);
 assert(sigpending(&old)==-1 && cp32_errno==ENOSYS);
 s.version=31;result=0;assert(!sigprocmask(SIG_BLOCK,&mask,&old) && !old);
 assert(operation==APP_SIGMASK && fd_value==0 && !pointer && options==mask);
 result=mask;assert(!sigprocmask(99,0,&old) && old==mask && fd_value==4 && !options);
 result=-22;old=99;assert(sigprocmask(2,&mask,&old)==-1 && old==99);
 result=mask;assert(!sigpending(&old) && old==mask && operation==APP_SIGPENDING && !fd_value && !pointer && !options);
 assert(sigpending(0)==-1 && cp32_errno==EFAULT);
 assert(signal(15,SIG_IGN)==-1 && cp32_errno==ENOSYS);
 s.version=32;result=0;assert(signal(15,SIG_IGN)==0);
 assert(operation==APP_SIGNAL && fd_value==15 && !pointer && options==1);
 result=1;assert(signal(15,SIG_DFL)==1);
 result=-22;assert(signal(9,SIG_IGN)==-1 && cp32_errno==EINVAL);
 s.version=25;assert(waitpid(-1,0,0)==-1 && cp32_errno==ENOSYS);
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(code)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-I'+str(root/'src/apps/lib'),str(p/'test.c'),str(root/'src/apps/lib/io.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('fork ABI: version gating, parent/child results, wait arguments and errno pass')
