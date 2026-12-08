#include <assert.h>
#include <setjmp.h>
#include <string.h>
#include "io.h"
int app_main(unsigned,char **,char **,const struct cp32_app_services *);

static const char *run;
static int calls;
static char output[64];
static jmp_buf replaced;
static int put(const char *text,unsigned n)
{
  assert(n<sizeof(output));
  memcpy(output,text,n);output[n]=0;
  return (int)n;
}
static void quit(int status){(void)status;assert(0);}
static int get(char *buffer,unsigned n){(void)buffer;(void)n;return 0;}

static int file(unsigned op,int fd,void *buffer,unsigned n)
{
  struct cp32_app_execve_request *q=buffer;
  if(op==CP32_APP_FD_CAPS)return -38;
  assert(!fd);calls++;
  if(op==CP32_APP_EXEC){
    assert(n==sizeof(q->program) && q->program.argc==1);
    return -CP32_ENOENT;
  }
  assert(op==CP32_APP_EXECVE && n==sizeof(*q));
  if(!strcmp(run,"start")){
    static const char args[]="custom-name\0--env-custom\0";
    static const char env[]="ITEM=first\0\0ITEM=second";
    assert(q->program.argc==3 && !memcmp(q->program.args,args,sizeof(args)));
    assert(q->envc==3 && !memcmp(q->env,env,sizeof(env)));
    if(calls==1){assert(!strcmp(q->program.path,"/boot/.cp32-noexec"));return -CP32_ENOENT;}
    assert(!strcmp(q->program.path,"/boot/hello"));longjmp(replaced,1);
  }
  if(!strcmp(run,"custom")){
    static const char args[]="hello\0--env-empty";
    assert(q->program.argc==2 && !memcmp(q->program.args,args,sizeof(args)) && !q->envc);
    assert(!strcmp(q->program.path,"/boot/hello"));longjmp(replaced,1);
  }
  return -CP32_ENOSYS;
}

int main(int argc,char **argv)
{
  assert(argc==2);run=argv[1];
  struct cp32_app_services api={.version=37,.read=get,.write=put,.exit=quit,.file=file};
  if(strcmp(run,"sdk")){
    char *start[]={"hello","--execenv",0},*custom[]={"custom-name","--env-custom","",0};
    char *empty[]={"hello","--env-empty",0},*custom_env[]={"ITEM=first","","ITEM=second",0};
    char *empty_env[]={0};
    if(!setjmp(replaced)){
      if(!strcmp(run,"start")){app_main(2,start,empty_env,&api);assert(0);}
      if(!strcmp(run,"custom")){app_main(3,custom,custom_env,&api);assert(0);}
      if(!strcmp(run,"wrong")){assert(app_main(3,custom,empty_env,&api)==3 && !calls);return 0;}
      assert(!strcmp(run,"empty") && !app_main(2,empty,empty_env,&api));
      assert(!strcmp(output,"Execve environment OK\n") && !calls);
    }else assert(calls==(!strcmp(run,"start") ? 2:1));
    return 0;
  }

  char a[249],e[122],path[257];const char *av[11],*env[10];
  memset(a,'a',sizeof(a));a[247]=0;a[248]=0;
  memset(e,'e',sizeof(e));e[120]=0;e[121]=0;
  memset(path,'p',sizeof(path));path[255]=0;path[256]=0;
  for(unsigned i=0;i<8;i++)av[i]="";
  av[8]=a;av[9]=0;av[10]=0;
  for(unsigned i=0;i<7;i++)env[i]="";
  env[7]=e;env[8]=0;env[9]=0;
  assert(!cp32_io_init(&api));
  assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_ENOSYS && calls==1);
  path[255]='p';assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_ENAMETOOLONG);path[255]=0;
  a[247]='a';assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_E2BIG);a[247]=0;
  e[120]='e';assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_E2BIG);e[120]=0;
  av[9]="";assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_E2BIG);av[9]=0;
  env[8]="";assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_E2BIG);env[8]=0;
  assert(cp32_execve(0,av,env)==-1 && cp32_errno==CP32_EFAULT);
  assert(cp32_execve(path,0,env)==-1 && cp32_errno==CP32_EFAULT);
  av[0]=0;assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_E2BIG);
  assert(calls==1);
  av[0]="hello";av[1]=0;env[0]=0;
  assert(cp32_execve(path,av,0)==-1 && cp32_errno==CP32_ENOSYS);
  assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_ENOSYS && calls==3);
  api.version=8;
  assert(cp32_execve(path,av,env)==-1 && cp32_errno==CP32_ENOSYS && calls==3);
  assert(cp32_execv(path,av)==-1 && cp32_errno==CP32_ENOENT && calls==4);
}
