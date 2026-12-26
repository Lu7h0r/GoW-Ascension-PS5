/* helper.c: "God of War: Ascension" in the PS5's own trophy list. A small payload the game sends to the console's ELF loader
 * (127.0.0.1:9021), since a title cannot reach /user itself. It does one job and ends.
 *
 * It writes ONE set only, SET below, a number no real game has, in two folders of its own:
 *   /user/trophy2/nobackup/conf/<SET>/TROPHY.UCP                         the set (texts, pictures)
 *   /user/home/<user>/trophy2/nobackup/data/<SET>/TRPTITLE.DAT           what this profile has earned
 * Everything else there is only read: one other set's record of the same profile, for the account's fields.
 * The job, from the game: JOB/list.txt = "user <8 hex digits> job <number>", then "<id> <grade 1-4> <hidden> <unix time or 0>" a trophy; and
 * JOB/TROPHY.UCP. The answer: JOB/result.txt, "result <0 = done> job <number>". A list of one line "remove <8 hex digits>" takes the two folders out again. */
#include "trophy_record.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SET "NPWR98200_00"
#ifndef ROOT
#define ROOT ""            /* the PC test puts a folder here */
#endif
#define JOB ROOT "/data/GOWA/gamedata/trophies/ps5"
#define CONF ROOT "/user/trophy2/nobackup/conf"

static uint8_t F[TR_MAX_FILE + 1], S[TR_MAX_FILE], N[TR_MAX_FILE], R[TR_MAX_FILE + 4096];
static char s_log[2048]; static size_t s_n;
static void say(const char* f, ...)
{
    va_list a; va_start(a, f);
    const int k = vsnprintf(s_log + s_n, sizeof s_log - s_n, f, a); va_end(a);
    if (k > 0) s_n = s_n + (size_t)k < sizeof s_log ? s_n + (size_t)k : sizeof s_log - 1;
}
static long rd(const char* p, uint8_t* b, size_t cap)
{
    const int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    size_t n = 0; ssize_t k = 0;
    while (n < cap && (k = read(fd, b + n, cap - n)) > 0) n += (size_t)k;
    close(fd); return k < 0 ? -1 : (long)n;
}
/* whole and on the disk, or not at all: <path>.tmp, then renamed; the owner and the rights of <like> */
static int put(const char* path, const uint8_t* b, size_t n, int from, const struct stat* like)
{
    char t[320]; snprintf(t, sizeof t, "%s.tmp", path);
    unlink(t);   /* a new file always, never one a link leads to */
    const int fd = open(t, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0660); if (fd < 0) return -1;
    int bad = 0;
    if (from >= 0) { static uint8_t c[65536]; ssize_t k; while ((k = read(from, c, sizeof c)) > 0) if (write(fd, c, (size_t)k) != k) { bad = 1; break; } bad |= k < 0; }
    else for (size_t o = 0; o < n && !bad; ) { const ssize_t k = write(fd, b + o, n - o); if (k <= 0) bad = 1; else o += (size_t)k; }
    if (like && (fchown(fd, like->st_uid, like->st_gid) || fchmod(fd, like->st_mode & 07777))) say("rights not set: errno %d\n", errno);
    if (!like) fchmod(fd, 0666);   /* the answer: the title and the FTP server read it with other rights */
    bad |= fsync(fd) != 0; bad |= close(fd) != 0;
    if (bad || rename(t, path)) { unlink(t); return -1; }
    return 0;
}
/* a path of ours that is there already: the rights of <like>, when it has others (an earlier run that was cut off) */
static void rights(const char* p, const struct stat* like)
{
    struct stat s;
    if (lstat(p, &s) || S_ISLNK(s.st_mode) || (s.st_uid == like->st_uid && s.st_gid == like->st_gid && !((s.st_mode ^ like->st_mode) & 07777))) return;
    if (chown(p, like->st_uid, like->st_gid) || chmod(p, like->st_mode & 07777)) say("rights not set: errno %d\n", errno);
}
/* 1 = the file is a whole set: its size and SHA-1 (over all of it with the digest's own 20 bytes as zeros) are the ones in its head */
static uint32_t rl(uint32_t x, int n) { return x << n | x >> (32 - n); }
static void sha1_block(uint32_t h[5], const uint8_t* p)
{
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 80; i++) w[i] = rl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        const uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
        const uint32_t k = i < 20 ? 0x5A827999u : i < 40 ? 0x6ED9EBA1u : i < 60 ? 0x8F1BBCDCu : 0xCA62C1D6u, t = rl(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rl(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}
static int whole_set(int fd, uint8_t head[0x60])
{
    static uint8_t b[65536 + 128]; uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    uint64_t n = 0, size = 0; int last = 0;
    if (lseek(fd, 0, SEEK_SET)) return 0;
    while (!last) {
        size_t k = 0; ssize_t r = 0;
        while (k < 65536 && (r = read(fd, b + k, 65536 - k)) > 0) k += (size_t)r;
        if (r < 0) return 0;
        if (!n) { if (k < 0x60) return 0; memcpy(head, b, 0x60); memset(b + 0x1C, 0, 20); }
        n += k;
        if (k < 65536) {
            size_t e = (k + 9 + 63) / 64 * 64; memset(b + k, 0, e - k); b[k] = 0x80;
            for (int i = 0; i < 8; i++) b[e - 1 - i] = (uint8_t)(n * 8 >> (8 * i));
            k = e; last = 1;
        }
        for (size_t i = 0; i < k; i += 64) sha1_block(h, b + i);
    }
    for (int i = 8; i < 16; i++) size = size << 8 | head[i];
    if (memcmp(head, "\xB2\x28\xC6\x0A", 4) || size != n) return 0;
    for (int i = 0; i < 20; i++) if (head[0x1C + i] != (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)))) return 0;
    return 1;
}
static int folder(const char* p, const struct stat* like)
{
    struct stat s; if (!lstat(p, &s)) { if (!S_ISDIR(s.st_mode)) return -1; rights(p, like); return 0; }   /* a link is refused */
    if (mkdir(p, 0770)) return -1;
    if (like && (chown(p, like->st_uid, like->st_gid) || chmod(p, like->st_mode & 07777))) say("folder rights not set: errno %d\n", errno);
    return 0;
}

