/* v01.02: the console thread library's internal memory: how much is left, and who takes it.
 *
 * libkernel makes every pthread mutex, condition variable, read-write lock and thread out of a small pool of its own
 * (about 13 MiB), and libSceLibcInternal's allocator lives in the same pool: strdup and asprintf texts and the 64 KiB
 * buffer of every FILE. When it is empty, a FILE reads through a buffer of a few bytes (a second for one shader file),
 * pthread_mutex_init answers ENOMEM (12) and the next lock call crashes: v01.01 did that after 40 minutes of play while an
 * area loaded (crash.log 2026-12-25: create_texture_mipped -> vkd3d -> pthread_mutex_lock). Measured in the opening level,
 * 11.8 MiB at the start and 5.4 left after four minutes: vkd3d's mutexes (96 bytes in each resource, view, pipeline ...;
 * now words of its own, vkd3d_common.h), the shader files' and the archives' buffers (rsx_live_draw.c ld_file_whole,
 * ppu_fs.cpp fd_own_buffer) and the copies of the shader texts, ~13 KiB a pipeline (strdup and its kin, below).
 *
 * ps5_kit_kobj_free(): the bytes left (0: not known); the status line prints it every 10 s.
 * GOWA_KOBJ=1 (off): the census. Each init/destroy call below (--wrap, ps5.cmake) is measured and charged to its
 * caller; ps5_kit_kobj_report() names the largest takers since the last report. ELF address = address - the load bias
 * (0x400000 on the PS5; crash.log prints it). Other threads' calls in between can be charged to the wrong caller: read the
 * large, steady entries only. */
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sceKernelInternalMemoryGetAvailableSize(size_t* size);

size_t ps5_kit_kobj_free(void)
{
    size_t n = 0;
    return sceKernelInternalMemoryGetAvailableSize(&n) ? 0 : n;
}

/* The C library's functions that hand out memory of its own: from the title's heap instead (malloc and free are the
 * platform's wraps, and free takes either). For the whole title: the game's code, vkd3d, RADV and FFmpeg. */
char* __wrap_strdup(const char* s)
{
    const size_t n = strlen(s) + 1;
    char* p = (char*)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}
char* __wrap_strndup(const char* s, size_t max)
{
    const size_t n = strnlen(s, max);
    char* p = (char*)malloc(n + 1);
    if (p) { memcpy(p, s, n); p[n] = 0; }
    return p;
}
int __wrap_vasprintf(char** out, const char* format, va_list args)
{
    va_list again;
    va_copy(again, args);
    char small[512];
    int n = vsnprintf(small, sizeof small, format, args);
    char* p = n < 0 ? NULL : (char*)malloc((size_t)n + 1);
    if (p && (size_t)n < sizeof small) memcpy(p, small, (size_t)n + 1);
    else if (p && vsnprintf(p, (size_t)n + 1, format, again) != n) { free(p); p = NULL; }
    va_end(again);
    *out = p;
    return p ? n : -1;
}
int __wrap_asprintf(char** out, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    const int n = __wrap_vasprintf(out, format, args);
    va_end(args);
    return n;
}

enum { K_MI, K_MD, K_CI, K_CD, K_RI, K_RD, K_MAP, K_UNMAP, K_RESERVE, K_ALLOC, K_RELEASE, K_MPROT, K_KMPROT, K_SEMI, K_SEMD, K_ATTR, K_MATTR, K_CATTR,
       K_CREATE, K_JOIN, K_MMAP, K_MUNMAP, K_SUBMIT, K_KEY, K_SETSP, K_FOPEN, K_FCLOSE, K_FREAD, K_FWRITE, K_OPENDIR, K_CLOSEDIR, K_STR, K_N };
static const char* const s_kn[K_N] = {"mutex_init", "mutex_destroy", "cond_init", "cond_destroy", "rwlock_init", "rwlock_destroy",
    "MapDirect", "Munmap", "Reserve", "AllocDirect", "ReleaseDirect", "mprotect", "sceMprotect", "sem_init", "sem_destroy", "attr_init", "mutexattr_init",
    "condattr_init", "pthread_create", "pthread_join", "mmap", "munmap", "SubmitDcb", "key_create", "setspecific",
    "fopen", "fclose", "fread", "fflush", "opendir", "closedir", "string/libc"};
