/* SPDX-License-Identifier: GPL-2.0-or-later
 * Optional, same-user Windows cache. Only immutable relocatable code from
 * this compiler is persisted. The directory must be trusted by the host.
 */
#include <windows.h>
#include <wincrypt.h>
#include <dpapi.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "x1.h"
#include "x1-version.h"

typedef struct {
    char version[sizeof(X1_VERSION)];
    X1Block block;
} X1Record;

enum { X1_PATH = 1024, X1_LIMIT = 4096 };

static bool x1_path(const X1Key *key, wchar_t *name)
{
    const wchar_t *dir = _wgetenv(L"IUWP_REGION_CACHE");
    if (!dir || !*dir || wcslen(dir) > X1_PATH - 100) return false;
    /* A filename collision is a miss. The sealed record contains the full
     * compiler identity and semantic key. Never treat a filename as proof. */
    uint64_t tag = UINT64_C(14695981039346656037);
    const unsigned char *p = (const unsigned char *)key;
    for (size_t i = 0; i < sizeof(*key); ++i)
        tag = (tag ^ p[i]) * UINT64_C(1099511628211);
    return swprintf(name, X1_PATH, L"%ls\\x1-%.16hs-%016llx.bin", dir,
                    X1_VERSION, (unsigned long long)tag) > 0;
}

unsigned x1_read(const X1Key *key, uint8_t *out, uint64_t *counts)
{
    wchar_t name[X1_PATH];
    if (!x1_path(key, name)) return 0;
    HANDLE h = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    BYTE raw[X1_LIMIT];
    LARGE_INTEGER size;
    DWORD n = 0;
    bool ok = GetFileType(h) == FILE_TYPE_DISK && GetFileSizeEx(h, &size) &&
              size.QuadPart > 0 && size.QuadPart <= X1_LIMIT &&
              ReadFile(h, raw, (DWORD)size.QuadPart, &n, NULL) && n == size.QuadPart;
    CloseHandle(h);
    DATA_BLOB sealed = { n, raw }, plain = {0};
    unsigned length = 0;
    if (ok && CryptUnprotectData(&sealed, NULL, NULL, NULL, NULL,
                                 CRYPTPROTECT_UI_FORBIDDEN, &plain)) {
        if (plain.cbData == sizeof(X1Record)) {
            X1Record rec;
            memcpy(&rec, plain.pbData, sizeof rec);
            if (!memcmp(rec.version, X1_VERSION, sizeof rec.version) &&
                !memcmp(&rec.block.key, key, sizeof(*key)) &&
                rec.block.length && rec.block.length <= X1_CAPACITY) {
                length = rec.block.length;
                memcpy(out, rec.block.bytes, length);
            }
        }
        LocalFree(plain.pbData);
    }
    counts[length ? X1_LOADED : X1_REJECTED]++;
    return length;
}

static bool x1_publish(const wchar_t *tmp, const wchar_t *name)
{
    /* Concurrent replacements can briefly hold the Windows rename target
     * open without delete sharing. Keep the complete private file and
     * retry the atomic rename only. Never remove another writer's record. */
    for (unsigned attempt = 0; ; ++attempt) {
        if (MoveFileExW(tmp, name, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        DWORD error = GetLastError();
        if (attempt == 4 || (error != ERROR_SHARING_VIOLATION &&
                             error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED))
            return false;
        Sleep(1u << attempt);
    }
}

static bool x1_save(const wchar_t *name, void *data, DWORD size, DWORD limit)
{
    wchar_t tmp[X1_PATH];
    bool saved = false;
    DATA_BLOB plain = { size, data }, sealed = {0};
    if (!CryptProtectData(&plain, L"iNT X1", NULL, NULL, NULL,
                          CRYPTPROTECT_UI_FORBIDDEN, &sealed)) return false;
    if (sealed.cbData <= limit &&
        swprintf(tmp, X1_PATH, L"%ls.%lu.%lu.tmp", name, GetCurrentProcessId(),
                 GetCurrentThreadId()) > 0) {
        HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD n;
            bool ok = WriteFile(h, sealed.pbData, sealed.cbData, &n, NULL) &&
                      n == sealed.cbData && FlushFileBuffers(h);
            CloseHandle(h);
            saved = ok && x1_publish(tmp, name);
            if (!saved) DeleteFileW(tmp);
        }
    }
    LocalFree(sealed.pbData);
    return saved;
}

void x1_write(const X1Key *key, const uint8_t *bytes, unsigned length, uint64_t *counts)
{
    wchar_t name[X1_PATH];
    if (!length || length > X1_CAPACITY || !x1_path(key, name)) return;
    X1Record rec = { .version = X1_VERSION, .block = { .key = *key, .length = length } };
    memcpy(rec.block.bytes, bytes, length);
    if (x1_save(name, &rec, sizeof rec, X1_LIMIT)) counts[X1_SAVED]++;
}

/* Startup snapshot of relocatable X1 leaves. The directory is supplied
 * by the host. No process pointers, guest RAM or patched edges persist.
 * The in-memory index is reconstructed only after validating the pack. */
enum { X1_PACK_MAX = 1024, X1_SLOTS = 2 * X1_PACK_MAX };
typedef struct {
    char version[sizeof(X1_VERSION)];
    uint32_t count;
    X1Block blocks[X1_PACK_MAX];
} X1Image;
enum { X1_PACK_LIMIT = sizeof(X1Image) + X1_LIMIT };

struct X1Pack {
    wchar_t name[X1_PATH];
    uint16_t slots[X1_SLOTS];
    unsigned loaded, hits, reused, rejected;
    X1Image image;
};

static unsigned x1_image_size(unsigned count)
{
    return offsetof(X1Image, blocks) + count * sizeof(X1Block);
}

static unsigned x1_slot(const X1Pack *p, const X1Key *key)
{
    const unsigned char *bytes = (const unsigned char *)key;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < sizeof(*key); ++i) hash = (hash ^ bytes[i]) * 16777619u;
    unsigned pos = (hash ^ (hash >> 16)) & (X1_SLOTS - 1);
    while (p->slots[pos] &&
           memcmp(&p->image.blocks[p->slots[pos] - 1].key, key, sizeof(*key)))
        pos = (pos + 1) & (X1_SLOTS - 1);
    return pos;
}

