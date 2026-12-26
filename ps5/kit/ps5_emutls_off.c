// ps5_emutls_off.c -- GOWA_PS5_KIT_EMUTLS=OFF (v00.72): the SDK libc's __emutls_get_address as before; the kit's
// and the SPU runtime's calls into ps5_emutls.c do nothing.
void ps5_emutls_thread_begin(void) {}
void ps5_emutls_thread_end(void) {}
long ps5_emutls_key(void) { return -1; }
void ps5_emutls_stats(long out[10]) {
    for (int i = 0; i < 10; i++) out[i] = 0;
}
void ps5_emutls_fast(int live, long out[3]) {
    (void)live;
    out[0] = -1;
    out[1] = out[2] = 0;
}
void ps5_emutls_thread_adopt(void) {}
