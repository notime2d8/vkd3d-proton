/* SPDX-License-Identifier: MIT
 * Command lists. Handles, addresses, rectangles and views have the public layout already. */
#include "front.h"

D3D12_BARRIER_LAYOUT barrier_layout(D3D12DDI_BARRIER_LAYOUT l);

typedef D3D12DDI_HCOMMANDLIST HL;
static ID3D12GraphicsCommandList9 *cl(HL h) { return obj<List>(h)->cl; }
static ID3D12Resource *res(D3D12DDI_HRESOURCE h) { Resource *r = obj<Resource>(h); return r ? r->res : nullptr; }
template <class T> static T *com(void *p) { return p ? *(T **)p : nullptr; }
static D3D12_CPU_DESCRIPTOR_HANDLE cpu(D3D12DDI_CPU_DESCRIPTOR_HANDLE h) { return {h.ptr}; }
static D3D12_GPU_DESCRIPTOR_HANDLE gpu(D3D12DDI_GPU_DESCRIPTOR_HANDLE h) { return {h.ptr}; }
static void failed(List *l, HRESULT hr) { say("command list: 0x%08lx", hr); l->dev->bind.core.pfnSetCommandListErrorCb(l->rt, hr); }

static void APIENTRY Close(HL h)
{
    List *l = obj<List>(h);
    HRESULT hr = l->cl->Close();
    l->open = false;
    if (FAILED(hr))
        failed(l, hr);
}
static void APIENTRY Reset(HL h, const D3D12DDIARG_RESETCOMMANDLIST_0040 *a)
{
    List *l = obj<List>(h);
    Pool *pool = obj<Recorder>(a->hDrvCommandRecorder)->pool;
    HRESULT hr = pool ? S_OK : E_INVALIDARG;
    /* A pool has no type of its own; the first list that records into it gives it one. */
    if (pool && !pool->alloc)
        hr = l->dev->dev->CreateCommandAllocator(l->type, IID_PPV_ARGS(&pool->alloc));
    if (l->open)
        l->cl->Close();
    if (SUCCEEDED(hr))
        hr = l->cl->Reset(pool->alloc, nullptr);
    l->open = SUCCEEDED(hr);
    for (FLOAT &f : l->blend)
        f = 1;
    if (FAILED(hr))
        failed(l, hr);
}

static void APIENTRY Draw(HL h, UINT n, UINT i, UINT fv, UINT fi) { cl(h)->DrawInstanced(n, i, fv, fi); }
static void APIENTRY DrawIndexed(HL h, UINT n, UINT i, UINT fx, INT bv, UINT fi) { cl(h)->DrawIndexedInstanced(n, i, fx, bv, fi); }
static void APIENTRY Dispatch(HL h, UINT x, UINT y, UINT z) { cl(h)->Dispatch(x, y, z); }
static void APIENTRY ClearUavUint(HL h, D3D12DDI_GPU_DESCRIPTOR_HANDLE g, D3D12DDI_CPU_DESCRIPTOR_HANDLE c, D3D12DDI_HRESOURCE r, const UINT v[4], UINT n, const D3D12DDI_RECT *rc)
{ cl(h)->ClearUnorderedAccessViewUint(gpu(g), cpu(c), res(r), v, n, (const D3D12_RECT *)rc); }
static void APIENTRY ClearUavFloat(HL h, D3D12DDI_GPU_DESCRIPTOR_HANDLE g, D3D12DDI_CPU_DESCRIPTOR_HANDLE c, D3D12DDI_HRESOURCE r, const FLOAT v[4], UINT n, const D3D12DDI_RECT *rc)
{ cl(h)->ClearUnorderedAccessViewFloat(gpu(g), cpu(c), res(r), v, n, (const D3D12_RECT *)rc); }
static void APIENTRY ClearRtv(HL h, D3D12DDI_CPU_DESCRIPTOR_HANDLE v, const FLOAT c[4], UINT n, const D3D12DDI_RECT *r) { cl(h)->ClearRenderTargetView(cpu(v), c, n, (const D3D12_RECT *)r); }
static void APIENTRY ClearDsv(HL h, D3D12DDI_CPU_DESCRIPTOR_HANDLE v, UINT f, FLOAT d, UINT8 s, UINT n, const D3D12DDI_RECT *r)
{ cl(h)->ClearDepthStencilView(cpu(v), (D3D12_CLEAR_FLAGS)f, d, s, n, (const D3D12_RECT *)r); }

