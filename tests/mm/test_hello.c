#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <setjmp.h>
#include <stdint.h>
#include <sys/wait.h>
#include <unistd.h>
#include "abi.h"
int app_main(unsigned,char **,char **,const struct cp32_app_services *);
static unsigned writes;
static char captured[256];
static int output(const char *s,unsigned n) {
  assert(strlen(captured)+n<sizeof(captured));
  strncat(captured,s,n); writes++; return n;
}
static jmp_buf exited;
static int exit_status;
static void quit(int status) { exit_status=status; longjmp(exited,1); }
static int get_pid(void) {return 12345;}
static unsigned char heap[512] __attribute__((aligned(16)));
static unsigned used;
static void *heap_break(int delta) {
 unsigned old=used;
 if(delta>0 && (unsigned)delta>sizeof(heap)-used) return (void *)-1;
 if(delta<0 && (unsigned)(-(delta+1))+1>used) return (void *)-1;
 used+=delta;
 if(used>old) memset(heap+old,0,used-old);
 return heap+old;
}
/* Exercise the on-board break test with real independent host children. */
static int corrupt_growth;
static int heap_file(unsigned op,int fd,void *buffer,unsigned arg) {
 if(op==CP32_APP_FD_CAPS)return -38;
 if(op==CP32_APP_FORK)return (int)fork();
 if(op==CP32_APP_WAITPID)return (int)waitpid(fd,(int *)buffer,0);
 assert(op==CP32_APP_BRK && !fd && !arg);
 uintptr_t end=(uintptr_t)buffer,base=(uintptr_t)heap;
 if(end<base || end-base>sizeof(heap))return -12;
 unsigned size=(unsigned)(end-base);
 if(size>used)memset(heap+used,corrupt_growth ? 1:0,size-used);
 used=size;
 return 0;
}
/* Independent process memory models the identities returned to --setid by
 * the MM callback. The production grant rules are exercised by the MM tests. */
