// Counts the memory blocks a process asks for, as a measure of work that no clock and no other program disturbs.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdatomic.h>
#include <stddef.h>

static atomic_ulong blocks;
static void* (*next_malloc)(size_t);

unsigned long allocated_blocks(void) { return atomic_load(&blocks); }

void* malloc(size_t size) {
    if (!next_malloc) next_malloc = (void* (*)(size_t))dlsym(RTLD_NEXT, "malloc");
    atomic_fetch_add_explicit(&blocks, 1, memory_order_relaxed);
    return next_malloc(size);
}
