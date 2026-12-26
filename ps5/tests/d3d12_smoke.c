// D3D12 smoke test for the PS5 (ps5/gpu/ps5_d3d12.c on vkd3d 2.1 on RADV): what God of War: Ascension's renderer
// needs from the stack, checked with exact readbacks.
//   1. D3D12CreateDevice, a direct queue, a command list, a fence.
//   2. Compute: an HLSL compute shader (vkd3d's HLSL compiler, on the console) writes 256 words through a root UAV;
//      read back and compared.
//   3. Graphics: an HLSL vertex + pixel shader draw a triangle into a 256x256 target cleared red; the centre texel
//      must be green, a corner red.
//   4. The swap chain on the TV: 360 frames (6 s at 60 Hz) cleared to a moving colour with the triangle over it,
//      Present(1): the frame rate must follow the display.
//   5. Then the screen stays green (all passed) or red (something failed) until the title is closed.
// Every line goes to /app0/d3d12-smoke.txt (beside eboot.bin), stderr and klog.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <vkd3d.h>
#include <vkd3d_d3dcommon.h>
#include <vkd3d_dxgi1_4.h>

#include "ps5_d3d12.h"

int sceKernelDebugOutText(int channel, const char* text);
HRESULT __stdcall CreateDXGIFactory2(UINT flags, REFIID iid, void** factory);   // ps5_d3d12.c (vkd3d declares none)
HRESULT vkd3d_utils_D3DCompile(const void* data, SIZE_T size, const char* filename, const D3D_SHADER_MACRO* macros,
                               ID3DInclude* include, const char* entry, const char* profile, UINT flags,
                               UINT effect_flags, ID3DBlob** shader, ID3DBlob** errors);

static FILE* s_results;
static int s_passed, s_failed;

static void report(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void report(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[d3d12-smoke] %s\n", line);
    char k[560];
    snprintf(k, sizeof k, "[d3d12-smoke] %s\n", line);
    sceKernelDebugOutText(0, k);
    if (s_results) {
        fprintf(s_results, "%s\n", line);
        fflush(s_results);
    }
}

static int check(int ok, const char* what) {
    report("%s %s", ok ? "PASS" : "FAIL", what);
    if (ok) s_passed++; else s_failed++;
    return ok;
}

static void layer_log(const char* line) { report("layer: %s", line); }

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static ID3D12Device* s_device;
static ID3D12CommandQueue* s_queue;
static ID3D12CommandAllocator* s_alloc;
static ID3D12GraphicsCommandList* s_list;
static ID3D12Fence* s_fence;
static UINT64 s_fence_value;

// Submits the list and waits for the GPU (5 s at most): 1 done.
static int run_list(void) {
    s_list->lpVtbl->Close(s_list);
    ID3D12CommandList* lists[] = {(ID3D12CommandList*)s_list};
    s_queue->lpVtbl->ExecuteCommandLists(s_queue, 1, lists);
    const UINT64 value = ++s_fence_value;
    s_queue->lpVtbl->Signal(s_queue, s_fence, value);
    const double give_up = now_s() + 5.0;
    while (s_fence->lpVtbl->GetCompletedValue(s_fence) < value) {
        if (now_s() > give_up) return 0;
        usleep(100);
    }
    s_alloc->lpVtbl->Reset(s_alloc);
    s_list->lpVtbl->Reset(s_list, s_alloc, NULL);
    return 1;
}

static ID3DBlob* compile(const char* what, const char* source, const char* profile) {
    ID3DBlob* blob = NULL;
    ID3DBlob* errors = NULL;
    const double t0 = now_s();
    const HRESULT hr = vkd3d_utils_D3DCompile(source, strlen(source), what, NULL, NULL, "main", profile, 0, 0, &blob,
                                              &errors);
    char line[200];
    snprintf(line, sizeof line, "%s: HLSL %s compiles on the console (%.0f ms)", what, profile, (now_s() - t0) * 1000.0);
    check(SUCCEEDED(hr) && blob, line);
    if (errors) {
        report("  %.*s", (int)errors->lpVtbl->GetBufferSize(errors), (const char*)errors->lpVtbl->GetBufferPointer(errors));
        errors->lpVtbl->Release(errors);
    }
    return SUCCEEDED(hr) ? blob : NULL;
}

static ID3D12RootSignature* root_signature(const D3D12_ROOT_SIGNATURE_DESC* desc, const char* what) {
    ID3DBlob* blob = NULL;
    ID3DBlob* errors = NULL;
    ID3D12RootSignature* rs = NULL;
    HRESULT hr = D3D12SerializeRootSignature(desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &errors);
    if (SUCCEEDED(hr))
        hr = s_device->lpVtbl->CreateRootSignature(s_device, 0, blob->lpVtbl->GetBufferPointer(blob),
                                                   blob->lpVtbl->GetBufferSize(blob), &IID_ID3D12RootSignature, (void**)&rs);
    char line[160];
    snprintf(line, sizeof line, "%s: root signature (hr %#x)", what, (unsigned)hr);
    check(SUCCEEDED(hr), line);
    if (blob) blob->lpVtbl->Release(blob);
    if (errors) errors->lpVtbl->Release(errors);
    return rs;
}

static ID3D12Resource* buffer(UINT64 size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES props;
    memset(&props, 0, sizeof props);
    props.Type = heap;
    D3D12_RESOURCE_DESC desc;
    memset(&desc, 0, sizeof desc);
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = flags;
    ID3D12Resource* r = NULL;
    s_device->lpVtbl->CreateCommittedResource(s_device, &props, D3D12_HEAP_FLAG_NONE, &desc, state, NULL,
                                              &IID_ID3D12Resource, (void**)&r);
    return r;
}

static void barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof b);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    s_list->lpVtbl->ResourceBarrier(s_list, 1, &b);
}