static bool x1_import(X1Pack *p, const DATA_BLOB *plain)
{
    if (plain->cbData < x1_image_size(1) || plain->cbData > sizeof(X1Image)) return false;
    memcpy(&p->image, plain->pbData, plain->cbData);
    unsigned n = p->image.count;
    if (memcmp(p->image.version, X1_VERSION, sizeof(X1_VERSION)) ||
        !n || n > X1_PACK_MAX || plain->cbData != x1_image_size(n)) return false;
    for (unsigned i = 0; i < n; ++i) {
        const X1Block *b = &p->image.blocks[i];
        if (!b->length || b->length > X1_CAPACITY || b->key.kind > X1_BODY)
            return false;
        unsigned slot = x1_slot(p, &b->key);
        if (p->slots[slot]) return false;
        p->slots[slot] = i + 1;
    }
    p->loaded = n;
    return true;
}

X1Pack *x1_pack_open(void)
{
    const wchar_t *dir = _wgetenv(L"IUWP_REGION_CACHE");
    if (!dir || !*dir || wcslen(dir) > X1_PATH - 100) return NULL;
    X1Pack *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    if (swprintf(p->name, X1_PATH, L"%ls\\x1-%.16hs.pack", dir, X1_VERSION) <= 0) {
        free(p);
        return NULL;
    }
    memcpy(p->image.version, X1_VERSION, sizeof(X1_VERSION));
    HANDLE h = CreateFileW(p->name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return p;
    LARGE_INTEGER size;
    BYTE *raw = NULL;
    DWORD n = 0;
    bool ok = GetFileType(h) == FILE_TYPE_DISK && GetFileSizeEx(h, &size) &&
              size.QuadPart > 0 && size.QuadPart <= X1_PACK_LIMIT &&
              (raw = malloc((size_t)size.QuadPart)) &&
              ReadFile(h, raw, (DWORD)size.QuadPart, &n, NULL) && n == size.QuadPart;
    CloseHandle(h);
    DATA_BLOB sealed = { n, raw }, plain = {0};
    if (!ok || !CryptUnprotectData(&sealed, NULL, NULL, NULL, NULL,
                                   CRYPTPROTECT_UI_FORBIDDEN, &plain) ||
        !x1_import(p, &plain)) {
        memset(p->slots, 0, sizeof p->slots);
        memset(&p->image, 0, sizeof p->image);
        memcpy(p->image.version, X1_VERSION, sizeof(X1_VERSION));
        p->rejected = 1;
    }
    LocalFree(plain.pbData);
    free(raw);
    return p;
}

const X1Block *x1_pack_find(X1Pack *p, const X1Key *key)
{
    unsigned i = p->slots[x1_slot(p, key)];
    if (!i) return NULL;
    if (i <= p->loaded) ++p->hits;
    else ++p->reused;
    return &p->image.blocks[i - 1];
}

void x1_pack_add(X1Pack *p, const X1Block *b)
{
    if (p->image.count == X1_PACK_MAX || !b->length || b->length > X1_CAPACITY) return;
    unsigned slot = x1_slot(p, &b->key);
    if (p->slots[slot]) return;
    X1Block *out = &p->image.blocks[p->image.count];
    out->key = b->key;
    out->length = b->length;
    memcpy(out->bytes, b->bytes, b->length);
    p->slots[slot] = ++p->image.count;
}

const X1Block *x1_pack_at(X1Pack *p, unsigned i)
{
    return i < p->loaded ? &p->image.blocks[i] : NULL;
}

void x1_pack_close(X1Pack *p, unsigned prepared, uint64_t replayed)
{
    unsigned added = p->image.count - p->loaded;
    unsigned saved = added && x1_save(p->name, &p->image,
                                     x1_image_size(p->image.count), X1_PACK_LIMIT);
    const char *report = getenv("IUWP_X1_PACK_REPORT");
    if (report && !strcmp(report, "1"))
        fprintf(stderr, "iNTX1Pack loaded=%u hits=%u reused=%u added=%u saved=%u rejected=%u prepared=%u replayed=%llu\n",
                p->loaded, p->hits, p->reused, added, saved, p->rejected,
                prepared, (unsigned long long)replayed);
    free(p);
}
