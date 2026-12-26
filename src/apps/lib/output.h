#ifndef APP_OUTPUT_H
#define APP_OUTPUT_H
#include "io.h"
/* Caller-owned stdout/stderr buffer. Initialize after io_init and flush
 * explicitly before exit or a blocking input operation. No automatic cleanup.
 * Keep one owner per stream; mixing buffered/raw writes can reorder output. */
struct output {
  unsigned char buffer[64];
  unsigned used;
  int fd, error;
};
int output_init(struct output *stream,int fd);
int putc(int character,struct output *stream);
int flush(struct output *stream);
int output_error(const struct output *stream);
/* Preserve unsent bytes; retry flush after resolving the underlying failure. */
void output_clearerr(struct output *stream);
#endif