static const char kCompute[] =
    "RWByteAddressBuffer output : register(u0);\n"
    "[numthreads(64, 1, 1)]\n"
    "void main(uint3 id : SV_DispatchThreadID)\n"
    "{\n"
    "    output.Store(id.x * 4, id.x * 3 + 1);\n"
    "}\n";

static const char kVertex[] =
    "float4 main(uint id : SV_VertexID) : SV_Position\n"
    "{\n"
    "    float x = (id == 0) ? -0.5 : ((id == 1) ? 0.0 : 0.5);\n"
    "    float y = (id == 1) ? 0.5 : -0.5;\n"
    "    return float4(x, y, 0.0, 1.0);\n"
    "}\n";

static const char kPixel[] =
    "float4 main() : SV_Target\n"
    "{\n"
    "    return float4(0.0, 1.0, 0.0, 1.0);\n"
    "}\n";

static void test_compute(void) {
    ID3DBlob* cs = compile("compute", kCompute, "cs_5_0");
    if (!cs) return;
    D3D12_ROOT_PARAMETER param;
    memset(&param, 0, sizeof param);
    param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    param.Descriptor.ShaderRegister = 0;
    param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rs_desc;
    memset(&rs_desc, 0, sizeof rs_desc);
    rs_desc.NumParameters = 1;
    rs_desc.pParameters = &param;
    ID3D12RootSignature* rs = root_signature(&rs_desc, "compute");
    if (!rs) return;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pso_desc;
    memset(&pso_desc, 0, sizeof pso_desc);
    pso_desc.pRootSignature = rs;
    pso_desc.CS.pShaderBytecode = cs->lpVtbl->GetBufferPointer(cs);
    pso_desc.CS.BytecodeLength = cs->lpVtbl->GetBufferSize(cs);
    ID3D12PipelineState* pso = NULL;
    const double t0 = now_s();
    HRESULT hr = s_device->lpVtbl->CreateComputePipelineState(s_device, &pso_desc, &IID_ID3D12PipelineState, (void**)&pso);
    char line[160];
    snprintf(line, sizeof line, "compute: pipeline (DXBC -> SPIR-V -> ACO) built (%.0f ms, hr %#x)", (now_s() - t0) * 1000.0,
             (unsigned)hr);
    if (!check(SUCCEEDED(hr), line)) return;

    ID3D12Resource* out = buffer(1024, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    ID3D12Resource* back = buffer(1024, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
    if (!check(out && back, "compute: a UAV buffer and a readback buffer")) return;
    s_list->lpVtbl->SetComputeRootSignature(s_list, rs);
    s_list->lpVtbl->SetPipelineState(s_list, pso);
    s_list->lpVtbl->SetComputeRootUnorderedAccessView(s_list, 0, out->lpVtbl->GetGPUVirtualAddress(out));
    s_list->lpVtbl->Dispatch(s_list, 4, 1, 1);
    barrier(out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    s_list->lpVtbl->CopyBufferRegion(s_list, back, 0, out, 0, 1024);
    if (!check(run_list(), "compute: the dispatch completes")) return;
    uint32_t* words = NULL;
    D3D12_RANGE range = {0, 1024};
    hr = back->lpVtbl->Map(back, 0, &range, (void**)&words);
    int wrong = 0;
    for (uint32_t i = 0; SUCCEEDED(hr) && i < 256; i++)
        if (words[i] != i * 3 + 1) {
            if (wrong < 3) report("  word %u = %u (want %u)", i, words[i], i * 3 + 1);
            wrong++;
        }
    if (SUCCEEDED(hr)) back->lpVtbl->Unmap(back, 0, NULL);
    snprintf(line, sizeof line, "compute: 256 words read back exactly (%d wrong)", wrong);
    check(SUCCEEDED(hr) && !wrong, line);
}

static ID3D12RootSignature* s_gfx_rs;
static ID3D12PipelineState* s_gfx_pso;

static int make_triangle_pipeline(void) {
    ID3DBlob* vs = compile("vertex", kVertex, "vs_5_0");
    ID3DBlob* ps = compile("pixel", kPixel, "ps_5_0");
    if (!vs || !ps) return 0;
    D3D12_ROOT_SIGNATURE_DESC rs_desc;
    memset(&rs_desc, 0, sizeof rs_desc);
    s_gfx_rs = root_signature(&rs_desc, "graphics");
    if (!s_gfx_rs) return 0;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d;
    memset(&d, 0, sizeof d);
    d.pRootSignature = s_gfx_rs;
    d.VS.pShaderBytecode = vs->lpVtbl->GetBufferPointer(vs);
    d.VS.BytecodeLength = vs->lpVtbl->GetBufferSize(vs);
    d.PS.pShaderBytecode = ps->lpVtbl->GetBufferPointer(ps);
    d.PS.BytecodeLength = ps->lpVtbl->GetBufferSize(ps);
    d.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    d.SampleMask = 0xffffffffu;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    const double t0 = now_s();
    const HRESULT hr = s_device->lpVtbl->CreateGraphicsPipelineState(s_device, &d, &IID_ID3D12PipelineState,
                                                                     (void**)&s_gfx_pso);
    char line[160];
    snprintf(line, sizeof line, "graphics: pipeline built (%.0f ms, hr %#x)", (now_s() - t0) * 1000.0, (unsigned)hr);
    return check(SUCCEEDED(hr), line);
}

static void draw_triangle(D3D12_CPU_DESCRIPTOR_HANDLE rtv, UINT w, UINT h, const float clear[4]) {
    s_list->lpVtbl->ClearRenderTargetView(s_list, rtv, clear, 0, NULL);
    s_list->lpVtbl->OMSetRenderTargets(s_list, 1, &rtv, FALSE, NULL);
    const D3D12_VIEWPORT vp = {0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f};
    const D3D12_RECT scissor = {0, 0, (LONG)w, (LONG)h};
    s_list->lpVtbl->RSSetViewports(s_list, 1, &vp);
    s_list->lpVtbl->RSSetScissorRects(s_list, 1, &scissor);
    s_list->lpVtbl->SetGraphicsRootSignature(s_list, s_gfx_rs);
    s_list->lpVtbl->SetPipelineState(s_list, s_gfx_pso);
    s_list->lpVtbl->IASetPrimitiveTopology(s_list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s_list->lpVtbl->DrawInstanced(s_list, 3, 1, 0, 0);
}

static ID3D12DescriptorHeap* s_rtv_heap;
static UINT s_rtv_step;

static D3D12_CPU_DESCRIPTOR_HANDLE rtv_handle(UINT i) {
    D3D12_CPU_DESCRIPTOR_HANDLE h;
    s_rtv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(s_rtv_heap, &h);
    h.ptr += (SIZE_T)i * s_rtv_step;
    return h;
}

static void test_triangle(void) {
    D3D12_HEAP_PROPERTIES props;
    memset(&props, 0, sizeof props);
    props.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc;
    memset(&desc, 0, sizeof desc);
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = 256;
    desc.Height = 256;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ID3D12Resource* rt = NULL;
    s_device->lpVtbl->CreateCommittedResource(s_device, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_RENDER_TARGET, NULL, &IID_ID3D12Resource, (void**)&rt);
    ID3D12Resource* back = buffer(256 * 1024, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE,
                                  D3D12_RESOURCE_STATE_COPY_DEST);
    if (!check(rt && back, "graphics: a 256x256 render target and a readback buffer")) return;
    s_device->lpVtbl->CreateRenderTargetView(s_device, rt, NULL, rtv_handle(2));
    const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    draw_triangle(rtv_handle(2), 256, 256, red);
    barrier(rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION dst, src;
    memset(&dst, 0, sizeof dst);
    memset(&src, 0, sizeof src);
    dst.pResource = back;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dst.PlacedFootprint.Footprint.Width = 256;
    dst.PlacedFootprint.Footprint.Height = 256;
    dst.PlacedFootprint.Footprint.Depth = 1;
    dst.PlacedFootprint.Footprint.RowPitch = 1024;
    src.pResource = rt;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;
    s_list->lpVtbl->CopyTextureRegion(s_list, &dst, 0, 0, 0, &src, NULL);
    if (!check(run_list(), "graphics: the draw completes")) return;
    const uint8_t* px = NULL;
    D3D12_RANGE range = {0, 256 * 1024};
    const HRESULT hr = back->lpVtbl->Map(back, 0, &range, (void**)&px);
    if (!check(SUCCEEDED(hr), "graphics: the readback maps")) return;
    const uint8_t* centre = px + 128 * 1024 + 128 * 4;
    const uint8_t* corner = px + 4 * 1024 + 4 * 4;
    char line[200];
    snprintf(line, sizeof line, "graphics: the triangle's centre is green (%02x %02x %02x %02x)", centre[0], centre[1],
             centre[2], centre[3]);
    check(centre[0] == 0x00 && centre[1] == 0xff && centre[2] == 0x00, line);
    snprintf(line, sizeof line, "graphics: a corner keeps the clear colour, red (%02x %02x %02x %02x)", corner[0], corner[1],
             corner[2], corner[3]);
    check(corner[0] == 0xff && corner[1] == 0x00 && corner[2] == 0x00, line);
    long green = 0;
    for (uint32_t i = 0; i < 256 * 256; i++)
        if (px[i * 4 + 1] == 0xff && px[i * 4] == 0x00) green++;
    // (-0.5,-0.5) (0,0.5) (0.5,-0.5) in a 256x256 viewport: base 128, height 128 texels -> 8192
    snprintf(line, sizeof line, "graphics: the triangle covers %ld of 65536 texels (8192 expected)", green);
    check(green > 8000 && green < 8400, line);
    back->lpVtbl->Unmap(back, 0, NULL);
}

static IDXGISwapChain3* s_swap;
static ID3D12Resource* s_back[2];

static int make_swapchain(void) {
    IDXGIFactory4* factory = NULL;
    HRESULT hr = CreateDXGIFactory2(0, &IID_IDXGIFactory4, (void**)&factory);
    if (!check(SUCCEEDED(hr), "swap chain: a DXGI factory")) return 0;
    DXGI_SWAP_CHAIN_DESC1 desc;
    memset(&desc, 0, sizeof desc);
    desc.Width = 1280;
    desc.Height = 720;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain1* sc1 = NULL;
    hr = factory->lpVtbl->CreateSwapChainForHwnd(factory, (IUnknown*)s_queue, NULL, &desc, NULL, NULL, &sc1);
    if (!check(SUCCEEDED(hr) && sc1, "swap chain: 2 back buffers of 1280x720 on the display")) return 0;
    hr = sc1->lpVtbl->QueryInterface(sc1, &IID_IDXGISwapChain3, (void**)&s_swap);
    sc1->lpVtbl->Release(sc1);
    factory->lpVtbl->Release(factory);
    if (!check(SUCCEEDED(hr), "swap chain: IDXGISwapChain3")) return 0;
    for (UINT i = 0; i < 2; i++) {
        hr = s_swap->lpVtbl->GetBuffer(s_swap, i, &IID_ID3D12Resource, (void**)&s_back[i]);
        if (FAILED(hr)) return check(0, "swap chain: GetBuffer");
        s_device->lpVtbl->CreateRenderTargetView(s_device, s_back[i], NULL, rtv_handle(i));
    }
    return 1;
}

// One frame on the TV: the back buffer cleared to `clear`, the triangle over it unless `plain`, presented.
static int frame(const float clear[4], int plain) {
    const UINT i = s_swap->lpVtbl->GetCurrentBackBufferIndex(s_swap);
    barrier(s_back[i], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (plain) s_list->lpVtbl->ClearRenderTargetView(s_list, rtv_handle(i), clear, 0, NULL);
    else draw_triangle(rtv_handle(i), 1280, 720, clear);
    barrier(s_back[i], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    if (!run_list()) return 0;
    return SUCCEEDED(s_swap->lpVtbl->Present(s_swap, 1, 0));
}

int main(void) {
    s_results = fopen("/app0/d3d12-smoke.txt", "w");
    report("D3D12 smoke test starts (vkd3d 2.1 on RADV, ps5_d3d12.c)");
    ps5_d3d12_set_log(layer_log);

    HRESULT hr = D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void**)&s_device);
    if (!check(SUCCEEDED(hr), "D3D12CreateDevice")) goto end;
    D3D12_COMMAND_QUEUE_DESC qdesc;
    memset(&qdesc, 0, sizeof qdesc);
    qdesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr = s_device->lpVtbl->CreateCommandQueue(s_device, &qdesc, &IID_ID3D12CommandQueue, (void**)&s_queue);
    if (!check(SUCCEEDED(hr), "a direct command queue")) goto end;
    hr = s_device->lpVtbl->CreateCommandAllocator(s_device, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                                  (void**)&s_alloc);
    if (SUCCEEDED(hr))
        hr = s_device->lpVtbl->CreateCommandList(s_device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, s_alloc, NULL,
                                                 &IID_ID3D12GraphicsCommandList, (void**)&s_list);
    if (SUCCEEDED(hr)) hr = s_device->lpVtbl->CreateFence(s_device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void**)&s_fence);
    if (!check(SUCCEEDED(hr), "a command allocator, a command list and a fence")) goto end;
    D3D12_DESCRIPTOR_HEAP_DESC hdesc;
    memset(&hdesc, 0, sizeof hdesc);
    hdesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hdesc.NumDescriptors = 3;
    hr = s_device->lpVtbl->CreateDescriptorHeap(s_device, &hdesc, &IID_ID3D12DescriptorHeap, (void**)&s_rtv_heap);
    if (!check(SUCCEEDED(hr), "an RTV descriptor heap")) goto end;
    s_rtv_step = s_device->lpVtbl->GetDescriptorHandleIncrementSize(s_device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    test_compute();
    if (make_triangle_pipeline()) test_triangle();

    if (s_gfx_pso && make_swapchain()) {
        const double t0 = now_s();
        int ok = 1, n = 0;
        for (; n < 360 && ok; n++) {
            const float t = (float)n / 360.0f;
            const float colour[4] = {0.1f + 0.3f * t, 0.1f, 0.4f - 0.3f * t, 1.0f};
            ok = frame(colour, 0);
        }
        const double secs = now_s() - t0;
        char line[200];
        snprintf(line, sizeof line, "swap chain: %d frames presented in %.2f s (%.2f fps; the display paces Present(1))",
                 n, secs, n / secs);
        check(ok && n == 360, line);
        check(n / secs > 50.0 && n / secs < 130.0, "swap chain: the frame rate follows the display");
        ps5_d3d12_present_stats_t stats;
        ps5_d3d12_present_stats(&stats);
        report("present stats: %llu presents, %llu dropped, back %ux%u -> screen %ux%u at %.3f Hz", stats.presents,
               stats.dropped, stats.back_width, stats.back_height, stats.screen_width, stats.screen_height,
               stats.refresh_millihz / 1000.0);
    }

end:
    report("D3D12 smoke test ends: %d passed, %d failed", s_passed, s_failed);
    // the verdict on the TV until the title is closed: green, all passed; red, something failed
    if (s_swap) {
        const float green[4] = {0.0f, 0.6f, 0.1f, 1.0f};
        const float red[4] = {0.7f, 0.0f, 0.0f, 1.0f};
        for (;;)
            if (!frame(s_failed ? red : green, 1)) break;
    }
    for (;;) sleep(1);
    return 0;
}
