/* ps5_trophies.c (v01.03): the game's trophies in the PS5's own trophy list.
 *
 * The title cannot write in /user, where the console keeps that list, so a small helper does (ps5/trophies/helper.c), sent to the
 * console's ELF loader on 127.0.0.1:9021. This file gives it its work: JOB/list.txt (every trophy, with the time of the earned
 * ones) and JOB/TROPHY.UCP, and reads its answer, JOB/result.txt. Once at every start, after the game has read its trophies (the helper
 * also checks and repairs what is there), and once after every new one, on a thread of its own that ends when there is nothing left.
 *
 * It does nothing when
 *   - GOWA_PS5_TROPHIES=0,
 *   - the title's folder has no trophies/TROPHY.UCP and trophies/gowa-trophies.elf,
 *   - a scripted test runs (PS3_TROPHY_DIR, PAD_SCRIPT, PAD_FILE, PS3_PAD_NO_HOST or PS3_SAVEDATA_ROOT is set): never into a profile,
 *   - the set was taken out again (JOB/off.txt, written by the helper's "remove"; scripts/ps5/trophies.py <ip> allow deletes it),
 *   - another profile than the first one started the game (JOB/user.txt): the game has one trophy list, it stays one person's. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#if defined(__PROSPERO__)
#include <pthread_np.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef TR_APP
#define TR_APP "/app0/trophies"
#define TR_ROOT "/data/GOWA/gamedata/trophies"
#define TR_PORT 9021
#endif
#define TR_JOB TR_ROOT "/ps5"
#define TR_N 128

extern int sceUserServiceGetInitialUser(int* user);

static struct { int id, grade, hidden; unsigned long long time; } s_t[TR_N];
static int s_count, s_pending, s_running, s_off;
static char s_set[44];   /* the set's SHA-1 in hex, a line: a changed set is a new job too */
static pthread_mutex_t s_mx = PTHREAD_MUTEX_INITIALIZER;

static long rd(const char* p, char* b, size_t cap)   /* a small file, with a 0 after it; -1 = none */
{
    const int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    size_t n = 0; ssize_t k = 0;
    while (n + 1 < cap && (k = read(fd, b + n, cap - 1 - n)) > 0) n += (size_t)k;
    close(fd); b[n] = 0; return k < 0 ? -1 : (long)n;
}
static int all(int fd, const char* b, size_t n) { while (n) { const ssize_t k = write(fd, b, n); if (k <= 0) return -1; b += k; n -= (size_t)k; } return 0; }
static int put(const char* p, const char* b, size_t n)
{
    char t[256]; snprintf(t, sizeof t, "%s.tmp", p);
    const int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0666); if (fd < 0) return -1;
    int bad = all(fd, b, n); bad |= close(fd);
    if (bad || rename(t, p)) { unlink(t); return -1; }
    return 0;
}

