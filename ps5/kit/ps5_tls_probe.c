// A native thread-local in a build whose thread-locals are emulated (v00.12): this one file is compiled with
// -fno-emulated-tls (ps5.cmake), so the title has a PT_TLS block of 32 bytes and lld fixes this variable's place
// at link time as if the block sat right below the thread pointer. ps5_kit.c's tls_layout_probe looks for the
// values where the console's loader really put them (only reads: nothing here is written), and the boot trace says
// both: the layout native thread-locals would need (v00.10/v00.11: they were not where lld put them).
#include <stdint.h>

static __thread uint64_t t_layout_probe[4] __attribute__((aligned(32))) = {
    0x50533554534c3032ull, 0x1122334455667788ull, 0x8877665544332211ull, 0x5a5a5a5aa5a5a5a5ull};

// Where lld's local-exec code reaches the probe on the calling thread (not necessarily where it is).
const uint64_t* ps5_tls_probe_addr(void) { return t_layout_probe; }
