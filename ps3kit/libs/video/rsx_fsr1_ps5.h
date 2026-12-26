/* PS5 FSR 1: AMD FidelityFX Super Resolution 1's EASU (edge-adaptive spatial upsampling) in the present pass, where the
 * frame is enlarged to the back buffers (which are at the display's size when FSR 1 started with the game:
 * rsx_fsr3_ps5.h ps5_upscaler_swapchain_size); the present pass's RCAS (ld_rcas_pso, FSR 1's sharpening as RPCS3 has
 * it) runs after it at the display's size. Included by rsx_live_draw.c before ld_pp_present (it uses the ld_pp_*
 * helpers); the state is rsx_fsr3_ps5.h's s_ps5up.
 *
 * The shader is FsrEasuF of AMD's ffx_fsr1.h (FidelityFX SDK 2.4.0, third_party/ffx/upscalers/fsr3/include/gpu/fsr1,
 * MIT) written out for one SM5 pixel shader without the FFX headers (the console's D3DCompile takes stand-alone
 * sources): the same 12-tap kernel, gather4 layout, approximations and constants (ffxFsrPopulateEasuConstants).
 * Copyright (C) 2026 Advanced Micro Devices, Inc.: Permission is hereby granted, free of charge, to any person
 * obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute,
 * sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions: The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE
 * AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#ifndef RSX_FSR1_PS5_H
#define RSX_FSR1_PS5_H

static const char k_ld_easu_src[] =
    "Texture2D src : register(t0);\n"
    "SamplerState point_clamp : register(s0);\n"
    "cbuffer PP : register(b0) { float4 con0; float4 con1; float4 con2; float4 con3; float4 org; };\n"
    "float arcp(float v) { return asfloat(0x7ef07ebbu - asuint(v)); }\n"
    "float arsq(float v) { return asfloat(0x5f347d74u - (asuint(v) >> 1u)); }\n"
    "void easu_set(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE) {\n"
    "    float dc = lD - lC; float cb = lC - lB;\n"
    "    float lenX = arcp(max(abs(dc), abs(cb)));\n"
    "    float dirX = lD - lB;\n"
    "    dir.x += dirX * w;\n"
    "    lenX = saturate(abs(dirX) * lenX); lenX *= lenX;\n"
    "    len += lenX * w;\n"
    "    float ec = lE - lC; float ca = lC - lA;\n"
    "    float lenY = arcp(max(abs(ec), abs(ca)));\n"
    "    float dirY = lE - lA;\n"
    "    dir.y += dirY * w;\n"
    "    lenY = saturate(abs(dirY) * lenY); lenY *= lenY;\n"
    "    len += lenY * w;\n"
    "}\n"
    "void easu_tap(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len, float lob, float clp, float3 c) {\n"
    "    float2 v;\n"
    "    v.x = (off.x * dir.x) + (off.y * dir.y);\n"
    "    v.y = (off.x * (-dir.y)) + (off.y * dir.x);\n"
    "    v *= len;\n"
    "    float d2 = min(v.x * v.x + v.y * v.y, clp);\n"
    "    float wB = (2.0 / 5.0) * d2 - 1.0;\n"
    "    float wA = lob * d2 - 1.0;\n"
    "    wB *= wB; wA *= wA;\n"
    "    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);\n"
    "    float w = wB * wA;\n"
    "    aC += c * w; aW += w;\n"
    "}\n"
    "float4 ps(float4 position : SV_Position) : SV_Target {\n"
    "    float2 ip = floor(position.xy - org.xy);\n"
    "    float2 pp = ip * con0.xy + con0.zw;\n"
    "    float2 fp = floor(pp);\n"
    "    pp -= fp;\n"
    "    float2 p0 = fp * con1.xy + con1.zw;\n"
    "    float2 p1 = p0 + con2.xy;\n"
    "    float2 p2 = p0 + con2.zw;\n"
    "    float2 p3 = p0 + con3.xy;\n"
    "    float4 bczzR = src.GatherRed(point_clamp, p0); float4 bczzG = src.GatherGreen(point_clamp, p0); float4 bczzB = src.GatherBlue(point_clamp, p0);\n"
    "    float4 ijfeR = src.GatherRed(point_clamp, p1); float4 ijfeG = src.GatherGreen(point_clamp, p1); float4 ijfeB = src.GatherBlue(point_clamp, p1);\n"
    "    float4 klhgR = src.GatherRed(point_clamp, p2); float4 klhgG = src.GatherGreen(point_clamp, p2); float4 klhgB = src.GatherBlue(point_clamp, p2);\n"
    "    float4 zzonR = src.GatherRed(point_clamp, p3); float4 zzonG = src.GatherGreen(point_clamp, p3); float4 zzonB = src.GatherBlue(point_clamp, p3);\n"
    "    float4 bczzL = bczzB * 0.5 + (bczzR * 0.5 + bczzG);\n"
    "    float4 ijfeL = ijfeB * 0.5 + (ijfeR * 0.5 + ijfeG);\n"
    "    float4 klhgL = klhgB * 0.5 + (klhgR * 0.5 + klhgG);\n"
    "    float4 zzonL = zzonB * 0.5 + (zzonR * 0.5 + zzonG);\n"
    "    float bL = bczzL.x, cL = bczzL.y, iL = ijfeL.x, jL = ijfeL.y, fL = ijfeL.z, eL = ijfeL.w;\n"
    "    float kL = klhgL.x, lL = klhgL.y, hL = klhgL.z, gL = klhgL.w, oL = zzonL.z, nL = zzonL.w;\n"
    "    float2 dir = 0.0; float len = 0.0;\n"
    "    easu_set(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);\n"
    "    easu_set(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);\n"
    "    easu_set(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);\n"
    "    easu_set(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);\n"
    "    float2 dir2 = dir * dir;\n"
    "    float dirR = dir2.x + dir2.y;\n"
    "    bool zro = dirR < (1.0 / 32768.0);\n"
    "    dirR = arsq(dirR);\n"
    "    dirR = zro ? 1.0 : dirR;\n"
    "    dir.x = zro ? 1.0 : dir.x;\n"
    "    dir *= dirR;\n"
    "    len = len * 0.5; len *= len;\n"
    "    float stretch = (dir.x * dir.x + dir.y * dir.y) * arcp(max(abs(dir.x), abs(dir.y)));\n"
    "    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);\n"
    "    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;\n"
    "    float clp = arcp(lob);\n"
    "    float3 f3 = float3(ijfeR.z, ijfeG.z, ijfeB.z), g3 = float3(klhgR.w, klhgG.w, klhgB.w);\n"
    "    float3 j3 = float3(ijfeR.y, ijfeG.y, ijfeB.y), k3 = float3(klhgR.x, klhgG.x, klhgB.x);\n"
    "    float3 min4 = min(min(min(f3, g3), j3), k3);\n"
    "    float3 max4 = max(max(max(f3, g3), j3), k3);\n"
    "    float3 aC = 0.0; float aW = 0.0;\n"
    "    easu_tap(aC, aW, float2( 0.0, -1.0) - pp, dir, len2, lob, clp, float3(bczzR.x, bczzG.x, bczzB.x));\n"
    "    easu_tap(aC, aW, float2( 1.0, -1.0) - pp, dir, len2, lob, clp, float3(bczzR.y, bczzG.y, bczzB.y));\n"
    "    easu_tap(aC, aW, float2(-1.0,  1.0) - pp, dir, len2, lob, clp, float3(ijfeR.x, ijfeG.x, ijfeB.x));\n"
    "    easu_tap(aC, aW, float2( 0.0,  1.0) - pp, dir, len2, lob, clp, j3);\n"
    "    easu_tap(aC, aW, float2( 0.0,  0.0) - pp, dir, len2, lob, clp, f3);\n"
    "    easu_tap(aC, aW, float2(-1.0,  0.0) - pp, dir, len2, lob, clp, float3(ijfeR.w, ijfeG.w, ijfeB.w));\n"
    "    easu_tap(aC, aW, float2( 1.0,  1.0) - pp, dir, len2, lob, clp, k3);\n"
    "    easu_tap(aC, aW, float2( 2.0,  1.0) - pp, dir, len2, lob, clp, float3(klhgR.y, klhgG.y, klhgB.y));\n"
    "    easu_tap(aC, aW, float2( 2.0,  0.0) - pp, dir, len2, lob, clp, float3(klhgR.z, klhgG.z, klhgB.z));\n"
    "    easu_tap(aC, aW, float2( 1.0,  0.0) - pp, dir, len2, lob, clp, g3);\n"
    "    easu_tap(aC, aW, float2( 1.0,  2.0) - pp, dir, len2, lob, clp, float3(zzonR.z, zzonG.z, zzonB.z));\n"
    "    easu_tap(aC, aW, float2( 0.0,  2.0) - pp, dir, len2, lob, clp, float3(zzonR.w, zzonG.w, zzonB.w));\n"
    "    float3 pix = min(max4, max(min4, aC * (1.0 / aW)));\n"
    "    return float4(pix, 1.0);\n"
    "}\n";

static ID3D12PipelineState* s_ld_easu_pso;   /* 0 not made, (void*)1 failed */