/* the undo: the two folders' own files by name, then the folders (rmdir: one with anything else in it stays) */
static int take_out(unsigned user)
{
    static const char* const f[] = { "TRPTITLE.DAT", "TRPTITLE.DAT.old", "TRPTITLE.DAT.tmp", "TROPHY.UCP", "TROPHY.UCP.tmp" };
    char d[2][200], p[260]; int left = 0; struct stat s;
    if (put(JOB "/off.txt", (const uint8_t*)"removed\n", 8, -1, NULL)) say("off.txt not written: errno %d\n", errno);   /* the title leaves it out from now on */
    snprintf(d[0], sizeof d[0], ROOT "/user/home/%08x/trophy2/nobackup/data/" SET, user);
    snprintf(d[1], sizeof d[1], CONF "/" SET);
    for (int k = 0; k < 2; k++) {
        if (lstat(d[k], &s)) continue;
        if (!S_ISDIR(s.st_mode)) { say("not a folder of ours: %s\n", d[k]); left++; continue; }
        for (size_t i = 0; i < sizeof f / sizeof *f; i++) { snprintf(p, sizeof p, "%s/%s", d[k], f[i]); unlink(p); }
        rmdir(d[k]);
        if (!lstat(d[k], &s)) { say("still there: %s (errno %d)\n", d[k], errno); left++; }
    }
    if (!left) say("removed\n");
    return left ? 8 : 0;
}