static _Atomic int64_t s_kb[K_N];   /* bytes taken in all, by kind */
#define KOBJ_SLOTS 1024   /* a power of two */
static struct { _Atomic uintptr_t key; _Atomic uint32_t calls; _Atomic int64_t bytes; uint32_t rcalls; int64_t rbytes; } s_k[KOBJ_SLOTS];
static _Atomic uint64_t s_n[K_N];
static atomic_int s_on = -1;

static int kobj_on(void)
{
    int on = atomic_load_explicit(&s_on, memory_order_relaxed);
    if (on < 0) return 0;
    return on;
}

/* after env.txt is read (gowa_ps4.cpp): the first locks are made before it */
void ps5_kit_kobj_start(void)
{
    const char* e = getenv("GOWA_KOBJ");
    atomic_store(&s_on, e && e[0] == '1');
}

static void kobj_note(int kind, uintptr_t ra, size_t before)
{
    const int64_t took = (int64_t)before - (int64_t)ps5_kit_kobj_free();
    const uintptr_t key = (ra << 5) | (uintptr_t)kind | ((uintptr_t)1 << 63);
    atomic_fetch_add_explicit(&s_kb[kind], took, memory_order_relaxed);
    unsigned h = (unsigned)((key * 0x9E3779B97F4A7C15ull) >> 54);
    atomic_fetch_add_explicit(&s_n[kind], 1, memory_order_relaxed);
    for (int i = 0; i < 64; i++, h++) {
        uintptr_t have = atomic_load_explicit(&s_k[h & (KOBJ_SLOTS - 1)].key, memory_order_relaxed);
        if (!have && atomic_compare_exchange_strong(&s_k[h & (KOBJ_SLOTS - 1)].key, &have, key)) have = key;
        if (have != key) continue;
        atomic_fetch_add_explicit(&s_k[h & (KOBJ_SLOTS - 1)].calls, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&s_k[h & (KOBJ_SLOTS - 1)].bytes, took, memory_order_relaxed);
        return;
    }
}

#define KOBJ_WRAP(name, kind, params, args) \
    int __real_##name params; \
    int __wrap_##name params \
    { \
        if (!kobj_on()) return __real_##name args; \
        const size_t before = ps5_kit_kobj_free(); \
        const int r = __real_##name args; \
        kobj_note(kind, (uintptr_t)__builtin_return_address(0), before); \
        return r; \
    }
KOBJ_WRAP(pthread_mutex_init, K_MI, (pthread_mutex_t* m, const pthread_mutexattr_t* a), (m, a))
KOBJ_WRAP(pthread_mutex_destroy, K_MD, (pthread_mutex_t* m), (m))
KOBJ_WRAP(pthread_cond_init, K_CI, (pthread_cond_t* c, const pthread_condattr_t* a), (c, a))
KOBJ_WRAP(pthread_cond_destroy, K_CD, (pthread_cond_t* c), (c))
KOBJ_WRAP(pthread_rwlock_init, K_RI, (pthread_rwlock_t* l, const pthread_rwlockattr_t* a), (l, a))
KOBJ_WRAP(pthread_rwlock_destroy, K_RD, (pthread_rwlock_t* l), (l))

#if defined(GOWA_KOBJ_WIDE)   /* a measuring build only: the memory calls and the rest of libkernel's makers */
#include <semaphore.h>
#include <sys/types.h>
#define KOBJ_WRAPR(ret, name, kind, params, args) \
    ret __real_##name params; \
    ret __wrap_##name params \
    { \
        if (!kobj_on()) return __real_##name args; \
        const size_t before = ps5_kit_kobj_free(); \
        const ret r = __real_##name args; \
        kobj_note(kind, (uintptr_t)__builtin_return_address(0), before); \
        return r; \
    }
