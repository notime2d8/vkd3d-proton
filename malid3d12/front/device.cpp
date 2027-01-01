/* SPDX-License-Identifier: MIT
 * Objects of the device: heaps and resources, descriptors, states, shaders, pipelines, queues, pools and lists. */
#include "front.h"
#include <new>

#define SAME(a, b) static_assert(sizeof(a) == sizeof(b), #a)
SAME(D3D12DDI_ROOT_SIGNATURE_0100, D3D12_ROOT_SIGNATURE_DESC2);
SAME(D3D12DDI_ROOT_PARAMETER_0013, D3D12_ROOT_PARAMETER1);
SAME(D3D12DDI_DESCRIPTOR_RANGE_0013, D3D12_DESCRIPTOR_RANGE1);
SAME(D3D12DDI_STATIC_SAMPLER_0100, D3D12_STATIC_SAMPLER_DESC1);
SAME(D3D12DDI_SAMPLER_DESC_0096, D3D12_SAMPLER_DESC2);
SAME(D3D12DDI_RENDER_TARGET_BLEND_DESC, D3D12_RENDER_TARGET_BLEND_DESC);
SAME(D3D12DDI_CLEAR_VALUES, D3D12_CLEAR_VALUE);

template <class... A> static SIZE_T APIENTRY size_none(D3D12DDI_HDEVICE, A...) { return sizeof(void *); }
template <class T, class... A> static SIZE_T APIENTRY size_of(D3D12DDI_HDEVICE, A...) { return sizeof(T); }
template <class H> static void APIENTRY drop(D3D12DDI_HDEVICE, H h)
{
    IUnknown *&u = *obj<IUnknown *>(h);
    if (u)
        u->Release();
    u = nullptr;
}

/* ---- formats ---- */
/* Multisampling is a property of a whole family of formats for the runtime: it refuses the device when two members that can be drawn to differ, when the
 * typeless parent has other quality levels than they have, or when a view of one plane (R32_FLOAT_X8X24, X24_G8, ...) claims it. */
struct Family { DXGI_FORMAT parent, first, last, plane1, plane2; };
static const Family families[] = {
    {DXGI_FORMAT_R32G32B32A32_TYPELESS, DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_SINT},
    {DXGI_FORMAT_R32G32B32_TYPELESS, DXGI_FORMAT_R32G32B32_FLOAT, DXGI_FORMAT_R32G32B32_SINT},
    {DXGI_FORMAT_R16G16B16A16_TYPELESS, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_SINT},
    {DXGI_FORMAT_R32G32_TYPELESS, DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32_SINT},
    {DXGI_FORMAT_R32G8X24_TYPELESS, DXGI_FORMAT_D32_FLOAT_S8X24_UINT, DXGI_FORMAT_D32_FLOAT_S8X24_UINT, DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS, DXGI_FORMAT_X32_TYPELESS_G8X24_UINT},
    {DXGI_FORMAT_R10G10B10A2_TYPELESS, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_UINT, DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM},
    {DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_SINT},
    {DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16G16_SINT},
    {DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_SINT},
    {DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_R24_UNORM_X8_TYPELESS, DXGI_FORMAT_X24_TYPELESS_G8_UINT},
    {DXGI_FORMAT_R8G8_TYPELESS, DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8_SINT},
    {DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_SINT},
    {DXGI_FORMAT_R8_TYPELESS, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_SINT},
    {DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM},
    {DXGI_FORMAT_B8G8R8X8_TYPELESS, DXGI_FORMAT_B8G8R8X8_UNORM, DXGI_FORMAT_B8G8R8X8_UNORM},
};

static bool device_multisamples(D3D12DDI_HDEVICE h, DXGI_FORMAT format)
{
    D3D12_FEATURE_DATA_FORMAT_SUPPORT f = {format};
    return SUCCEEDED(d3d(h)->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &f, sizeof(f))) && (f.Support1 & D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RENDERTARGET);
}

static UINT device_levels(D3D12DDI_HDEVICE h, DXGI_FORMAT format, UINT samples)
{
    D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS q = {format, samples};
    return SUCCEEDED(d3d(h)->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &q, sizeof(q))) ? q.NumQualityLevels : 0;
}

/* The two sRGB formats of BGRA and BGRX lie away from their families. */
static const Family *family_of(DXGI_FORMAT format)
{
    if (format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)
        format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB)
        format = DXGI_FORMAT_B8G8R8X8_UNORM;
    for (const Family &f : families)
        if (format == f.parent || (format >= f.first && format <= f.last) || (format && (format == f.plane1 || format == f.plane2)))
            return &f;
    return nullptr;
}

static bool multisamples(D3D12DDI_HDEVICE h, DXGI_FORMAT format, bool parent_too)
{
    const Family *f = family_of(format);
    if (!f)
        return device_multisamples(h, format);
    if (format == f->plane1 || format == f->plane2 || (format == f->parent && !parent_too))
        return false;
    for (int i = f->first; i <= f->last; i++)
        if (!device_multisamples(h, (DXGI_FORMAT)i))
            return false;
    return true;
}

static void APIENTRY CheckFormatSupport(D3D12DDI_HDEVICE h, DXGI_FORMAT format, UINT *out)
{
    D3D12_FEATURE_DATA_FORMAT_SUPPORT f = {format};
    *out = 0;
    if (FAILED(d3d(h)->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &f, sizeof(f)))) {
        *out = D3D12DDI_FORMAT_SUPPORT_NOT_SUPPORTED;
        return;
    }
    static const struct { UINT one, two, ddi; } map[] = {
        {D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE, 0, D3D12DDI_FORMAT_SUPPORT_SHADER_SAMPLE},
        {D3D12_FORMAT_SUPPORT1_RENDER_TARGET, 0, D3D12DDI_FORMAT_SUPPORT_RENDERTARGET},
        {D3D12_FORMAT_SUPPORT1_BLENDABLE, 0, D3D12DDI_FORMAT_SUPPORT_BLENDABLE},
        {D3D12_FORMAT_SUPPORT1_MULTISAMPLE_RENDERTARGET, 0, D3D12DDI_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET},
        {D3D12_FORMAT_SUPPORT1_MULTISAMPLE_LOAD, 0, D3D12DDI_FORMAT_SUPPORT_MULTISAMPLE_LOAD},
        {D3D12_FORMAT_SUPPORT1_IA_VERTEX_BUFFER, 0, D3D12DDI_FORMAT_SUPPORT_VERTEX_BUFFER},
        {0, D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE, D3D12DDI_FORMAT_SUPPORT_UAV_WRITES},
        {0, D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD, D3D12DDI_FORMAT_SUPPORT_UAV_READS},
        {D3D12_FORMAT_SUPPORT1_BUFFER, 0, D3D12DDI_FORMAT_SUPPORT_BUFFER},
        {0, D3D12_FORMAT_SUPPORT2_OUTPUT_MERGER_LOGIC_OP, D3D12DDI_FORMAT_SUPPORT_OUTPUT_MERGER_LOGIC_OP},
        {D3D12_FORMAT_SUPPORT1_SHADER_GATHER, 0, D3D12DDI_FORMAT_SUPPORT_SHADER_GATHER},
    };
    for (const auto &m : map)
        if ((m.one && (f.Support1 & m.one)) || (m.two && (f.Support2 & m.two)))
            *out |= m.ddi;
    if ((*out & D3D12DDI_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET) && !multisamples(h, format, false))
        *out &= ~D3D12DDI_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET;
    NOTE("format %d: device 0x%x 0x%x, answer 0x%x", format, f.Support1, f.Support2, *out);
}

static void APIENTRY CheckQualityLevels(D3D12DDI_HDEVICE h, DXGI_FORMAT format, UINT samples, D3D12DDI_MULTISAMPLE_QUALITY_LEVEL_FLAGS, UINT *levels)
{
    *levels = 0;
    if (samples && samples <= D3D12_MAX_MULTISAMPLE_SAMPLE_COUNT && !(samples & (samples - 1)) && multisamples(h, format, true)) {
        const Family *f = family_of(format);
        *levels = device_levels(h, f ? f->first : format, samples);
        for (int i = f ? f->first + 1 : 1; f && i <= f->last; i++) {
            const UINT other = device_levels(h, (DXGI_FORMAT)i, samples);
            if (other < *levels)
                *levels = other;
        }
    }
}

/* ---- heaps and resources ----
 * The runtime makes a buffer over the whole of every heap; a placed resource names that buffer and an offset. A committed resource comes with a heap of
 * its own. Here the heap is a real one in both cases and every resource is placed in it. */
