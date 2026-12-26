#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app-update.h"
static unsigned char disk[65536],original[65536],payload[8200];
static unsigned calls,fail;
static int read_disk(unsigned at,char *p,int n) {
 if(at>sizeof(disk) || (unsigned)n>sizeof(disk)-at)return -1;
 memcpy(p,disk+at,n);return n;
}
static int write_disk(unsigned at,const char *p,int n) {
 if(++calls==fail)return -1;
 if(at>sizeof(disk) || (unsigned)n>sizeof(disk)-at)return -1;
 memcpy(disk+at,p,n);return n;
}
static void reset(void) {memcpy(disk,original,sizeof(disk));cache_invalidate();calls=fail=0;}
#ifdef TEST_PAYLOAD
#include "app-payload.h"
#endif
int main(int argc,char **argv) {
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);
 assert(fread(original,1,sizeof(original),f)==sizeof(original));fclose(f);
 for(unsigned i=0;i<sizeof(payload);i++)payload[i]=(unsigned char)(i*13);
 struct cp32_update_entry entry={"/boot/new",payload,sizeof(payload)};
 struct minix_stat st;
 reset();assert(!update_one(read_disk,write_disk,sizeof(disk),&entry));
 assert(!minix_stat(read_disk,sizeof(disk),entry.path,&st) && st.size==sizeof(payload) && (st.mode&0777)==0555);
 unsigned total=calls;calls=0;
 assert(update_one(read_disk,write_disk,sizeof(disk),&entry)==1 && !calls);
 /* Shrink replacement, then repair interrupted write from the same payload. */
 entry.size=1200;assert(!update_one(read_disk,write_disk,sizeof(disk),&entry));
 assert(!minix_stat(read_disk,sizeof(disk),entry.path,&st) && st.size==1200);
 assert(!minix_link(read_disk,write_disk,sizeof(disk),entry.path,"/alias"));
 calls=0;assert(update_one(read_disk,write_disk,sizeof(disk),&entry)==-FILE_BUSY && !calls);
 entry.path="/boot";calls=0;assert(update_one(read_disk,write_disk,sizeof(disk),&entry)==-FILE_BUSY && !calls);
 entry.path="/boot/new";entry.size=sizeof(payload);
 /* Sample allocation, data, metadata and final chmod failures. Reboot/retry
  * must not report success for incomplete contents or leak descriptors. */
 for(unsigned stop=1;stop<=total;stop+=17) {
  reset();fail=stop;assert(update_one(read_disk,write_disk,sizeof(disk),&entry)<0);
  fail=0;cache_invalidate();
  int r=update_one(read_disk,write_disk,sizeof(disk),&entry);assert(r>=0);
  calls=0;assert(update_one(read_disk,write_disk,sizeof(disk),&entry)==1 && !calls);
 }
 reset();entry.path="/absent/new";assert(update_one(read_disk,write_disk,sizeof(disk),&entry)<0 && !calls);
 /* Missing readme is recreated; existing content, hard links and modes survive. */
 reset();assert(update_readme(read_disk,write_disk,sizeof(disk))==1 && !calls);
 assert(!minix_unlink(read_disk,write_disk,sizeof(disk),"/readme"));
 assert(!update_readme(read_disk,write_disk,sizeof(disk)));
 assert(!minix_stat(read_disk,sizeof(disk),"/readme",&st) && st.size>2 && (st.mode&0777)==0644);
 int rd=fd_open(read_disk,sizeof(disk),"/readme");char text[64];assert(rd>=0);
 int bytes=fd_read(rd,text,sizeof(text));assert(bytes==(int)strlen("CP32 MINIX V2 filesystem.\nApplications are in /boot.\n") && !memcmp(text,"CP32 MINIX V2 filesystem.\nApplications are in /boot.\n",bytes));
 assert(!fd_close(rd));calls=0;
 assert(update_readme(read_disk,write_disk,sizeof(disk))==1 && !calls);
 assert(!minix_unlink(read_disk,write_disk,sizeof(disk),"/readme"));
 assert(minix_create(read_disk,write_disk,sizeof(disk),"/readme","custom",6)>=0);
 calls=0;assert(update_readme(read_disk,write_disk,sizeof(disk))==1 && !calls);
 assert(!minix_unlink(read_disk,write_disk,sizeof(disk),"/readme"));
 assert(!minix_mkdir(read_disk,write_disk,sizeof(disk),"/readme"));calls=0;
 assert(update_readme(read_disk,write_disk,sizeof(disk))==-FILE_BUSY && !calls);
 reset();assert(!minix_unlink(read_disk,write_disk,sizeof(disk),"/readme"));
 fail=calls+1;assert(update_readme(read_disk,write_disk,sizeof(disk))<0);
#ifdef TEST_PAYLOAD
 reset();
 for(unsigned i=0;i<sizeof(cp32_update_entries)/sizeof(cp32_update_entries[0]);i++)
   assert(update_one(read_disk,write_disk,sizeof(disk),&cp32_update_entries[i])>=0);
 cache_invalidate();calls=0;
 for(unsigned i=0;i<sizeof(cp32_update_entries)/sizeof(cp32_update_entries[0]);i++)
   assert(update_one(read_disk,write_disk,sizeof(disk),&cp32_update_entries[i])==1);
 assert(!calls);
#endif
 puts("application updater: install, verify/skip, replacement, hardlink/directory rejection and fault retry pass");
}
