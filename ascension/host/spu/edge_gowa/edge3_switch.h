/* edge3 (v00.53): switches of the faster native paths in host/spu/edge_gowa/edge3_*.h. Each is read once from the
 * environment (env.txt) the first time its native runs; "0" turns it off and the native runs as before. One weak
 * variable each, shared by every lifted module that includes this. -1: not read yet. */
#ifndef GOWA_EDGE3_SWITCH_H
#define GOWA_EDGE3_SWITCH_H
#include <stdlib.h>

#if defined(_MSC_VER)
#define EDGE3_ONE __declspec(selectany)
#else
#define EDGE3_ONE __attribute__((weak))
#endif

#define EDGE3_SWITCH(fn, var, env, def)                                                       \
    EDGE3_ONE int var = -1;                                                                   \
    static inline __attribute__((always_inline)) int fn(void)                                 \
    {                                                                                         \
        int v = var;                                                                          \
        if (__builtin_expect(v < 0, 0)) {                                                     \
            const char* e = getenv(env);                                                      \
            v = e ? !(e[0] == '0') : (def);                                                   \
            var = v;                                                                          \
        }                                                                                     \
        return v;                                                                             \
    }

/* GOWA_F538_REG: fn_0000F538's groups in registers (edge3_f538.h) */
EDGE3_SWITCH(edge3_f538_on, g_edge3_f538, "GOWA_F538_REG", 1)
/* GOWA_PL752_VEC: the vector fields and results of plugins 0x752710 / 0x74EF90 (edge3_pl752.h) */
EDGE3_SWITCH(edge3_pl752_on, g_edge3_pl752, "GOWA_PL752_VEC", 1)
/* GOWA_PL757_VEC: plugin 0x757930's loop with its batches in registers (edge3_pl757.h; v00.89) */
EDGE3_SWITCH(edge3_pl757_on, g_edge3_pl757, "GOWA_PL757_VEC", 1)
/* GOWA_E3C4_REG: fn_0000DCC0_e3c4's 48-byte blocks merged in registers (edge3_e3c4.h) */
EDGE3_SWITCH(edge3_e3c4_on, g_edge3_e3c4, "GOWA_E3C4_REG", 1)
/* GOWA_DCC0_UNPACK: DCC0's DE6C / DFF0 bit unpacking in AVX2 (edge3_unpack.h) */
EDGE3_SWITCH(edge3_unpack_on, g_edge3_unpack, "GOWA_DCC0_UNPACK", 1)

#endif
