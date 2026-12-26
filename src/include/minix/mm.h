#ifndef MINIX_MM_H
#define MINIX_MM_H

/* MINIX-style master MM header. The current service remains kernel-linked
 * and uses the existing process table; no separate MM process table yet. */
#include "../../kernel/kernel.h"
#include "../../kernel/proc.h"
#include <minix/com.h>
#include <minix/callnr.h>
#include "../../mm/proto.h"

#define MM_ALLOCATE 1001
#define MM_RELEASE  1002

#endif