static bool location(D3D12_TEXTURE_COPY_LOCATION *l, const D3D12DDIARG_BUFFER_PLACEMENT *at, const D3D12DDIARG_PLACED_RESOURCE &p)
{
    l->pResource = res(at->BaseAddress.UMD.hResource);
    switch (p.Layout) {
    case D3D12DDI_RL_SELECT_SUBRESOURCE:
        l->Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        l->SubresourceIndex = (UINT)at->BaseAddress.UMD.Offset;        /* no layout comes with it: d3d12umddi.h */
        return true;
    case D3D12DDI_RL_PLACED_PHYSICAL_SUBRESOURCE_PITCHED: {
        const auto *f = (const D3D12DDIARG_PHYSICAL_SUBRESOURCE_PITCHED_LAYOUT *)p.pLayout;
        l->Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        l->PlacedFootprint = {at->BaseAddress.UMD.Offset, {f->Format, f->PhysicalWidth, f->PhysicalHeight, f->PhysicalDepth, f->Pitch}};
        return true;
    }
    case D3D12DDI_RL_PLACED_VIRTUAL_SUBRESOURCE_PITCHED: {
        const auto *f = (const D3D12DDIARG_VIRTUAL_SUBRESOURCE_PITCHED_LAYOUT *)p.pLayout;
        l->Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        l->PlacedFootprint = {at->BaseAddress.UMD.Offset, {f->Format, f->VirtualWidth, f->VirtualHeight, f->VirtualDepth, f->Pitch}};
        return true;
    }
    default: say("copy with layout %d", p.Layout); return false;
    }
}
static void APIENTRY CopyTexture(HL h, const D3D12DDIARG_BUFFER_PLACEMENT *d, D3D12DDIARG_PLACED_RESOURCE dp, UINT x, UINT y, UINT z, const D3D12DDIARG_BUFFER_PLACEMENT *s,
                                 D3D12DDIARG_PLACED_RESOURCE sp, const D3D12DDI_BOX *box)
{
    D3D12_TEXTURE_COPY_LOCATION to = {}, from = {};
    D3D12_BOX b;
    if (!location(&to, d, dp) || !location(&from, s, sp))
        return;
    if (box)
        b = {(UINT)box->Left, (UINT)box->Top, (UINT)box->Front, (UINT)box->Right, (UINT)box->Bottom, (UINT)box->Back};
    cl(h)->CopyTextureRegion(&to, x, y, z, &from, box ? &b : nullptr);
}
static void APIENTRY CopyResource(HL h, D3D12DDI_HRESOURCE d, D3D12DDI_HRESOURCE s) { cl(h)->CopyResource(res(d), res(s)); }
static void APIENTRY CopyBuffer(HL h, D3D12DDIARG_BUFFER_PLACEMENT d, D3D12DDIARG_BUFFER_PLACEMENT s, UINT64 n)
{ cl(h)->CopyBufferRegion(res(d.BaseAddress.UMD.hResource), d.BaseAddress.UMD.Offset, res(s.BaseAddress.UMD.hResource), s.BaseAddress.UMD.Offset, n); }
static void APIENTRY Resolve(HL h, D3D12DDI_HRESOURCE d, UINT ds, D3D12DDI_HRESOURCE s, UINT ss, DXGI_FORMAT f) { cl(h)->ResolveSubresource(res(d), ds, res(s), ss, f); }
static void APIENTRY ResolveRegion(HL h, D3D12DDI_HRESOURCE d, UINT ds, UINT x, UINT y, D3D12DDI_HRESOURCE s, UINT ss, D3D12DDI_RECT *r, DXGI_FORMAT f, D3D12DDI_RESOLVE_MODE m)
{ cl(h)->ResolveSubresourceRegion(res(d), ds, x, y, res(s), ss, (D3D12_RECT *)r, f, (D3D12_RESOLVE_MODE)m); }
static void APIENTRY StreamTargets(HL h, UINT first, UINT n, const D3D12DDI_STREAM_OUTPUT_BUFFER_VIEW *v)
{
    static_assert(sizeof(*v) == sizeof(D3D12_STREAM_OUTPUT_BUFFER_VIEW), "stream output view");
    cl(h)->SOSetTargets(first, n, (const D3D12_STREAM_OUTPUT_BUFFER_VIEW *)v);
}
static void APIENTRY Predication(HL h, D3D12DDI_HRESOURCE b, UINT64 at, D3D12DDI_PREDICATION_OP op) { cl(h)->SetPredication(res(b), at, (D3D12_PREDICATION_OP)op); }
static ID3D12QueryHeap *queries(D3D12DDI_HQUERYHEAP h) { return com<ID3D12QueryHeap>(h.pDrvPrivate); }
static void APIENTRY BeginQuery(HL h, D3D12DDI_HQUERYHEAP q, D3D12DDI_QUERY_TYPE t, UINT i) { if (auto *p = queries(q)) cl(h)->BeginQuery(p, (D3D12_QUERY_TYPE)t, i); }
static void APIENTRY EndQuery(HL h, D3D12DDI_HQUERYHEAP q, D3D12DDI_QUERY_TYPE t, UINT i) { if (auto *p = queries(q)) cl(h)->EndQuery(p, (D3D12_QUERY_TYPE)t, i); }
static void APIENTRY ResolveQueries(HL h, D3D12DDI_HQUERYHEAP q, D3D12DDI_QUERY_TYPE t, UINT first, UINT n, D3D12DDI_HRESOURCE d, UINT64 at)
{ if (auto *p = queries(q)) cl(h)->ResolveQueryData(p, (D3D12_QUERY_TYPE)t, first, n, res(d), at); }
static void APIENTRY Indirect(HL h, D3D12DDI_HCOMMANDSIGNATURE s, UINT most, D3D12DDIARG_BUFFER_PLACEMENT a, D3D12DDIARG_BUFFER_PLACEMENT n)
{
    if (auto *p = com<ID3D12CommandSignature>(s.pDrvPrivate))
        cl(h)->ExecuteIndirect(p, most, res(a.BaseAddress.UMD.hResource), a.BaseAddress.UMD.Offset, res(n.BaseAddress.UMD.hResource), n.BaseAddress.UMD.Offset);
}
static void APIENTRY Discard(HL h, D3D12DDI_HRESOURCE r, const D3D12DDIARG_DISCARD_RESOURCE_0003 *a)
{
    static_assert(sizeof(*a) == sizeof(D3D12_DISCARD_REGION), "discard region");
    cl(h)->DiscardResource(res(r), (const D3D12_DISCARD_REGION *)a);
}
static void APIENTRY WriteImmediate(HL h, UINT n, const D3D12DDI_WRITEBUFFERIMMEDIATE_PARAMETER_0032 *p, const D3D12DDI_WRITEBUFFERIMMEDIATE_MODE_0032 *m)
{
    static_assert(sizeof(*p) == sizeof(D3D12_WRITEBUFFERIMMEDIATE_PARAMETER), "immediate write");
    cl(h)->WriteBufferImmediate(n, (const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER *)p, (const D3D12_WRITEBUFFERIMMEDIATE_MODE *)m);
}
static void APIENTRY ExecuteBundle(HL h, HL b) { cl(h)->ExecuteBundle(cl(b)); }