static D3D12_RESOURCE_DESC1 resource_desc(const D3D12DDIARG_CREATERESOURCE_0109 *r)
{
    D3D12_RESOURCE_DESC1 d = {};
    d.Dimension = (D3D12_RESOURCE_DIMENSION)r->ResourceType;
    d.Width = r->Width;
    d.Height = r->Height ? r->Height : 1;
    d.DepthOrArraySize = r->DepthOrArraySize ? r->DepthOrArraySize : 1;
    d.MipLevels = r->MipLevels;
    d.Format = r->Format;
    d.SampleDesc = r->SampleDesc;
    d.Layout = (D3D12_TEXTURE_LAYOUT)r->Layout;
    static const struct { int ddi; D3D12_RESOURCE_FLAGS flag; } map[] = {
        {D3D12DDI_RESOURCE_FLAG_0003_RENDER_TARGET, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET},
        {D3D12DDI_RESOURCE_FLAG_0003_DEPTH_STENCIL, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL},
        {D3D12DDI_RESOURCE_FLAG_0003_CROSS_ADAPTER, D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER},
        {D3D12DDI_RESOURCE_FLAG_0003_SIMULTANEOUS_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS},
        {D3D12DDI_RESOURCE_FLAG_0022_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS},
    };
    for (const auto &m : map)
        if (r->Flags & m.ddi)
            d.Flags |= m.flag;
    if (r->ResourceType == D3D12DDI_RT_BUFFER) {
        /* A buffer is linear whatever the runtime wrote, and only its unordered access flag means something. */
        d.Format = DXGI_FORMAT_UNKNOWN;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        d.MipLevels = 1;
        d.SampleDesc = {1, 0};
        d.Flags &= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    } else if ((r->Flags & D3D12DDI_RESOURCE_FLAG_0003_DEPTH_STENCIL) && !(r->Flags & D3D12DDI_RESOURCE_FLAG_0003_SHADER_RESOURCE)) {
        d.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    }
    return d;
}

D3D12_BARRIER_LAYOUT barrier_layout(D3D12DDI_BARRIER_LAYOUT l)
{
    switch ((unsigned)l) {
    case (unsigned)D3D12DDI_BARRIER_LAYOUT_LEGACY_COPY_SOURCE: return D3D12_BARRIER_LAYOUT_COPY_SOURCE;
    case (unsigned)D3D12DDI_BARRIER_LAYOUT_LEGACY_COPY_DEST: return D3D12_BARRIER_LAYOUT_COPY_DEST;
    case (unsigned)D3D12DDI_BARRIER_LAYOUT_LEGACY_SHADER_RESOURCE:
    case (unsigned)D3D12DDI_BARRIER_LAYOUT_LEGACY_PIXEL_SHADER_RESOURCE: return D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
    case (unsigned)D3D12DDI_BARRIER_LAYOUT_LEGACY_DIRECT_QUEUE_GENERIC_READ_COMPUTE_QUEUE_ACCESSIBLE: return D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ;
    default: return (D3D12_BARRIER_LAYOUT)l;
    }
}

static D3D12DDI_HEAP_AND_RESOURCE_SIZES APIENTRY HeapAndResourceSizes(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATEHEAP_0001 *heap, const D3D12DDIARG_CREATERESOURCE_0109 *res,
                                                                      D3D12DDI_HPROTECTEDRESOURCESESSION_0030)
{
    return {heap ? sizeof(Heap) : 0, res ? sizeof(Resource) : 0};
}

static HRESULT heap_make(ID3D12Device10 *dev, Heap *h, const D3D12DDIARG_CREATEHEAP_0001 *a, bool alone)
{
    D3D12_HEAP_DESC d = {};
    d.SizeInBytes = a->ByteSize;
    d.Alignment = a->Alignment > D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT ? D3D12_DEFAULT_MSAA_RESOURCE_PLACEMENT_ALIGNMENT : 0;
    if (a->CPUPageProperty == D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE) {
        d.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    } else {
        d.Properties.Type = D3D12_HEAP_TYPE_CUSTOM;
        d.Properties.CPUPageProperty = a->CPUPageProperty == D3D12DDI_CPU_PAGE_PROPERTY_WRITE_BACK ? D3D12_CPU_PAGE_PROPERTY_WRITE_BACK : D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE;
        d.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
        h->cpu = true;
    }
    if (!(a->Flags & D3D12DDI_HEAP_FLAG_BUFFERS) && !h->cpu)       /* MapHeap needs a buffer over it */
        d.Flags |= D3D12_HEAP_FLAG_DENY_BUFFERS;
    if (!(a->Flags & D3D12DDI_HEAP_FLAG_NON_RT_DS_TEXTURES))
        d.Flags |= D3D12_HEAP_FLAG_DENY_NON_RT_DS_TEXTURES;
    if (!(a->Flags & D3D12DDI_HEAP_FLAG_RT_DS_TEXTURES))
        d.Flags |= D3D12_HEAP_FLAG_DENY_RT_DS_TEXTURES;
    if (alone)
        d.Flags |= HEAP_FLAG_ALONE;
    h->flags = a->Flags;
    HRESULT hr = dev->CreateHeap(&d, IID_PPV_ARGS(&h->heap));
    NOTE("heap %llu bytes, page property %d, flags 0x%x: 0x%08lx", (unsigned long long)a->ByteSize, a->CPUPageProperty, a->Flags, hr);
    return hr;
}

static HRESULT APIENTRY CreateHeapAndResource(D3D12DDI_HDEVICE hd, const D3D12DDIARG_CREATEHEAP_0001 *ha, D3D12DDI_HHEAP hh, D3D12DDI_HRTRESOURCE rt,
                                              const D3D12DDIARG_CREATERESOURCE_0109 *ra, const D3D12DDI_CLEAR_VALUES *clear, D3D12DDI_HPROTECTEDRESOURCESESSION_0030,
                                              D3D12DDI_HRESOURCE hr_)
{
    ID3D12Device10 *dev = d3d(hd);
    Heap *heap = obj<Heap>(hh);
    Resource *res = ra ? new (hr_.pDrvPrivate) Resource{} : nullptr;
    HRESULT hr;
    if (ha) {
        new (heap) Heap{};
        NOTE("runtime resource %p, heap flags 0x%x%s", rt.handle, ha->Flags, ra ? "" : ", no resource");
        if (ra)
            res->desc = resource_desc(ra);
        const bool primary = ha->Flags & D3D12DDI_HEAP_FLAG_PRIMARY;
        const bool fits = ra && surface_fits(&res->desc) && ha->CPUPageProperty == D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE;
        const Caller who = fits && !primary && (ra->Flags & D3D12DDI_RESOURCE_FLAG_0003_RENDER_TARGET) ? caller() : CALLER_PROGRAM;
        const bool shown = fits && (primary || who == CALLER_DXGI);
        /* A texture for two queues, processes or interfaces at a time: the one mark of a program's shared texture that the driver gets to see. Without
           it the texture keeps its tiling, and the runtime refuses the shared handle (0x80070057): a known gap. */
        const bool surface = shown || (fits && (who == CALLER_UNKNOWN || (ra->Flags & D3D12DDI_RESOURCE_FLAG_0003_SIMULTANEOUS_ACCESS)));
        if (surface)
            NOTE("shareable layout: %s", primary ? "primary" : who == CALLER_DXGI ? "from DXGI" : who == CALLER_UNKNOWN ? "caller unknown" : "simultaneous access");
        if (surface)
            surface_begin(obj<Device>(hd), rt.handle, &res->desc, primary, shown);
        hr = heap_make(dev, heap, ha, surface);
        if (surface) {
            res->allocation = surface_end(obj<Device>(hd));
            res->rt = rt.handle;
            NOTE("surface of runtime resource %p: allocation 0x%x", rt.handle, res->allocation);
            if (SUCCEEDED(hr) && !res->allocation)
                hr = E_FAIL;
        }
        if (FAILED(hr))
            return hr;
    }
    if (!ra)
        return S_OK;
    res->desc = resource_desc(ra);
    if (!ha) {
        const Resource *base = obj<Resource>(ra->ReuseBufferGPUVA.BaseAddress.UMD.hResource);
        if (!heap)
            heap = base ? base->heap : nullptr;
        res->offset = ra->ReuseBufferGPUVA.BaseAddress.UMD.Offset;
        if (!heap) {
            say("a resource without a heap (tiled) is not supported");
            return E_NOTIMPL;
        }
    }
    res->heap = heap;
    if (res->desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && !(heap->flags & D3D12DDI_HEAP_FLAG_BUFFERS))
        return S_OK;             /* the runtime's buffer over a heap for textures: only a name for the heap */
    const bool target = res->desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    const bool buffer = res->desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER;
    const bool reachable = heap->cpu && !buffer && res->desc.SampleDesc.Count == 1;
    surface_images(res->rt != nullptr || reachable);
    hr = dev->CreatePlacedResource2(heap->heap, res->offset, &res->desc, buffer ? D3D12_BARRIER_LAYOUT_UNDEFINED : barrier_layout(ra->InitialBarrierLayout),
                                    target ? (const D3D12_CLEAR_VALUE *)clear : nullptr, ra->NumCastableFormats, ra->pCastableFormats, IID_PPV_ARGS(&res->res));
    surface_images(false);
    if (SUCCEEDED(hr) && reachable && linear_image(&res->linear)) {
        UINT64 at, size, row, slice;
        res->desc.MipLevels = res->res->GetDesc().MipLevels;
        const UINT last = res->desc.MipLevels * (res->desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D ? 1 : res->desc.DepthOrArraySize) - 1;
        linear_layout(res->linear, res->desc, last, &at, &size, &row, &slice);
        NOTE("linear, ends at %llu, first bytes of the last level at %llu, row %llu, slice %llu", (unsigned long long)(at + size), (unsigned long long)at, (unsigned long long)row, (unsigned long long)slice);
        if (res->offset + at + size > heap->heap->GetDesc().SizeInBytes) {
            say("a linear texture of %llu bytes does not fit its heap", (unsigned long long)(at + size));
            res->res->Release();
            res->res = nullptr;
            res->linear = {};
            hr = E_OUTOFMEMORY;
        }
    }
    NOTE("resource type %d %llux%u format %d flags 0x%x layout %d, first 0x%x at %llu: 0x%08lx", ra->ResourceType, (unsigned long long)ra->Width, ra->Height, ra->Format, ra->Flags, ra->Layout,
         ra->InitialBarrierLayout, (unsigned long long)res->offset, hr);
    if (FAILED(hr) && ha) {
        heap->heap->Release();
        heap->heap = nullptr;
    }
    return hr;
}

