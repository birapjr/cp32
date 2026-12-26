from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
code=r'''
#include <assert.h>
#include <limits.h>
#include <string.h>
#include <setjmp.h>
#include "io.h"
int app_main(unsigned,char **,char **,const struct cp32_app_services *);
static int mode,child,writes;static unsigned mask,pending,ignored;static jmp_buf done;
static int pid(void){return child ? 101:100;}
static void quit(int n){(void)n;assert(0);}
static int input(char *p,unsigned n){(void)p;(void)n;return 0;}
static int output(const char *p,unsigned n){assert(n==15 && !memcmp(p,"Signal sets OK\n",15));writes++;return n;}
static int file(unsigned op,int fd,void *p,unsigned n){
 switch(op){
 case APP_SIGMASK:{unsigned old=mask;if(fd==0)mask|=n;else if(fd==1)mask&=~n;else mask=n;if(pending&~mask)longjmp(done,10);return old;}
 case APP_SIGPENDING:return pending;
 case APP_SIGNAL:{unsigned bit=SIGSET(fd),old=!!(ignored&bit);if(n){ignored|=bit;pending&=~bit;}else ignored&=~bit;return old;}
 case APP_FORK:if(mode==1){child=1;return 0;}return 101;
 case APP_YIELD:assert(child);pending=SIGSET(10)|SIGSET(12);return 0;
 case APP_KILL:if(fd==100)assert(n==1 && (ignored&1));else assert(fd==101 && (n==10 || n==12));return 0;
 case APP_WAITPID:assert(fd==101);*(int *)p=10;return 101;
 default:assert(0);return -1;
 }
}
int main(int argc,char **argv){
 cp32_sigset_t set;
 assert(sigemptyset(&set)==0 && set==0);
 for(int sig=1;sig<=15;sig++){
  assert(sigaddset(&set,sig)==0 && sigismember(&set,sig)==1);
  assert(sigaddset(&set,sig)==0);
 }
 assert(set==SIGNAL_MASK);
 int invalid[]={INT_MIN,-1,0,16,INT_MAX};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++){
  assert(sigdelset(&set,invalid[i])==-1 && cp32_errno==EINVAL);
  assert(sigaddset(&set,invalid[i])==-1 && cp32_errno==EINVAL);
  assert(sigismember(&set,invalid[i])==-1 && cp32_errno==EINVAL);
  assert(set==SIGNAL_MASK);
 }
 for(int sig=15;sig>=1;sig--){
  assert(sigdelset(&set,sig)==0 && sigismember(&set,sig)==0);
 }
 assert(set==0 && sigfillset(&set)==0 && set==SIGNAL_MASK);
 assert(sigemptyset(0)==-1 && cp32_errno==EFAULT);
 assert(sigfillset(0)==-1 && cp32_errno==EFAULT);
 assert(sigaddset(0,1)==-1 && cp32_errno==EFAULT);
 assert(sigdelset(0,1)==-1 && cp32_errno==EFAULT);
 assert(sigismember(0,1)==-1 && cp32_errno==EFAULT);
 mode=argc>1 ? argv[1][0]-'0':0;
 struct cp32_app_services s={.version=mode==2 ? 32:33,.read=input,.write=output,.exit=quit,.file=file,.getpid=pid};
 char *args[]={"hello","--signals",0};int signal=setjmp(done);
 if(!signal){int r=app_main(2,args,0,&s);if(mode==2)assert(r==90);else assert(!mode && !r && writes==1 && !ignored && mask==(SIGSET(10)|SIGSET(12)));}
 else assert(mode==1 && signal==10 && pending==SIGSET(10));
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(code)
 subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fsanitize=undefined','-I'+str(root/'src/apps/lib'),str(p/'test.c'),str(root/'tests/mm/process_hello.c'),str(root/'src/apps/lib/io.c'),'-o',str(p/'test')],check=True)
 for n in range(3):subprocess.run([str(p/'test'),str(n)],check=True)
print('signals app: independent masks, pending-bit removal, wait status and ABI gate PASS')