static void APIENTRY Barriers(HL h, UINT n, const D3D12DDIARG_RESOURCE_BARRIER_0022 *a)
{
    std::vector<D3D12_RESOURCE_BARRIER> v;
    for (UINT i = 0; i < n; i++) {
        D3D12_RESOURCE_BARRIER b = {};
        b.Flags = (D3D12_RESOURCE_BARRIER_FLAGS)(a[i].Flags & (D3D12DDI_RESOURCE_BARRIER_FLAG_BEGIN_ONLY | D3D12DDI_RESOURCE_BARRIER_FLAG_END_ONLY));
        switch (a[i].Type) {
        case D3D12DDI_RESOURCE_BARRIER_TYPE_TRANSITION:
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {res(a[i].Transition.hResource), a[i].Transition.Subresource, (D3D12_RESOURCE_STATES)a[i].Transition.StateBefore,
                            (D3D12_RESOURCE_STATES)a[i].Transition.StateAfter};
            break;
        case D3D12DDI_RESOURCE_BARRIER_TYPE_UAV:
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            b.UAV.pResource = res(a[i].UAV.hResource);
            break;
        default:                 /* ranged (aliasing, atomic copies): everything before is done and visible */
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
            b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
            b.Aliasing.pResourceAfter = a[i].Type == D3D12DDI_RESOURCE_BARRIER_TYPE_0022_RANGED ? res(a[i].Ranged.hResource) : nullptr;
        }
        v.push_back(b);
    }
    cl(h)->ResourceBarrier((UINT)v.size(), v.data());
}

