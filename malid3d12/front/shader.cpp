/* SPDX-License-Identifier: MIT
 * The runtime hands over a bare shader program and its signatures without names. vkd3d-proton wants a DXBC container: this puts one around the program,
 * with every signature element named "R" and its register * 4 + first column, for several may share one, and system values "S" with their kind before
 * that (a sample index is not the position in the same register). Vertex inputs are matched the same way (CreateElementLayout). */
#include "front.h"

#define TAG(a, b, c, d) ((UINT)(a) | (UINT)(b) << 8 | (UINT)(c) << 16 | (UINT)(d) << 24)

struct Words {
    std::vector<UINT> w;
    void add(UINT v) { w.push_back(v); }
    size_t bytes() const { return w.size() * 4; }
};

static UINT index_of(const D3D12DDIARG_SIGNATURE_ENTRY_0012 &e) { return e.SystemValue << 8 | (e.Register & 63) << 2 | (e.Mask ? __builtin_ctz(e.Mask) : 0); }

/* What the stream output takes, by register and column: the names inside DXIL are the application's. An entry without a register is a gap. */
void shader_stream(Shader *s, const D3D12DDIARG_CREATE_GEOMETRY_SHADER_WITH_STREAM_OUTPUT_0026 *a)
{
    const auto *io = a->CreateShader.IOSignatures.Standard;
    Stream *t = s->stream = new Stream{};
    t->rasterized = a->RasterizedStream;
    t->strides.assign(a->BufferStridesInBytes, a->BufferStridesInBytes + a->NumStrides);
    for (UINT i = 0; i < a->NumEntries; i++) {
        const auto &e = a->pOutputStreamDecl[i];
        D3D12_SO_DECLARATION_ENTRY d = {e.Stream, nullptr, 0, 0, (BYTE)__builtin_popcount(e.RegisterMask), (BYTE)e.OutputSlot};
        for (UINT k = 0; io && k < io->NumOutputSignatureEntries && e.RegisterIndex != ~0u; k++) {
            const auto &o = io->pOutputSignature[k];
            if (o.Stream != e.Stream || o.Register != e.RegisterIndex || !(o.Mask & e.RegisterMask))
                continue;
            d.SemanticName = "@";
            d.SemanticIndex = o.Register * 4 + __builtin_ctz(o.Mask);
            d.StartComponent = (BYTE)(__builtin_ctz(e.RegisterMask) - __builtin_ctz(o.Mask));
            break;
        }
        NOTE("stream output %u: stream %u register %d mask 0x%x to slot %u: %s%u from %u", i, e.Stream, (int)e.RegisterIndex, e.RegisterMask, e.OutputSlot,
             d.SemanticName ? d.SemanticName : "gap", d.SemanticIndex, d.StartComponent);
        t->entries.push_back(d);
    }
}

static void signature(Words &out, UINT tag, const D3D12DDIARG_SIGNATURE_ENTRY_0012 *e, UINT count)
{
    const UINT names = 8 + count * 32;           /* the names after the elements: "R", 0, "S", 0 */
    out.add(tag);
    out.add(names + 4);
    out.add(count);
    out.add(8);
    for (UINT i = 0; i < count; i++) {
        out.add(e[i].Stream);
        out.add(names + (e[i].SystemValue ? 2 : 0));
        out.add(index_of(e[i]));
        out.add(e[i].SystemValue);
        out.add(e[i].RegisterComponentType);
        out.add(e[i].Register);
        out.add(e[i].Mask | (UINT)e[i].Mask << 8);
        out.add(e[i].MinPrecision);
    }
    out.add('R' | 'S' << 16);
}

void shader_container(Shader *s, const D3D12DDIARG_CREATE_SHADER_0026 *a, bool patch)
{
    /* Word 0: kind and model, word 1: length in words. DXIL has its own magic in word 2. */
    const UINT *code = a->pShaderCode, length = code[1];
    const bool dxil = length > 2 && code[2] == TAG('D', 'X', 'I', 'L');
    Words parts;
    std::vector<UINT> at;
    if (patch && a->IOSignatures.Tessellation) {
        const auto *io = a->IOSignatures.Tessellation;
        at.push_back((UINT)parts.bytes());
        signature(parts, TAG('I', 'S', 'G', '1'), io->pInputSignature, io->NumInputSignatureEntries);
        at.push_back((UINT)parts.bytes());
        signature(parts, TAG('O', 'S', 'G', '1'), io->pOutputSignature, io->NumOutputSignatureEntries);
        at.push_back((UINT)parts.bytes());
        signature(parts, TAG('P', 'S', 'G', '1'), io->pPatchConstantSignature, io->NumPatchConstantSignatureEntries);
    } else if (a->IOSignatures.Standard) {
        const auto *io = a->IOSignatures.Standard;
        at.push_back((UINT)parts.bytes());
        signature(parts, TAG('I', 'S', 'G', '1'), io->pInputSignature, io->NumInputSignatureEntries);
        at.push_back((UINT)parts.bytes());
        signature(parts, TAG('O', 'S', 'G', '1'), io->pOutputSignature, io->NumOutputSignatureEntries);
    }
    at.push_back((UINT)parts.bytes());
    parts.add(dxil ? TAG('D', 'X', 'I', 'L') : TAG('S', 'H', 'E', 'X'));
    parts.add(length * 4);
    parts.w.insert(parts.w.end(), code, code + length);

    const UINT header = 32 + 4 * (UINT)at.size();
    s->size = header + parts.bytes();
    s->code = malloc(s->size);
    if (!s->code) {
        s->size = 0;
        return;
    }
    UINT *h = (UINT *)s->code;
    h[0] = TAG('D', 'X', 'B', 'C');
    h[1] = h[2] = h[3] = h[4] = 0;
    h[5] = 1;
    h[6] = (UINT)s->size;
    h[7] = (UINT)at.size();
    for (size_t i = 0; i < at.size(); i++)
        h[8 + i] = header + at[i];
    memcpy((char *)s->code + header, parts.w.data(), parts.bytes());
    NOTE("shader 0x%x: %u words, %s, %u parts", code[0], length, dxil ? "DXIL" : "DXBC", (UINT)at.size());
}
