/*
 * God of War: Ascension's PS5 title: the intermediate PIE layout, with native thread-locals.
 *
 * PS5_Vulkan's tooling/native/ps5-pie.ld and tooling/psbc/ps5-pie-unwind.ld in one file, plus a PT_TLS header
 * for .tdata/.tbss (v00.10). The originals put the thread-local sections in the data segment but declare no
 * PT_TLS, so lld refuses native (non-emulated) thread-locals ("has an STT_TLS symbol but doesn't have a PT_TLS
 * segment"). ps5-native-tool's converter (sce_module_writer.cpp) writes the title's own PT_TLS from the
 * sections' SHF_TLS flags, alignment at least 0x20; lld's offsets match it when the block's alignment is 32
 * (ps5_kit.c's probe has that, and checks the layout at startup). ps5-link.sh uses this file instead of the
 * recipe's -T.
 *
 * ps5-pie.ld: Copyright (C) 2026 BlackBearReloaded (ps5-native-app-boilerplate)
 * ps5-pie-unwind.ld: Copyright (C) 2026 Mihawk-99 (PS5 Vulkan compatibility probe)
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)

PHDRS {
    text PT_LOAD FLAGS (0x5);
    ro PT_LOAD FLAGS (0x4);
    relro PT_LOAD FLAGS (0x6);
    data PT_LOAD FLAGS (0x6);
    dynamic PT_DYNAMIC FLAGS (0x6);
    tls PT_TLS FLAGS (0x4);
}

SECTIONS {
    .text 0 : ALIGN(CONSTANT(MAXPAGESIZE)) {
        QUAD(0xcccccccccccccccc)
        QUAD(0xcccccccccccccccc)
        *(.text .text.*)
        *(.plt .plt.*)
    } : text

    .eh_frame_hdr : ALIGN(CONSTANT(MAXPAGESIZE)) {
        KEEP(*(.eh_frame_hdr))
    } : ro
    .eh_frame : { KEEP(*(.eh_frame)) } : ro
    .gcc_except_table : { *(.gcc_except_table .gcc_except_table.*) } : ro
    .rodata : { *(.rodata .rodata.*) } : ro

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .data.rel.ro : {
        *(.data.rel.ro .data.rel.ro.*)
    } : relro
    .got : { *(.got) } : relro
    .got.plt : { *(.got.plt) } : relro
    .preinit_array : {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    } : relro
    .init_array : {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
        KEEP(*(.init_array .ctors))
        PROVIDE_HIDDEN(__init_array_end = .);
    } : relro
    .fini_array : {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
        KEEP(*(.fini_array .dtors))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } : relro

    /* Kept only long enough for the converter to read and rewrite them. */
    .dynsym : { *(.dynsym) } : relro
    .gnu.hash : { *(.gnu.hash) } : relro
    .dynstr : { *(.dynstr) } : relro
    .rela.dyn : { *(.rela.dyn) } : relro
    .rela.plt : { *(.rela.plt) } : relro

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .dynamic : {
        *(.dynamic)
    } : data : dynamic
    .data : { *(.data .data.*) } : data
    /* the thread-locals' initial image and their zeroed part: in the data segment, and the PT_TLS block.
     * lld fixes every local-exec offset at link time as X - round(size, align), as if the title's block sat right
     * below the thread pointer; the PS5's loader does not put it there (v00.10: the probe read 0 at tp - 0x8b20).
     * A bigger alignment cannot line them up: the kernel's rtld refuses PT_TLS aligned above 32 ("alignment of
     * segment 7 is 10000. it must be less than 32", v00.11: the app could not start). */
    .tdata : { *(.tdata .tdata.*) } : data : tls
    .tbss : { *(.tbss .tbss.*) } : data : tls
    .bss : {
        *(.bss .bss.*)
        *(COMMON)
    } : data
}

/* ps5-pie-unwind.ld: libunwind finds the unwind tables through these (and ps5_kit.c's profile and crash
 * reports name the image's place by __eh_frame_hdr_start) */
PROVIDE(__eh_frame_start = ADDR(.eh_frame));
PROVIDE(__eh_frame_end = ADDR(.eh_frame) + SIZEOF(.eh_frame));
PROVIDE(__eh_frame_hdr_start = ADDR(.eh_frame_hdr));
PROVIDE(__eh_frame_hdr_end = ADDR(.eh_frame_hdr) + SIZEOF(.eh_frame_hdr));
