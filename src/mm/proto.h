#ifndef MM_PROTO_H
#define MM_PROTO_H
/* Include via mm.h for the shared kernel/message types. */
/* alloc.c */
IRAM_EXT phys_clicks mem_alloc(phys_clicks clicks, int owner);
IRAM_EXT int mem_free(phys_clicks base, int owner);
IRAM_EXT int mem_owned(phys_clicks base, phys_clicks clicks, int owner);
/* main.c */
IRAM_EXT int mm_handle_request(message *m);
IRAM_EXT void mm_task(void);
#endif
