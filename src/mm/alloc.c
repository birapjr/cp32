/* MINIX mm/alloc.c: physical allocation, release and coalescing.
 * CP32 uses a bounded owner-tagged block table over its internal SRAM heap. */
#include "mm.h"

#define MAX_MEM_BLOCKS 64
struct mem_block { phys_clicks base, size; int owner, used; };
static struct mem_block mem_blocks[MAX_MEM_BLOCKS];
static int mem_allocator_ready;

IRAM_EXT static void mem_allocator_init(void)
{
    int i;
    for (i = 0; i < MAX_MEM_BLOCKS; i++) {
        mem_blocks[i].base = 0;
        mem_blocks[i].size = 0;
        mem_blocks[i].owner = -1;
        mem_blocks[i].used = FALSE;
    }
    mem_blocks[0].base = mem[1].base;
    mem_blocks[0].size = mem[1].size;
    mem_allocator_ready = TRUE;
}

IRAM_EXT PUBLIC phys_clicks mem_alloc(phys_clicks clicks, int owner)
{
    int i, j;
    if (clicks == 0 || owner < -NR_TASKS || owner >= NR_PROCS ||
        (uint64_t)clicks > 0x100000ULL) return 0;
    if (!mem_allocator_ready) mem_allocator_init();
    for (i = 0; i < MAX_MEM_BLOCKS; i++) {
        if (mem_blocks[i].used || mem_blocks[i].size < clicks) continue;
        for (j = 1; j < MAX_MEM_BLOCKS; j++)
            if (mem_blocks[j].size == 0) break;
        if (j == MAX_MEM_BLOCKS) return 0;
        mem_blocks[j] = mem_blocks[i];
        mem_blocks[j].base += clicks;
        mem_blocks[j].size -= clicks;
        mem_blocks[i].size = clicks;
        mem_blocks[i].owner = owner;
        mem_blocks[i].used = TRUE;
        return mem_blocks[i].base;
    }
    return 0;
}

IRAM_EXT PUBLIC int mem_free(phys_clicks base, int owner)
{
    int i, j;
    for (i = 0; i < MAX_MEM_BLOCKS; i++) {
        if (base == 0) return EINVAL;
        if (mem_blocks[i].used && mem_blocks[i].base == base) {
            if (mem_blocks[i].owner != owner) return EACCES;
            mem_blocks[i].used = FALSE;
            mem_blocks[i].owner = -1;
            /* Coalesce adjacent free blocks so repeated IPC allocation and
             * release does not permanently fragment the CP32 heap. */
            for (j = 0; j < MAX_MEM_BLOCKS; j++) {
                if (j == i || mem_blocks[j].used ||
                    mem_blocks[j].size == 0) continue;
                if (mem_blocks[j].base + mem_blocks[j].size ==
                    mem_blocks[i].base) {
                    mem_blocks[j].size += mem_blocks[i].size;
                    mem_blocks[i].base = 0;
                    mem_blocks[i].size = 0;
                    i = j;
                    j = -1;
                } else if (mem_blocks[i].base + mem_blocks[i].size ==
                           mem_blocks[j].base) {
                    mem_blocks[i].size += mem_blocks[j].size;
                    mem_blocks[j].base = 0;
                    mem_blocks[j].size = 0;
                    j = -1;
                }
            }
            return OK;
        }
    }
    return EINVAL;
}

/* Keep the allocator's public boundary strict: callers may only release the
 * beginning of a block they own.  The coalescing loop above deliberately
 * leaves zero-sized slots reusable, so this is safe under repeated IPC use. */

IRAM_EXT PUBLIC int mem_owned(phys_clicks base, phys_clicks clicks, int owner)
{
    int i;
    if (clicks == 0 || owner < -NR_TASKS || owner >= NR_PROCS) return FALSE;
    for (i = 0; i < MAX_MEM_BLOCKS; i++) {
        if (mem_blocks[i].used && mem_blocks[i].owner == owner &&
            base >= mem_blocks[i].base &&
            clicks <= mem_blocks[i].size &&
            (uint64_t)base + clicks <= 0x100000000ULL &&
            base - mem_blocks[i].base <=
                mem_blocks[i].size - clicks)
            return TRUE;
    }
    return FALSE;
}

