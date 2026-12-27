/* rsx_strstr.h -- strstr for shader texts, 16 bytes at a time (SSE2).
 *
 * A new pipeline's pixel shader text is searched some twenty times over its whole length (rsx_fp_apply_*, ld_apply_*), and a view seen for
 * the first time makes 200-330 of them in two frames: with the console library's strstr that was 50 ms of a 143 ms frame (chapter 20's start,
 * measured, v01.07). The same answers as strstr's: test in tests/test_fp_text.c. Reads whole 16-byte steps, but never into a page that the text
 * itself does not reach. */
#ifndef RSX_STRSTR_H
#define RSX_STRSTR_H
#include <emmintrin.h>
#include <stdint.h>
#include <string.h>
static inline char* rsx_strstr(const char* h, const char* n)
{
    const size_t m = strlen(n);
    if (m < 2) return strstr(h, n);
    const __m128i a = _mm_set1_epi8(n[0]), b = _mm_set1_epi8(n[1]), z = _mm_setzero_si128();
    for (;; h += 16) {
        if (__builtin_expect(((uintptr_t)h & 4095u) > 4096u - 17u, 0)) {   /* near a page's end: one character at a time to the next page */
            for (int i = 0; i < 16; i++) {
                if (!h[i]) return NULL;
                if (h[i] == n[0] && !strncmp(h + i, n, m)) return (char*)(h + i);
            }
            continue;
        }
        const __m128i x = _mm_loadu_si128((const __m128i*)h), y = _mm_loadu_si128((const __m128i*)(h + 1));
        unsigned hit = (unsigned)_mm_movemask_epi8(_mm_and_si128(_mm_cmpeq_epi8(x, a), _mm_cmpeq_epi8(y, b)));
        const unsigned end = (unsigned)_mm_movemask_epi8(_mm_cmpeq_epi8(x, z));
        if (end) hit &= (end & (0u - end)) - 1u;          /* not behind the text's end */
        for (; hit; hit &= hit - 1u) {
            const char* p = h + __builtin_ctz(hit);
            if (!strncmp(p + 2, n + 2, m - 2)) return (char*)p;
        }
        if (end) return NULL;
    }
}
#endif