static void APIENTRY Barriers2(HL h, UINT32 n, const D3D12DDIARG_BARRIER_0094 *a)
{
    std::vector<D3D12_GLOBAL_BARRIER> g;
    std::vector<D3D12_TEXTURE_BARRIER> t;
    std::vector<D3D12_BUFFER_BARRIER> b;
    for (UINT32 i = 0; i < n; i++)
        switch (a[i].Type) {
        case D3D12DDI_BARRIER_TYPE_GLOBAL: {
            const auto &s = a[i].GlobalBarrier;
            g.push_back({(D3D12_BARRIER_SYNC)s.SyncBefore, (D3D12_BARRIER_SYNC)s.SyncAfter, (D3D12_BARRIER_ACCESS)s.AccessBefore, (D3D12_BARRIER_ACCESS)s.AccessAfter});
            break;
        }
        case D3D12DDI_BARRIER_TYPE_TEXTURE: {
            const auto &s = a[i].TextureBarrier;
            t.push_back({(D3D12_BARRIER_SYNC)s.SyncBefore, (D3D12_BARRIER_SYNC)s.SyncAfter, (D3D12_BARRIER_ACCESS)s.AccessBefore, (D3D12_BARRIER_ACCESS)s.AccessAfter,
                         barrier_layout(s.LayoutBefore), barrier_layout(s.LayoutAfter), res(s.hResource),
                         {s.Subresources.IndexOrFirstMipLevel, s.Subresources.NumMipLevels, s.Subresources.FirstArraySlice, s.Subresources.NumArraySlices, s.Subresources.FirstPlane,
                          s.Subresources.NumPlanes}, (D3D12_TEXTURE_BARRIER_FLAGS)s.Flags});
            break;
        }
        case D3D12DDI_BARRIER_TYPE_BUFFER: {
            const auto &s = a[i].BufferBarrier;
            b.push_back({(D3D12_BARRIER_SYNC)s.SyncBefore, (D3D12_BARRIER_SYNC)s.SyncAfter, (D3D12_BARRIER_ACCESS)s.AccessBefore, (D3D12_BARRIER_ACCESS)s.AccessAfter, res(s.hResource), 0, UINT64_MAX});
            break;
        }
        default:
            g.push_back({D3D12_BARRIER_SYNC_ALL, D3D12_BARRIER_SYNC_ALL, D3D12_BARRIER_ACCESS_COMMON, D3D12_BARRIER_ACCESS_COMMON});
        }
    D3D12_BARRIER_GROUP groups[3];
    UINT count = 0;
    if (!g.empty()) { groups[count] = {D3D12_BARRIER_TYPE_GLOBAL, (UINT32)g.size()}; groups[count++].pGlobalBarriers = g.data(); }
    if (!t.empty()) { groups[count] = {D3D12_BARRIER_TYPE_TEXTURE, (UINT32)t.size()}; groups[count++].pTextureBarriers = t.data(); }
    if (!b.empty()) { groups[count] = {D3D12_BARRIER_TYPE_BUFFER, (UINT32)b.size()}; groups[count++].pBufferBarriers = b.data(); }
    if (count)
        cl(h)->Barrier(count, groups);
}

