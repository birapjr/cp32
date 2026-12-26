#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "heap.h"
static unsigned char arena[12288] __attribute__((aligned(16)));
static unsigned used;
static int reject_shrink;
static void *grow(int n) {
 if(n<0) {
   unsigned amount=(unsigned)(-(n+1))+1;
   if(reject_shrink || amount>used) return (void *)-1;
   void *old=arena+used;used-=amount;return old;
 }
 if((unsigned)n>sizeof(arena)-used) return (void *)-1;
 void *p=arena+used; used+=(unsigned)n; return p;
}
int main(void) {
 struct cp32_app_services s={4,0,0,0,0,grow,0,0};
 assert(!malloc(8)); assert(heap_init(0)==-1);
 assert(!heap_init(&s)); assert(heap_init(&s)==-1);
 unsigned char *a=malloc(100),*b=malloc(80),*c=malloc(33);
 assert(a && b && c && !((uintptr_t)a&15) && !((uintptr_t)c&15));
 memset(b,0x5a,80); unsigned before=used;
 free(a); unsigned char *small=malloc(16);
 assert(small==a && used==before); /* split */
 for(unsigned i=0;i<80;i++) assert(b[i]==0x5a);
 free(small); free(c); free(b);
 assert(malloc(240)==a && used==before); /* bidirectional merging */
 assert(!malloc(0) && !malloc(0xffffffffU) && used==before);
 free(a); free(0);
 void *blocks[128]; unsigned count=0;
 while(count<128 && (blocks[count]=malloc(128))) count++;
 assert(count>10 && count<128); unsigned full=used;
 assert(!malloc(12288) && used==full);
 for(unsigned i=0;i<count;i+=2) free(blocks[i]);
 for(unsigned i=1;i<count;i+=2) free(blocks[i]);
 assert(malloc(11000)==a && used==full);
 free(a);
 unsigned char *zero=calloc(4,8);
 assert(zero); for(unsigned i=0;i<32;i++) assert(!zero[i]);
 memset(zero,0x3c,32);
 unsigned char *guard=malloc(64); assert(guard);memset(guard,0x7a,64);
 unsigned char *larger=realloc(zero,96);assert(larger && larger!=zero);
 for(unsigned i=0;i<32;i++) assert(larger[i]==0x3c);
 for(unsigned i=0;i<64;i++) assert(guard[i]==0x7a);
 assert(!realloc(larger,12288) && !realloc(larger,~0U));
 for(unsigned i=0;i<32;i++) assert(larger[i]==0x3c);
 assert(realloc(larger,16)==larger);
 assert(!realloc(larger,0));free(guard);
 assert(!calloc(0x80000000U,2) && !calloc(0,8));
 zero=calloc(8,16);assert(zero);
 for(unsigned i=0;i<128;i++) assert(!zero[i]);
 free(zero);zero=realloc(0,33);assert(zero);free(zero);
 a=malloc(32);b=malloc(96);c=malloc(32);
 assert(a && b && c);memset(a,0x19,32);memset(c,0x71,32);
 before=used;free(b);
 assert(realloc(a,112)==a && used==before);
 for(unsigned i=0;i<32;i++) assert(a[i]==0x19 && c[i]==0x71);
 assert(realloc(a,16)==a);
 b=malloc(64);assert(b && used==before);
 free(a);free(b);free(c);
 before=used;reject_shrink=1;
 assert(heap_trim()==-1 && used==before);reject_shrink=0;
 assert(heap_trim()==(int)before && !used && !heap_trim());
 a=malloc(32);before=used;b=malloc(64);
 assert(a && b && !heap_trim());memset(a,0x2a,32);
 free(b);assert(heap_trim()>0 && used==before);
 for(unsigned i=0;i<32;i++) assert(a[i]==0x2a);
 free(a);assert(heap_trim()>0 && !used);
 return 0;
}
