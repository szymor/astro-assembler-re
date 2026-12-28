/*
 * Low-memory builds (ASTRO_LOW_MEMORY), for handhelds with 32 MB of RAM: the
 * emulated address space is mapped without being reserved, so only the pages
 * in use count, and pages can be given back (they then read as zeros).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "astro.h"

#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef MAP_FIXED_NOREPLACE            /* Linux < 4.17: a hint, checked below */
#define MAP_FIXED_NOREPLACE 0
#endif

bool lowmem_map(void)
{
    void *p = mmap(mem, RT_MEM_SIZE, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return false;
    if (p != (void *)mem) { munmap(p, RT_MEM_SIZE); return false; }
    return true;
}

void lowmem_discard(uint32_t va, uint32_t size)
{
    const uint32_t page = (uint32_t)sysconf(_SC_PAGESIZE);
    const uint32_t from = (va + page - 1) / page * page, to = (va + size) / page * page;
    if (from < to) madvise(&mem[from], to - from, MADV_DONTNEED);
    /* the parts of pages at either end */
    memset(&mem[va], 0, (from < va + size ? from : va + size) - va);
    if (to >= from && to < va + size) memset(&mem[to], 0, va + size - to);
}