static HRESULT APIENTRY OpenHeapAndResource(D3D12DDI_HDEVICE hd, const D3D12DDIARG_OPENHEAP_0003 *a, D3D12DDI_HHEAP hh, D3D12DDI_HRTRESOURCE rt, D3D12DDI_HPROTECTEDRESOURCESESSION_0030,
                                            D3D12DDI_HRESOURCE hr_)
{
    Device *d = obj<Device>(hd);
    Heap *heap = new (hh.pDrvPrivate) Heap{};
    Resource *res = new (hr_.pDrvPrivate) Resource{};
    if (!surface_begin_open(d, rt.handle, a, &res->desc)) {
        say("this shared resource cannot be opened: only textures of one level, layer and sample");
        return E_INVALIDARG;
    }
    D3D12_HEAP_DESC h = {surface_size(&res->desc), {D3D12_HEAP_TYPE_DEFAULT}, 0, HEAP_FLAG_ALONE};
    HRESULT hr = d->dev->CreateHeap(&h, IID_PPV_ARGS(&heap->heap));
    res->allocation = surface_end(d);
    res->heap = heap;
    heap->flags = D3D12DDI_HEAP_FLAG_NON_RT_DS_TEXTURES | D3D12DDI_HEAP_FLAG_BUFFERS | D3D12DDI_HEAP_FLAG_RT_DS_TEXTURES;
    if (SUCCEEDED(hr) && !res->allocation)
        hr = E_FAIL;
    if (SUCCEEDED(hr)) {
        surface_images(true);
        hr = d->dev->CreatePlacedResource2(heap->heap, 0, &res->desc, D3D12_BARRIER_LAYOUT_COMMON, nullptr, 0, nullptr, IID_PPV_ARGS(&res->res));
        surface_images(false);
    }
    if (SUCCEEDED(hr))
        res->rt = rt.handle;
    else if (heap->heap) {
        heap->heap->Release();
        heap->heap = nullptr;
    }
    NOTE("opened runtime resource %p: allocation 0x%x, 0x%08lx", rt.handle, res->allocation, hr);
    return hr;
}
static void APIENTRY DestroyHeapAndResource(D3D12DDI_HDEVICE hd, D3D12DDI_HHEAP hh, D3D12DDI_HRESOURCE hr)
{
    void *surface = nullptr;
    if (Resource *r = obj<Resource>(hr)) {
        if (r->res)
            r->res->Release();
        r->res = nullptr;
        surface = r->rt;
        r->rt = nullptr;
    }
    if (Heap *h = obj<Heap>(hh)) {
        if (h->whole.res)
            h->whole.res->Release();
        if (h->heap)
            h->heap->Release();
        *h = {};
    }
    if (surface)
        surface_destroy(obj<Device>(hd), surface);
}

/* The heap's memory for the CPU: a buffer over all of it, kept mapped. */
static HRESULT APIENTRY MapHeap(D3D12DDI_HDEVICE hd, D3D12DDI_HHEAP hh, void **out)
{
    Heap *h = obj<Heap>(hh);
    HRESULT hr = S_OK;
    if (!h->map) {
        D3D12_RESOURCE_DESC1 d = {};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width = h->heap->GetDesc().SizeInBytes;
        d.Height = d.DepthOrArraySize = d.MipLevels = 1;
        d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (!h->cpu)
            hr = E_INVALIDARG;
        else if (SUCCEEDED(hr = d3d(hd)->CreatePlacedResource2(h->heap, 0, &d, D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, IID_PPV_ARGS(&h->whole.res))))
            hr = h->whole.res->Map(0, nullptr, &h->map);
        NOTE("heap mapped at %p: 0x%08lx", h->map, hr);
    }
    *out = h->map;
    return hr;
}
static void APIENTRY UnmapHeap(D3D12DDI_HDEVICE, D3D12DDI_HHEAP) {}

/* PanVK keeps every allocation resident itself. */
static HRESULT APIENTRY MakeResident(D3D12DDI_HDEVICE, D3D12DDIARG_MAKERESIDENT_0001 *a)
{
    for (UINT i = 0; i < a->NumAdapters && a->pPagingFenceValue; i++)
        a->pPagingFenceValue[i] = 0;
    a->WaitMask = 0;
    return S_OK;
}
static HRESULT APIENTRY Evict(D3D12DDI_HDEVICE, const D3D12DDIARG_EVICT *) { return S_OK; }

static D3D12DDI_GPU_VIRTUAL_ADDRESS APIENTRY ResourceAddress(D3D12DDI_HDEVICE, D3D12DDI_HRESOURCE h)
{
    Resource *r = obj<Resource>(h);
    return r->res && r->desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER ? r->res->GetGPUVirtualAddress() : 0;
}

static void allocation_info(ID3D12Device10 *dev, D3D12_RESOURCE_DESC1 d, UINT32 alignment, D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *out)
{
    *out = {};
    if (d.Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR && d.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER) {
        /* The runtime knows this layout and checks the size to the byte; whether the texture can be made is told when it is. */
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT f = {};
        UINT rows = 0;
        dev->GetCopyableFootprints1(&d, 0, 1, 0, &f, &rows, nullptr, nullptr);
        out->ResourceDataSize = (UINT64)f.Footprint.RowPitch * rows;
        out->ResourceDataAlignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
        out->AdditionalDataHeaderAlignment = out->AdditionalDataAlignment = 1;
        out->Layout = D3D12DDI_TL_ROW_MAJOR;
        return;
    }
    D3D12_RESOURCE_ALLOCATION_INFO1 one;
    D3D12_RESOURCE_ALLOCATION_INFO i = {UINT64_MAX, 0};
    if (alignment && d.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER) {
        d.Alignment = alignment;
        i = dev->GetResourceAllocationInfo2(0, 1, &d, &one);
        if (i.SizeInBytes == UINT64_MAX)
            d.Alignment = 0;
    }
    if (i.SizeInBytes == UINT64_MAX)
        i = dev->GetResourceAllocationInfo2(0, 1, &d, &one);
    out->ResourceDataSize = i.SizeInBytes == UINT64_MAX ? i.SizeInBytes : std::max(i.SizeInBytes, surface_size(&d));
    out->ResourceDataAlignment = (UINT32)i.Alignment;
    out->AdditionalDataHeaderAlignment = out->AdditionalDataAlignment = 1;
    out->Layout = (D3D12DDI_TEXTURE_LAYOUT)d.Layout;
}
static void APIENTRY AllocationInfo(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATERESOURCE_0109 *a, D3D12DDI_RESOURCE_OPTIMIZATION_FLAGS use, UINT32 alignment, UINT,
                                    D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *out)
{
    allocation_info(d3d(h), resource_desc(a), alignment, out);
    NOTE("size of type %d %llux%u format %d, use 0x%x, alignment %u: %llu, %u", a->ResourceType, (unsigned long long)a->Width, a->Height, a->Format, use, alignment,
         (unsigned long long)out->ResourceDataSize, out->ResourceDataAlignment);
}
static void APIENTRY ExistingAllocationInfo(D3D12DDI_HDEVICE h, D3D12DDI_HRESOURCE r, D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *out)
{
    allocation_info(d3d(h), obj<Resource>(r)->desc, 0, out);
    if (obj<Resource>(r)->linear.image)
        out->Layout = D3D12DDI_TL_ROW_MAJOR;
    NOTE("existing resource: %llu bytes, layout %d", (unsigned long long)out->ResourceDataSize, out->Layout);
}
static void APIENTRY SubresourceInfo(D3D12DDI_HDEVICE h, D3D12DDI_HRESOURCE r, UINT sub, D3D12DDI_SUBRESOURCE_INFO *out)
{
    const D3D12_RESOURCE_DESC1 &d = obj<Resource>(r)->desc;
    *out = {};
    if (d.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER) {
        out->RowStride = out->DepthStride = d.Width;
        return;
    }
    if (const LinearImage &i = obj<Resource>(r)->linear; i.image) {
        UINT64 size;
        linear_layout(i, d, sub, &out->Offset, &size, &out->RowStride, &out->DepthStride);
        NOTE("subresource %u: at %llu, row %llu, slice %llu", sub, (unsigned long long)out->Offset, (unsigned long long)out->RowStride, (unsigned long long)out->DepthStride);
        return;
    }
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT f = {};
    UINT rows = 0;
    d3d(h)->GetCopyableFootprints1(&d, sub, 1, 0, &f, &rows, nullptr, nullptr);
    out->RowStride = f.Footprint.RowPitch;
    out->DepthStride = (UINT64)f.Footprint.RowPitch * rows;
}