/* the set into the job's folder, when it is not there already (its head holds the whole file's SHA-1 and size) */
static int set_there(void)
{
    static char c[65536]; char a[0x60], b[0x60]; struct stat s, d;
    const int in = open(TR_APP "/TROPHY.UCP", O_RDONLY); if (in < 0) return -1;
    if (fstat(in, &s) || read(in, a, sizeof a) != (ssize_t)sizeof a) { close(in); return -1; }
    for (int i = 0; i < 20; i++) snprintf(s_set + 2 * i, 3, "%02x", (unsigned char)a[0x1C + i]);
    s_set[40] = '\n'; s_set[41] = 0;
    int fd = open(TR_JOB "/TROPHY.UCP", O_RDONLY);
    if (fd >= 0) {
        const int same = !fstat(fd, &d) && d.st_size == s.st_size && read(fd, b, sizeof b) == (ssize_t)sizeof b && !memcmp(a, b, sizeof a);
        close(fd); if (same) { close(in); return 0; }
    }
    if ((fd = open(TR_JOB "/TROPHY.UCP.tmp", O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0) { close(in); return -1; }
    int bad = all(fd, a, sizeof a); ssize_t k = 0;
    while (!bad && (k = read(in, c, sizeof c)) > 0) bad = all(fd, c, (size_t)k);
    bad |= k < 0; bad |= fsync(fd) != 0; bad |= close(fd); close(in);
    if (bad || rename(TR_JOB "/TROPHY.UCP.tmp", TR_JOB "/TROPHY.UCP")) { unlink(TR_JOB "/TROPHY.UCP.tmp"); return -1; }
    return 0;
}

static int send_helper(void)   /* 0 = the loader took it */
{
    struct stat s; int r = -1, sk = -1;
    const int fd = open(TR_APP "/gowa-trophies.elf", O_RDONLY); if (fd < 0) return -1;
    char* b = fstat(fd, &s) || s.st_size <= 0 || s.st_size > 4 << 20 ? NULL : malloc((size_t)s.st_size);
    if (b && read(fd, b, (size_t)s.st_size) == (ssize_t)s.st_size && (sk = socket(AF_INET, SOCK_STREAM, 0)) >= 0) {
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        struct timeval tv = { 10, 0 }; int one = 1;
        setsockopt(sk, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#ifdef SO_NOSIGPIPE
        setsockopt(sk, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        (void)one;
        a.sin_family = AF_INET; a.sin_port = htons(TR_PORT); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (!connect(sk, (struct sockaddr*)&a, sizeof a)) {
            size_t o = 0; ssize_t k = 1;
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
            while (o < (size_t)s.st_size && (k = send(sk, b + o, (size_t)s.st_size - o, MSG_NOSIGNAL)) > 0) o += (size_t)k;
            if (o == (size_t)s.st_size && !shutdown(sk, SHUT_WR)) r = 0;
        }
    }
    const int e = errno;
    if (sk >= 0) close(sk);
    free(b); close(fd); errno = e;
    return r;
}

static void one_job(void)
{
    static char list[8192], key[8192], done[8192], res[2300]; static unsigned turn; int user = 0;
    char who[32], first[32];
    if (sceUserServiceGetInitialUser(&user) || !user || user == -1) { printf("[trophy] PS5 list: no profile\n"); return; }
    if (mkdir(TR_JOB, 0777) && errno != EEXIST) { printf("[trophy] PS5 list: no folder %s (errno %d)\n", TR_JOB, errno); s_off = 1; return; }
    if (!access(TR_JOB "/off.txt", F_OK)) { printf("[trophy] PS5 list: off (the set was taken out again: off.txt)\n"); s_off = 1; return; }
    snprintf(who, sizeof who, "%08x\n", (unsigned)user);
    if (rd(TR_JOB "/user.txt", first, sizeof first) <= 0) { if (put(TR_JOB "/user.txt", who, strlen(who))) { printf("[trophy] PS5 list: user.txt cannot be written\n"); s_off = 1; return; } }
    else if (strncmp(first, who, 8)) { printf("[trophy] PS5 list: off, another profile started the game\n"); s_off = 1; return; }
    if (set_there()) { printf("[trophy] PS5 list: the set could not be copied (errno %d)\n", errno); return; }

    const unsigned job = (unsigned)time(NULL) * 8 + (turn++ & 7);   /* the helper repeats it: a late answer to an older job is not taken for ours */
    size_t n = (size_t)snprintf(list, sizeof list, "user %08x job %u\n", (unsigned)user, job); int earned = 0;
    const size_t h = n;
    pthread_mutex_lock(&s_mx);
    for (int i = 0; i < s_count; i++) {
        n += (size_t)snprintf(list + n, sizeof list - n, "%d %d %d %llu\n", s_t[i].id, s_t[i].grade, s_t[i].hidden, s_t[i].time);
        earned += s_t[i].time != 0;
    }
    pthread_mutex_unlock(&s_mx);
    snprintf(key, sizeof key, "%s%s%s", s_set, who, list + h);   /* set, profile, trophies: not twice in one run of the title */
    if (!strcmp(done, key)) { printf("[trophy] PS5 list: up to date, %d earned\n", earned); return; }
    unlink(TR_JOB "/result.txt");
    if (put(TR_JOB "/list.txt", list, n)) { printf("[trophy] PS5 list: list.txt cannot be written (errno %d)\n", errno); return; }
    if (send_helper()) { printf("[trophy] PS5 list: no ELF loader on port %d (errno %d); tried again at the next trophy or start\n", TR_PORT, errno); return; }
    int r = -1, ok = 0;
    for (int i = 0; i < 120 && !ok; i++) {
        unsigned j = 0; usleep(250000);
        ok = rd(TR_JOB "/result.txt", res, sizeof res) > 0 && sscanf(res, "result %d job %u", &r, &j) == 2 && j == job;
    }
    if (!ok) { printf("[trophy] PS5 list: the helper did not answer\n"); return; }
    for (char* c = res; *c; c++) if (*c == '\n') *c = c[1] ? ';' : 0;
    printf("[trophy] PS5 list: %d earned: %s\n", earned, res);
    if (!r) memcpy(done, key, sizeof done);
    if (r == 3) unlink(TR_JOB "/TROPHY.UCP");   /* damaged on the way: copied again next time */
}

static void* worker(void* a)
{
    (void)a;
#if defined(__PROSPERO__)
    pthread_set_name_np(pthread_self(), "PS5 trophies");
#endif
    for (;;) {
        sleep(2);   /* the platinum comes right after the last trophy: one job */
        pthread_mutex_lock(&s_mx);
        if (!s_pending || s_off) { s_running = 0; pthread_mutex_unlock(&s_mx); return NULL; }
        s_pending = 0;
        pthread_mutex_unlock(&s_mx);
        one_job(); fflush(stdout);
    }
}

/* The state of every trophy of the set, from sceNpTrophy (g_np_trophy_state_hook): grades 'P' 'G' 'S' 'B', time 0 = not earned.
 * Copies and returns at once. */
void ps5_trophies_state(int count, const char* grade, const unsigned char* hidden, const unsigned long long* unix_time)
{
    static int first = 1;
    if (first) {
        first = 0;
        static const char* const test[] = { "PS3_TROPHY_DIR", "PAD_SCRIPT", "PAD_FILE", "PS3_PAD_NO_HOST", "PS3_SAVEDATA_ROOT" };
        const char *e = getenv("GOWA_PS5_TROPHIES"), *d = NULL; struct stat s;
        for (size_t i = 0; i < sizeof test / sizeof *test && !(d && *d); i++) d = getenv(test[i]);
        if (e && e[0] == '0') { s_off = 1; printf("[trophy] PS5 list: off (GOWA_PS5_TROPHIES=0)\n"); }
        else if (d && *d) { s_off = 1; printf("[trophy] PS5 list: off (a scripted test)\n"); }
        else if (stat(TR_APP "/TROPHY.UCP", &s) || stat(TR_APP "/gowa-trophies.elf", &s)) { s_off = 1; printf("[trophy] PS5 list: off (no set in the title's folder)\n"); }
    }
    if (count < 1 || count > TR_N) return;
    pthread_mutex_lock(&s_mx);
    if (!s_off) {
        s_count = count; s_pending = 1;
        for (int i = 0; i < count; i++) {
            s_t[i].id = i; s_t[i].grade = grade[i] == 'P' ? 1 : grade[i] == 'G' ? 2 : grade[i] == 'S' ? 3 : 4;
            s_t[i].hidden = hidden[i] != 0; s_t[i].time = unix_time[i];
        }
        if (!s_running) {
            pthread_t t; pthread_attr_t at; pthread_attr_init(&at);
            pthread_attr_setstacksize(&at, 256 << 10); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
            s_running = pthread_create(&t, &at, worker, NULL) == 0;
            pthread_attr_destroy(&at);
        }
    }
    pthread_mutex_unlock(&s_mx);
}
