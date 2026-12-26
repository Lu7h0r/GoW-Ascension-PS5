#!/usr/bin/env python3
"""The SPIR-V shader blobs of AMD FidelityFX frame interpolation, optical flow and the FSR 3 upscaler (FidelityFX SDK
2.4.0) for the PS5's Vulkan backend, in the layout the SDK's *_shaderblobs.cpp include: <pass>_permutations.h (+ the _wave64, _16bit and
_wave64_16bit names, which alias the plain ones: on Vulkan the SDK reports shader model 5.1, so wave64 permutations are
never asked for, and its shader-blob lookups ignore the 16-bit flag).

AMD builds these headers with its own shader compiler tool, which the SDK's source drop does not contain. This script
does the same job with Microsoft's DirectX Shader Compiler (the Vulkan SDK's dxc, SPIR-V back end) and a small SPIR-V
reader for the resource reflection the VK backend lays its descriptor sets out from:
    register  t<n> -> binding n        (SRV textures, structured buffers)
              u<n> -> binding 100 + n  (UAVs)
              b<n> -> binding 200 + n  (constant buffers)
              s<n> -> binding 320 + n  (samplers: the backend's SAMPLER_BINDING_SHIFT)
Every option combination of each pass is compiled (identical SPIR-V is kept once).

The shaders are AMD's (framegeneration/fsr3/internal/shaders/*.hlsl, upscalers/fsr3/internal/shaders/*.hlsl and the
headers they include, MIT: see the
notice in each file and licenses/FidelityFX-MIT.md); the generated headers are their compiled form.

usage (WSL): python3 gen_ffx_spirv.py [--dxc PATH] [--only NAME-PART]   (default dxc: the Windows Vulkan SDK's
dxc.exe through WSL; --only: the passes whose name contains it, e.g. fsr3upscaler)
Writes ps5/spirv/*.h beside this script. Our own script."""
import argparse
import concurrent.futures
import hashlib
import itertools
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FFX = os.path.dirname(HERE)
SHADERS = os.path.join(FFX, "framegeneration/fsr3/internal/shaders")
INCLUDE = os.path.join(FFX, "framegeneration/fsr3/include/gpu")
OUT = os.path.join(HERE, "spirv")
UP_SHADERS = os.path.join(FFX, "upscalers/fsr3/internal/shaders")
UP_INCLUDE = os.path.join(FFX, "upscalers/fsr3/include/gpu")

FI_OPTS = ["FFX_FRAMEINTERPOLATION_OPTION_LOW_RES_MOTION_VECTORS",
           "FFX_FRAMEINTERPOLATION_OPTION_JITTER_MOTION_VECTORS",
           "FFX_FRAMEINTERPOLATION_OPTION_INVERTED_DEPTH"]
OF_OPTS = ["FFX_OPTICALFLOW_OPTION_HDR_COLOR_INPUT"]
# the order of the SDK's POPULATE_PERMUTATION_KEY (upscalers/fsr3/internal/ffx_fsr3upscaler_shaderblobs.cpp)
UP_OPTS = ["FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE",
           "FFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT",
           "FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS",
           "FFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS",
           "FFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH",
           "FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING"]
