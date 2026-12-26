#include <assert.h>
#include <string.h>
#include "stream.h"
static const unsigned char *data;
static unsigned size, pos, calls;
static int fail;
static int input(char *p,unsigned n) {
  calls++;
  if(fail) return -1;
  if(n>size-pos)n=size-pos;
  memcpy(p,data+pos,n);pos+=n;return n;
}
static int output(const char *p,unsigned n) {(void)p;return n;}
static void reset(struct cp32_input *s,const unsigned char *p,unsigned n) {
  data=p;size=n;pos=calls=0;fail=0;input_init(s);
}
int main(void) {
  struct cp32_app_services api={5,output,0,0,0,0,input,0};
  struct cp32_input s;char line[8];unsigned char all[130];
  assert(!io_init(&api));
  for(unsigned i=0;i<sizeof(all);i++)all[i]=(unsigned char)(i+128);
  reset(&s,all,sizeof(all));
  for(unsigned i=0;i<sizeof(all);i++)assert(getc(&s)==all[i]);
  assert(calls==3 && !feof(&s));
  assert(getc(&s)==EOF && feof(&s) && !ferror(&s));
  assert(getc(&s)==EOF && calls==4);
  clearerr(&s);assert(!feof(&s));
  assert(getc(&s)==EOF && calls==5);
  reset(&s,(const unsigned char *)"abc\ndefghijk",12);
  assert(fgets(line,sizeof(line),&s)==line && !strcmp(line,"abc\n"));
  assert(fgets(line,sizeof(line),&s)==line && !strcmp(line,"defghij"));
  assert(fgets(line,sizeof(line),&s)==line && !strcmp(line,"k"));
  assert(feof(&s) && !fgets(line,sizeof(line),&s));
  reset(&s,all,1);fail=1;
  assert(getc(&s)==EOF && ferror(&s) && !feof(&s));
  assert(cp32_errno==EIO);
  fail=0;assert(getc(&s)==EOF && calls==1);
  clearerr(&s);assert(getc(&s)==128);
  assert(!fgets(line,1,&s) && cp32_errno==EINVAL);
  reset(&s,(const unsigned char *)"ab",2);
  assert(getc(&s)=='a');fail=1;
  assert(!fgets(line,sizeof(line),&s) && !strcmp(line,"b"));
  assert(ferror(&s) && !feof(&s));
  return 0;
}
