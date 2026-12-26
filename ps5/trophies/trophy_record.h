/* A PS5 profile's record of one trophy set (TRPTITLE.DAT), made and changed in memory. No file access and no console calls here, so
 * the same code is tested on the PC (ps5/trophies/test_record.c). The layout was worked out from the console's own files
 * (scripts/trophies/trptitle.py: 44 real records read, every field recomputed). Numbers are big-endian; bit i of a mask is
 * byte i / 8, bit i % 8.
 *
 *   file    0x40-byte header 'T2PD' (u32 blocks at 0x24), then blocks: 0x400 bytes + their SHA-256 (an empty block: zeros)
 *   stream  the blocks joined: 'T2TD', u32 tables at 0x08, table entries of 0x20 bytes from 0x30 (type, size, 1, count, u64 offset),
 *           records of size + 0x10 bytes (type, size, index, 0, data)
 *   0x500   one a trophy: id +10, grade +14 (1 P, 2 G, 3 S, 4 B), hidden +18; the platinum's has the mask of all others at +50
 *   0x800   one a trophy: id +10, earned +14 (1), 0x2000 +18, time +20 and +30 (microseconds since year 1)
 *   0x600   the set: masks of the earned at +80 and +180, times; 0x700 the group: mask +40, last time +20 */
#ifndef GOWA_TROPHY_RECORD_H
#define GOWA_TROPHY_RECORD_H
#include <stdint.h>
#include <stddef.h>
#define TR_MAX_TROPHIES 128
#define TR_MAX_FILE (256 * 1024)
typedef struct { int id, grade, hidden; uint64_t unix_time; /* 0 = not earned */ } tr_trophy;
/* Reads and checks a record: every block's hash, every table and record. Returns the stream's length (written to out), 0 = refused. */
size_t tr_open(const uint8_t* file, size_t n, uint8_t* out, size_t cap);
/* 1 = the stream is the record of set <set> with exactly these trophies. */
int tr_is_set(const uint8_t* s, size_t n, const char* set, const tr_trophy* t, int count);
/* A new record for <set> from another record of the SAME profile (its account fields are kept, nothing of its progress).
 * ucp_sha1 = the 20 bytes at 0x1C of the set's TROPHY.UCP; now = unix time. Returns the stream's length, 0 = refused. */
size_t tr_build(const uint8_t* donor, size_t dn, const char* set, const uint8_t ucp_sha1[20], const tr_trophy* t, int count, uint64_t now,
                uint8_t* out, size_t cap);
/* Marks the trophies with a time as earned; ones already earned keep their first time. Returns how many are new, -1 = refused. */
int tr_earn(uint8_t* s, size_t n, const tr_trophy* t, int count, uint64_t now);
/* The record's own copy of the set's SHA-1 (0x1C of its TROPHY.UCP). Returns 1 when it was another one, 0 = the same, -1 = refused. */
int tr_set_sha1(uint8_t* s, size_t n, const uint8_t ucp_sha1[20]);
/* The file for a stream (the donor's or the old file's first 0x40 bytes as its header). Returns the length, 0 = no room. */
size_t tr_close(const uint8_t head[0x40], const uint8_t* s, size_t n, uint8_t* out, size_t cap);
void tr_sha256(const uint8_t* p, size_t n, uint8_t out[32]);
#endif
