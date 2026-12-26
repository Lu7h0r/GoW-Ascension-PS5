// ps5_emutls.c -- the title's emulated thread-locals (v00.72).
//
// The PS5 build compiles thread-locals with -femulated-tls: every access is __emutls_get_address(control), which
// the SDK's libc defines weak (compiler-rt's emutls.c). This file is the strong definition, with the same algorithm
// and the same data (the control layout {size, align, index, initial value}, 1-based indexes handed out under one
// mutex, one array per thread {skip_destructor_rounds, size, data[size]} grown in steps of 16 words, objects
// aligned with the original pointer one word below them, a pthread key whose destructor frees them at thread end),
// so a thread that keeps its array behaves exactly as before, at the same cost (one pthread_getspecific).
//
// What it adds: on the SPURS task threads, pthread_getspecific of the emutls key sometimes stops returning the
// thread's array in the middle of the thread's life (v00.69-v00.71: a task found every thread-local fresh by its
// EXIT, the halt pad's flag moved to a new object on the same thread; 446 dead threads kept their slot in the kit's
// register because the kit's own key destructor never ran for them). compiler-rt then makes a fresh array and fresh
// objects: everything the thread kept in thread-locals is gone. Here a thread made by ps5_kit_pthread_create
// (every game, SPU and SPURS task thread) registers its kernel thread id in a table when it starts
// (ps5_emutls_thread_begin, kit_thread_entry) and leaves it when its start routine returns (ps5_emutls_thread_end)
// or at its key destructor; its array is recorded there. When pthread_getspecific gives NULL to a registered thread
// that already has an array, the array comes back from the table and is set again: the thread keeps its objects.
// Thread ids are reused (lowest free), which is why only a thread that registered itself at its start is ever
// given an array back, and why the start and the end clear the id's entry.
//
// v01.00 (GOWA_EMUTLS_FAST, default on; =0: every access asks pthread_getspecific, as before): the calling thread's
// array comes from a small table by the thread's own pointer, which libkernel keeps in the thread control block (one
// %fs load), instead of from a call to pthread_getspecific through the PLT: ~1.2 ms of SPU and main-thread time a frame
// in the bull fight were those two functions. An entry exists only for a registered thread (the main thread:
// ps5_emutls_thread_adopt), from its first array to its end; the pthread key keeps holding the same array (its
// destructor frees it, as before). Where the pointer lies in the control block is not assumed but found, when the first thread registers: the word of the block's first
// four that equals pthread_self(); every thread checks it for itself before it takes an entry. No such word, an
// unregistered thread, a full line of the table: the old way. The boot trace and ps5_emutls_fast say which it is.
//
// GOWA_EMUTLS_REPAIR=0 (read at the first loss): make fresh ones as compiler-rt does. Counters for the logs:
// ps5_emutls_stats. Nothing here may use a thread-local (it is the thread-local implementation).
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
static long emu_tid(void) { return (long)syscall(SYS_gettid); }
#else
int pthread_getthreadid_np(void);
static long emu_tid(void) { return (long)pthread_getthreadid_np(); }
#endif

typedef struct emu_array {
    uintptr_t skip_destructor_rounds;
    uintptr_t size;   // number of elements in data
    void* data[];
} emu_array;

typedef struct emu_control {
    size_t size;
    size_t align;
    union {
        uintptr_t index;   // data[index - 1] is the object
        void* address;
    } object;
    void* value;   // NULL or the initial value
} emu_control;

static pthread_mutex_t s_emu_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_key_t s_emu_key;
static volatile int s_emu_key_made;   // 1 once s_emu_key exists
static uintptr_t s_emu_num_object;
#define EMU_CTL_N 2048u
static emu_control* s_emu_ctl[EMU_CTL_N];   // v00.95: by index - 1, for ps5_emutls_reset

// --- the registered threads: kernel thread id -> its array -------------------------------------------------------
#define EMU_SLOTS 8192u   // power of two; the kit registers at most 512 live threads
#define EMU_EMPTY 0L
#define EMU_GONE (-1L)
typedef struct {
    volatile long tid;
    void* volatile array;
} emu_slot;
static emu_slot s_emu_tab[EMU_SLOTS];
static volatile long s_emu_stat[8];   // see ps5_emutls_stats
enum { ST_ARRAYS, ST_REPAIRED, ST_SETFAIL, ST_TABFULL, ST_KITKEY_LOST, ST_BEGUN, ST_STALE, ST_FRESH_LOSS };
static volatile long s_emu_last_tid, s_emu_last_array;
static int s_emu_repair = -1;