static ID3D12PipelineState* ld_easu_pso(void)
{
    if (s_ld_easu_pso) return s_ld_easu_pso == (ID3D12PipelineState*)(uintptr_t)1 ? NULL : s_ld_easu_pso;
    s_ld_easu_pso = (ID3D12PipelineState*)(uintptr_t)1;
    if (!ld_pp_init()) return NULL;
    ID3DBlob* ps = ld_pp_compile(k_ld_easu_src, sizeof k_ld_easu_src - 1u, "pp_easu", "ps", "ps_5_0");
    if (!ps) { fprintf(stderr, "[fsr1] EASU shader not compiled: bilinear scaling instead\n"); return NULL; }
    ID3D12PipelineState* pso = ld_pp_pipeline(s_pp.copy_vs, ps, DXGI_FORMAT_R8G8B8A8_UNORM);
    ps->lpVtbl->Release(ps);
    if (!pso) { fprintf(stderr, "[fsr1] EASU pipeline not made: bilinear scaling instead\n"); return NULL; }
    s_ld_easu_pso = pso;
    fprintf(stderr, "[fsr1] EASU ready (FSR 1 upscaling in the present pass)\n");
    return pso;
}

/* FSR 1 for this present: on, and the frame is enlarged (src rect sw x sh to dw x dh). */
static int ld_fsr1_wanted(u32 sw, u32 sh, u32 dw, u32 dh)
{
    return s_ps5up.fsr1_live && s_ps5up.fsr1_bb && (sw < dw || sh < dh) && sw > 0 && sh > 0;
}
/* The RCAS strength under FSR 1: LD_SHARPEN's when set, else PS5_FSR1_SHARP (default 90: AMD's 0.2 stops). */
static int ld_fsr1_sharp(int strength)
{
    if (strength > 0) return strength;
    static int v = -1;
    if (v < 0) { const char* e = getenv("PS5_FSR1_SHARP"); long x = e ? atol(e) : 90; v = x < 0 ? 0 : x > 100 ? 100 : (int)x; }
    return v;
}