static void APIENTRY Topology(HL h, D3D12DDI_PRIMITIVE_TOPOLOGY t) { cl(h)->IASetPrimitiveTopology((D3D12_PRIMITIVE_TOPOLOGY)t); }
static void APIENTRY Viewports(HL h, UINT n, const D3D12DDI_VIEWPORT *v) { cl(h)->RSSetViewports(n, (const D3D12_VIEWPORT *)v); }
static void APIENTRY Scissors(HL h, UINT n, const D3D12DDI_RECT *r) { cl(h)->RSSetScissorRects(n, (const D3D12_RECT *)r); }
static void APIENTRY BlendFactor(HL h, const FLOAT f[4]) { memcpy(obj<List>(h)->blend, f, sizeof(FLOAT) * 4); cl(h)->OMSetBlendFactor(f); }
static void APIENTRY AlphaBlendFactor(HL h, FLOAT f) { obj<List>(h)->blend[3] = f; cl(h)->OMSetBlendFactor(obj<List>(h)->blend); }
static void APIENTRY StencilRef(HL h, UINT r) { cl(h)->OMSetStencilRef(r); }
static void APIENTRY StencilRefs(HL h, UINT front, UINT back) { cl(h)->OMSetFrontAndBackStencilRef(front, back); }
static void APIENTRY DepthBias(HL h, FLOAT bias, FLOAT clamp, FLOAT slope) { cl(h)->RSSetDepthBias(bias, clamp, slope); }
static void APIENTRY StripCut(HL h, D3D12DDI_INDEX_BUFFER_STRIP_CUT_VALUE v) { cl(h)->IASetIndexBufferStripCutValue((D3D12_INDEX_BUFFER_STRIP_CUT_VALUE)v); }
static void APIENTRY DepthBounds(HL h, FLOAT lo, FLOAT hi) { cl(h)->OMSetDepthBounds(lo, hi); }
static void APIENTRY Pipeline(HL h, D3D12DDI_HPIPELINESTATE p) { if (auto *s = com<ID3D12PipelineState>(p.pDrvPrivate)) cl(h)->SetPipelineState(s); }
static void APIENTRY Heaps(HL h, UINT n, D3D12DDI_HDESCRIPTORHEAP *a)
{
    ID3D12DescriptorHeap *v[2] = {};
    UINT k = 0;
    for (UINT i = 0; i < n && k < 2; i++)
        if (auto *d = com<ID3D12DescriptorHeap>(a[i].pDrvPrivate))
            v[k++] = d;
    cl(h)->SetDescriptorHeaps(k, v);
}
static void APIENTRY ComputeRoot(HL h, D3D12DDI_HROOTSIGNATURE r) { cl(h)->SetComputeRootSignature(com<ID3D12RootSignature>(r.pDrvPrivate)); }
static void APIENTRY GraphicsRoot(HL h, D3D12DDI_HROOTSIGNATURE r) { cl(h)->SetGraphicsRootSignature(com<ID3D12RootSignature>(r.pDrvPrivate)); }
static void APIENTRY ComputeTable(HL h, UINT i, D3D12DDI_GPU_DESCRIPTOR_HANDLE d) { cl(h)->SetComputeRootDescriptorTable(i, gpu(d)); }
static void APIENTRY GraphicsTable(HL h, UINT i, D3D12DDI_GPU_DESCRIPTOR_HANDLE d) { cl(h)->SetGraphicsRootDescriptorTable(i, gpu(d)); }
static void APIENTRY ComputeConstant(HL h, UINT i, UINT v, UINT o) { cl(h)->SetComputeRoot32BitConstant(i, v, o); }
static void APIENTRY GraphicsConstant(HL h, UINT i, UINT v, UINT o) { cl(h)->SetGraphicsRoot32BitConstant(i, v, o); }
static void APIENTRY ComputeConstants(HL h, UINT i, UINT n, const void *v, UINT o) { cl(h)->SetComputeRoot32BitConstants(i, n, v, o); }
static void APIENTRY GraphicsConstants(HL h, UINT i, UINT n, const void *v, UINT o) { cl(h)->SetGraphicsRoot32BitConstants(i, n, v, o); }
static void APIENTRY ComputeCbv(HL h, UINT i, D3D12DDI_GPU_VIRTUAL_ADDRESS a) { cl(h)->SetComputeRootConstantBufferView(i, a); }
static void APIENTRY GraphicsCbv(HL h, UINT i, D3D12DDI_GPU_VIRTUAL_ADDRESS a) { cl(h)->SetGraphicsRootConstantBufferView(i, a); }
static void APIENTRY ComputeSrv(HL h, UINT i, D3D12DDI_GPU_VIRTUAL_ADDRESS a) { cl(h)->SetComputeRootShaderResourceView(i, a); }
static void APIENTRY GraphicsSrv(HL h, UINT i, D3D12DDI_GPU_VIRTUAL_ADDRESS a) { cl(h)->SetGraphicsRootShaderResourceView(i, a); }
static void APIENTRY ComputeUav(HL h, UINT i, D3D12DDI_GPU_VIRTUAL_ADDRESS a) { cl(h)->SetComputeRootUnorderedAccessView(i, a); }
static void APIENTRY GraphicsUav(HL h, UINT i, D3D12DDI_GPU_VIRTUAL_ADDRESS a) { cl(h)->SetGraphicsRootUnorderedAccessView(i, a); }
static void APIENTRY IndexBuffer(HL h, const D3D12DDI_INDEX_BUFFER_VIEW *v)
{
    static_assert(sizeof(*v) == sizeof(D3D12_INDEX_BUFFER_VIEW), "index buffer view");
    cl(h)->IASetIndexBuffer((const D3D12_INDEX_BUFFER_VIEW *)v);
}
static void APIENTRY VertexBuffers(HL h, UINT s, UINT n, const D3D12DDI_VERTEX_BUFFER_VIEW *v)
{
    static_assert(sizeof(*v) == sizeof(D3D12_VERTEX_BUFFER_VIEW), "vertex buffer view");
    cl(h)->IASetVertexBuffers(s, n, (const D3D12_VERTEX_BUFFER_VIEW *)v);
}
static void APIENTRY Targets(HL h, UINT n, const D3D12DDI_CPU_DESCRIPTOR_HANDLE *r, BOOL range, const D3D12DDI_CPU_DESCRIPTOR_HANDLE *d)
{ cl(h)->OMSetRenderTargets(n, (const D3D12_CPU_DESCRIPTOR_HANDLE *)r, range, (const D3D12_CPU_DESCRIPTOR_HANDLE *)d); }
static void APIENTRY Marker(HL, UINT64) {}
/* The runtime clears before a root signature is set again; setting one clears the arguments here too. */
static void APIENTRY ClearRoot(HL h) { glue_clear_constants(cl(h)); }

