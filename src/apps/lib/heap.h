#ifndef APP_HEAP_H
#define APP_HEAP_H
#include "../hello/abi.h"
/* Initialize once per process, before allocation. Owns sbrk exclusively after
 * success; do not mix direct break changes with this allocator. Single-threaded.
 * malloc(0)/exhaustion returns NULL. free(NULL) is harmless. Reused bytes are
 * unspecified. Blocks have 16-byte alignment; free does not shrink the break. */
int heap_init(const struct cp32_app_services *services);
void *malloc(unsigned size);
void free(void *pointer);
/* calloc checks multiplication overflow and clears reused storage.
 * realloc(NULL,n) allocates; realloc(p,0) frees. Failure preserves p.
 * Shrinking returns reusable tail space; growing uses adjacent free space
 * when possible, otherwise may move. Old contents are preserved. */
void *calloc(unsigned count,unsigned size);
void *realloc(void *pointer,unsigned size);
/* Release a free top block: bytes returned, 0 if none, -1 on failure. */
int heap_trim(void);
#endif
