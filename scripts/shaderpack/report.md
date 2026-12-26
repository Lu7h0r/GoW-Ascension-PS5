# freezes: short stops when something is seen for the first time

Sources: play1 logs (gowa.prev.log = session 1, gowa2.log = session 2), the source tree, the game's PSARC archives and the shader pack
(shaders/src, dxbc). Nothing was run on the console. M = measured here on the PC, L = from the logs, E = estimate.

## 1. Where the time goes (L)
A hold is almost always ONE new pixel shader, for one pipeline and one draw. Mean of 23 such holds: held 54.5 ms, built in 67.2 ms:

| step (builder thread) | ms |
|---|---|
| vkd3d's HLSL to DXBC | 24.6 (8 holds that print it) |
| file work in the D3DCompile shim: .req written before, .dxbc after, plus look-ups | 16.8 |
| shader_disk_cache_store and the rest | 7 |
| CreateGraphicsPipelineState | 1.0 |
| RADV compile (not in Mesa's cache) | 18.0 |

It is asked for only ~13 ms before the present that needs it. LD_FLOOR_ZERO/DEFER parks the draw and the present waits, so no incomplete
picture is shown. A pipeline whose DXBC and Mesa entry exist costs ~1 ms on a builder and holds nothing (117 built in 122 ms).
Session 1: 57 frames waited, 1,808 ms, 38 new pixel shaders. Session 2: 24 frames, 279 ms, 4 pixel + 1 vertex.

Hitches WITHOUT a hold are the walker making HLSL text for new keys, ~0.44 ms a key, before it can ask whether the pipeline exists.
Frame 20300: 184 keys, ~82 of 102 ms, every pipeline was already there. Frame 13790: 74 keys, ~33 of 59 ms. Both sessions: 1,386 of 2,799
keys (50%) were "ready at once". Frame 14072: 26 keys (~12 ms) and a 60 ms hold for 3 new shaders. File reads are not the cost.
Not shaders: 21976-21993 (GPU), 3002/13611/15311/16459 (park waits), 4175/23233 (fence waits).

Recipes are dead on the PS5: ld_pso_saver_start() is only reached when the pipeline library opens (hr 0x887A0004 there), so nothing met
is written, and every start logs "no recipes yet".

## 2. Can the whole game be read out of the archives? Yes (M)
extract.py reads all 13 single-player archives in 63 s: 122,710 shader records (class 8 in .WAD and .AS), none unread.
34,027 different fragment programs, 2,971 vertex programs, 35,929 pairs, 422 level files. The layout is described in extract.py.

Against the pack's game shaders (1,967 pixel texts = 1,388 programs; 467 vertex texts = 437 programs):
* pixel: 1,353 of 1,388 programs are in the archives (1,922 texts); vertex: 359 of 437 (387 texts).
* The pack holds 4% of the pixel programs that ship (1,353 of 34,027), but most are never drawn: records named _C0EFD9EB, _421150A8 and eleven
  more suffixes were never met. Rule: the _00000000 record of a name (else its only record), plus _651291EA = 12,465 programs. It covers all
  1,353 met. In level files that were played: HECA100 158 of 189, HECA100LOD 54 of 60, HECA500 154 of 215 met.

Exact texts from the archive alone (byte-identical, so the pack key matches; my keys equal the pack's file names for 1,967 of 1,967):
* pixel: 1,279 of 1,353 programs have an exact text; 1,761 of the 1,967 pack texts are reproduced (18 variants tried a program).
* vertex: 359 of 359 programs.
* What a text needs beside the program follows from the sampler table of the record: the semantic id gives cube (0x16, 0x17), 3D (0x2c),
  sRGB decode, and the 1280x720 mask (0x26). Within the pack no program ever changes a unit's type.
* Hold-out: cube and sRGB rules learned only from HECA programs, tested on the 473 programs met only elsewhere: 408 exact (362 at the first
  guess); 43 of the 65 misses are only in GAME/SHELL (engine passes, menu), already in the pack. The 3D and mask rules came from all texts.
* keys.tsv: 15,503 keys for the whole game at render scale > 1 (12,465 plain, 2,106 half height, 932 alpha tested) with their level files;
  1,259 are in the pack. Render scale 100 needs its own set of texts (the window line differs).
* 150 random new ones compile with d3dcompiler_47: 0 failures, 10.4 s for all, 10.2 KB each. So all: ~17 minutes on one PC core, ~150 MB,
  ~25 MB with zlib (the pack compresses to 15%) (E).

Not covered: 35 pixel programs of the pack and 78 vertex programs are in none of these archives (origin not found, EBOOT.ELF has none in
this layout); shadow compare, a few post passes, and 23 alpha-tested texts whose form differs.

## 3. State a pipeline needs
RADV's compile key (radv_shader.h, radv_graphics_state_key) holds colour export formats, blend on/off (through the export format),
vertex attribute formats/offsets/strides, topology, cull mode, write mask. No depth, stencil or blend factors. So a program pair has few
variants. Derivable from the archives: the pair, attribute mask, texture types. Not derived here: target format by pass, blend/cull by
material, vertex formats by mesh. Cheapest way: record them (recipes), then see what is constant for a record name.

## 4. Warm-up at level load (E)
Picked pairs in a level file: median 33, mean 61, max 675. HECA100 + LOD + SKY ~260 pairs x 18 ms = ~4.7 s of builder time the first time,
~1.2 s on 4 builders; ~1 ms each once Mesa's cache has them. The whole game: 13,373 pairs, ~4 minutes of one core, once.
Which level file is being read can be told from the PSARC offset of the read (a table from the extractor); how long before the first
draw that is has not been measured.

## 5. A cheaper stand-in?
The existing ubershader costs ~7-8 ms of GPU for one 2560x1440 layer (earlier note in the source) and is only enabled on NVIDIA; with the
GPU over 90% busy it is the wrong tool. Leaving a draw out for 2-3 frames shows a missing object, and leaving out passes gave a black screen
in v00.07/08. With the shaders in the pack the wait left is ~7 ms, so neither is worth its risk.

## 6. Order of work
1. Pack for the whole game (P1). 2. HLSL memo (P2). 3. Recipe saver (P3), then 4. warm-up by level file (P5). P4 is the safety net.
First check, no build needed: compare the file names in the console's /data/GOWA/d3dcompile (2,712 shaders made there and not in the pack)
with keys.tsv. The share found is the share of first-time stops P1 would have removed.

## Corrections made on the way
A first count (1,205 bodies / 1,915 texts) was wrong: programs with a face input fell into one empty body. "3D never varies" was first
stated without 3D units being seen at all; repeated with them, it holds. Structural hash and text are one to one (33,981 to 33,980), so the
extra keys do not come from the program hash.

## Files
extract.py (archives -> sp.pkl), match.py, cand.py (pick), exact.py (texts), makereq.py (request files for d3dcompile-helper.py compile/pack),
keys.py -> keys.tsv, hold.py (hold-out), vexact.py, holds.py (log), regs_shim.c + librsxdec.so (the tree's own decompiler, built here).
