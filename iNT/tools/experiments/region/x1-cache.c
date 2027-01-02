/* SPDX-License-Identifier: GPL-2.0-or-later
 * Optional, same-user Windows cache. Only immutable relocatable code from
 * this compiler is persisted. The directory must be trusted by the host.
 */
#include <windows.h>
#include <wincrypt.h>
#include <dpapi.h>
#include <bcrypt.h>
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

static bool x1_write_file(const wchar_t *name, const BYTE *bytes, DWORD size)
{
    wchar_t tmp[X1_PATH];
    bool saved = false;
    if (swprintf(tmp, X1_PATH, L"%ls.%lu.%lu.tmp", name, GetCurrentProcessId(),
                 GetCurrentThreadId()) > 0) {
        HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD n;
            bool ok = WriteFile(h, bytes, size, &n, NULL) && n == size && FlushFileBuffers(h);
            CloseHandle(h);
            saved = ok && x1_publish(tmp, name);
            if (!saved) DeleteFileW(tmp);
        }
    }
    return saved;
}

void x1_write(const X1Key *key, const uint8_t *bytes, unsigned length, uint64_t *counts)
{
    wchar_t name[X1_PATH];
    if (!length || length > X1_CAPACITY || !x1_path(key, name)) return;
    X1Record rec = { .version = X1_VERSION, .block = { .key = *key, .length = length } };
    memcpy(rec.block.bytes, bytes, length);
    DATA_BLOB plain = { sizeof rec, (BYTE *)&rec }, sealed = {0};
    if (CryptProtectData(&plain, L"iNT X1", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN,
                         &sealed)) {
        if (sealed.cbData <= X1_LIMIT && x1_write_file(name, sealed.pbData, sealed.cbData))
            counts[X1_SAVED]++;
        LocalFree(sealed.pbData);
    }
}

/* Per-application snapshot. Keep the small region leaves independent of
 * the variable-length integer stream. Offsets and all probes are local. */
enum {
    X1_LEAVES = 1024, X1_BODY_BITS = 18, X1_BODIES = 1u << X1_BODY_BITS,
    X1_STREAM = 20u << 20,
    X1_KEY_SIZE = 32, X1_MAX_WRAPPED = 4096
};
typedef struct {
    char version[sizeof(X1_VERSION)];
    uint32_t isa, leaves, bodies, bytes;
} X1Image;
typedef struct {
    DWORD wrapped;
    BYTE nonce[12], tag[16];
} X1Envelope;
enum {
    X1_PLAIN_MAX = sizeof(X1Image) + X1_LEAVES * sizeof(X1Block) + X1_STREAM,
    X1_PACK_LIMIT = sizeof(X1Envelope) + X1_MAX_WRAPPED + X1_PLAIN_MAX
};

struct X1Pack {
    wchar_t name[X1_PATH];
    unsigned loaded, prepared, hits, reused, rejected, imported_bytes;
    X1Image header;
    uint16_t slots[2 * X1_LEAVES];
    uint32_t offsets[2 * X1_BODIES];
    X1Block leaves[X1_LEAVES];
    _Alignas(8) uint8_t stream[X1_STREAM];
};

/* Use CNG's authenticated cipher for the bulk data. DPAPI only has to
 * seal a fresh, single-use key for the current Windows account. */
static bool x1_cipher(bool encrypt, BYTE *secret, X1Envelope *e, BYTE *data, DWORD size)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = e->nonce;
    info.cbNonce = sizeof e->nonce;
    info.pbTag = e->tag;
    info.cbTag = sizeof e->tag;
    ULONG done = 0;
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, NULL, 0) >= 0 &&
        BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (BYTE *)BCRYPT_CHAIN_MODE_GCM,
                          sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0 &&
        BCryptGenerateSymmetricKey(alg, &key, NULL, 0, secret, X1_KEY_SIZE, 0) >= 0 &&
        (encrypt ? BCryptEncrypt : BCryptDecrypt)(key, data, size, &info, NULL, 0,
                                                  data, size, &done, 0) >= 0 && done == size;
    if (key) BCryptDestroyKey(key);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