/* ---- descriptors: the runtime hands the handles through as they are ---- */
static HRESULT APIENTRY CreateDescriptorHeap(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_DESCRIPTOR_HEAP_0001 *a, D3D12DDI_HDESCRIPTORHEAP out)
{
    D3D12_DESCRIPTOR_HEAP_DESC d = {(D3D12_DESCRIPTOR_HEAP_TYPE)a->Type, a->NumDescriptors,
                                    a->Flags & D3D12DDI_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    auto **p = obj<ID3D12DescriptorHeap *>(out);
    *p = nullptr;
    return d3d(h)->CreateDescriptorHeap(&d, IID_PPV_ARGS(p));
}
static UINT APIENTRY DescriptorSize(D3D12DDI_HDEVICE h, D3D12DDI_DESCRIPTOR_HEAP_TYPE t) { return d3d(h)->GetDescriptorHandleIncrementSize((D3D12_DESCRIPTOR_HEAP_TYPE)t); }
static D3D12DDI_CPU_DESCRIPTOR_HANDLE APIENTRY HeapStartCpu(D3D12DDI_HDEVICE, D3D12DDI_HDESCRIPTORHEAP h) { return {(*obj<ID3D12DescriptorHeap *>(h))->GetCPUDescriptorHandleForHeapStart().ptr}; }
static D3D12DDI_GPU_DESCRIPTOR_HANDLE APIENTRY HeapStartGpu(D3D12DDI_HDEVICE, D3D12DDI_HDESCRIPTORHEAP h) { return {(*obj<ID3D12DescriptorHeap *>(h))->GetGPUDescriptorHandleForHeapStart().ptr}; }

static ID3D12Resource *native(D3D12DDI_HRESOURCE h) { Resource *r = obj<Resource>(h); return r ? r->res : nullptr; }
static bool sampled(D3D12DDI_HRESOURCE h) { Resource *r = obj<Resource>(h); return r && r->desc.SampleDesc.Count > 1; }
static bool layered(D3D12DDI_HRESOURCE h, UINT first, UINT count) { Resource *r = obj<Resource>(h); return first || count != 1 || (r && r->desc.DepthOrArraySize > 1); }
static D3D12_CPU_DESCRIPTOR_HANDLE cpu(D3D12DDI_CPU_DESCRIPTOR_HANDLE h) { return {h.ptr}; }

static void APIENTRY CreateSrv(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_SHADER_RESOURCE_VIEW_0002 *a, D3D12DDI_CPU_DESCRIPTOR_HANDLE to)
{
    D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
    d.Format = a->Format;
    d.Shader4ComponentMapping = a->Shader4ComponentMapping;
    switch (a->ResourceDimension) {
    case D3D12DDI_RD_BUFFER:
        d.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        d.Buffer = {a->Buffer.FirstElement, a->Buffer.NumElements, a->Buffer.StructureByteStride, (D3D12_BUFFER_SRV_FLAGS)a->Buffer.Flags};
        break;
    case D3D12DDI_RD_TEXTURE1D:
        d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1DARRAY;
        d.Texture1DArray = {a->Tex1D.MostDetailedMip, a->Tex1D.MipLevels, a->Tex1D.FirstArraySlice, a->Tex1D.ArraySize, a->Tex1D.ResourceMinLODClamp};
        if (!layered(a->hDrvResource, a->Tex1D.FirstArraySlice, a->Tex1D.ArraySize)) {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1D;
            d.Texture1D = {a->Tex1D.MostDetailedMip, a->Tex1D.MipLevels, a->Tex1D.ResourceMinLODClamp};
        }
        break;
    case D3D12DDI_RD_TEXTURE2D: {
        const auto &t = a->Tex2D;
        const bool many = layered(a->hDrvResource, t.FirstArraySlice, t.ArraySize);
        if (sampled(a->hDrvResource)) {
            d.ViewDimension = many ? D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY : D3D12_SRV_DIMENSION_TEXTURE2DMS;
            d.Texture2DMSArray = {t.FirstArraySlice, t.ArraySize};
        } else if (many) {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            d.Texture2DArray = {t.MostDetailedMip, t.MipLevels, t.FirstArraySlice, t.ArraySize, t.PlaneSlice, t.ResourceMinLODClamp};
        } else {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            d.Texture2D = {t.MostDetailedMip, t.MipLevels, t.PlaneSlice, t.ResourceMinLODClamp};
        }
        break;
    }
    case D3D12DDI_RD_TEXTURE3D:
        d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        d.Texture3D = {a->Tex3D.MostDetailedMip, a->Tex3D.MipLevels, a->Tex3D.ResourceMinLODClamp};
        break;
    case D3D12DDI_RD_TEXTURECUBE: {
        const auto &t = a->TexCube;
        if (t.First2DArrayFace || t.NumCubes != 1) {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            d.TextureCubeArray = {t.MostDetailedMip, t.MipLevels, t.First2DArrayFace, t.NumCubes, t.ResourceMinLODClamp};
        } else {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            d.TextureCube = {t.MostDetailedMip, t.MipLevels, t.ResourceMinLODClamp};
        }
        break;
    }
    default: say("shader resource view of dimension %d", a->ResourceDimension); return;
    }
    d3d(h)->CreateShaderResourceView(native(a->hDrvResource), &d, cpu(to));
}

static void APIENTRY CreateUav(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_UNORDERED_ACCESS_VIEW_0002 *a, D3D12DDI_CPU_DESCRIPTOR_HANDLE to)
{
    D3D12_UNORDERED_ACCESS_VIEW_DESC d = {};
    ID3D12Resource *counter = nullptr;
    d.Format = a->Format;
    switch (a->ResourceDimension) {
    case D3D12DDI_RD_BUFFER:
        d.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        d.Buffer = {a->Buffer.FirstElement, a->Buffer.NumElements, a->Buffer.StructureByteStride, a->Buffer.CounterOffsetInBytes, (D3D12_BUFFER_UAV_FLAGS)a->Buffer.Flags};
        counter = native(a->Buffer.hDrvCounterResource);
        break;
    case D3D12DDI_RD_TEXTURE1D:
        d.ViewDimension = layered(a->hDrvResource, a->Tex1D.FirstArraySlice, a->Tex1D.ArraySize) ? D3D12_UAV_DIMENSION_TEXTURE1DARRAY : D3D12_UAV_DIMENSION_TEXTURE1D;
        d.Texture1DArray = {a->Tex1D.MipSlice, a->Tex1D.FirstArraySlice, a->Tex1D.ArraySize};
        break;
    case D3D12DDI_RD_TEXTURE2D:
        if (layered(a->hDrvResource, a->Tex2D.FirstArraySlice, a->Tex2D.ArraySize)) {
            d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            d.Texture2DArray = {a->Tex2D.MipSlice, a->Tex2D.FirstArraySlice, a->Tex2D.ArraySize, a->Tex2D.PlaneSlice};
        } else {
            d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            d.Texture2D = {a->Tex2D.MipSlice, a->Tex2D.PlaneSlice};
        }
        break;
    case D3D12DDI_RD_TEXTURE3D:
        d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
        d.Texture3D = {a->Tex3D.MipSlice, a->Tex3D.FirstW, a->Tex3D.WSize};
        break;
    default: say("unordered access view of dimension %d", a->ResourceDimension); return;
    }
    d3d(h)->CreateUnorderedAccessView(native(a->hDrvResource), counter, &d, cpu(to));
}

static void APIENTRY CreateRtv(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_RENDER_TARGET_VIEW_0002 *a, D3D12DDI_CPU_DESCRIPTOR_HANDLE to)
{
    D3D12_RENDER_TARGET_VIEW_DESC d = {};
    d.Format = a->Format;
    UINT first = a->Tex2D.FirstArraySlice, count = a->Tex2D.ArraySize;
    switch (a->ResourceDimension) {
    case D3D12DDI_RD_BUFFER:
        d.ViewDimension = D3D12_RTV_DIMENSION_BUFFER;
        d.Buffer = {a->Buffer.FirstElement, a->Buffer.NumElements};
        break;
    case D3D12DDI_RD_TEXTURE1D:
        d.ViewDimension = layered(a->hDrvResource, first, count) ? D3D12_RTV_DIMENSION_TEXTURE1DARRAY : D3D12_RTV_DIMENSION_TEXTURE1D;
        d.Texture1DArray = {a->Tex1D.MipSlice, first, count};
        break;
    case D3D12DDI_RD_TEXTURE2D:
    case D3D12DDI_RD_TEXTURECUBE:
        if (sampled(a->hDrvResource)) {
            d.ViewDimension = layered(a->hDrvResource, first, count) ? D3D12_RTV_DIMENSION_TEXTURE2DMSARRAY : D3D12_RTV_DIMENSION_TEXTURE2DMS;
            d.Texture2DMSArray = {first, count};
        } else if (layered(a->hDrvResource, first, count)) {
            d.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
            d.Texture2DArray = {a->Tex2D.MipSlice, first, count, a->ResourceDimension == D3D12DDI_RD_TEXTURE2D ? a->Tex2D.PlaneSlice : 0};
        } else {
            d.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            d.Texture2D = {a->Tex2D.MipSlice, a->ResourceDimension == D3D12DDI_RD_TEXTURE2D ? a->Tex2D.PlaneSlice : 0};
        }
        break;
    case D3D12DDI_RD_TEXTURE3D:
        d.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
        d.Texture3D = {a->Tex3D.MipSlice, a->Tex3D.FirstW, a->Tex3D.WSize};
        break;
    default: say("render target view of dimension %d", a->ResourceDimension); return;
    }
    d3d(h)->CreateRenderTargetView(native(a->hDrvResource), &d, cpu(to));
}

static void APIENTRY CreateDsv(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_DEPTH_STENCIL_VIEW *a, D3D12DDI_CPU_DESCRIPTOR_HANDLE to)
{
    D3D12_DEPTH_STENCIL_VIEW_DESC d = {};
    d.Format = a->Format;
    d.Flags = (D3D12_DSV_FLAGS)(a->Flags & D3D12DDI_CREATE_DSV_FLAG_MASK);
    const UINT mip = a->Tex2D.MipSlice, first = a->Tex2D.FirstArraySlice, count = a->Tex2D.ArraySize;
    const bool many = layered(a->hDrvResource, first, count);
    if (a->ResourceDimension == D3D12DDI_RD_TEXTURE1D) {
        d.ViewDimension = many ? D3D12_DSV_DIMENSION_TEXTURE1DARRAY : D3D12_DSV_DIMENSION_TEXTURE1D;
        d.Texture1DArray = {mip, first, count};
    } else if (sampled(a->hDrvResource)) {
        d.ViewDimension = many ? D3D12_DSV_DIMENSION_TEXTURE2DMSARRAY : D3D12_DSV_DIMENSION_TEXTURE2DMS;
        d.Texture2DMSArray = {first, count};
    } else {
        d.ViewDimension = many ? D3D12_DSV_DIMENSION_TEXTURE2DARRAY : D3D12_DSV_DIMENSION_TEXTURE2D;
        d.Texture2DArray = {mip, first, count};
    }
    d3d(h)->CreateDepthStencilView(native(a->hDrvResource), &d, cpu(to));
}

static void APIENTRY CreateCbv(D3D12DDI_HDEVICE h, const D3D12DDI_CONSTANT_BUFFER_VIEW_DESC *a, D3D12DDI_CPU_DESCRIPTOR_HANDLE to)
{
    D3D12_CONSTANT_BUFFER_VIEW_DESC d = {a->BufferLocation, a->SizeInBytes};
    d3d(h)->CreateConstantBufferView(&d, cpu(to));
}
static void APIENTRY CreateSampler(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_SAMPLER_0096 *a, D3D12DDI_CPU_DESCRIPTOR_HANDLE to)
{
    /* CreateSampler2 is not in vkd3d-proton's ID3D12Device10; border colours given as integers wait for it. */
    const D3D12_SAMPLER_DESC2 &s = *(const D3D12_SAMPLER_DESC2 *)a->pSamplerDesc;
    D3D12_SAMPLER_DESC d = {s.Filter, s.AddressU, s.AddressV, s.AddressW, s.MipLODBias, s.MaxAnisotropy, s.ComparisonFunc, {}, s.MinLOD, s.MaxLOD};
    memcpy(d.BorderColor, s.FloatBorderColor, sizeof(d.BorderColor));
    d3d(h)->CreateSampler(&d, cpu(to));
}
static void APIENTRY CopyDescriptors(D3D12DDI_HDEVICE h, UINT nd, const D3D12DDI_CPU_DESCRIPTOR_HANDLE *d, const UINT *ds, UINT ns, const D3D12DDI_CPU_DESCRIPTOR_HANDLE *s, const UINT *ss,
                                     D3D12DDI_DESCRIPTOR_HEAP_TYPE t)
{
    d3d(h)->CopyDescriptors(nd, (const D3D12_CPU_DESCRIPTOR_HANDLE *)d, ds, ns, (const D3D12_CPU_DESCRIPTOR_HANDLE *)s, ss, (D3D12_DESCRIPTOR_HEAP_TYPE)t);
}
static void APIENTRY CopyDescriptorsSimple(D3D12DDI_HDEVICE h, UINT n, D3D12DDI_CPU_DESCRIPTOR_HANDLE d, D3D12DDI_CPU_DESCRIPTOR_HANDLE s, D3D12DDI_DESCRIPTOR_HEAP_TYPE t)
{
    d3d(h)->CopyDescriptorsSimple(n, cpu(d), cpu(s), (D3D12_DESCRIPTOR_HEAP_TYPE)t);
}

/* ---- states: kept as the public descriptions until a pipeline needs them ---- */
static void APIENTRY CreateElementLayout(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATEELEMENTLAYOUT_0010 *a, D3D12DDI_HELEMENTLAYOUT h)
{
    Layout *l = new (h.pDrvPrivate) Layout{};
    l->count = a->NumElements < ARRAYSIZE(l->e) ? a->NumElements : ARRAYSIZE(l->e);
    /* The runtime has matched the names already and gives registers, one for each input: the shader's signature gets the same names (shader.cpp). */
    for (UINT i = 0; i < l->count; i++) {
        const D3D12DDIARG_INPUT_ELEMENT_DESC &e = a->pVertexElements[i];
        l->e[i] = {"R", e.InputRegister * 4, e.Format, e.InputSlot, e.AlignedByteOffset, (D3D12_INPUT_CLASSIFICATION)e.InputSlotClass, e.InstanceDataStepRate};
    }
}
static void APIENTRY CreateBlend(D3D12DDI_HDEVICE, const D3D12DDI_BLEND_DESC_0010 *a, D3D12DDI_HBLENDSTATE h)
{
    D3D12_BLEND_DESC *b = obj<D3D12_BLEND_DESC>(h);
    b->AlphaToCoverageEnable = a->AlphaToCoverageEnable;
    b->IndependentBlendEnable = a->IndependentBlendEnable;
    memcpy(b->RenderTarget, a->RenderTarget, sizeof(b->RenderTarget));
}
static void APIENTRY CreateDepth(D3D12DDI_HDEVICE, const D3D12DDI_DEPTH_STENCIL_DESC_0095 *a, D3D12DDI_HDEPTHSTENCILSTATE h)
{
    static const D3D12_DEPTH_STENCILOP_DESC1 keep = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS, 0xff, 0xff};
    auto face = [](const D3D12DDI_DEPTH_STENCILOP_DESC &f, UINT8 read, UINT8 write) {
        return D3D12_DEPTH_STENCILOP_DESC1{(D3D12_STENCIL_OP)f.StencilFailOp, (D3D12_STENCIL_OP)f.StencilDepthFailOp, (D3D12_STENCIL_OP)f.StencilPassOp, (D3D12_COMPARISON_FUNC)f.StencilFunc,
                                           read, write};
    };
    *obj<D3D12_DEPTH_STENCIL_DESC2>(h) = {a->DepthEnable, (D3D12_DEPTH_WRITE_MASK)a->DepthWriteMask, (D3D12_COMPARISON_FUNC)a->DepthFunc, a->StencilEnable,
        a->StencilEnable && a->FrontEnable ? face(a->FrontFace, a->FrontFaceStencilReadMask, a->FrontFaceStencilWriteMask) : keep,
        a->StencilEnable && a->BackEnable ? face(a->BackFace, a->BackFaceStencilReadMask, a->BackFaceStencilWriteMask) : keep, a->DepthBoundsTestEnable};
}
static void APIENTRY CreateRaster(D3D12DDI_HDEVICE, const D3D12DDI_RASTERIZER_DESC_0102 *a, D3D12DDI_HRASTERIZERSTATE h)
{
    *obj<D3D12_RASTERIZER_DESC2>(h) = {(D3D12_FILL_MODE)a->FillMode, (D3D12_CULL_MODE)a->CullMode, a->FrontCounterClockwise, a->DepthBias, a->DepthBiasClamp, a->SlopeScaledDepthBias,
        a->DepthClipEnable, (D3D12_LINE_RASTERIZATION_MODE)a->LineRasterizationMode, a->ForcedSampleCount, (D3D12_CONSERVATIVE_RASTERIZATION_MODE)a->ConservativeRasterizationMode};
}
template <class H> static void APIENTRY forget(D3D12DDI_HDEVICE, H) {}

