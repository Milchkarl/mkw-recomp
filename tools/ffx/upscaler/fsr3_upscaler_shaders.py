#!/usr/bin/env python3
"""FSR 3.1 upscaler shaders of the vendored FidelityFX SDK -> third_party/FidelityFX/spirv/ffx_fsr3upscaler_vk.h.

The SDK ships its Vulkan shaders as GLSL and builds the permutation headers with FidelityFX_SC (Windows only), which
also records each shader's resource bindings by name. This does the same for the permutations the runtime uses
(runtime/gfx/vk/exec/vk_tmp_fsr3_sdk.cpp): SDR input, low-resolution motion vectors without jitter, depth not
inverted, the reference Lanczos, 32-bit and 16-bit floats, and the accumulate pass without and with sharpening
(FFX_FSR3UPSCALER_PASS_ACCUMULATE / _SHARPEN). glslangValidator compiles; a small SPIR-V reader below collects the
descriptor bindings the entry point uses, in the layout of the SDK's FfxShaderBlob.

    python3 tools/ffx/upscaler/fsr3_upscaler_shaders.py [--sdk DIR] [--out HEADER] [--glslang PATH] [--check]

Defaults: --sdk third_party/FidelityFX/sdk, --out third_party/FidelityFX/spirv/ffx_fsr3upscaler_vk.h,
--glslang glslangValidator. --check writes nothing and fails when the output differs from the committed header.
The committed header reproduces byte for byte with glslangValidator 16.6.0 (see third_party/FidelityFX/README.md).
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = 'tools/ffx/upscaler/fsr3_upscaler_shaders.py'

# FfxFsr3UpscalerPass order: (shader file stem, FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING); None for the pass that has
# no shader in 3.1 (the deprecated TCR pass), an empty blob.
PASSES = [('prepare_inputs_pass', 0), ('luma_pyramid_pass', 0), ('shading_change_pyramid_pass', 0),
          ('shading_change_pass', 0), ('prepare_reactivity_pass', 0), ('luma_instability_pass', 0),
          ('accumulate_pass', 0), ('accumulate_pass', 1), ('rcas_pass', 0), ('debug_view_pass', 0),
          ('autogen_reactive_pass', 0), None]
OPTIONS = {
    'UPSAMPLE_SAMPLERS_USE_DATA_HALF': 0,
    'ACCUMULATE_SAMPLERS_USE_DATA_HALF': 0,
    'REPROJECT_SAMPLERS_USE_DATA_HALF': 1,
    'POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF': 0,
    'UPSAMPLE_USE_LANCZOS_TYPE': 2,
    'REPROJECT_USE_LANCZOS_TYPE': 2,
    'REPROJECT_CATMULL_ROM_5': 1,
    'HDR_COLOR_INPUT': 0,
    'LOW_RESOLUTION_MOTION_VECTORS': 1,
    'JITTERED_MOTION_VECTORS': 0,
    'INVERTED_DEPTH': 0,
}
# FfxShaderBlob's resource kinds, in its field order
KINDS = ('cb', 'srv_tex', 'uav_tex', 'srv_buf', 'uav_buf', 'sampler')


class Spirv:
    """The parts of a SPIR-V module that tell which descriptors the entry point uses and how."""

    def __init__(self, blob):
        self.words = struct.unpack('<%dI' % (len(blob) // 4), blob)
        self.names, self.decorations, self.member_decorations = {}, {}, {}
        self.types, self.constants, self.pointee, self.variables, self.interface = {}, {}, {}, [], set()
        pos = 5   # after the header
        while pos < len(self.words):
            opcode, count = self.words[pos] & 0xffff, self.words[pos] >> 16
            self._instruction(opcode, self.words[pos + 1:pos + count])
            pos += count

    @staticmethod
    def _string(operands):
        raw = struct.pack('<%dI' % len(operands), *operands)
        return raw[:raw.index(b'\0')].decode()

    def _instruction(self, op, a):
        if op == 5:      # OpName
            self.names[a[0]] = self._string(a[1:])
        elif op == 15:   # OpEntryPoint: model, id, name, interface ids
            name = self._string(a[2:])
            self.interface.update(a[2 + (len(name.encode()) + 4) // 4:])
        elif op == 71:   # OpDecorate
            self.decorations.setdefault(a[0], {})[a[1]] = a[2] if len(a) > 2 else True
        elif op == 72:   # OpMemberDecorate
            self.member_decorations.setdefault(a[0], {}).setdefault(a[1], set()).add(a[2])
        elif op == 43:   # OpConstant
            self.constants[a[1]] = a[2]
        elif op in (25, 26, 28, 29, 30):   # OpTypeImage, Sampler, Array, RuntimeArray, Struct
            self.types[a[0]] = (op, a[1:])
        elif op == 32:   # OpTypePointer
            self.pointee[a[0]] = a[2]
        elif op == 59:   # OpVariable: result type, id, storage class
            self.variables.append((a[1], a[0], a[2]))

    def resources(self):
        """{kind: [(name, binding, count, set)]}, each kind sorted by binding"""
        out = {k: [] for k in KINDS}
        for var, ptr_type, storage in self.variables:
            deco = self.decorations.get(var, {})
            if var not in self.interface or 33 not in deco:   # 33: Binding
                continue
            t, count = self.pointee[ptr_type], 1
            while self.types.get(t, (None,))[0] == 28:   # arrays of resources: one binding, count elements
                elem, length = self.types[t][1][0], self.types[t][1][1]
                count *= self.constants[length]
                t = elem
            op, args = self.types[t]
            name = self.names.get(var) or self.names.get(t)
            if op == 30:   # a block: uniform (constant buffer) or storage buffer
                members = self.member_decorations.get(t, {})
                read_only = len(members) == len(args) and all(24 in m for m in members.values())   # 24: NonWritable
                if storage == 2 and 2 in self.decorations.get(t, {}):   # Uniform storage, Block decoration
                    kind = 'cb'
                else:
                    kind = 'srv_buf' if read_only else 'uav_buf'
            elif op == 25:
                kind = 'uav_tex' if args[5] == 2 else 'srv_tex'   # Sampled 2: a storage image
            elif op == 26:
                kind = 'sampler'
            else:
                sys.exit('%s: unknown resource type' % name)
            out[kind].append((name, deco[33], count, deco.get(34, 0)))   # 34: DescriptorSet
        for k in KINDS:
            out[k].sort(key=lambda r: r[1])
        return out


def compile_pass(glslang, sdk, stem, sharpen, half):
    gpu = os.path.join(sdk, 'include', 'FidelityFX', 'gpu')
    src = os.path.join(sdk, 'src', 'backends', 'vk', 'shaders', 'fsr3upscaler', 'ffx_fsr3upscaler_%s.glsl' % stem)
    defs = ['-DFFX_FSR3UPSCALER_OPTION_%s=%d' % kv for kv in OPTIONS.items()]
    defs.append('-DFFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING=%d' % sharpen)
    with tempfile.TemporaryDirectory() as tmp:
        spv = os.path.join(tmp, 'pass.spv')
        cmd = [glslang, '-V', '--target-env', 'vulkan1.2', '-S', 'comp', '-Os', '-DFFX_GLSL=1', '-DFFX_GPU=1',
               '-DFFX_HALF=%d' % half] + defs + ['-I' + gpu, '-I' + os.path.join(gpu, 'fsr3upscaler'), '-o', spv, src]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode:
            sys.exit('%s\n%s%s' % (' '.join(cmd), res.stdout, res.stderr))
        with open(spv, 'rb') as f:
            return f.read()


def blob_initializer(cname, res):
    """one FfxShaderBlob: data, size, the six counts (and the acceleration structures' 0), then per kind its
    names / bindings / counts / spaces arrays, then the acceleration structures' four (unused)"""
    fields = ['(const uint8_t *)%s_spv' % cname, 'sizeof %s_spv' % cname]
    fields += [str(len(res[k])) for k in KINDS] + ['0']
    for k in KINDS:
        if res[k]:
            fields += ['%s_%s_%s' % (cname, k, f) for f in ('names', 'bind', 'count', 'space')]
        else:
            fields += ['0'] * 4
    fields += ['0'] * 4
    return '    {' + ', '.join(fields) + '},'


def generate(sdk, glslang):
    lines = ['// Generated by %s from the AMD FidelityFX SDK (MIT, see third_party/FidelityFX/LICENSE.txt).' % SCRIPT,
             '// Do not edit.', '#pragma once', '#include <stdint.h>', '']
    table = []
    for half in (0, 1):
        row = []
        for entry in PASSES:
            if entry is None:
                row.append('    {},')
                continue
            stem, sharpen = entry
            cname = 'fu%d_%s_%d' % (half, stem, sharpen)
            spv = compile_pass(glslang, sdk, stem, sharpen, half)
            res = Spirv(spv).resources()
            words = struct.unpack('<%dI' % (len(spv) // 4), spv)
            lines.append('static const uint32_t %s_spv[%d] = {' % (cname, len(words)))
            lines += ['    ' + ','.join('0x%x' % w for w in words[i:i + 12]) + ',' for i in range(0, len(words), 12)]
            lines.append('};')
            for k in KINDS:
                if not res[k]:
                    continue
                names = ', '.join('"%s"' % r[0] for r in res[k])
                lines.append('static const char *%s_%s_names[] = {%s};' % (cname, k, names))
                for field, idx in (('bind', 1), ('count', 2), ('space', 3)):
                    values = ', '.join(str(r[idx]) for r in res[k])
                    lines.append('static const uint32_t %s_%s_%s[] = {%s};' % (cname, k, field, values))
            lines.append('')
            row.append(blob_initializer(cname, res))
        table.append(row)
    lines.append('// [16-bit floats][FfxFsr3UpscalerPass] (an empty blob: no shader)')
    lines.append('static const FfxShaderBlob ffx_fu_blobs[2][%d] = {' % len(PASSES))
    for row in table:
        lines += [' {'] + row + [' },']
    lines.append('};')
    return '\n'.join(lines) + '\n'


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--sdk', default=os.path.join(ROOT, 'third_party', 'FidelityFX', 'sdk'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'third_party', 'FidelityFX', 'spirv', 'ffx_fsr3upscaler_vk.h'))
    ap.add_argument('--glslang', default='glslangValidator')
    ap.add_argument('--check', action='store_true', help='compare with --out instead of writing it')
    args = ap.parse_args()
    text = generate(args.sdk, args.glslang)
    if args.check:
        with open(args.out, newline='') as f:
            same = f.read() == text
        print('%s: %s' % (args.out, 'reproduced byte for byte' if same else 'DIFFERS'))
        sys.exit(0 if same else 1)
    with open(args.out, 'w', newline='\n') as f:
        f.write(text)
    print('%s: %d KB' % (args.out, len(text) // 1024))


if __name__ == '__main__':
    main()
