/* test_snd_poison <cap dir> <id:entry,...> <steps> <records of each>: that nobody reads the registers the natives of
 * snd_*.h leave alone. Whole stretches of the job run in the interpreter twice in step, from the captured states; in the
 * second run every such register is given a random value each time a function (or loop) with a native returns. The way
 * taken and the values written to channels must be the same, and the local store at the end: what differs is listed
 * (known: the scratch line of the biquad loop, 1F640 in the decoder, 23A90 in the mixer, which nothing reads). */
#include "snd_host.h"
int main(int argc, char** argv)
{
    static int at[65536]; for (int i = 0; i < NT; i++) if (snd_table[i].fn) at[snd_table[i].pc >> 2] = i + 1;
    static long poisoned[NT]; long steps = 0, split = 0, chan = 0, runs = 0; const long max = atol(argv[3]); const int per = atoi(argv[4]);
    static uint32_t dw[65536];
    spu_context *a = rj_new(), *b = rj_new();
    for (char* p = strtok(strdup(argv[2]), ","); p; p = strtok(0, ",")) {
        char path[300]; uint32_t e; int id; sscanf(p, "%d:%x", &id, &e); sprintf(path, "%s/cap_%d.bin", argv[1], id); rj_open(path);
        for (long r = 0; r < s_n && r < per; r++) {
            rj_load(a, r); rj_copy(b, a); a->pc = b->pc = e; a->host_depth = b->host_depth = 1; runs++;
            static struct { uint32_t ret, sp; int t; } fr[256]; int d = 0; why[0] = 0;
            if (!sigsetjmp(J, 1))
                for (long n = 0; n < max; n++) {
                    const uint32_t pc = a->pc & 0x3FFFC; if ((b->pc & 0x3FFFC) != pc) { split++; printf("cap %d record %ld step %ld: %05X / %05X\n", id, r, n, pc, b->pc & 0x3FFFC); break; }
                    while (d && fr[d - 1].ret == pc && fr[d - 1].sp == a->gpr[1]._u32[0]) { const snd_ent* t = &snd_table[fr[--d].t]; poisoned[fr[d].t]++;
                        for (int g = 2; g < 83; g++) { const int in = t->w[g >> 6] >> (g & 63) & 1; if (t->end ? in : g < 80 && !in) for (int k = 0; k < 4; k++) b->gpr[g]._u32[k] = rnd() ^ rnd() << 16; } }
                    if (at[pc >> 2] && d < 256) { const snd_ent* t = &snd_table[at[pc >> 2] - 1]; if (!d || fr[d - 1].t != at[pc >> 2] - 1 || !t->end) { fr[d].t = at[pc >> 2] - 1; fr[d].ret = t->end ? t->end : a->gpr[0]._u32[0] & 0x3FFFC; fr[d++].sp = a->gpr[1]._u32[0]; } }
                    uint32_t in; memcpy(&in, a->ls + pc, 4); in = __builtin_bswap32(in);
                    if (in >> 21 == 0x10D && a->gpr[in & 127]._u32[0] != b->gpr[in & 127]._u32[0]) { chan++; printf("cap %d record %ld step %ld: %05X writes channel %u %08X / %08X\n", id, r, n, pc, in >> 7 & 127, a->gpr[in & 127]._u32[0], b->gpr[in & 127]._u32[0]); }
                    const int sa = spu_step(a), sb = spu_step(b); steps++; if (sa || sb) break;
                    if (in >> 21 == 0x00D || in >> 21 == 0x00F) b->gpr[in & 127] = a->gpr[in & 127];
                }
            for (uint32_t x = 0; x < 65536; x++) if (memcmp(a->ls + 4 * x, b->ls + 4 * x, 4)) dw[x]++;
        }
        free(s_st);
    }
    printf("%ld runs, %ld steps, %ld took another way, %ld channel values differ; natives' returns:", runs, steps, split, chan);
    for (int i = 0; i < NT; i++) if (snd_table[i].fn) printf(" %05X %ld", snd_table[i].pc, poisoned[i]);
    printf("\nlocal store words that differ at the end (runs in which):");
    for (uint32_t x = 0; x < 65536; x++) if (dw[x]) { uint32_t y = x, m = 0; while (y < 65536 && dw[y]) { if (dw[y] > m) m = dw[y]; y++; } printf(" %05X-%05X (%u)", 4 * x, 4 * y, m); x = y; }
    printf("\n");
    return split || chan;
}