/* ---- root signature ---- */
static HRESULT APIENTRY CreateRootSignature(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_ROOT_SIGNATURE_0100 *a, D3D12DDI_HROOTSIGNATURE out)
{
    auto **p = obj<ID3D12RootSignature *>(out);
    *p = nullptr;
    /* The runtime gives every version in the newest structures. */
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC d = {};
    d.Version = D3D_ROOT_SIGNATURE_VERSION_1_2;
    d.Desc_1_2 = *(const D3D12_ROOT_SIGNATURE_DESC2 *)a->pRootSignature_1_2;
    ID3DBlob *blob = nullptr;
    HRESULT hr = glue_root_signature(&d, &blob);
    if (SUCCEEDED(hr))
        hr = d3d(h)->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(p));
    if (blob)
        blob->Release();
    NOTE("root signature version %d, %u parameters, flags 0x%x: 0x%08lx", a->Version, d.Desc_1_2.NumParameters, d.Desc_1_2.Flags, hr);
    return hr;
}

/* ---- shaders and pipelines ---- */
static void APIENTRY CreateShader(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_SHADER_0026 *a, D3D12DDI_HSHADER h) { shader_container(new (h.pDrvPrivate) Shader{}, a, false); }
static void APIENTRY CreateTessellationShader(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_SHADER_0026 *a, D3D12DDI_HSHADER h) { shader_container(new (h.pDrvPrivate) Shader{}, a, true); }
/* Without a geometry shader the program here is that of the stage before, and only the stream output counts. */
static void APIENTRY CreateStreamShader(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_GEOMETRY_SHADER_WITH_STREAM_OUTPUT_0026 *a, D3D12DDI_HSHADER h)
{
    Shader *s = new (h.pDrvPrivate) Shader{};
    const UINT *program = a->CreateShader.pShaderCode;
    NOTE("stream output of %u entries, %u strides, program 0x%x", a->NumEntries, a->NumStrides, program ? program[0] : 0);
    if (program && program[0] >> 16 == 2)
        shader_container(s, &a->CreateShader, false);
    shader_stream(s, a);
}
static void APIENTRY DestroyShader(D3D12DDI_HDEVICE, D3D12DDI_HSHADER h) { delete obj<Shader>(h)->stream; free(obj<Shader>(h)->code); *obj<Shader>(h) = {}; }

