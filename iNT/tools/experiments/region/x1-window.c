/* SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "x1-flow.h"

bool x1_setting(const char *key, bool fallback)
{
    const char *s = getenv(key);
    if (!s || !*s) return fallback;
    return !strcmp(s, "1");
}

void x1_window_open(X1Window *w)
{
    if (w->base || w->disabled) return;
    uint8_t *raw = VirtualAlloc(NULL, X1_WINDOW_SIZE + X1_PAGES,
                                MEM_RESERVE, PAGE_NOACCESS);
    if (!raw) return;
    if (!VirtualAlloc(raw, X1_PAGES, MEM_COMMIT, PAGE_READWRITE)) {
        VirtualFree(raw, 0, MEM_RELEASE);
        return;
    }
    w->base = raw + X1_PAGES;
}

void x1_window_close(X1Window *w)
{
    if (w->base) VirtualFree(w->base - X1_PAGES, 0, MEM_RELEASE);
    w->base = NULL;
}

static bool inside(const X1Window *w, uint64_t addr, uint64_t size)
{
    return w->base && addr < X1_WINDOW_SIZE && size && size <= X1_WINDOW_SIZE - addr &&
           !((addr | size) & ((1u << X1_PAGE_SHIFT) - 1));
}

void *x1_back(X1Window *w, uint64_t addr, uint64_t size)
{
    if (w->disabled || !inside(w, addr, size)) return NULL;
    void *ptr = VirtualAlloc(w->base + addr, size, MEM_COMMIT, PAGE_READWRITE);
    /* A snapshot may retain an older backing. Never reuse one after COW. */
    if (ptr) x1_forget(w, addr, size);
    return ptr;
}

void x1_release(X1Window *w, uint64_t addr, uint64_t size)
{
    if (!w->splitting && !w->disabled && inside(w, addr, size)) {
        if (!VirtualFree(w->base + addr, size, MEM_DECOMMIT)) {
            x1_clear(w);
            w->disabled = true;
        }
    }
}

void x1_forget(X1Window *w, uint64_t addr, uint64_t size)
{
    if (!w->base || addr >= X1_WINDOW_SIZE || !size) return;
    uint64_t first = addr >> X1_PAGE_SHIFT;
    uint64_t end = size > X1_WINDOW_SIZE - addr ? X1_WINDOW_SIZE : addr + size;
    memset(w->base - X1_PAGES + first, 0, ((end - 1) >> X1_PAGE_SHIFT) + 1 - first);
}

void x1_publish(X1Window *w, uint64_t addr)
{
    if (!w->base || w->disabled || addr >= X1_WINDOW_SIZE) return;
    unsigned i = addr >> X1_PAGE_SHIFT;
    w->active[i >> 18] |= UINT64_C(1) << ((i >> 12) & 63);
    (w->base - X1_PAGES)[i] = 1;
}

/* A new virtual translation must go through the fault hooks again. Only
 * touch 4 KiB strips that have actually acquired a valid entry. */
void x1_clear(X1Window *w)
{
    if (!w->base) return;
    for (unsigned k = 0; k < sizeof(w->active) / sizeof(w->active[0]); ++k) {
        for (uint64_t bits = w->active[k]; bits; bits &= bits - 1) {
            unsigned strip = k * 64 + __builtin_ctzll(bits);
            memset(w->base - X1_PAGES + strip * 4096, 0, 4096);
        }
        w->active[k] = 0;
    }
}