void fill_list(D3D12DDI_COMMAND_LIST_FUNCS_3D_0108 *t)
{
    t->pfnCloseCommandList = Close;
    t->pfnResetCommandList = Reset;
    t->pfnDrawInstanced = Draw;
    t->pfnDrawIndexedInstanced = DrawIndexed;
    t->pfnDispatch = Dispatch;
    t->pfnClearUnorderedAccessViewUint = ClearUavUint;
    t->pfnClearUnorderedAccessViewFloat = ClearUavFloat;
    t->pfnClearRenderTargetView = ClearRtv;
    t->pfnClearDepthStencilView = ClearDsv;
    t->pfnCopyTextureRegion = CopyTexture;
    t->pfnResourceCopy = CopyResource;
    t->pfnCopyBufferRegion = CopyBuffer;
    t->pfnResourceResolveSubresource = Resolve;
    t->pfnResourceResolveSubresourceRegion = ResolveRegion;
    t->pfnSetPredication = Predication;
    t->pfnSOSetTargets = StreamTargets;
    t->pfnExecuteBundle = ExecuteBundle;
    t->pfnBeginQuery = BeginQuery;
    t->pfnEndQuery = EndQuery;
    t->pfnResolveQueryData = ResolveQueries;
    t->pfnExecuteIndirect = Indirect;
    t->pfnPresent = surface_present;
    t->pfnDiscardResource = Discard;
    t->pfnWriteBufferImmediate = WriteImmediate;
    t->pfnResourceBarrier = Barriers;
    t->pfnBarrier = Barriers2;
    t->pfnIaSetTopology = Topology;
    t->pfnRsSetViewports = Viewports;
    t->pfnRsSetScissorRects = Scissors;
    t->pfnOmSetBlendFactor = BlendFactor;
    t->pfnOmSetAlphaBlendFactor = AlphaBlendFactor;
    t->pfnOmSetStencilRef = StencilRef;
    t->pfnOmSetFrontAndBackStencilRef = StencilRefs;
    t->pfnOMSetDepthBounds = DepthBounds;
    t->pfnRSSetDepthBias = DepthBias;
    t->pfnIASetIndexBufferStripCutValue = StripCut;
    t->pfnSetPipelineState = Pipeline;
    t->pfnSetDescriptorHeaps = Heaps;
    t->pfnSetComputeRootSignature = ComputeRoot;
    t->pfnSetGraphicsRootSignature = GraphicsRoot;
    t->pfnSetComputeRootDescriptorTable = ComputeTable;
    t->pfnSetGraphicsRootDescriptorTable = GraphicsTable;
    t->pfnSetComputeRoot32BitConstant = ComputeConstant;
    t->pfnSetGraphicsRoot32BitConstant = GraphicsConstant;
    t->pfnSetComputeRoot32BitConstants = ComputeConstants;
    t->pfnSetGraphicsRoot32BitConstants = GraphicsConstants;
    t->pfnSetComputeRootConstantBufferView = ComputeCbv;
    t->pfnSetGraphicsRootConstantBufferView = GraphicsCbv;
    t->pfnSetComputeRootShaderResourceView = ComputeSrv;
    t->pfnSetGraphicsRootShaderResourceView = GraphicsSrv;
    t->pfnSetComputeRootUnorderedAccessView = ComputeUav;
    t->pfnSetGraphicsRootUnorderedAccessView = GraphicsUav;
    t->pfnIASetIndexBuffer = IndexBuffer;
    t->pfnIASetVertexBuffers = VertexBuffers;
    t->pfnOMSetRenderTargets = Targets;
    t->pfnSetMarker = Marker;
    t->pfnClearRootArguments = ClearRoot;
}