static unsigned emu_hash(long tid) { return (unsigned)(((uint32_t)tid * 2654435761u) >> 19) & (EMU_SLOTS - 1u); }
static emu_slot* emu_find(long tid) {
    unsigned i = emu_hash(tid);
    for (unsigned n = 0; n < EMU_SLOTS; n++, i = (i + 1u) & (EMU_SLOTS - 1u)) {
        const long t = __atomic_load_n(&s_emu_tab[i].tid, __ATOMIC_ACQUIRE);
        if (t == tid) return &s_emu_tab[i];
        if (t == EMU_EMPTY) return NULL;
    }
    return NULL;
}
static emu_slot* emu_claim(long tid) {
    unsigned i = emu_hash(tid);
    for (unsigned n = 0; n < EMU_SLOTS; n++, i = (i + 1u) & (EMU_SLOTS - 1u)) {
        long t = __atomic_load_n(&s_emu_tab[i].tid, __ATOMIC_ACQUIRE);
        if ((t == EMU_EMPTY || t == EMU_GONE) &&
            __atomic_compare_exchange_n(&s_emu_tab[i].tid, &t, tid, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return &s_emu_tab[i];
    }
    __atomic_add_fetch(&s_emu_stat[ST_TABFULL], 1, __ATOMIC_RELAXED);
    return NULL;
}
// --- the table by thread pointer (GOWA_EMUTLS_FAST) ------------------------------------------------------------------
// Two entries a hash line. key: the thread's pointer + 1 (0: free). Only the thread that a key names writes its entry
// (claimed with a compare-and-swap), so what it reads there is what it wrote.
#define EMU_FAST_LINES 2048u   // power of two; ~100 threads live at once
typedef struct {
    uintptr_t key;
    emu_array* array;
} emu_fast;
static emu_fast s_emu_fast[EMU_FAST_LINES * 2u] __attribute__((aligned(64)));
static long s_emu_fast_off = 16;         // where in the control block the thread pointer is
static long s_emu_fsoff = 16;   // the word the accesses look up: the same one, or (switched off live) another
static volatile int s_emu_fast_on = -1;  // -1: not looked at yet, 0: off, 1: on
static volatile long s_emu_fast_n[2];    // threads that took an entry; that could not

static inline __attribute__((always_inline)) uintptr_t emu_tcb_word(long off) {
    uintptr_t v;
    __asm__("movq %%fs:(%1), %0" : "=r"(v) : "r"(off));
    return v;
}
static inline __attribute__((always_inline)) emu_fast* emu_fast_line(uintptr_t key) {
    return &s_emu_fast[(((uint32_t)(key >> 4) * 2654435761u) >> (32 - 11)) * 2u];
}
_Static_assert(EMU_FAST_LINES == 1u << 11, "emu_fast_line's shift");
static int emu_fast_on(void) {   // the first registered thread decides (threads starting at the same time find the same)
    int on = __atomic_load_n(&s_emu_fast_on, __ATOMIC_ACQUIRE);
    if (on >= 0) return on;
    const char* const v = getenv("GOWA_EMUTLS_FAST");
    on = 0;
    if (!(v && v[0] == '0')) {
        static const long at[4] = {16, 0, 8, 24};
        for (int i = 0; i < 4 && !on; i++)
            if (emu_tcb_word(at[i]) == (uintptr_t)pthread_self()) {
                s_emu_fast_off = at[i];
                __atomic_store_n(&s_emu_fsoff, at[i], __ATOMIC_RELAXED);
                on = 1;
            }
    }
    __atomic_store_n(&s_emu_fast_on, on, __ATOMIC_RELEASE);
    return on;
}
static emu_fast* emu_fast_mine(void) {   // the calling thread's entry, or NULL
    if (__atomic_load_n(&s_emu_fast_on, __ATOMIC_ACQUIRE) != 1) return NULL;
    const uintptr_t key = (uintptr_t)pthread_self() + 1u;
    emu_fast* const f = emu_fast_line(key);
    return __atomic_load_n(&f[0].key, __ATOMIC_RELAXED) == key ? f : __atomic_load_n(&f[1].key, __ATOMIC_RELAXED) == key ? f + 1 : NULL;
}
static void emu_fast_drop(void) {
    emu_fast* const f = emu_fast_mine();
    if (!f) return;
    __atomic_store_n(&f->array, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&f->key, 0, __ATOMIC_RELEASE);
}
static void emu_fast_set(emu_array* array, int registered) {   // the thread's array, new or grown
    if (__atomic_load_n(&s_emu_fast_on, __ATOMIC_ACQUIRE) != 1) return;
    emu_fast* f = emu_fast_mine();
    if (f) { f->array = array; return; }
    if (!registered) return;
    const uintptr_t self = (uintptr_t)pthread_self(), key = self + 1u;
    if (emu_tcb_word(s_emu_fast_off) != self) return;   // not on this thread: never an entry for it
    f = emu_fast_line(key);
    for (int i = 0; i < 2; i++) {
        uintptr_t none = 0;
        if (__atomic_load_n(&f[i].key, __ATOMIC_RELAXED) == 0 &&
            __atomic_compare_exchange_n(&f[i].key, &none, (uintptr_t)-1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            f[i].array = array;   // (-1: claimed, nobody's key; 1 would be that of a control block word that is 0)
            __atomic_store_n(&f[i].key, key, __ATOMIC_RELEASE);
            __atomic_add_fetch(&s_emu_fast_n[0], 1, __ATOMIC_RELAXED);
            return;
        }
    }
    __atomic_add_fetch(&s_emu_fast_n[1], 1, __ATOMIC_RELAXED);
}
// The array the calling thread has now: its entry's, else the pthread key's.
static emu_array* emu_current(void) {
    emu_fast* const f = emu_fast_mine();
    return f ? f->array : (emu_array*)pthread_getspecific(s_emu_key);
}

static void emu_drop(emu_slot* e) {
    __atomic_store_n(&e->array, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&e->tid, EMU_GONE, __ATOMIC_RELEASE);
}

// A thread the kit made, at its start (before its first thread-local) and when its start routine has returned.
void ps5_emutls_thread_begin(void) {
    if (emu_fast_on()) emu_fast_drop();   // an earlier thread's entry under this thread pointer: not ours
    const long tid = emu_tid();
    emu_slot* e = emu_find(tid);
    if (e) {   // an earlier thread with this id ended without leaving: not ours
        __atomic_add_fetch(&s_emu_stat[ST_STALE], 1, __ATOMIC_RELAXED);
        __atomic_store_n(&e->array, NULL, __ATOMIC_RELEASE);
        return;
    }
    if (emu_claim(tid)) __atomic_add_fetch(&s_emu_stat[ST_BEGUN], 1, __ATOMIC_RELAXED);
}
static void emu_fast_leave(void);
void ps5_emutls_thread_end(void) {
    emu_fast_leave();
    emu_slot* e = emu_find(emu_tid());
    if (e) emu_drop(e);
}

// The process's main thread (the game's main PPU thread runs on it): no kit thread, and it has thread-locals long before
// env.txt is read (GOWA_EMUTLS_FAST). It calls this itself, once, after that: from here on it is a registered thread
// with the array it has. Without it the main thread would never have an entry in the table by thread pointer.
void ps5_emutls_thread_adopt(void) {
    if (!emu_fast_on()) return;   // (=0: as before)
    const long tid = emu_tid();
    emu_slot* e = emu_find(tid);
    if (!e && !(e = emu_claim(tid))) return;
    emu_array* const array = __atomic_load_n(&s_emu_key_made, __ATOMIC_ACQUIRE) ? (emu_array*)pthread_getspecific(s_emu_key) : NULL;
    __atomic_store_n(&e->array, array, __ATOMIC_RELEASE);
    if (array) emu_fast_set(array, 1);   // (none yet: with its first thread-local, emu_set)
}

// --- compiler-rt's algorithm ----------------------------------------------------------------------------------------
static void* emu_memalign_alloc(size_t align, size_t size) {
    const size_t extra = align - 1 + sizeof(void*);
    char* object = (char*)malloc(extra + size);
    if (!object) abort();
    void* base = (void*)(((uintptr_t)(object + extra)) & ~(uintptr_t)(align - 1));
    ((void**)base)[-1] = object;
    return base;
}
static void emu_memalign_free(void* base) { free(((void**)base)[-1]); }

static void emu_shutdown(emu_array* array) {
    if (!array) return;
    for (uintptr_t i = 0; i < array->size; ++i)
        if (array->data[i]) emu_memalign_free(array->data[i]);
}
static void emu_key_destructor(void* ptr) {
    emu_array* array = (emu_array*)ptr;
    {   // v01.00: and the table by thread pointer (a thread that ended without ps5_emutls_thread_end)
        const emu_fast* const f = emu_fast_mine();
        if (f && f->array == array) emu_fast_drop();
    }
    {   // leave the table first, so a thread-local touched by a later destructor cannot be given this array back
        emu_slot* e = emu_find(emu_tid());
        if (e && __atomic_load_n(&e->array, __ATOMIC_ACQUIRE) == ptr) emu_drop(e);
    }
    if (array->skip_destructor_rounds > 0) {
        array->skip_destructor_rounds--;
        pthread_setspecific(s_emu_key, ptr);
    } else {
        emu_shutdown(array);
        free(ptr);
    }
}
static void emu_init(void) {
    if (pthread_key_create(&s_emu_key, emu_key_destructor) != 0) abort();
    __atomic_store_n(&s_emu_key_made, 1, __ATOMIC_RELEASE);
}
static pthread_once_t s_emu_once = PTHREAD_ONCE_INIT;

static uintptr_t emu_get_index(emu_control* control) {
    uintptr_t index = __atomic_load_n(&control->object.index, __ATOMIC_ACQUIRE);
    if (!index) {
        pthread_once(&s_emu_once, emu_init);
        pthread_mutex_lock(&s_emu_mutex);
        index = control->object.index;
        if (!index) {
            index = ++s_emu_num_object;
            if (index <= EMU_CTL_N) __atomic_store_n(&s_emu_ctl[index - 1], control, __ATOMIC_RELEASE);
            __atomic_store_n(&control->object.index, index, __ATOMIC_RELEASE);
        }
        pthread_mutex_unlock(&s_emu_mutex);
    }
    return index;
}
static uintptr_t emu_new_size(uintptr_t index) {
    const uintptr_t header_words = sizeof(emu_array) / sizeof(void*);
    return ((index + header_words + 15) & ~((uintptr_t)15)) - header_words;
}
static size_t emu_asize(uintptr_t n) { return n * sizeof(void*) + sizeof(emu_array); }

static void emu_set(emu_array* array, emu_slot* e) {
    if (pthread_setspecific(s_emu_key, array) != 0) __atomic_add_fetch(&s_emu_stat[ST_SETFAIL], 1, __ATOMIC_RELAXED);
    if (e) __atomic_store_n(&e->array, array, __ATOMIC_RELEASE);
    emu_fast_set(array, e != NULL);
}
// The thread's start routine is done: out of the table. If the key lost the array meanwhile (the losses above, which
// an entry hides), it gets it back, so that its destructor frees the objects.
static void emu_fast_leave(void) {
    const emu_fast* const f = emu_fast_mine();
    if (!f) return;
    emu_array* const array = f->array;
    emu_fast_drop();
    if (array && pthread_getspecific(s_emu_key) == NULL) {
        __atomic_add_fetch(&s_emu_stat[ST_REPAIRED], 1, __ATOMIC_RELAXED);
        if (pthread_setspecific(s_emu_key, array) != 0) __atomic_add_fetch(&s_emu_stat[ST_SETFAIL], 1, __ATOMIC_RELAXED);
    }
}

int ps5_kit_thread_key_lost(void) __attribute__((weak));   // ps5_kit.c: this kit thread's own key value is gone too

static emu_array* emu_get_array(uintptr_t index) {
    emu_array* array = (emu_array*)pthread_getspecific(s_emu_key);
    if (__builtin_expect(array == NULL, 0)) {   // v01.00: lost by the key, but the thread's entry has it
        const emu_fast* const f = emu_fast_mine();
        if (f && f->array) {
            array = f->array;
            __atomic_add_fetch(&s_emu_stat[ST_REPAIRED], 1, __ATOMIC_RELAXED);
            __atomic_store_n(&s_emu_last_tid, emu_tid(), __ATOMIC_RELAXED);
            __atomic_store_n(&s_emu_last_array, (long)(uintptr_t)array, __ATOMIC_RELAXED);
            if (pthread_setspecific(s_emu_key, array) != 0) __atomic_add_fetch(&s_emu_stat[ST_SETFAIL], 1, __ATOMIC_RELAXED);
        }
    }
    if (__builtin_expect(array != NULL && index <= array->size, 1)) return array;
    emu_slot* e = NULL;
    if (array == NULL) {
        // compiler-rt makes a new array here. A registered thread that has one already lost it: give it back.
        const long tid = emu_tid();
        e = emu_find(tid);
        emu_array* kept = e ? (emu_array*)__atomic_load_n(&e->array, __ATOMIC_ACQUIRE) : NULL;
        if (kept) {
            if (s_emu_repair < 0) { const char* v = getenv("GOWA_EMUTLS_REPAIR"); s_emu_repair = !(v && v[0] == '0'); }
            if (ps5_kit_thread_key_lost && ps5_kit_thread_key_lost())
                __atomic_add_fetch(&s_emu_stat[ST_KITKEY_LOST], 1, __ATOMIC_RELAXED);
            __atomic_store_n(&s_emu_last_tid, tid, __ATOMIC_RELAXED);
            __atomic_store_n(&s_emu_last_array, (long)(uintptr_t)kept, __ATOMIC_RELAXED);
            if (s_emu_repair) {
                __atomic_add_fetch(&s_emu_stat[ST_REPAIRED], 1, __ATOMIC_RELAXED);
                emu_set(kept, e);
                array = kept;
                if (index <= array->size) return array;
            } else {
                __atomic_add_fetch(&s_emu_stat[ST_FRESH_LOSS], 1, __ATOMIC_RELAXED);
            }
        }
        if (array == NULL) {
            const uintptr_t new_size = emu_new_size(index);
            array = (emu_array*)malloc(emu_asize(new_size));
            if (!array) abort();
            memset(array->data, 0, new_size * sizeof(void*));
            array->skip_destructor_rounds = 0;
            array->size = new_size;
            __atomic_add_fetch(&s_emu_stat[ST_ARRAYS], 1, __ATOMIC_RELAXED);
            emu_set(array, e);
            return array;
        }
    }
    // index > array->size: grow (objects stay where they are)
    const uintptr_t orig_size = array->size;
    const uintptr_t new_size = emu_new_size(index);
    emu_array* grown = (emu_array*)realloc(array, emu_asize(new_size));
    if (!grown) abort();
    memset(grown->data + orig_size, 0, (new_size - orig_size) * sizeof(void*));
    grown->size = new_size;
    if (!e) e = emu_find(emu_tid());
    if (e && __atomic_load_n(&e->array, __ATOMIC_ACQUIRE) != array) e = NULL;   // not this thread's record
    emu_set(grown, e);
    return grown;
}

static void* emu_allocate_object(emu_control* control) {
    const size_t size = control->size;
    size_t align = control->align;
    if (align < sizeof(void*)) align = sizeof(void*);
    if ((align & (align - 1)) != 0) abort();
    void* base = emu_memalign_alloc(align, size);
    if (control->value) memcpy(base, control->value, size);
    else memset(base, 0, size);
    return base;
}

__attribute__((noinline, cold)) static void* emu_get_address_slow(emu_control* control) {
    uintptr_t index = emu_get_index(control);
    emu_array* array = emu_get_array(index--);
    if (array->data[index] == NULL) array->data[index] = emu_allocate_object(control);
    return array->data[index];
}
__attribute__((noinline)) static void* emu_get_address_key(emu_control* control) {
    // as before v01.00: the fast path, as compiler-rt's after inlining: the index known, the array there and big
    // enough, the object made
    // (an index exists only after the key was made: emu_get_index makes the key first)
    const uintptr_t index = __atomic_load_n(&control->object.index, __ATOMIC_ACQUIRE);
    if (__builtin_expect(index != 0, 1)) {
        const emu_array* const array = (const emu_array*)pthread_getspecific(s_emu_key);
        if (__builtin_expect(array != NULL && index <= array->size, 1)) {
            void* const object = array->data[index - 1];
            if (__builtin_expect(object != NULL, 1)) return object;
        }
    }
    return emu_get_address_slow(control);
}
__attribute__((visibility("default"))) void* __emutls_get_address(emu_control* control) {
    // v01.00: a registered thread's array by its thread pointer. With the switch off, or before the first thread
    // registered, no entry has a key: the way of before.
    const uintptr_t key = emu_tcb_word(__atomic_load_n(&s_emu_fsoff, __ATOMIC_RELAXED)) + 1u;
    const emu_fast* const f = emu_fast_line(key);
    if (__builtin_expect(__atomic_load_n(&f->key, __ATOMIC_RELAXED) == key, 1)) {
        const uintptr_t i = __atomic_load_n(&control->object.index, __ATOMIC_ACQUIRE) - 1u;
        const emu_array* const array = f->array;
        if (__builtin_expect(i < array->size, 1)) {   // (no index yet: i is huge)
            void* const object = array->data[i];
            if (__builtin_expect(object != NULL, 1)) return object;
        }
    }
    return emu_get_address_key(control);
}

// v00.95 (ST_POOL, spu_stask.inc): a SPURS task thread is used again for the next task and must start it as a new thread
// would. ps5_emutls_mark notes which variables the calling thread has already (made before its first task: the kit's
// record of the thread and the like; bit i = index i + 1) and returns 0 when they do not fit; ps5_emutls_reset puts
// every other one it has made since back to its initial value. The objects stay where they are, so an address taken
// by the thread itself stays good, as for any thread that lives on.
int ps5_emutls_mark(uint8_t* bits, size_t bytes) {
    memset(bits, 0, bytes);
    if (!__atomic_load_n(&s_emu_key_made, __ATOMIC_ACQUIRE)) return 1;
    const emu_array* const array = emu_current();
    if (!array) return 1;
    for (uintptr_t i = 0; i < array->size; i++) {
        if (!array->data[i]) continue;
        if (i >= bytes * 8u || i >= EMU_CTL_N) return 0;
        bits[i >> 3] |= (uint8_t)(1u << (i & 7));
    }
    return 1;
}
void ps5_emutls_reset(const uint8_t* bits, size_t bytes) {
    if (!__atomic_load_n(&s_emu_key_made, __ATOMIC_ACQUIRE)) return;
    emu_array* const array = emu_current();
    if (!array) return;
    for (uintptr_t i = 0; i < array->size; i++) {
        void* const o = array->data[i];
        if (!o || (i < bytes * 8u && (bits[i >> 3] >> (i & 7) & 1))) continue;
        const emu_control* const c = i < EMU_CTL_N ? __atomic_load_n(&s_emu_ctl[i], __ATOMIC_ACQUIRE) : NULL;
        if (!c) {   // not known by its index: a fresh object at the next use
            array->data[i] = NULL;
            emu_memalign_free(o);
        } else if (c->value) memcpy(o, c->value, c->size);
        else memset(o, 0, c->size);
    }
}

// For the SPU runtime's checks and logs: the key (-1 before the first thread-local) and the counters
// {arrays made, given back, setspecific failures, table full, losses where the kit's key was gone too,
//  threads registered, stale ids cleared, losses left to compiler-rt's way (GOWA_EMUTLS_REPAIR=0)}, the last
// thread id given back and its array.
long ps5_emutls_key(void) { return __atomic_load_n(&s_emu_key_made, __ATOMIC_ACQUIRE) ? (long)s_emu_key : -1; }
void ps5_emutls_stats(long out[10]) {
    for (int i = 0; i < 8; i++) out[i] = __atomic_load_n(&s_emu_stat[i], __ATOMIC_RELAXED);
    out[8] = __atomic_load_n(&s_emu_last_tid, __ATOMIC_RELAXED);
    out[9] = __atomic_load_n(&s_emu_last_array, __ATOMIC_RELAXED);
}
// v01.00: {the control block offset of the thread pointer, or -1 with the table off (GOWA_EMUTLS_FAST=0, or no word
// there equals pthread_self()) or not looked at yet; threads that took an entry; threads that found its line full}.
// live (the lab's "emutls 0|1"): 0/1: the accesses look a thread up in the table or go the old way (any other word of
// the control block has no entry); -1: only the counters. Either way finds the same array, so it may change at any time.
void ps5_emutls_fast(int live, long out[3]) {
    if (live >= 0 && __atomic_load_n(&s_emu_fast_on, __ATOMIC_ACQUIRE) == 1)
        __atomic_store_n(&s_emu_fsoff, live ? s_emu_fast_off : (s_emu_fast_off == 8 ? 24 : 8), __ATOMIC_RELAXED);
    out[0] = __atomic_load_n(&s_emu_fast_on, __ATOMIC_ACQUIRE) == 1 &&
                     __atomic_load_n(&s_emu_fsoff, __ATOMIC_RELAXED) == s_emu_fast_off ? s_emu_fast_off : -1;
    out[1] = __atomic_load_n(&s_emu_fast_n[0], __ATOMIC_RELAXED);
    out[2] = __atomic_load_n(&s_emu_fast_n[1], __ATOMIC_RELAXED);
}