template <D3D12_PIPELINE_STATE_SUBOBJECT_TYPE T, class V> struct alignas(void *) Part { D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type = T; V v = {}; };
#define PART(name, V) Part<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_##name, V>

static D3D12_SHADER_BYTECODE code(D3D12DDI_HSHADER h) { Shader *s = obj<Shader>(h); return s && s->code ? D3D12_SHADER_BYTECODE{s->code, s->size} : D3D12_SHADER_BYTECODE{}; }
template <class T, class H> static T state(H h, const T &otherwise) { return h.pDrvPrivate ? *obj<T>(h) : otherwise; }

static HRESULT APIENTRY CreatePipeline(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_PIPELINE_STATE_0099 *a, D3D12DDI_HPIPELINESTATE out, D3D12DDI_HRTPIPELINESTATE)
{
    auto **p = obj<ID3D12PipelineState *>(out);
    *p = nullptr;
    ID3D12RootSignature *root = a->hRootSignature.pDrvPrivate ? *obj<ID3D12RootSignature *>(a->hRootSignature) : nullptr;
    HRESULT hr;
    if (a->hComputeShader.pDrvPrivate) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC c = {};
        c.pRootSignature = root;
        c.CS = code(a->hComputeShader);
        hr = d3d(h)->CreateComputePipelineState(&c, IID_PPV_ARGS(p));
        NOTE("compute pipeline: 0x%08lx", hr);
        return hr;
    }
    static const D3D12_DEPTH_STENCILOP_DESC1 keep = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS, 0xff, 0xff};
    static const D3D12_DEPTH_STENCIL_DESC2 no_depth = {FALSE, D3D12_DEPTH_WRITE_MASK_ZERO, D3D12_COMPARISON_FUNC_ALWAYS, FALSE, keep, keep, FALSE};
    static const D3D12_RASTERIZER_DESC2 plain = {D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_BACK, FALSE, 0, 0, 0, TRUE};
    D3D12_BLEND_DESC opaque = {};
    for (auto &t : opaque.RenderTarget)
        t = {FALSE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, 15};
    struct {
        PART(ROOT_SIGNATURE, ID3D12RootSignature *) root;
        PART(VS, D3D12_SHADER_BYTECODE) vs;
        PART(PS, D3D12_SHADER_BYTECODE) ps;
        PART(DS, D3D12_SHADER_BYTECODE) ds;
        PART(HS, D3D12_SHADER_BYTECODE) hs;
        PART(GS, D3D12_SHADER_BYTECODE) gs;
        PART(STREAM_OUTPUT, D3D12_STREAM_OUTPUT_DESC) stream;
        PART(BLEND, D3D12_BLEND_DESC) blend;
        PART(SAMPLE_MASK, UINT) mask;
        PART(RASTERIZER2, D3D12_RASTERIZER_DESC2) raster;
        PART(DEPTH_STENCIL2, D3D12_DEPTH_STENCIL_DESC2) depth;
        PART(INPUT_LAYOUT, D3D12_INPUT_LAYOUT_DESC) layout;
        PART(IB_STRIP_CUT_VALUE, D3D12_INDEX_BUFFER_STRIP_CUT_VALUE) cut;
        PART(PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE) topology;
        PART(RENDER_TARGET_FORMATS, D3D12_RT_FORMAT_ARRAY) targets;
        PART(DEPTH_STENCIL_FORMAT, DXGI_FORMAT) depth_format;
        PART(SAMPLE_DESC, DXGI_SAMPLE_DESC) samples;
        PART(FLAGS, D3D12_PIPELINE_STATE_FLAGS) flags;
    } s;
    s.root.v = root;
    s.vs.v = code(a->hVertexShader);
    s.ps.v = code(a->hPixelShader);
    s.ds.v = code(a->hDomainShader);
    s.hs.v = code(a->hHullShader);
    s.gs.v = code(a->hGeometryShader);
    if (Shader *g = obj<Shader>(a->hGeometryShader); g && g->stream)
        s.stream.v = {g->stream->entries.data(), (UINT)g->stream->entries.size(), g->stream->strides.data(), (UINT)g->stream->strides.size(), g->stream->rasterized};
    s.blend.v = state(a->hBlendState, opaque);
    s.mask.v = a->SampleMask;
    s.raster.v = state(a->hRasterizerState, plain);
    s.depth.v = state(a->hDepthStencilState, no_depth);
    if (Layout *l = obj<Layout>(a->hElementLayout))
        s.layout.v = {l->e, l->count};
    s.cut.v = (D3D12_INDEX_BUFFER_STRIP_CUT_VALUE)a->IBStripCutValue;
    s.topology.v = (D3D12_PRIMITIVE_TOPOLOGY_TYPE)a->PrimitiveTopologyType;
    s.targets.v.NumRenderTargets = a->NumRenderTargets;
    memcpy(s.targets.v.RTFormats, a->RTVFormats, sizeof(s.targets.v.RTFormats));
    s.depth_format.v = a->DSVFormat;
    s.samples.v = a->SampleDesc.Count ? a->SampleDesc : DXGI_SAMPLE_DESC{1, 0};
    s.flags.v = (D3D12_PIPELINE_STATE_FLAGS)a->Flags;
    D3D12_PIPELINE_STATE_STREAM_DESC d = {sizeof(s), &s};
    hr = d3d(h)->CreatePipelineState(&d, IID_PPV_ARGS(p));
    NOTE("graphics pipeline: %u targets, format %d, topology %d, vs %u ps %u bytes, %u inputs: 0x%08lx", a->NumRenderTargets, a->RTVFormats[0], a->PrimitiveTopologyType,
         (unsigned)s.vs.v.BytecodeLength, (unsigned)s.ps.v.BytecodeLength, s.layout.v.NumElements, hr);
    return hr;
}

