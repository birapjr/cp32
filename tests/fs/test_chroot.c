/* Exercise the public application ABI and both inode anchors against a V2 volume. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "fproc.h"
#include "io.h"

extern int app_main(unsigned,char **,char **,const struct cp32_app_services *);
static unsigned char disk[65536],starting[65536];
static struct cp32_fproc p={.pid=2,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};
static int written,printed;
static int rd(unsigned at,char *out,int n){assert(at+(unsigned)n<=sizeof(disk));memcpy(out,disk+at,n);return n;}
#ifndef CP32_ROOT_RAM
#define CP32_ROOT_RAM 0
#endif
#if !CP32_ROOT_RAM
static int wr(unsigned at,const char *in,int n){assert(at+(unsigned)n<=sizeof(disk));memcpy(disk+at,in,n);written++;return n;}
#define writer wr
#else
#define writer 0
#endif
static int call(struct cp32_fproc *f,unsigned op,int fd,void *buf,unsigned n)
{ return cp32_fproc_file(f,rd,writer,sizeof(disk),op,fd,buf,n); }
static int path(struct cp32_fproc *f,unsigned op,const char *name)
{ return call(f,op,0,(void *)name,(unsigned)strlen(name)+1); }
static int root(struct cp32_fproc *f,const char *dir){return call(f,CP32_APP_CHROOT,0,(char *)dir,0);}
static int status(struct cp32_fproc *f,const char *name,struct cp32_app_stat *st)
{
  struct cp32_app_stat_request q;strcpy(q.path,name);
  int r=call(f,CP32_APP_STAT,0,&q,sizeof(q));if(!r)*st=q.info;return r;
}
static void cwd(struct cp32_fproc *f,const char *name)
{ char out[256];assert(!call(f,CP32_APP_GETCWD,0,out,sizeof(out)) && !strcmp(out,name)); }
static int open_mode(struct cp32_fproc *f,const char *name,unsigned flags)
{
  struct cp32_app_open_request q;strcpy(q.path,name);q.mode=0644;q.flags=flags;
  return call(f,CP32_APP_OPEN_MODE,0,&q,sizeof(q));
}
static int directory(struct cp32_fproc *f,const char *name)
{
  struct cp32_app_open_request q;strcpy(q.path,name);q.mode=0755;q.flags=0;
  return call(f,CP32_APP_MKDIR,0,&q,sizeof(q));
}
#if !CP32_ROOT_RAM
static int pair(struct cp32_fproc *f,unsigned op,const char *old,const char *next)
{
  struct cp32_app_link_request q;strcpy(q.source,old);strcpy(q.destination,next);
  return call(f,op,0,&q,sizeof(q));
}
#endif
static void anchors(void)
{
  struct cp32_fproc child={0};struct cp32_app_stat st;char out[8]="keep";
  char probe[258];memset(probe,'X',sizeof(probe));uintptr_t lo=(uintptr_t)probe;
  assert(cp32_fproc_validate(CP32_APP_CHROOT,probe,0,lo,lo+256)==-36);
  assert(cp32_fproc_validate(CP32_APP_CHROOT,probe+255,0,lo,lo+256)==-14);
  assert(cp32_fproc_validate(CP32_APP_CHROOT,probe,3,lo,lo+256)==-22);
  probe[255]=0;assert(!cp32_fproc_validate(CP32_APP_CHROOT,probe,0,lo,lo+256));
  p.uid=0;p.euid=9;assert(root(&p,"/missing")==-1 && p.root_inode==1);p.euid=0;
  assert(root(&p,"/readme")==-20 && root(&p,"/missing")==-2 && root(&p,"")==-2 && p.root_inode==1);
  int fd=path(&p,CP32_APP_OPENDIR,"/");assert(fd==3);
  assert(!root(&p,"/boot") && p.cwd_inode==1 && p.root_inode==2);
  assert(call(&p,CP32_APP_GETCWD,0,out,sizeof(out))==-2 && !strcmp(out,"keep"));
  assert(!status(&p,"/../readme",&st) && st.inode==3);
  assert(!status(&p,".",&st) && st.inode==1 && !status(&p,"boot",&st) && st.inode==2);
  assert(!call(&p,CP32_APP_FSTAT,fd,&st,sizeof(st)) && st.inode==1);
  assert(!call(&p,CP32_APP_SETFD,fd,0,1));
  assert(!cp32_fproc_clone(&child,&p,7));cp32_fproc_exec(&child);
  assert(child.root_inode==2 && child.cwd_inode==1 && call(&child,CP32_APP_FSTAT,fd,&st,sizeof(st))==-9);
  assert(!path(&child,CP32_APP_CHDIR,"/") && !path(&child,CP32_APP_CHDIR,".."));cwd(&child,"/");
  assert(!call(&p,CP32_APP_FSTAT,fd,&st,sizeof(st)) && st.inode==1);
  assert(!root(&child,"/large"));assert(child.root_inode==6 && child.cwd_inode==2);
  assert(!path(&child,CP32_APP_CHDIR,"/") && !status(&child,"../../..",&st) && st.inode==6);
  assert(p.root_inode==2 && p.cwd_inode==1);cp32_fproc_exit(&child);assert(!call(&p,CP32_APP_CLOSE,fd,0,0));
  /* A corrupt on-disk dot-dot at the process root still clamps traversal. */
  unsigned char saved[2];memcpy(saved,disk+7168+16,2);disk[7168+16]=3;disk[7168+17]=0;cp32_cache_invalidate();
  assert(!status(&p,"/..",&st) && st.inode==2);memcpy(disk+7168+16,saved,2);cp32_cache_invalidate();
}
static void mutations(void)
{
#if CP32_ROOT_RAM
  assert(directory(&p,"/inside")==-30 && open_mode(&p,"/inside",CP32_O_RDWR|CP32_O_CREAT)==-30 && !written);
#else
  struct cp32_fproc observer={.pid=4,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};struct cp32_app_stat st,a,b;
  assert(!directory(&p,"/inside") && !directory(&p,"outside"));
  assert(!status(&observer,"/boot/inside",&st) && status(&observer,"/inside",&st)==-2);
  assert(!status(&observer,"/outside",&st) && status(&p,"/outside",&st)==-2);
  int fd=open_mode(&p,"/inside/new",CP32_O_RDWR|CP32_O_CREAT|CP32_O_EXCL);assert(fd==3);
  assert(!call(&p,CP32_APP_FSTAT,fd,&a,sizeof(a)));
  assert(!pair(&p,CP32_APP_LINK,"/inside/new","outside/alias"));
  assert(!status(&observer,"/outside/alias",&b) && b.inode==a.inode && b.links==2);
  assert(!pair(&p,CP32_APP_RENAME,"/inside/new","outside/moved"));
  assert(status(&p,"/inside/new",&st)==-2 && !status(&observer,"/outside/moved",&b) && b.inode==a.inode);
  unsigned before=(unsigned)written;
  assert(pair(&p,CP32_APP_RENAME_NOREPLACE,"outside/moved","readme")==-17);
  assert(path(&p,CP32_APP_UNLINK,"/outside/alias")==-2 && (unsigned)written==before);
  assert(!path(&p,CP32_APP_UNLINK,"outside/alias") && !call(&p,CP32_APP_CLOSE,fd,0,0));
  assert(!pair(&p,CP32_APP_RENAME,"outside/moved","/inside/back"));
  /* The observer cannot remove or replace a suspended client's root or cwd. */
  assert(!directory(&observer,"/held") && !directory(&observer,"/replacement"));
  assert(!path(&p,CP32_APP_CHDIR,"/inside"));
  struct cp32_fproc held={.pid=71,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};assert(!root(&held,"/held"));
  cp32_fproc_suspended=&held;
  assert(path(&observer,CP32_APP_RMDIR,"/held")==-16 && pair(&observer,CP32_APP_RENAME,"/replacement","/held")==-16);
  cp32_fproc_suspended=0;assert(!path(&observer,CP32_APP_RMDIR,"/held"));
  assert(!pair(&observer,CP32_APP_RENAME,"/boot/inside","/replacement"));
  char out[8]="prior";assert(call(&p,CP32_APP_GETCWD,0,out,sizeof(out))==-2 && !strcmp(out,"prior"));
  assert(!status(&p,"back",&b) && b.inode==a.inode && status(&p,"/back",&st)==-2);
  assert(!path(&p,CP32_APP_CHDIR,"/") && p.cwd_inode==p.root_inode);cwd(&p,"/");
#endif
}
static int app_call(unsigned op,int value,void *data,unsigned n)
{
  if(op==CP32_APP_FORK)return (int)fork();
  if(op==CP32_APP_WAITPID)return (int)waitpid(value,data,0);
  if(op==CP32_APP_SETUID){assert(value==257 && !p.euid);p.uid=p.euid=257;return 0;}
  return call(&p,op,value,data,n);
}
static int output(const char *s,unsigned n){assert(n==10 && !memcmp(s,"Chroot OK\n",10));printed++;return (int)n;}
static int input(char *p_,unsigned n){(void)p_;(void)n;return 0;}
static void terminate(int n){_exit(n);}
int main(int argc,char **argv)
{
  assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f && fread(disk,1,sizeof(disk),f)==sizeof(disk));fclose(f);
  memcpy(starting,disk,sizeof(disk));anchors();mutations();cp32_fproc_exit(&p);
  p=(struct cp32_fproc){.pid=10,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};memcpy(disk,starting,sizeof(disk));cp32_cache_invalidate();written=0;
  struct cp32_app_services api={.version=37,.read=input,.write=output,.exit=terminate,.file=app_call};
  char *args[]={"hello","--chroot",0};pid_t parent=getpid();int result=app_main(2,args,0,&api);
  if(getpid()!=parent)_exit(result);assert(result==0 && printed==1 && !written && !memcmp(disk,starting,sizeof(disk)));
  puts("chroot: independent anchors, fork, exec cleanup, boundary validation, mutation scope and public command pass");
}
