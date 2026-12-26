/* MINIX stdio semantics over the bootstrap stdin service; caller-owned buffer. */
#include "stream.h"
void input_init(struct cp32_input *s)
{
  s->next=s->used=0;
  s->eof=s->error=0;s->fd=0;
}
void input_fd(struct cp32_input *s,int fd)
{
  input_init(s);s->fd=fd;
}
int getc(struct cp32_input *s)
{
  int n;
  if(s->eof || s->error) return EOF;
  if(s->next==s->used) {
    n=read(s->fd,s->buffer,sizeof(s->buffer));
    if(n<0) {s->error=1;return EOF;}
    if(!n) {s->eof=1;return EOF;}
    s->next=0;s->used=(unsigned)n;
  }
  return s->buffer[s->next++];
}
char *fgets(char *text,unsigned capacity,struct cp32_input *s)
{
  unsigned used=0;
  int c;
  if(!text || capacity<2 || capacity>0x7fffffffU) {
    cp32_errno=!text ? EFAULT : EINVAL;
    s->error=1;return 0;
  }
  text[0]=0;
  while(used<capacity-1) {
    c=getc(s);
    if(c==EOF) break;
    text[used++]=(char)c;text[used]=0;
    if(c=='\n') break;
  }
  return used && !s->error ? text : 0;
}
int feof(const struct cp32_input *s) {return s->eof;}
int ferror(const struct cp32_input *s) {return s->error;}
void clearerr(struct cp32_input *s) {s->eof=s->error=0;}