/* EASU: src's rect (0, 0, sw, sh) of its src_w x src_h pixels (state src_state before and after) drawn over the rect
 * (0, 0, dw, dh) of rtv (R8G8B8A8_UNORM, in RENDER_TARGET). 0 when not done (nothing recorded). */
static int ld_fsr1_easu(ID3D12Resource* src, D3D12_RESOURCE_STATES src_state, u32 src_w, u32 src_h, u32 sw, u32 sh,
                        D3D12_CPU_DESCRIPTOR_HANDLE rtv, u32 dw, u32 dh)
{
    ID3D12PipelineState* pso = ld_easu_pso();
    if (!pso || !src || !src_w || !src_h) return 0;
    /* ffxFsrPopulateEasuConstants (ffx_fsr1.h): viewport sw x sh in a src_w x src_h texture, output dw x dh */
    const float c[20] = {
        (float)sw / (float)dw, (float)sh / (float)dh, 0.5f * (float)sw / (float)dw - 0.5f, 0.5f * (float)sh / (float)dh - 0.5f,
        1.0f / (float)src_w, 1.0f / (float)src_h, 1.0f / (float)src_w, -1.0f / (float)src_h,
        -1.0f / (float)src_w, 2.0f / (float)src_h, 1.0f / (float)src_w, 2.0f / (float)src_h,
        0.0f, 4.0f / (float)src_h, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f };   /* org: the output rect's corner */
    D3D12_GPU_VIRTUAL_ADDRESS va;
    if (!ld_pp_room(c, 5, 1, 1, &va)) return 0;
    srv_write(SRV_PP_BASE + LD_PP_N, src);
    const D3D12_GPU_DESCRIPTOR_HANDLE table = ld_pp_table(SRV_PP_BASE + LD_PP_N, SRV_WHITE, SRV_WHITE);
    if (!table.ptr) return 0;
    ld_pp_barrier(src, src_state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    ld_pp_draw(pso, table, va, rtv, 0, 0, dw, dh);
    ld_pp_barrier(src, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, src_state);
    static unsigned logs;
    if (logs++ < 2) fprintf(stderr, "[fsr1] EASU %ux%u (of %ux%u) -> %ux%u\n", sw, sh, src_w, src_h, dw, dh);
    return 1;
}

/* ---- the upscaler choice (the quick menu's hook, LD_UPSCALER_API in rsx_ingame_menu.h) ---------------------------- */
#define LD_UPSCALER_API 1
/* The option running now: "fsr3fg" / "fsr3fg3" (generation on: one / two generated frames), "fsr1" (EASU on), "off". */
static __attribute__((unused)) const char* ld_upscaler_get(void)
{
    if (s_fsr3.on && !s_fsr3.user_off) return s_ps5up.fg_multi == 3 ? "fsr3fg3" : "fsr3fg";
    if (s_ps5up.fsr1_moot) return s_ps5up.fsr1_sel ? "fsr1" : "off";   /* v00.94: nothing to enlarge either way */
    return s_ps5up.fsr1_live && s_ps5up.fsr1_bb ? "fsr1" : "off";
}
/* At a frame's end on the renderer's thread (after its Present, nothing recorded yet): 1 live now, 0 used after a
 * restart, -1 not possible now (*why). "fsr3fg" keeps FSR 1 on when the game started with it (generation at the
 * display's size then: about twice the GPU time). */
static __attribute__((unused)) int ld_upscaler_set(const char* val, const char** why)
{
    *why = "";
    if (!val) return -1;
    if (!strcmp(val, "fsr3fg") || !strcmp(val, "fsr3fg3")) {
        if (s_fsr3.scale_on) { *why = "Not with FSR 3 anti-aliasing: set AMD FSR 3.1 to Off first."; return -1; }   /* v00.93 */
        s_ps5up.fg_multi = !strcmp(val, "fsr3fg3") ? 3 : 0;   /* the swap chain takes it at the next Present */
        if (!(s_fsr3.on && !s_fsr3.user_off)) {
            if (s_fsr3.ps5_setup != 1 && !ps5_fg_setup(g.dev, g.queue, g.bb_w, g.bb_h, why)) return -1;
            s_fsr3.on = 1; s_fsr3.user_off = 0; s_fsr3.was_enabled = 0; s_fsr3.have = 0; s_fsr3.have_prev = 0;
            s_fsr3.fl_us = 0; s_fsr3.fl_n = 0; s_fsr3.fl_low = 0; s_fsr3.below = 0;
            fprintf(stderr, "[fsr3] frame generation switched ON at frame %u\n", g_ld_frames);
        }
        return 1;
    }
    if (s_fsr3.on) {   /* "off" / "fsr1": no generation (the resources stay for the next switch-on) */
        s_fsr3.on = 0; s_fsr3.user_off = 1; s_fsr3.have = 0; s_fsr3.have_prev = 0;
        ps5_d3d12_fg_next(NULL);
        fprintf(stderr, "[fsr3] frame generation switched OFF at frame %u\n", g_ld_frames);
    }
    if (!strcmp(val, "fsr1")) {
        if (s_ps5up.fsr1_moot) { s_ps5up.fsr1_sel = 1; return 1; }   /* v00.94: the same picture as "off" here */
        if (!s_ps5up.fsr1_bb) {
            *why = "FSR 1 needs the screen-size buffers made at start: used after a restart.";
            return 0;
        }
        s_ps5up.fsr1_live = 1;
        return 1;
    }
    if (!strcmp(val, "off")) { s_ps5up.fsr1_live = 0; s_ps5up.fsr1_sel = 0; return 1; }
    *why = "Unknown upscaler option.";
    return -1;
}
/* From any thread (a lab command, say): asked for, done at the next frame's end (ps5_upscaler_frame). */
int rsx_upscaler_request(const char* val)
{
    const long r = !val ? 0 : !strcmp(val, "off") ? 1 : !strcmp(val, "fsr1") ? 2 : !strcmp(val, "fsr3fg") ? 3
                 : !strcmp(val, "fsr3fg3") ? 4 : 0;
    if (!r) return 0;
    __atomic_store_n(&s_ps5up.req, r, __ATOMIC_RELEASE);
    return 1;
}
const char* rsx_upscaler_get(void) { return ld_upscaler_get(); }
/* v00.94: the panel's line for the option running, in place of its table text (NULL: the table's). The menu
 * uses it when LD_UPSCALER_NOTE is defined. */
#define LD_UPSCALER_NOTE 1
static __attribute__((unused)) const char* ld_upscaler_note(void)
{
    if (s_ps5up.fsr1_moot && !(s_fsr3.on && !s_fsr3.user_off))
        return "Nothing to enlarge: the game renders at the screen's size. Sharpening only (Image page).";
    return NULL;
}
/* ld_present, before frame generation's look at the frame: a request from another thread. */
static void ps5_upscaler_frame(void)
{
    const long r = __atomic_exchange_n(&s_ps5up.req, 0, __ATOMIC_ACQ_REL);
    if (!r) return;
    const char* why = "";
    const char* v = r == 1 ? "off" : r == 2 ? "fsr1" : r == 4 ? "fsr3fg3" : "fsr3fg";
    const int k = ld_upscaler_set(v, &why);
    fprintf(stderr, "[upscaler] %s: %s%s%s\n", v, k > 0 ? "live now" : k == 0 ? "at the next start" : "not possible now",
            why[0] ? ": " : "", why);
}
#endif