/* ---- pipeline libraries ---- Empty ones: a pipeline taken from a library is built like any other, and the shader caches below do the rest. */
static SIZE_T APIENTRY LibrarySize(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_PIPELINE_LIBRARY_0010 *) { return sizeof(UINT64); }
static HRESULT APIENTRY CreateLibrary(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_PIPELINE_LIBRARY_0010 *a, D3D12DDI_HPIPELINELIBRARY)
{ NOTE("pipeline library from %u bytes", (UINT)a->InitialDataSize); return S_OK; }
static void APIENTRY DestroyLibrary(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINELIBRARY) {}
static HRESULT APIENTRY AddToLibrary(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINELIBRARY, D3D12DDI_HPIPELINESTATE, UINT) { return S_OK; }
static SIZE_T APIENTRY SerializedSize(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINELIBRARY) { return sizeof(UINT64); }
static HRESULT APIENTRY SerializeLibrary(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINELIBRARY, void *blob) { memset(blob, 0, sizeof(UINT64)); return S_OK; }

/* ---- queries and indirect commands ---- */
static HRESULT APIENTRY CreateQueryHeap(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_QUERY_HEAP_0001 *a, D3D12DDI_HQUERYHEAP out)
{
    auto **p = obj<ID3D12QueryHeap *>(out);
    *p = nullptr;
    D3D12_QUERY_HEAP_DESC d = {(D3D12_QUERY_HEAP_TYPE)a->Type, a->Count, 0};
    HRESULT hr = d3d(h)->CreateQueryHeap(&d, IID_PPV_ARGS(p));
    NOTE("query heap type %d, %u queries: 0x%08lx", a->Type, a->Count, hr);
    return hr;
}

SAME(D3D12DDI_INDIRECT_ARGUMENT_DESC, D3D12_INDIRECT_ARGUMENT_DESC);
static HRESULT APIENTRY CreateCommandSignature(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_COMMAND_SIGNATURE_0001 *a, D3D12DDI_HCOMMANDSIGNATURE out)
{
    auto **p = obj<ID3D12CommandSignature *>(out);
    *p = nullptr;
    D3D12_COMMAND_SIGNATURE_DESC d = {a->ByteStride, a->NumArgumentDescs, (const D3D12_INDIRECT_ARGUMENT_DESC *)a->pArgumentDescs, 0};
    ID3D12RootSignature *root = a->hRootSignature.pDrvPrivate ? *obj<ID3D12RootSignature *>(a->hRootSignature) : nullptr;
    HRESULT hr = d3d(h)->CreateCommandSignature(&d, root, IID_PPV_ARGS(p));
    NOTE("command signature: stride %u, %u arguments, the last of type %d, root signature %d: 0x%08lx", a->ByteStride, a->NumArgumentDescs,
         a->NumArgumentDescs ? (int)a->pArgumentDescs[a->NumArgumentDescs - 1].Type : -1, root != nullptr, hr);
    return hr;
}

/* ---- queues, pools, recorders, lists ---- */
static D3D12_COMMAND_LIST_TYPE type_of(D3D12DDI_COMMAND_QUEUE_FLAGS f)
{
    return f & D3D12DDI_COMMAND_QUEUE_FLAG_3D ? D3D12_COMMAND_LIST_TYPE_DIRECT : f & D3D12DDI_COMMAND_QUEUE_FLAG_COMPUTE ? D3D12_COMMAND_LIST_TYPE_COMPUTE : D3D12_COMMAND_LIST_TYPE_COPY;
}

static void on_submit_thread(void *arg)
{
    Queue *q = (Queue *)arg;
    binding_thread(&q->dev->bind);
    context_of_this_thread(q->ctx);
}

static HRESULT APIENTRY CreateQueue(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATECOMMANDQUEUE_0050 *a, D3D12DDI_HCOMMANDQUEUE out, D3D12DDI_HRTCOMMANDQUEUE rt)
{
    Queue *q = new (out.pDrvPrivate) Queue{};
    D3D12_COMMAND_QUEUE_DESC d = {type_of(a->QueueFlags)};
    q->dev = obj<Device>(h);
    q->rt = rt;
    HRESULT hr = context_open(&q->dev->bind, rt, &q->ctx);
    if (FAILED(hr))
        return hr;
    hr = d3d(h)->CreateCommandQueue(&d, IID_PPV_ARGS(&q->queue));
    if (FAILED(hr)) {
        context_close(&q->dev->bind, rt, q->ctx);
        return hr;
    }
    glue_on_submit_thread(q->queue, on_submit_thread, q);
    /* The runtime wants the work submitted on the thread that calls. Known cost: 10 to 14 % of the frames off screen against vkd3d-proton with its own
       submission thread; in a window this driver is faster all the same. */
    if (FAILED(hr = glue_inline(q->queue))) {
        q->queue->Release();
        q->queue = nullptr;
        context_close(&q->dev->bind, rt, q->ctx);
        return hr;
    }
    NOTE("queue flags 0x%x on context %d", a->QueueFlags, q->ctx);
    return S_OK;
}
static void APIENTRY DestroyQueue(D3D12DDI_HDEVICE, D3D12DDI_HCOMMANDQUEUE h)
{
    Queue *q = obj<Queue>(h);
    if (!q->queue)
        return;
    glue_drain(q->queue);
    q->queue->Release();
    context_close(&q->dev->bind, q->rt, q->ctx);
    q->queue = nullptr;
}

/* The work is with the kernel when this returns: the runtime's signals and waits on the queue's context come after it in the right order. */
static void APIENTRY Execute(D3D12DDI_HCOMMANDQUEUE h, UINT count, const D3D12DDI_HCOMMANDLIST *lists)
{
    Queue *q = obj<Queue>(h);
    std::vector<ID3D12CommandList *> native_lists(count);
    for (UINT i = 0; i < count; i++)
        native_lists[i] = obj<List>(lists[i])->cl;
    const uint32_t before = q->dev->bind.submits, foreign = q->dev->bind.foreign;
    {
        Stage stage(STAGE_EXECUTE);
        context_of_this_thread(q->ctx);
        q->queue->ExecuteCommandLists(count, native_lists.data());
        context_of_this_thread(0);
    }
    NOTE("execute %u lists on context %d: %u submissions, %u of them from other threads", count, q->ctx, q->dev->bind.submits - before, q->dev->bind.foreign - foreign);
}
/* The runtime signals and waits on the context itself. */
static void APIENTRY SignalFence(D3D12DDI_HCOMMANDQUEUE, D3D12DDIARG_FENCE_OPERATION *) {}
static void APIENTRY WaitForFence(D3D12DDI_HCOMMANDQUEUE, D3D12DDIARG_FENCE_OPERATION *) {}
static HRESULT APIENTRY CreateFence(D3D12DDI_HDEVICE, D3D12DDI_HFENCE, const D3D12DDIARG_CREATE_FENCE *) { return S_OK; }

static HRESULT APIENTRY CreatePool(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_COMMAND_POOL_0040 *, D3D12DDI_HCOMMANDPOOL_0040 h) { new (h.pDrvPrivate) Pool{}; return S_OK; }
static void APIENTRY DestroyPool(D3D12DDI_HDEVICE, D3D12DDI_HCOMMANDPOOL_0040 h) { Pool *p = obj<Pool>(h); if (p->alloc) p->alloc->Release(); *p = {}; }
static void APIENTRY ResetPool(D3D12DDI_HDEVICE, D3D12DDI_HCOMMANDPOOL_0040 h)
{
    Pool *p = obj<Pool>(h);
    HRESULT hr = p->alloc ? p->alloc->Reset() : S_OK;
    if (FAILED(hr))
        say("command pool reset: 0x%08lx", hr);
}
static HRESULT APIENTRY CreateRecorder(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_COMMAND_RECORDER_0040 *, D3D12DDI_HCOMMANDRECORDER_0040 h) { new (h.pDrvPrivate) Recorder{}; return S_OK; }
static void APIENTRY SetTargetPool(D3D12DDI_HDEVICE, D3D12DDI_HCOMMANDRECORDER_0040 r, D3D12DDI_HCOMMANDPOOL_0040 p) { obj<Recorder>(r)->pool = obj<Pool>(p); }

