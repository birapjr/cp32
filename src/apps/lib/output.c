/* MINIX fflush-style completion/error reporting over bounded IPC writes. */
#include "output.h"
int output_init(struct output *s,int fd)
{
  s->used=0;s->fd=fd;s->error=0;
  if(fd!=1 && fd!=2) {
    cp32_errno=EBADF;s->error=1;return -1;
  }
  return 0;
}
int flush(struct output *s)
{
  int n;
  unsigned i;
  if(s->error) return -1;
  if(!s->used) return 0;
  n=write(s->fd,s->buffer,s->used);
  if(n>0) {
    s->used-=(unsigned)n;
    for(i=0;i<s->used;i++)s->buffer[i]=s->buffer[i+(unsigned)n];
  }
  if(n<0 || s->used) {
    if(n>=0)cp32_errno=EIO;
    s->error=1;return -1;
  }
  return 0;
}
int putc(int c,struct output *s)
{
  if(s->error) return -1;
  /* Flush before accepting another byte, so failure never consumes c. */
  if(s->used==sizeof(s->buffer) && flush(s))return -1;
  s->buffer[s->used++]=(unsigned char)c;
  return (unsigned char)c;
}
int output_error(const struct output *s) {return s->error;}
void output_clearerr(struct output *s) {s->error=0;}
