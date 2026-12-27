/* LD_IDX_NOTE (v01.08): what EDGE's geometry job (host/spu/edge_gowa/edge_rgn.h, edge_idx_out) tells the renderer
 * (libs/video/rsx_live_draw.c, ld_idx_note_find) of an index list it writes to main memory: where, how many, the smallest
 * and the largest index. One writer a slot at a time matters little: ea is cleared first and written last. */
#ifndef PS3EMU_LD_IDX_NOTE_H
#define PS3EMU_LD_IDX_NOTE_H
#include <stdint.h>
typedef struct { uint32_t ea, n, range, when; } ld_idx_note;   /* range: largest << 16 | smallest; when: rdtsc >> 10 */
#define LD_IDX_NOTES 8192u
#define LD_IDX_NOTE_AT(ea) ((((uint32_t)(ea) >> 4) * 2654435761u) >> 19)
#endif