PASSES = [(p, FI_OPTS, SHADERS, INCLUDE) for p in [
    "ffx_frameinterpolation_reconstruct_and_dilate_pass",
    "ffx_frameinterpolation_setup_pass",
    "ffx_frameinterpolation_reconstruct_previous_depth_pass",
    "ffx_frameinterpolation_game_motion_vector_field_pass",
    "ffx_frameinterpolation_optical_flow_vector_field_pass",
    "ffx_frameinterpolation_disocclusion_mask_pass",
    "ffx_frameinterpolation_pass",
    "ffx_frameinterpolation_compute_inpainting_pyramid_pass",
    "ffx_frameinterpolation_inpainting_pass",
    "ffx_frameinterpolation_compute_game_vector_field_inpainting_pyramid_pass",
    "ffx_frameinterpolation_debug_view_pass",
]] + [(p, OF_OPTS, SHADERS, INCLUDE) for p in [
    "ffx_opticalflow_prepare_luma_pass",
    "ffx_opticalflow_compute_luminance_pyramid_pass",
    "ffx_opticalflow_generate_scd_histogram_pass",
    "ffx_opticalflow_compute_scd_divergence_pass",
    "ffx_opticalflow_compute_optical_flow_advanced_pass_v5",
    "ffx_opticalflow_filter_optical_flow_pass_v5",
    "ffx_opticalflow_scale_optical_flow_advanced_pass_v5",
]] + [(p, UP_OPTS, UP_SHADERS, UP_INCLUDE) for p in [
    "ffx_fsr3upscaler_prepare_inputs_pass",
    "ffx_fsr3upscaler_luma_pyramid_pass",
    "ffx_fsr3upscaler_shading_change_pyramid_pass",
    "ffx_fsr3upscaler_shading_change_pass",
    "ffx_fsr3upscaler_prepare_reactivity_pass",
    "ffx_fsr3upscaler_luma_instability_pass",
    "ffx_fsr3upscaler_accumulate_pass",
    "ffx_fsr3upscaler_rcas_pass",
    "ffx_fsr3upscaler_autogen_reactive_pass",
    "ffx_fsr3upscaler_debug_view_pass",
]]
SHIFT = {"t": 0, "u": 100, "b": 200, "s": 320}
BASE_DEFINES = ["FFX_GPU=1", "FFX_HLSL=1", "FFX_HLSL_SM=62", "FFX_HALF=0"]
DXC_ARGS = ["-T", "cs_6_2", "-E", "CS", "-spirv", "-fspv-target-env=vulkan1.1", "-O3",
            "-fvk-t-shift", "0", "0", "-fvk-u-shift", "100", "0", "-fvk-b-shift", "200", "0",
            "-fvk-s-shift", "320", "0"]


def winpath(p, exe):
    if exe.lower().endswith(".exe"):
        return subprocess.check_output(["wslpath", "-w", p]).decode().strip()
    return p


