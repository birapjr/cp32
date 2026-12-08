/* Exercise the public hello command against an offline V2 volume. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fproc.h"
#include "io.h"

extern int app_main(unsigned,char **,char **,const struct cp32_app_services *);
static struct cp32_fproc client={.pid=2,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};
static FILE *media;
static unsigned base,capacity;
static int writable,printed,permissions,namespace_test;

static int read_media(unsigned off,char *buffer,int length)
{
  assert(off<=capacity && (unsigned)length<=capacity-off);
  assert(!fseek(media,(long)(base+off),SEEK_SET));
  return (int)fread(buffer,1,(size_t)length,media);
}
static int unexpected_write(unsigned off,const char *buffer,int length)
{
  (void)off;(void)buffer;(void)length;assert(0);return -1;
}
static int file_call(unsigned op,int arg,void *path,unsigned length)
{
  if(op==CP32_APP_FD_CAPS)return -38;
  if(!permissions && !namespace_test)assert(op==CP32_APP_ACCESS || op==CP32_APP_CHDIR);
  assert(!cp32_fproc_validate(op,path,length,1,UINTPTR_MAX));
  return cp32_fproc_file(&client,read_media,writable ? unexpected_write:0,capacity,op,arg,path,length);
}
static int output(const char *text,unsigned size)
{
  const char *expected=writable ? "Access OK (writable)\n":"Access OK (read-only)\n";
  if(permissions)expected="Effective permissions OK\n";
  if(namespace_test)expected="Namespace checks OK\n";
  assert(size==strlen(expected) && !memcmp(expected,text,size));printed++;return (int)size;
}
static int input(char *buffer,unsigned length){(void)buffer;(void)length;assert(0);return -1;}
static void terminate(int status){(void)status;assert(0);}
int main(int argc,char **argv)
{
  const struct cp32_app_services services={.version=37,.read=input,.write=output,.file=file_call,.exit=terminate};
  char *args[]={"hello","--access",0};
  assert(argc==4);permissions=!strcmp(argv[3],"--perm");namespace_test=!strcmp(argv[3],"--ns");args[1]=argv[3];writable=!strcmp(argv[2],"sd");
  media=fopen(argv[1],"rb");assert(media);
  assert(!fseek(media,0,SEEK_END));capacity=(unsigned)ftell(media);
  if(writable) {
    unsigned char mbr[512];
    assert(!fseek(media,0,SEEK_SET) && fread(mbr,1,sizeof(mbr),media)==sizeof(mbr));
    assert(mbr[510]==0x55 && mbr[511]==0xaa);
    unsigned sector=mbr[454]|((unsigned)mbr[455]<<8)|((unsigned)mbr[456]<<16)|((unsigned)mbr[457]<<24);
    assert(sector && sector<capacity/512);base=sector*512;capacity-=base;
  }
  assert(!app_main(2,args,0,&services) && printed==1);
  for(int i=3;i<CP32_FPROC_FDS;i++)assert(client.fds[i]==0);
  fclose(media);return 0;
}
