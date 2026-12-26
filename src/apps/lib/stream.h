#ifndef APP_STREAM_H
#define APP_STREAM_H
#include "io.h"
#define EOF (-1)
/* One owner of stdin: do not mix buffered reads with read/readline.
 * Initialize once before reading. No seeking, output buffering or FILE ABI. */
struct cp32_input {
  unsigned char buffer[64];
  unsigned next, used;
  int eof, error, fd;
};
void input_init(struct cp32_input *stream);
void input_fd(struct cp32_input *stream,int fd);
int getc(struct cp32_input *stream);
char *fgets(char *text, unsigned capacity, struct cp32_input *stream);
int feof(const struct cp32_input *stream);
int ferror(const struct cp32_input *stream);
void clearerr(struct cp32_input *stream);
#endif
