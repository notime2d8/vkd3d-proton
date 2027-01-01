/* SPDX-License-Identifier: MIT
 * Shared textures, swap chain buffers among them, and presents. Another process (the desktop's compositor), another device or the Direct3D 11 driver reads such
 * a texture, so its memory is the runtime's own allocation, linear, with the description the Direct3D 11 driver opens one by. */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include "front.h"

/* ---- linear images ----
 * vkd3d-proton knows no linear textures. While a swap chain buffer is made, the images it asks for are made linear on their way to PanVK. */
static thread_local bool linear;
static PFN_vkGetInstanceProcAddr real_instance_proc;
static PFN_vkGetDeviceProcAddr real_device_proc;
static PFN_vkCreateImage real_create_image;
static PFN_vkGetImageSubresourceLayout real_layout;
static thread_local VkImage last_image;
static thread_local VkDevice last_device;
static PFN_vkGetDeviceImageMemoryRequirements real_image_requirements;

static VKAPI_ATTR VkResult VKAPI_CALL create_image(VkDevice dev, const VkImageCreateInfo *info, const VkAllocationCallbacks *alloc, VkImage *image)
{
    VkImageCreateInfo own = *info;
    if (linear)
        own.tiling = VK_IMAGE_TILING_LINEAR;
    const VkResult r = real_create_image(dev, &own, alloc, image);
    if (linear && r == VK_SUCCESS) {
        last_image = *image;
        last_device = dev;
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL image_requirements(VkDevice dev, const VkDeviceImageMemoryRequirements *info, VkMemoryRequirements2 *out)
{
    VkDeviceImageMemoryRequirements own = *info;
    VkImageCreateInfo image = *info->pCreateInfo;
    if (linear)
        image.tiling = VK_IMAGE_TILING_LINEAR;
    own.pCreateInfo = &image;
    real_image_requirements(dev, &own, out);
}

static PFN_vkVoidFunction replace(const char *name, PFN_vkVoidFunction f)
{
    if (f && !strcmp(name, "vkGetImageSubresourceLayout"))
        real_layout = (PFN_vkGetImageSubresourceLayout)f;
    if (f && !strcmp(name, "vkCreateImage")) {
        real_create_image = (PFN_vkCreateImage)f;
        return (PFN_vkVoidFunction)create_image;
    }
    if (f && (!strcmp(name, "vkGetDeviceImageMemoryRequirements") || !strcmp(name, "vkGetDeviceImageMemoryRequirementsKHR"))) {
        real_image_requirements = (PFN_vkGetDeviceImageMemoryRequirements)f;
        return (PFN_vkVoidFunction)image_requirements;
    }
    return f;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_proc(VkDevice dev, const char *name) { return replace(name, real_device_proc(dev, name)); }
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL instance_proc(VkInstance instance, const char *name)
{
    PFN_vkVoidFunction f = real_instance_proc(instance, name);
    if (f && !strcmp(name, "vkGetDeviceProcAddr")) {
        real_device_proc = (PFN_vkGetDeviceProcAddr)f;
        return (PFN_vkVoidFunction)device_proc;
    }
    if (!strcmp(name, "vkGetInstanceProcAddr"))
        return (PFN_vkVoidFunction)instance_proc;
    return replace(name, f);
}
void *surface_instance_proc(void *real)
{
    real_instance_proc = (PFN_vkGetInstanceProcAddr)real;
    return (void *)instance_proc;
}

/* ---- the description the desktop's driver opens a surface by (SharedDesc.h of its front end; its numbers are Mesa's) ---- */
struct SharedDesc {
    uint32_t magic[2], size, target, format, width, height, depth, layers, last_level, samples, storage_samples, bind, usage, dxgi, levels;
};
enum { TARGET_2D = 2, BIND_RENDER_TARGET = 1 << 1, BIND_SAMPLER_VIEW = 1 << 3, BIND_DISPLAY_TARGET = 1 << 7, BIND_SHADER_IMAGE = 1 << 15, BIND_SHARED = 1 << 20, BIND_LINEAR = 1 << 21 };
static const struct { DXGI_FORMAT dxgi; uint32_t mesa, bytes, scanout; } formats[] = {
    {DXGI_FORMAT_B8G8R8A8_UNORM, 105, 4, 21}, {DXGI_FORMAT_B8G8R8X8_UNORM, 282, 4, 21}, {DXGI_FORMAT_R8G8B8A8_UNORM, 84, 4, 32},
    {DXGI_FORMAT_R10G10B10A2_UNORM, 114, 4, 0}, {DXGI_FORMAT_R16G16B16A16_FLOAT, 56, 8, 0},
    {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, 349, 4, 0}, {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 346, 4, 0}, {DXGI_FORMAT_R11G11B10_FLOAT, 124, 4, 0}, {DXGI_FORMAT_R8_UNORM, 81, 1, 0},
    {DXGI_FORMAT_R8G8_UNORM, 82, 2, 0}, {DXGI_FORMAT_R16_FLOAT, 53, 2, 0}, {DXGI_FORMAT_R16G16_FLOAT, 54, 4, 0}, {DXGI_FORMAT_R32_FLOAT, 21, 4, 0},
    {DXGI_FORMAT_R32G32B32A32_FLOAT, 24, 16, 0}, {DXGI_FORMAT_R16_UNORM, 57, 2, 0}, {DXGI_FORMAT_R16G16_UNORM, 58, 4, 0},
};

typedef void (*BeginCreate)(void *, void *, unsigned, unsigned, const void *, unsigned);
typedef unsigned (*End)(void);
typedef void (*Destroy)(void *, void *);
typedef void (*Two)(unsigned, unsigned);
template <class F> static F layer(Device *d, const char *name) { return (F)(void *)GetProcAddress(d->vulkan, name); }

bool surface_fits(const D3D12_RESOURCE_DESC1 *r)
{
    for (const auto &f : formats)
        if (f.dxgi == r->Format && r->Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && r->Layout == D3D12_TEXTURE_LAYOUT_UNKNOWN && r->DepthOrArraySize == 1 && r->MipLevels == 1 && r->SampleDesc.Count == 1)
            return true;
    return false;
}

/* What a linear texture takes: never less than that is told to the runtime, for its question comes before the texture. 0: not one that can be shared. */
UINT64 surface_size(const D3D12_RESOURCE_DESC1 *r)
{
    for (const auto &f : formats)
        if (f.dxgi == r->Format && surface_fits(r))
            return ((((r->Width * f.bytes + 63) & ~63ull) * r->Height) + 0xffff) & ~0xffffull;
    return 0;
}

/* Who asks for this texture? The interface does not say whether it will be shared: heap, resource and use flags of a swap chain's buffer or of a texture
 * made with D3D12_HEAP_FLAG_SHARED are those of any other, the runtime's handle is never null, and the kernel's name of the resource is not given either
 * (guessing it from the allocation's works only until handles are used again). So the call stack is looked at, and only for a texture that could be a
 * swap chain's buffer. An overlay's hook between DXGI and the runtime does no harm: DXGI is still further up. If the walk ends before the start of the
 * thread (a hook without unwind data, a stack of the program's own), the answer is UNKNOWN: laid out as a buffer of DXGI's, but not offered to the
 * display hardware. The picture is right, and it costs a copy, or an ordinary render target its tiling. */
Caller caller()
{
    struct Range {
        uintptr_t from, to;
        Range(const wchar_t *name) : from((uintptr_t)GetModuleHandleW(name)), to(from) {
            if (from)
                to += ((const IMAGE_NT_HEADERS *)(from + ((const IMAGE_DOS_HEADER *)from)->e_lfanew))->OptionalHeader.SizeOfImage;
        }
        bool has(const void *p) const { return (uintptr_t)p >= from && (uintptr_t)p < to; }
    };
    static const Range dxgi(L"dxgi.dll"), ntdll(L"ntdll.dll");
    void *frames[62];
    const USHORT n = RtlCaptureStackBackTrace(1, 62, frames, nullptr);
    for (USHORT i = 0; i < n; i++)
        if (dxgi.has(frames[i]))
            return CALLER_DXGI;
    return n && ntdll.has(frames[n - 1]) ? CALLER_PROGRAM : CALLER_UNKNOWN;
}

/* The next memory PanVK allocates on this thread becomes the runtime's allocation for its resource. */
void surface_begin(Device *d, void *runtime_resource, const D3D12_RESOURCE_DESC1 *r, bool primary, bool shown)
{
    SharedDesc s = {{0x494c414d, 0x31524853}, sizeof(s), TARGET_2D};
    uint32_t pitch = 0, scanout = 0;
    for (const auto &f : formats)
        if (f.dxgi == r->Format) {
            s.format = f.mesa;
            scanout = f.scanout;
            pitch = ((uint32_t)r->Width * f.bytes + 63) & ~63u;
        }
    s.width = (uint32_t)r->Width;
    s.height = r->Height;
    s.depth = s.layers = s.levels = 1;
    s.bind = BIND_RENDER_TARGET | BIND_SAMPLER_VIEW | BIND_SHARED | BIND_LINEAR | (shown ? BIND_DISPLAY_TARGET : 0) |
             (r->Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS ? BIND_SHADER_IMAGE : 0);
    s.dxgi = r->Format;
    layer<BeginCreate>(d, "malikm_shared_begin_create")(d->bind.rt.handle, runtime_resource, s.width, s.height, &s, sizeof(s));
    if (primary)
        layer<Two>(d, "malikm_shared_primary")(0, pitch);
    if (shown && scanout && s.width >= 64 && s.height >= 64)
        layer<Two>(d, "malikm_shared_scanout")(pitch, scanout);
    linear = true;
}

/* The same on an allocation the runtime opened for this device: a texture shared by another device or by the Direct3D 11 driver. */
bool surface_begin_open(Device *d, void *runtime_resource, const D3D12DDIARG_OPENHEAP_0003 *a, D3D12_RESOURCE_DESC1 *r)
{
    SharedDesc s = {};
    struct { uint32_t version, flags; uint64_t size; } info = {};     /* the start of MW_ALLOCATION_INFO, what the kernel driver is told (maliwddm_abi.h) */
    if (a->NumAllocations != 1 || !a->pOpenAllocationInfo)
        return false;
    const D3DDDI_OPENALLOCATIONINFO &one = a->pOpenAllocationInfo[0];
    const struct { const void *data; UINT size; } places[] = {{a->pPrivateDriverData, a->PrivateDriverDataSize}, {one.pPrivateDriverData, one.PrivateDriverDataSize}};
    bool found = false;
    for (const auto &p : places)
        for (UINT at = 0; p.data && !found && at + sizeof(s) <= p.size; at += 4) {
            memcpy(&s, (const char *)p.data + at, sizeof(s));
            found = s.magic[0] == 0x494c414d && s.magic[1] == 0x31524853 && s.size == sizeof(s);
        }
    if (one.pPrivateDriverData && one.PrivateDriverDataSize >= sizeof(info))
        memcpy(&info, one.pPrivateDriverData, sizeof(info));
    NOTE("open: description %s, target %u %ux%u format %u levels %u layers %u bind 0x%x, allocation 0x%x of %llu bytes", found ? "found" : "missing", s.target, s.width, s.height, s.dxgi,
         s.levels, s.layers, s.bind, one.hAllocation, (unsigned long long)info.size);
    if (!found || s.target != TARGET_2D || !s.width || !s.height || s.width > 16384 || s.height > 16384)
        return false;
    *r = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, s.width, s.height, (UINT16)s.layers, (UINT16)s.levels, (DXGI_FORMAT)s.dxgi, {s.samples ? s.samples : 1, 0}};
    r->Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS | (s.bind & BIND_RENDER_TARGET ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE) |
               (s.bind & BIND_SHADER_IMAGE ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE);
    if (!surface_fits(r))
        return false;
    /* The numbers come from another process: never more than the allocation has. */
    for (const auto &f : formats)
        if (f.dxgi == r->Format && (info.version != 1 || ((r->Width * f.bytes + 63) & ~63ull) * r->Height > info.size))
            return false;
    layer<void (*)(void *, void *, unsigned)>(d, "malikm_shared_begin_open")(d->bind.rt.handle, runtime_resource, one.hAllocation);
    layer<void (*)(unsigned long long)>(d, "malikm_shared_size")(info.size);
    linear = true;
    return true;
}

D3DKMT_HANDLE surface_end(Device *d)
{
    linear = false;
    return layer<End>(d, "malikm_shared_end")();
}
void surface_images(bool on) { linear = on; if (on) last_image = VK_NULL_HANDLE; }
/* A texture the CPU can reach: the runtime reads and writes it itself, through the heap's memory, so it is linear too. */
bool linear_image(LinearImage *out)
{
    if (!last_image)
        return false;
    if (!real_layout)
        real_layout = (PFN_vkGetImageSubresourceLayout)real_device_proc(last_device, "vkGetImageSubresourceLayout");
    *out = {last_device, (uint64_t)last_image};
    return real_layout != nullptr;
}
void linear_layout(const LinearImage &i, const D3D12_RESOURCE_DESC1 &d, UINT sub, UINT64 *offset, UINT64 *size, UINT64 *row, UINT64 *slice)
{
    const VkImageSubresource s = {VK_IMAGE_ASPECT_COLOR_BIT, sub % d.MipLevels, sub / d.MipLevels};
    VkSubresourceLayout l = {};
    real_layout((VkDevice)i.dev, (VkImage)i.image, &s, &l);
    *offset = l.offset;
    *size = l.size;
    *row = l.rowPitch;
    *slice = d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D ? l.depthPitch : l.size;
}
void surface_destroy(Device *d, void *runtime_resource) { layer<Destroy>(d, "malikm_shared_destroy")(d->bind.rt.handle, runtime_resource); }

/* ---- presents ---- The runtime does them itself; it asks for the allocation and the context the picture was drawn on. */
void APIENTRY surface_present(D3D12DDI_HCOMMANDLIST, D3D12DDI_HCOMMANDQUEUE hq, const D3D12DDIARG_PRESENT_0001 *a, D3D12DDI_PRESENT_0051 *out, D3D12DDI_PRESENT_CONTEXTS_0051 *contexts,
                              D3D12DDI_PRESENT_HWQUEUES_0051 *queues)
{
    Queue *q = obj<Queue>(hq);
    *out = {};
    out->BackBufferMultiplicity = 1;
    if (a->SurfacesToPresent)
        out->BroadcastSrcAllocation[0] = obj<Resource>(a->phSurfacesToPresent[0].hSurface)->allocation;
    if (a->hDstResource.pDrvPrivate)
        out->BroadcastDstAllocation[0] = obj<Resource>(a->hDstResource)->allocation;
    if (contexts) {
        *contexts = {};
        contexts->hContext = q->dev->bind.ctx[q->ctx].handle;
    }
    if (queues)
        *queues = {};
    NOTE("present of %u surfaces, flags 0x%x, interval %d, source %u: allocation 0x%x to 0x%x, context %d%s", a->SurfacesToPresent, *(const UINT *)&a->Flags, (int)a->FlipInterval,
         a->VidPnSourceID, out->BroadcastSrcAllocation[0], out->BroadcastDstAllocation[0], q->ctx, contexts ? "" : ", contexts not asked for");
}