static HRESULT APIENTRY CreateList(D3D12DDI_HDEVICE h, const D3D12DDIARG_CREATE_COMMAND_LIST_0040 *a, D3D12DDI_HCOMMANDLIST out, D3D12DDI_HRTCOMMANDLIST rt)
{
    List *l = new (out.pDrvPrivate) List{};
    l->dev = obj<Device>(h);
    l->rt = rt;
    l->type = a->Type == D3D12DDI_COMMAND_LIST_TYPE_BUNDLE ? D3D12_COMMAND_LIST_TYPE_BUNDLE : type_of(a->QueueFlags);
    HRESULT hr = d3d(h)->CreateCommandList1(0, l->type, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&l->cl));
    l->dev->bind.core.pfnSetCommandListDDITableCb(rt, l->dev->adapter->lists[0]);
    NOTE("command list type %d (queue flags 0x%x, list flags 0x%x): 0x%08lx", l->type, a->QueueFlags, a->CommandListFlags, hr);
    return hr;
}
static void APIENTRY DestroyList(D3D12DDI_HDEVICE, D3D12DDI_HCOMMANDLIST h) { List *l = obj<List>(h); if (l->cl) l->cl->Release(); *l = {}; }

/* There are none. A refusal here would remove the runtime's device. */
static HRESULT APIENTRY MetaCommands(D3D12DDI_HDEVICE, UINT *count, D3D12DDIARG_META_COMMAND_DESC *) { *count = 0; return S_OK; }

static void APIENTRY NodeMap(D3D12DDI_HDEVICE, UINT n, UINT *map) { for (UINT i = 0; i < n; i++) map[i] = i; }
static UINT APIENTRY AdapterMask(D3D12DDI_HDEVICE) { return 1; }
static UINT APIENTRY PresentDataSize(D3D12DDI_HDEVICE, const D3D12DDIARG_PRESENT_0001 *) { return 0; }
static void APIENTRY MipPacking(D3D12DDI_HDEVICE, D3D12DDI_HRESOURCE, UINT *mips, UINT *tiles) { *mips = *tiles = 0; }

void fill_device(D3D12DDI_DEVICE_FUNCS_CORE_0109 *t)
{
    t->pfnCheckFormatSupport = CheckFormatSupport;
    t->pfnCheckMultisampleQualityLevels = CheckQualityLevels;
    t->pfnGetMipPacking = MipPacking;
    t->pfnCalcPrivateElementLayoutSize = size_of<Layout>;
    t->pfnCreateElementLayout = CreateElementLayout;
    t->pfnDestroyElementLayout = forget;
    t->pfnCalcPrivateBlendStateSize = size_of<D3D12_BLEND_DESC>;
    t->pfnCreateBlendState = CreateBlend;
    t->pfnDestroyBlendState = forget;
    t->pfnCalcPrivateDepthStencilStateSize = size_of<D3D12_DEPTH_STENCIL_DESC2>;
    t->pfnCreateDepthStencilState = CreateDepth;
    t->pfnDestroyDepthStencilState = forget;
    t->pfnCalcPrivateRasterizerStateSize = size_of<D3D12_RASTERIZER_DESC2>;
    t->pfnCreateRasterizerState = CreateRaster;
    t->pfnDestroyRasterizerState = forget;
    t->pfnCalcPrivateShaderSize = size_of<Shader>;
    t->pfnCreateVertexShader = t->pfnCreatePixelShader = t->pfnCreateGeometryShader = t->pfnCreateComputeShader = CreateShader;
    t->pfnCalcPrivateGeometryShaderWithStreamOutput = size_of<Shader>;
    t->pfnCreateGeometryShaderWithStreamOutput = CreateStreamShader;
    t->pfnCalcPrivateTessellationShaderSize = size_of<Shader>;
    t->pfnCreateHullShader = t->pfnCreateDomainShader = CreateTessellationShader;
    t->pfnDestroyShader = DestroyShader;
    t->pfnCalcPrivateCommandQueueSize = size_of<Queue>;
    t->pfnCreateCommandQueue = GUARDED(CreateQueue);
    t->pfnDestroyCommandQueue = DestroyQueue;
    t->pfnCalcPrivateCommandPoolSize = size_of<Pool>;
    t->pfnCreateCommandPool = GUARDED(CreatePool);
    t->pfnDestroyCommandPool = DestroyPool;
    t->pfnResetCommandPool = ResetPool;
    t->pfnCalcPrivatePipelineStateSize = size_none;
    t->pfnCreatePipelineState = GUARDED(CreatePipeline);
    t->pfnDestroyPipelineState = drop;
    t->pfnCalcPrivateCommandListSize = size_of<List>;
    t->pfnCreateCommandList = GUARDED(CreateList);
    t->pfnDestroyCommandList = DestroyList;
    t->pfnCalcPrivateFenceSize = size_none;
    t->pfnCreateFence = GUARDED(CreateFence);
    t->pfnDestroyFence = forget;
    t->pfnCalcPrivateDescriptorHeapSize = size_none;
    t->pfnCreateDescriptorHeap = GUARDED(CreateDescriptorHeap);
    t->pfnDestroyDescriptorHeap = drop;
    t->pfnGetDescriptorSizeInBytes = DescriptorSize;
    t->pfnGetCPUDescriptorHandleForHeapStart = HeapStartCpu;
    t->pfnGetGPUDescriptorHandleForHeapStart = HeapStartGpu;
    t->pfnCreateShaderResourceView = CreateSrv;
    t->pfnCreateConstantBufferView = CreateCbv;
    t->pfnCreateSampler = CreateSampler;
    t->pfnCreateUnorderedAccessView = CreateUav;
    t->pfnCreateRenderTargetView = CreateRtv;
    t->pfnCreateDepthStencilView = CreateDsv;
    t->pfnCalcPrivateRootSignatureSize = size_none;
    t->pfnCreateRootSignature = GUARDED(CreateRootSignature);
    t->pfnDestroyRootSignature = drop;
    t->pfnMapHeap = GUARDED(MapHeap);
    t->pfnUnmapHeap = UnmapHeap;
    t->pfnCalcPrivateHeapAndResourceSizes = HeapAndResourceSizes;
    t->pfnCreateHeapAndResource = GUARDED(CreateHeapAndResource);
    t->pfnDestroyHeapAndResource = DestroyHeapAndResource;
    t->pfnMakeResident = MakeResident;
    t->pfnEvict = Evict;
    t->pfnCopyDescriptors = CopyDescriptors;
    t->pfnCopyDescriptorsSimple = CopyDescriptorsSimple;
    t->pfnCheckResourceVirtualAddress = ResourceAddress;
    t->pfnCheckResourceAllocationInfo = AllocationInfo;
    t->pfnCheckSubresourceInfo = SubresourceInfo;
    t->pfnCheckExistingResourceAllocationInfo = ExistingAllocationInfo;
    t->pfnCalcPrivateQueryHeapSize = size_none;
    t->pfnCreateQueryHeap = GUARDED(CreateQueryHeap);
    t->pfnDestroyQueryHeap = drop;
    t->pfnCalcPrivateCommandSignatureSize = size_none;
    t->pfnCreateCommandSignature = GUARDED(CreateCommandSignature);
    t->pfnDestroyCommandSignature = drop;
    t->pfnGetImplicitPhysicalAdapterMask = AdapterMask;
    t->pfnGetPresentPrivateDriverDataSize = PresentDataSize;
    t->pfnQueryNodeMap = NodeMap;
    t->pfnEnumerateMetaCommands = MetaCommands;
    t->pfnCalcPrivateCommandRecorderSize = size_of<Recorder>;
    t->pfnCreateCommandRecorder = GUARDED(CreateRecorder);
    t->pfnDestroyCommandRecorder = forget;
    t->pfnCommandRecorderSetCommandPoolAsTarget = SetTargetPool;
    t->pfnOpenHeapAndResource = GUARDED(OpenHeapAndResource);
    t->pfnCalcPrivateOpenedHeapAndResourceSizes = [](D3D12DDI_HDEVICE, auto...) { return D3D12DDI_HEAP_AND_RESOURCE_SIZES{sizeof(Heap), sizeof(Resource)}; };
    t->pfnCalcPrivatePipelineLibrarySize = LibrarySize;
    t->pfnCreatePipelineLibrary = GUARDED(CreateLibrary);
    t->pfnDestroyPipelineLibrary = DestroyLibrary;
    t->pfnAddPipelineStateToLibrary = GUARDED(AddToLibrary);
    t->pfnCalcSerializedLibrarySize = SerializedSize;
    t->pfnSerializeLibrary = GUARDED(SerializeLibrary);
    t->pfnCalcSerializedLibrarySize = [](D3D12DDI_HDEVICE, auto...) -> SIZE_T { return 0; };
    t->pfnCalcPrivateSchedulingGroupSize = size_none;
    t->pfnCalcPrivateMetaCommandSize = size_none;
    t->pfnCalcPrivateStateObjectSize = size_none;
    t->pfnCalcPrivateAddToStateObjectSize = size_none;
    t->pfnCalcPrivateMeshShaderSize = size_of<Shader>;
}

void fill_queue(D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001 *t)
{
    t->pfnExecuteCommandLists = Execute;
    t->pfnSignalFence = SignalFence;
    t->pfnWaitForFence = WaitForFence;
}
