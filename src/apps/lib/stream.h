#ifndef APP_STREAM_H
#define APP_STREAM_H
#include "io.h"
#define EOF (-1)
/* One owner of stdin: do not mix buffered reads with read/readline.
 * Initialize once before reading. No seeking, output buffering or FILE ABI. */
struct input {
  unsigned char buffer[64];
  unsigned next, used;
  int eof, error, fd;
};
void input_init(struct input *stream);
void input_fd(struct input *stream,int fd);
int getc(struct input *stream);
char *fgets(char *text, unsigned capacity, struct input *stream);
int feof(const struct input *stream);
int ferror(const struct input *stream);
void clearerr(struct input *stream);
#endif