static bool x1_store_pack(X1Pack *p)
{
    BYTE secret[X1_KEY_SIZE];
    DATA_BLOB plain = { sizeof secret, secret }, sealed = {0};
    bool saved = false;
    if (BCryptGenRandom(NULL, secret, sizeof secret, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0 &&
        CryptProtectData(&plain, L"iNT X1 snapshot", NULL, NULL, NULL,
                         CRYPTPROTECT_UI_FORBIDDEN, &sealed) &&
        sealed.cbData && sealed.cbData <= X1_MAX_WRAPPED) {
        unsigned leaves = p->header.leaves * sizeof(X1Block);
        DWORD size = sizeof(X1Image) + leaves + p->header.bytes;
        DWORD total = sizeof(X1Envelope) + sealed.cbData + size;
        X1Envelope *e = malloc(total);
        if (e && BCryptGenRandom(NULL, e->nonce, sizeof e->nonce, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0) {
            e->wrapped = sealed.cbData;
            BYTE *wrapped = (BYTE *)(e + 1), *data = wrapped + e->wrapped;
            memcpy(wrapped, sealed.pbData, e->wrapped);
            memcpy(data, &p->header, sizeof(X1Image));
            memcpy(data + sizeof(X1Image), p->leaves, leaves);
            memcpy(data + sizeof(X1Image) + leaves, p->stream, p->header.bytes);
            saved = x1_cipher(true, secret, e, data, size) &&
                    x1_write_file(p->name, (BYTE *)e, total);
        }
        free(e);
    }
    SecureZeroMemory(secret, sizeof secret);
    LocalFree(sealed.pbData);
    return saved;
}

static unsigned x1_slot(const X1Pack *p, const X1Key *key)
{
    const unsigned char *bytes = (const unsigned char *)key;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < sizeof(*key); ++i) hash = (hash ^ bytes[i]) * 16777619u;
    unsigned pos = (hash ^ (hash >> 16)) & (2 * X1_LEAVES - 1);
    while (p->slots[pos] &&
           memcmp(&p->leaves[p->slots[pos] - 1].key, key, sizeof(*key)))
        pos = (pos + 1) & (2 * X1_LEAVES - 1);
    return pos;
}

static unsigned x1_size(const X1Body *b)
{
    return (sizeof(*b) + 5 * b->count + b->length + 7) & ~7u;
}

/* At most half full. A collision never displaces an earlier PC. Full
 * mode and instruction matching still runs on every positive probe. */
static uint32_t *x1_offset(X1Pack *p, uint64_t pc)
{
    unsigned i = ((pc >> 2) * UINT64_C(0x9e3779b97f4a7c15)) >> (64 - X1_BODY_BITS - 1);
    while (p->offsets[i]) {
        const X1Body *b = (const X1Body *)(p->stream + p->offsets[i] - 1);
        if (b->pc == pc) break;
        i = (i + 1) & (2 * X1_BODIES - 1);
    }
    return p->offsets + i;
}

bool x1_pack_ready(const X1Pack *p)
{
    return p->prepared != 0;
}

const X1Body *x1_body_find(X1Pack *p, uint64_t pc)
{
    if (!p->prepared) return NULL;
    uint32_t off = *x1_offset(p, pc);
    return off && off <= p->imported_bytes ? (const X1Body *)(p->stream + off - 1) : NULL;
}

void x1_body_add(X1Pack *p, const X1Body *b, const uint32_t *words,
                 const uint8_t *ends, const uint8_t *code)
{
    unsigned size = x1_size(b);
    if (p->header.bodies == X1_BODIES || size > X1_STREAM - p->header.bytes) return;
    uint32_t *index = x1_offset(p, b->pc);
    if (*index) return;
    X1Body *out = (X1Body *)(p->stream + p->header.bytes);
    *out = *b;
    memcpy(out->words, words, 4 * b->count);
    BYTE *tail = (BYTE *)(out->words + b->count);
    memcpy(tail, ends, b->count);
    memcpy(tail + b->count, code, b->length);
    *index = p->header.bytes + 1;
    p->header.bytes += size;
    ++p->header.bodies;
}

static bool x1_import(X1Pack *p, const BYTE *data, DWORD size)
{
    X1Image h;
    if (size < sizeof h || size > X1_PLAIN_MAX) return false;
    memcpy(&h, data, sizeof h);
    if (memcmp(h.version, X1_VERSION, sizeof h.version) || h.isa != p->header.isa ||
        h.leaves > X1_LEAVES || h.bodies > X1_BODIES || h.bytes > X1_STREAM ||
        !(h.leaves + h.bodies) || size != sizeof h + h.leaves * sizeof(X1Block) + h.bytes)
        return false;
    data += sizeof h;
    memcpy(p->leaves, data, h.leaves * sizeof(X1Block));
    for (unsigned i = 0; i < h.leaves; ++i) {
        const X1Block *b = &p->leaves[i];
        if (!b->length || b->length > X1_CAPACITY || b->key.kind > X1_ARC_LINK)
            return false;
        unsigned slot = x1_slot(p, &b->key);
        if (p->slots[slot]) return false;
        p->slots[slot] = i + 1;
    }
    memcpy(p->stream, data + h.leaves * sizeof(X1Block), h.bytes);
    unsigned off = 0;
    for (unsigned i = 0; i < h.bodies; ++i) {
        if (h.bytes - off < sizeof(X1Body)) return false;
        const X1Body *b = (const X1Body *)(p->stream + off);
        if (!b->count || b->count > 16 || !b->length || x1_size(b) > h.bytes - off ||
            b->input > 31 || b->output > 31 || (b->pc & 3) ||
            (b->jcc && (b->jcc & 0xf0) != 0x80)) return false;
        const BYTE *ends = (const BYTE *)(b->words + b->count);
        for (unsigned j = 0; j < b->count; ++j)
            if (ends[j] > b->length || (j && ends[j] < ends[j - 1])) return false;
        uint32_t *index = x1_offset(p, b->pc);
        if (*index) return false;
        *index = off + 1;
        off += x1_size(b);
    }
    if (off != h.bytes) return false;
    p->header = h;
    p->loaded = h.leaves;
    p->prepared = h.bodies;
    p->imported_bytes = h.bytes;
    return true;
}

static bool x1_unseal(X1Pack *p, X1Envelope *e, DWORD size)
{
    if (size <= sizeof *e || !e->wrapped || e->wrapped > X1_MAX_WRAPPED ||
        size <= sizeof *e + e->wrapped) return false;
    DATA_BLOB sealed = { e->wrapped, (BYTE *)(e + 1) }, key = {0};
    if (!CryptUnprotectData(&sealed, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN,
                            &key)) return false;
    BYTE *data = sealed.pbData + e->wrapped;
    size -= sizeof *e + e->wrapped;
    bool ok = key.cbData == X1_KEY_SIZE && x1_cipher(false, key.pbData, e, data, size);
    SecureZeroMemory(key.pbData, key.cbData);
    LocalFree(key.pbData);
    return ok && x1_import(p, data, size);
}

X1Pack *x1_pack_open(unsigned isa)
{
    const wchar_t *dir = _wgetenv(L"IUWP_REGION_CACHE");
    if (!dir || !*dir || wcslen(dir) > X1_PATH - 100) return NULL;
    X1Pack *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    if (swprintf(p->name, X1_PATH, L"%ls\\x1-%.16hs-%x.pack", dir, X1_VERSION, isa) <= 0) {
        free(p);
        return NULL;
    }
    memcpy(p->header.version, X1_VERSION, sizeof(X1_VERSION));
    p->header.isa = isa;
    HANDLE h = CreateFileW(p->name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return p;
    LARGE_INTEGER size;
    X1Envelope *raw = NULL;
    DWORD n = 0;
    bool ok = GetFileType(h) == FILE_TYPE_DISK && GetFileSizeEx(h, &size) &&
              size.QuadPart > 0 && size.QuadPart <= X1_PACK_LIMIT &&
              (raw = malloc((size_t)size.QuadPart)) &&
              ReadFile(h, raw, (DWORD)size.QuadPart, &n, NULL) && n == size.QuadPart;
    CloseHandle(h);
    if (!ok || !x1_unseal(p, raw, n)) {
        memset(p->slots, 0, sizeof p->slots);
        memset(p->offsets, 0, sizeof p->offsets);
        p->rejected = 1;
    }
    free(raw);
    return p;
}

const X1Block *x1_pack_find(X1Pack *p, const X1Key *key)
{
    unsigned i = p->slots[x1_slot(p, key)];
    if (!i) return NULL;
    if (i <= p->loaded) ++p->hits;
    else ++p->reused;
    return &p->leaves[i - 1];
}

void x1_pack_add(X1Pack *p, const X1Block *b)
{
    if (p->header.leaves == X1_LEAVES || !b->length || b->length > X1_CAPACITY) return;
    unsigned slot = x1_slot(p, &b->key);
    if (p->slots[slot]) return;
    X1Block *out = &p->leaves[p->header.leaves];
    out->key = b->key;
    out->length = b->length;
    memcpy(out->bytes, b->bytes, b->length);
    p->slots[slot] = ++p->header.leaves;
}

void x1_pack_close(X1Pack *p, uint64_t replayed)
{
    /* Avoid re-sealing megabytes for small per-launch variations. A new
     * leaf, first training run or at least 1% body growth merits a write. */
    if (p->header.leaves == p->loaded && p->prepared &&
        (p->header.bodies - p->prepared) * 100 < p->prepared) {
        p->header.bodies = p->prepared;
        p->header.bytes = p->imported_bytes;
    }
    unsigned loaded = p->loaded + p->prepared;
    unsigned added = p->header.leaves + p->header.bodies - loaded;
    unsigned saved = added && x1_store_pack(p);
    const char *report = getenv("IUWP_X1_PACK_REPORT");
    if (report && !strcmp(report, "1"))
        fprintf(stderr, "iNTX1Pack loaded=%u hits=%u reused=%u added=%u saved=%u rejected=%u prepared=%u replayed=%llu\n",
                loaded, p->hits, p->reused, added, saved, p->rejected,
                p->prepared, (unsigned long long)replayed);
    free(p);
}