static unsigned s_job;
static int job(void)
{
    static char text[16384]; static tr_trophy t[TR_MAX_TROPHIES];
    unsigned user = 0; int count = 0, used = 0;
    long n = rd(JOB "/list.txt", (uint8_t*)text, sizeof text - 1);
    if (n <= 0) { say("no list\n"); return 1; }
    text[n] = 0;
    char* p = text;
    if (sscanf(p, "remove %8x job %u", &user, &s_job) >= 1) return user ? take_out(user) : 1;
    if (sscanf(p, "user %8x job %u\n%n", &user, &s_job, &used) != 2 || !used || !user) { say("the list has no user\n"); return 1; }
    for (p += used; *p && count < TR_MAX_TROPHIES; count++, p += used) {
        unsigned long long x = 0; used = 0;
        if (sscanf(p, "%d %d %d %llu\n%n", &t[count].id, &t[count].grade, &t[count].hidden, &x, &used) != 4 || !used) { say("line %d of the list cannot be read\n", count + 2); return 1; }
        t[count].unix_time = x;
    }
    if (*p) { say("too many trophies\n"); return 1; }

    char home[160], dir[200], file[240];
    snprintf(home, sizeof home, ROOT "/user/home/%08x/trophy2/nobackup/data", user);
    struct stat st, ld, lf, cd, cf;   /* another set of this profile: its folder and record, its set's folder and file */
    if (stat(home, &st) || !S_ISDIR(st.st_mode)) { say("this profile has no PS5 trophies yet: %s\n", home); return 2; }

    /* the set */
    uint8_t want[0x60], have[0x60];
    const int src = open(JOB "/TROPHY.UCP", O_RDONLY);
    if (src < 0) { say("no TROPHY.UCP\n"); return 3; }
    if (!whole_set(src, want)) { say("TROPHY.UCP is not whole\n"); close(src); return 3; }

    /* our two folders: real ones or none (a link would lead into another set) */
    snprintf(dir, sizeof dir, "%s/" SET, home);
    if ((!lstat(dir, &st) && !S_ISDIR(st.st_mode)) || (!lstat(CONF "/" SET, &st) && !S_ISDIR(st.st_mode))) { say("a folder of the set is a link\n"); close(src); return 6; }

    /* the record: this set's own, or a new one; worked out in memory before anything is written */
    snprintf(file, sizeof file, "%s/TRPTITLE.DAT", dir);
    size_t len = 0; int fresh = 0, keep_old = 0;
    n = rd(file, F, sizeof F);
    if (n < 0 && errno != ENOENT) { say("the record is there but cannot be read: errno %d\n", errno); close(src); return 7; }
    if (n > 0) { len = tr_open(F, (size_t)n, S, sizeof S); if (!len || !tr_is_set(S, len, SET, t, count)) { len = 0; keep_old = 1; } else memcpy(N, S, len); }
    static uint8_t D[TR_MAX_FILE + 1], M[TR_MAX_FILE];
    DIR* d = opendir(home); struct dirent* e; size_t sn = 0;
    while (d && !sn && (e = readdir(d))) {
        if (strlen(e->d_name) != 12 || memcmp(e->d_name, "NPWR", 4) || !strcmp(e->d_name, SET)) continue;
        char q[420], a[420], b[420], g[420];
        snprintf(q, sizeof q, "%s/%.12s", home, e->d_name); snprintf(a, sizeof a, "%s/%.12s/TRPTITLE.DAT", home, e->d_name);
        snprintf(b, sizeof b, CONF "/%.12s", e->d_name); snprintf(g, sizeof g, CONF "/%.12s/TROPHY.UCP", e->d_name);
        if (stat(q, &ld) || stat(a, &lf) || stat(b, &cd) || stat(g, &cf)) continue;
        const long m = rd(a, D, sizeof D); sn = m > 0 ? tr_open(D, (size_t)m, M, sizeof M) : 0;
    }
    if (d) closedir(d);
    if (!sn) { say("no other set of this profile could be used as a model\n"); close(src); return 4; }
    if (!len) {
        len = tr_build(M, sn, SET, want + 0x1C, t, count, (uint64_t)time(NULL), N, sizeof N);
        if (!len) { say("no record could be made for this list\n"); close(src); return 4; }
        memcpy(F, D, 0x40);
        fresh = 1;
    }
    const int k = tr_earn(N, len, t, count, (uint64_t)time(NULL)), other = tr_set_sha1(N, len, want + 0x1C);
    const size_t out = k < 0 || other < 0 ? 0 : tr_close(F, N, len, R, sizeof R);
    /* read it back as a stranger would, before it goes to the disk */
    if (!out || tr_open(R, out, S, sizeof S) != len || memcmp(S, N, len) || !tr_is_set(S, len, SET, t, count)) { say("the record could not be made\n"); close(src); return 5; }

    char c[200]; snprintf(c, sizeof c, CONF "/" SET "/TROPHY.UCP");
    const int there = open(c, O_RDONLY | O_NOFOLLOW), good = there >= 0 && whole_set(there, have) && !memcmp(have, want, sizeof want);
    if (there >= 0) close(there);
    if (!good) {
        if (lseek(src, 0, SEEK_SET)) { close(src); return 6; }
        if (folder(CONF "/" SET, &cd) || put(c, NULL, 0, src, &cf)) { say("the set could not be written: errno %d\n", errno); close(src); return 6; }
        say("set written\n");
    } else { say("set is there\n"); rights(CONF "/" SET, &cd); rights(c, &cf); }
    close(src);
    if (!fresh && !k && !other) { rights(dir, &ld); rights(file, &lf); say("nothing new\n"); return 0; }
    if (folder(dir, &ld)) { say("no folder for the record: errno %d\n", errno); return 7; }
    if (keep_old) { char o[260]; snprintf(o, sizeof o, "%s.old", file); if (rename(file, o)) { say("the old record could not be set aside: errno %d\n", errno); return 7; } }
    if (put(file, R, out, -1, &lf)) { say("the record could not be written: errno %d\n", errno); return 7; }
    say("record %s, %d newly earned\n", fresh ? "made" : "updated", k);
    return 0;
}

int main(void)
{
    const int lock = open(JOB "/lock", O_RDWR | O_CREAT | O_NOFOLLOW, 0666);   /* one at a time */
    if (lock < 0) return 9;
    for (int i = 0; flock(lock, LOCK_EX | LOCK_NB); i++) { if (i == 100) return 9; usleep(200000); }
    const int r = job();
    static char ans[sizeof s_log + 64];
    snprintf(ans, sizeof ans, "result %d job %u at %lld\n%s", r, s_job, (long long)time(NULL), s_log);
    put(JOB "/result.txt", (const uint8_t*)ans, strlen(ans), -1, NULL);
    return r;
}