def compile_pass(dxc, name, defines, tmp, shaders=SHADERS, include=INCLUDE):
    out = os.path.join(tmp, "%s_%s.spv" % (name, hashlib.sha1(" ".join(defines).encode()).hexdigest()[:12]))
    cmd = [dxc] + DXC_ARGS + ["-I", winpath(include, dxc), "-Fo", winpath(out, dxc)]
    for d in BASE_DEFINES + defines:
        cmd += ["-D", d]
    cmd.append(name + ".hlsl")
    r = subprocess.run(cmd, cwd=shaders, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode != 0 or not os.path.exists(out):
        sys.exit("dxc failed for %s %s:\n%s" % (name, defines, r.stdout.decode(errors="replace")))
    data = open(out, "rb").read()
    os.remove(out)
    return data


def reflect(spv):
    """The module's descriptor-bound variables: [(name, binding, kind)], kind 'image' / 'sampler' / 'buffer'."""
    w = struct.unpack("<%dI" % (len(spv) // 4), spv)
    assert w[0] == 0x07230203, "not SPIR-V"
    names, binding, dset, types, ptr, var = {}, {}, {}, {}, {}, {}
    i = 5
    while i < len(w):
        op, n = w[i] & 0xFFFF, w[i] >> 16
        a = w[i + 1:i + n]
        if op == 5:   # OpName
            names[a[0]] = bytes(struct.pack("<%dI" % (n - 2), *a[1:])).split(b"\0")[0].decode()
        elif op == 71:   # OpDecorate
            if a[1] == 33: binding[a[0]] = a[2]
            elif a[1] == 34: dset[a[0]] = a[2]
        elif op in (25, 27):   # OpTypeImage, OpTypeSampledImage
            types[a[0]] = ("image",)
        elif op == 26:   # OpTypeSampler
            types[a[0]] = ("sampler",)
        elif op == 30:   # OpTypeStruct
            types[a[0]] = ("struct",)
        elif op in (28, 29):   # OpTypeArray, OpTypeRuntimeArray
            types[a[0]] = ("array", a[1])
        elif op == 32:   # OpTypePointer
            ptr[a[0]] = a[2]
        elif op == 59:   # OpVariable
            var[a[1]] = a[0]
        i += n
    res = []
    for v, t in var.items():
        if v not in binding:
            continue
        pt = ptr.get(t)
        kind = types.get(pt, ("?",))
        count = 1
        while kind[0] == "array":
            kind = types.get(kind[1], ("?",))
        k = {"image": "image", "sampler": "sampler", "struct": "buffer"}.get(kind[0])
        if not k:
            sys.exit("unknown resource type for %s" % names.get(v))
        assert dset.get(v, 0) == 0
        res.append((names.get(v, "v%d" % v), binding[v], k, count))
    return sorted(res, key=lambda r: r[1])


def classify(res):
    """FFX's categories: cbv, srvTexture, uavTexture, srvBuffer, uavBuffer, sampler -> [(name, binding, count)]"""
    cat = {c: [] for c in ("cbv", "srvTexture", "uavTexture", "srvBuffer", "uavBuffer", "sampler")}
    for name, b, k, count in res:
        if b >= SHIFT["s"]: c = "sampler"
        elif b >= SHIFT["b"]:
            c = "cbv"
            if name.startswith("type."): name = name[5:]
        elif b >= SHIFT["u"]: c = "uavBuffer" if k == "buffer" else "uavTexture"
        else: c = "srvBuffer" if k == "buffer" else "srvTexture"
        cat[c].append((name, b, count))
    return cat


FIELDS = [("cbv", "numConstantBuffers", "constantBuffer"), ("srvTexture", "numSRVTextures", "srvTexture"),
          ("uavTexture", "numUAVTextures", "uavTexture"), ("srvBuffer", "numSRVBuffers", "srvBuffer"),
          ("uavBuffer", "numUAVBuffers", "uavBuffer"), ("sampler", "numSamplers", "sampler")]
NOTICE = """// Generated by ps3kit/libs/video/third_party/ffx/ps5/gen_ffx_spirv.py: SPIR-V compiled with Microsoft's DXC from
// AMD's %s.hlsl (AMD FidelityFX SDK 2.4.0, %s) and the headers it includes.
// Those sources are Copyright (C) Advanced Micro Devices, Inc., under the MIT licence their headers carry (see
// licenses/FidelityFX-MIT.md): Permission is hereby granted, free of charge, to any person obtaining a copy of this
// software and associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following
// conditions: The above copyright notice and this permission notice shall be included in all copies or substantial
// portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
// INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
// SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
// Do not edit: run the script again.
"""


def emit(name, opts, variants, table, where="framegeneration/fsr3/internal/shaders"):
    o = [NOTICE % (name, where), "#pragma once", "#include <stdint.h>", ""]
    o.append("typedef union %s_PermutationKey {" % name)
    o.append("    struct {")
    for opt in opts:
        o.append("        uint32_t %s : 1;" % opt)
    o.append("    };")
    o.append("    uint32_t index;")
    o.append("} %s_PermutationKey;" % name)
    o.append("")
    o.append("typedef struct %s_PermutationInfo {" % name)
    o.append("    const uint32_t       blobSize;")
    o.append("    const unsigned char* blobData;")
    o.append("    const char*          entryName;")
    for _, n, _p in FIELDS:
        o.append("    const uint32_t  %s;" % n)
    o.append("    const uint32_t  numRTAccelerationStructures;")
    for _, _n, p in FIELDS + [(None, None, "rtAccelerationStructure")]:
        o.append("    const char**    %sNames;" % p)
        o.append("    const uint32_t* %sBindings;" % p)
        o.append("    const uint32_t* %sCounts;" % p)
        o.append("    const uint32_t* %sSpaces;" % p)
    o.append("} %s_PermutationInfo;" % name)
    o.append("")
    infos = []
    for vi, (spv, cat) in enumerate(variants):
        tag = "g_%s_v%d" % (name, vi)
        words = struct.unpack("<%dI" % (len(spv) // 4), spv)
        o.append("static const uint32_t %s_code[%d] = {" % (tag, len(words)))
        for k in range(0, len(words), 12):
            o.append("    " + ", ".join("0x%08x" % x for x in words[k:k + 12]) + ",")
        o.append("};")
        refs = {}
        for c, _n, p in FIELDS:
            items = cat[c]
            if not items:
                refs[p] = ("nullptr", "nullptr", "nullptr", "nullptr")
                continue
            o.append("static const char* %s_%sNames[] = { %s };" % (tag, p, ", ".join('"%s"' % it[0] for it in items)))
            o.append("static const uint32_t %s_%sBindings[] = { %s };" % (tag, p, ", ".join(str(it[1]) for it in items)))
            o.append("static const uint32_t %s_%sCounts[] = { %s };" % (tag, p, ", ".join(str(it[2]) for it in items)))
            o.append("static const uint32_t %s_%sSpaces[] = { %s };" % (tag, p, ", ".join("0" for _ in items)))
            refs[p] = tuple("%s_%s%s" % (tag, p, s) for s in ("Names", "Bindings", "Counts", "Spaces"))
        counts = ", ".join(str(len(cat[c])) for c, _n, _p in FIELDS)
        arrays = ", ".join(", ".join(refs[p]) for _c, _n, p in FIELDS)
        infos.append("    { %d, (const unsigned char*)%s_code, \"CS\", %s, 0, %s, nullptr, nullptr, nullptr, nullptr },"
                     % (len(spv), tag, counts, arrays))
    o.append("")
    o.append("static const int32_t g_%s_IndirectionTable[] = { %s };" % (name, ", ".join(str(t) for t in table)))
    o.append("static const %s_PermutationInfo g_%s_PermutationInfo[] = {" % (name, name))
    o += infos
    o.append("};")
    return "\n".join(o) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dxc", default=os.environ.get("FFX_DXC", "/mnt/c/VulkanSDK/1.4.363.0/Bin/dxc.exe"))
    ap.add_argument("--only", default="", help="only the passes whose name contains this")
    ap.add_argument("--jobs", type=int, default=8, help="compiles at once")
    args = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    total = 0
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        for name, opts, shaders, include in PASSES:
            if args.only not in name:
                continue
            variants, seen, table = [], {}, []
            combos = list(itertools.product((0, 1), repeat=len(opts)))
            # index: the first option is bit 0 (the key's first bit-field)
            defs = [["%s=%d" % (opt, b) for opt, b in zip(opts, bits)] for bits in combos]
            with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as ex:
                spvs = list(ex.map(lambda d: compile_pass(args.dxc, name, d, tmp, shaders, include), defs))
            for bits, spv in zip(combos, spvs):
                h = hashlib.sha1(spv).hexdigest()
                if h not in seen:
                    seen[h] = len(variants)
                    variants.append((spv, classify(reflect(spv))))
                table.append((sum(b << i for i, b in enumerate(bits)), seen[h]))
            ordered = [v for _, v in sorted(table)]
            text = emit(name, opts, variants, ordered, os.path.relpath(shaders, FFX))
            with open(os.path.join(OUT, name + "_permutations.h"), "w") as f:
                f.write(text)
            for suffix in ("_wave64", "_16bit", "_wave64_16bit"):
                with open(os.path.join(OUT, name + suffix + "_permutations.h"), "w") as f:
                    f.write("// Generated by gen_ffx_spirv.py: the PS5 build has one SPIR-V set per pass (see %s_permutations.h).\n"
                            "#pragma once\n#include \"%s_permutations.h\"\n"
                            "#define g_%s%s_IndirectionTable g_%s_IndirectionTable\n"
                            "#define g_%s%s_PermutationInfo g_%s_PermutationInfo\n"
                            % (name, name, name, suffix, name, name, suffix, name))
            size = sum(len(v[0]) for v in variants)
            total += size
            print("%-72s %d variants, %6d bytes of SPIR-V; %s" % (name, len(variants), size,
                  " ".join("%s:%d" % (c, len(variants[0][1][c])) for c in variants[0][1])))
    print("total %d bytes of SPIR-V" % total)


if __name__ == "__main__":
    main()