static int test_uid,test_gid,test_mask=0022,grant_stime,occupied;
static int setid_file(unsigned op,int value,void *buffer,unsigned arg) {
 if(op==CP32_APP_FD_CAPS)return -38;
 if(op==CP32_APP_FORK)return (int)fork();
 if(op==CP32_APP_WAITPID)return (int)waitpid(value,buffer,0);
 if(op==CP32_APP_MKDIR)return occupied ? -17:-30;
 if(op==CP32_APP_UMASK){int old=test_mask;test_mask=(int)arg;return old;}
 if(op==CP32_APP_TIME || op==CP32_APP_STIME) {
   assert(buffer && arg==sizeof(unsigned));
   if(op==CP32_APP_TIME){*(unsigned *)buffer=100;return 0;}
   assert(*(unsigned *)buffer==100 && test_uid==257);return grant_stime ? 0:-1;
 }
 assert(!buffer && !arg);
 switch(op) {
 case CP32_APP_GETUID:return test_uid;
 case CP32_APP_GETGID:return test_gid;
 case CP32_APP_GETPGRP:return 2;
 case CP32_APP_SETSID:return 12346;
 case CP32_APP_SETGID:if(test_uid)return -1;assert(value==513);test_gid=value;return 0;
 case CP32_APP_SETUID:if(test_uid)return -1;assert(value==257 && test_gid==513);test_uid=value;return 0;
 case CP32_APP_KILL:assert(value==12345 || value==-2);return -1;
 default:assert(0);return -38;
 }
}
static int input(char *p,unsigned n) {assert(n==64);memcpy(p,"test\n",5);return 5;}
static int credential_file(unsigned op,int effective,void *buffer,unsigned argument) {
  if(op==CP32_APP_FD_CAPS)return -38;
  assert(!buffer && !argument && (effective==0 || effective==1));
  if(op==CP32_APP_GETUID)return effective ? 22:11;
  assert(op==CP32_APP_GETGID);
  return effective ? 65535:33;
}
static int unsupported_file(unsigned op,int fd,void *buffer,unsigned arg) {
  (void)op;(void)fd;(void)buffer;(void)arg;
  return -38;
}
static unsigned line_at;
static int line_input(char *p,unsigned n) {static const char text[]="a longer line than sixteen\n";assert(n==1);if(!text[line_at])return 0;*p=text[line_at++];return 1;}
int main(int argc,char **argv) {
  struct cp32_app_services services={1,output,quit,0,0,0,0,0};
  if(argc>1 && (!strcmp(argv[1],"brk") || !strcmp(argv[1],"bad-brk"))) {
    pid_t parent=getpid();
    char *args[]={"hello","--brk",0};
    services.version=37;services.read=input;services.sbrk=heap_break;services.file=heap_file;
    corrupt_growth=!strcmp(argv[1],"bad-brk");
    int r=app_main(2,args,0,&services);
    if(getpid()!=parent)_exit(r);
    assert(r==(corrupt_growth ? 2:0));
    assert(!strcmp(captured,corrupt_growth ? "":"Absolute brk OK\n"));
    return 0;
  }
  if(argc>1 && (!strcmp(argv[1],"setid") || !strcmp(argv[1],"bad-setid") || !strcmp(argv[1],"occupied-setid"))) {
    pid_t parent=getpid();char *args[]={"hello","--setid",0};
    services.version=37;services.read=input;services.getpid=get_pid;services.file=setid_file;
    grant_stime=!strcmp(argv[1],"bad-setid");occupied=!strcmp(argv[1],"occupied-setid");
    int r=app_main(2,args,0,&services);if(getpid()!=parent)_exit(r);
    assert(r==(occupied ? 2:grant_stime ? 7:0) && !test_uid && !test_gid && test_mask==0022);
    assert(!strcmp(captured,grant_stime || occupied ? "":"Set IDs OK (read-only)\n"));return 0;
  }
  if(argc>1 && (!strcmp(argv[1],"ids") || !strcmp(argv[1],"old-ids"))) {
    int available=!strcmp(argv[1],"ids");
    char *args[]={"hello","--ids",0};
    services.version=37;services.read=input;
    services.file=available ? credential_file:unsupported_file;
    assert(app_main(2,args,0,&services)==(available ? 0:1));
    assert(!strcmp(captured,available ? "uid=11 euid=22 gid=33 egid=65535\n":""));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"errno")) {
    char *args[]={"hello","--errno",0};services.version=5;services.read=input;
    assert(!app_main(2,args,0,&services));assert(!strcmp(captured,"I/O errno OK\n"));return 0;
  }
  if(argc>1 && !strcmp(argv[1],"line")) {
    char *args[]={"hello","--line",0};services.version=5;services.read=line_input;
    assert(!app_main(2,args,0,&services));assert(!strcmp(captured,"Line: a longer line than sixteen\n"));return 0;
  }
  if(argc>1 && !strcmp(argv[1],"io")) {
    char *args[]={"hello","--io",0};services.version=5;services.read=input;
    assert(!app_main(2,args,0,&services));assert(!strcmp(captured,"Standard input: Read: test\n"));return 0;
  }
  if(argc>1 && !strcmp(argv[1],"read")) {
    char *args[]={"hello","--read",0};services.version=5;services.read=input;
    assert(!app_main(2,args,0,&services));assert(!strcmp(captured,"Type a line: Read: test\n"));return 0;
  }
  if(argc>1 && !strcmp(argv[1],"trim")) {
    char *args[]={"hello","--trim",0};
    services.version=4;services.sbrk=heap_break;
    assert(!app_main(2,args,0,&services));assert(!strcmp(captured,"Heap trim OK\n"));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"resize")) {
    char *args[]={"hello","--resize",0};
    services.version=4;services.sbrk=heap_break;
    assert(!app_main(2,args,0,&services));
    assert(!strcmp(captured,"Resize in place OK\n"));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"alloc")) {
    char *args[]={"hello","--alloc",0};
    services.version=4;services.sbrk=heap_break;
    assert(!app_main(2,args,0,&services));
    assert(!strcmp(captured,"Calloc/realloc OK\n"));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"malloc")) {
    char *args[]={"hello","--malloc",0};
    services.version=4;services.sbrk=heap_break;
    assert(!app_main(2,args,0,&services));
    assert(!strcmp(captured,"Malloc/free OK\n"));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"heap")) {
    char *args[]={"hello","--heap",0};
    services.version=4;services.sbrk=heap_break;
    assert(!app_main(2,args,0,&services));
    assert(!strcmp(captured,"Heap grow/shrink OK\n") && !used);
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"ppid")) {
    char *args[]={"hello","--ppid",0};
    services.version=3;services.getppid=get_pid;
    assert(!app_main(2,args,0,&services));assert(!strcmp(captured,"PPID=12345\n"));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"pid")) {
    char *args[]={"hello","--pid",0};
    services.version=2;services.getpid=get_pid;
    assert(!app_main(2,args,0,&services));assert(!strcmp(captured,"PID=12345\n"));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"env")) {
    char *args[]={"hello","--env",0};
    char *env[]={"HOME=/","PATH=/boot","USER=root",0};
    assert(!app_main(2,args,env,&services));
    assert(!strcmp(captured,"HOME=/\nPATH=/boot\nUSER=root\n"));
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"empty-env")) {
    char *args[]={"hello","--env",0};
    char *env[]={0};
    assert(!app_main(2,args,env,&services) && !writes);
    return 0;
  }
  if(argc>1 && !strcmp(argv[1],"--suite")) {
    char *args[]={"hello","--t",0};services.version=32;
    assert(app_main(2,args,0,&services)==CP32_HELLO_TEST_REQUEST && !writes);return 0;
  }
  if(argc>1) {
    char *args[]={"hello","--exit",argv[1],0};
    if(argc>2) {
      assert(app_main(3,args,0,&services)==2);
      assert(!strcmp(captured,"Usage: hello --exit 0..65535\n"));
    } else {
      if(!setjmp(exited)) { app_main(3,args,0,&services); assert(0); }
      assert(exit_status==atoi(argv[1]) && !writes);
    }
    return 0;
  }
  assert(app_main(0,0,0,0)==1);
  services.version=38; assert(app_main(0,0,0,&services)==1);
  char *args[]={"hello","one","two",0};
  services.version=1; assert(!app_main(3,args,0,&services)); assert(writes==7);
  assert(!strcmp(captured,"Hello from a CP32 application!\narg: one\narg: two\n"));
  assert(app_main(0,0,0,&services)==1); /* loader must reset BSS each launch */
}