KOBJ_WRAPR(int, sceKernelMapDirectMemory, K_MAP, (void** a, size_t n, int p, int f, off_t ph, size_t al), (a, n, p, f, ph, al))
KOBJ_WRAPR(int, sceKernelMunmap, K_UNMAP, (void* a, size_t n), (a, n))
KOBJ_WRAPR(int, sceKernelReserveVirtualRange, K_RESERVE, (void** a, size_t n, int f, size_t al), (a, n, f, al))
KOBJ_WRAPR(int, sceKernelAllocateDirectMemory, K_ALLOC, (off_t s, off_t e, size_t n, size_t al, int t, off_t* o), (s, e, n, al, t, o))
KOBJ_WRAPR(int, sceKernelReleaseDirectMemory, K_RELEASE, (off_t s, size_t n), (s, n))
KOBJ_WRAPR(int, sem_init, K_SEMI, (sem_t* s, int p, unsigned v), (s, p, v))
KOBJ_WRAPR(int, sem_destroy, K_SEMD, (sem_t* s), (s))
KOBJ_WRAPR(int, pthread_attr_init, K_ATTR, (pthread_attr_t* a), (a))
KOBJ_WRAPR(int, pthread_mutexattr_init, K_MATTR, (pthread_mutexattr_t* a), (a))
KOBJ_WRAPR(int, pthread_condattr_init, K_CATTR, (pthread_condattr_t* a), (a))
KOBJ_WRAPR(int, sceAgcDriverSubmitDcb, K_SUBMIT, (void* d), (d))
KOBJ_WRAPR(int, pthread_key_create, K_KEY, (pthread_key_t* k, void (*d)(void*)), (k, d))
KOBJ_WRAPR(int, pthread_setspecific, K_SETSP, (pthread_key_t k, const void* v), (k, v))
#endif

/* fopen, opendir: ps5_kit.c has their wrappers, which call these */
void ps5_kobj_file(int dir, uintptr_t ra, size_t before) { if (kobj_on()) kobj_note(dir ? K_OPENDIR : K_FOPEN, ra, before); }
#if defined(GOWA_KOBJ_WIDE)
#include <dirent.h>
KOBJ_WRAPR(size_t, fread, K_FREAD, (void* p, size_t a, size_t b, FILE* f), (p, a, b, f))
KOBJ_WRAPR(int, closedir, K_CLOSEDIR, (DIR* d), (d))
/* the C library's own allocations: a FILE on a descriptor, sorting, printing */
typedef FILE* kobj_file;
KOBJ_WRAPR(kobj_file, fdopen, K_STR, (int d, const char* m), (d, m))
KOBJ_WRAPR(int, vsnprintf, K_STR, (char* o, size_t n, const char* f, va_list a), (o, n, f, a))
void __real_qsort(void* b, size_t n, size_t w, int (*c)(const void*, const void*));
void __wrap_qsort(void* b, size_t n, size_t w, int (*c)(const void*, const void*))
{
    const size_t before = ps5_kit_kobj_free();
    __real_qsort(b, n, w, c);
    if (kobj_on()) kobj_note(K_STR, (uintptr_t)__builtin_return_address(0), before);
}
#endif

/* the status thread only (one reader). An empty text: the census is off or nothing was made since the last call. */
void ps5_kit_kobj_report(char* out, size_t size)
{
    out[0] = 0;
    if (!kobj_on()) return;
    size_t n = 0;
    for (int k = 0; k < K_N; k++) {
        const int w = snprintf(out + n, size - n, "%s%s %llu/%lld", n ? ", " : "kobj: calls/bytes in all: ", s_kn[k], (unsigned long long)atomic_load(&s_n[k]), (long long)atomic_load(&s_kb[k]));
        if (w < 0 || (size_t)w >= size - n) return;
        n += (size_t)w;
    }
    for (int top = 0; top < 10; top++) {   /* five by bytes, then five by calls */
        int best = -1; int64_t bb = 0; uint32_t bc = 0;
        for (int i = 0; i < KOBJ_SLOTS; i++) {
            if (!atomic_load_explicit(&s_k[i].key, memory_order_relaxed)) continue;
            const int64_t b = atomic_load_explicit(&s_k[i].bytes, memory_order_relaxed) - s_k[i].rbytes;
            const uint32_t c = atomic_load_explicit(&s_k[i].calls, memory_order_relaxed) - s_k[i].rcalls;
            if (top < 5 ? (b < 0 ? -b : b) > (bb < 0 ? -bb : bb) : c > bc) { best = i; bb = b; bc = c; }
        }
        if (best < 0) return;
        const uintptr_t key = atomic_load(&s_k[best].key);
        s_k[best].rbytes += bb; s_k[best].rcalls += bc;
        const int w = snprintf(out + n, size - n, "; %s from 0x%llx: %u calls, %lld bytes", s_kn[key & 31],
                               (unsigned long long)((key & ~((uintptr_t)1 << 63)) >> 5), bc, (long long)bb);
        if (w < 0 || (size_t)w >= size - n) return;
        n += (size_t)w;
    }
}
