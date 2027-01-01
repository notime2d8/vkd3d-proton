/* SPDX-License-Identifier: MIT
 * OpenAdapter12, the tables, what the adapter reports, and the device. */
#include "front.h"
#include <stdarg.h>
#include <stdio.h>
#include <stddef.h>
#include <new>

bool talkative()
{
    static const bool on = GetEnvironmentVariableA("MALID3D12_LOG", nullptr, 0) != 0;
    return on;
}

void say(const char *format, ...)
{
    char line[600];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(line, sizeof(line) - 2, format, args);
    va_end(args);
    if (n < 0)
        return;
    strcat(line, "\n");
    OutputDebugStringA("malid3d12: ");
    OutputDebugStringA(line);
    if (talkative()) {
        char out[640];
        DWORD done, size = (DWORD)snprintf(out, sizeof(out), "malid3d12: %s", line);
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), out, size, &done, nullptr);
    }
}

/* The kernel driver's answer to KMTQAITYPE_UMDRIVERPRIVATE (MW_UMD_ADAPTER_INFO), by layout. */
struct AdapterInfo { UINT Magic, Size, Ddi, FeatureLevel, Dxgi12, Video, DecodeNode, VirtualMode, KmdBuild, More[7]; };
#define ADAPTER_INFO_MAGIC 0x3149574Du

template <class T> static HRESULT put(const D3D12DDIARG_GETCAPS *c, const T &v)
{
    if (c->DataSize < sizeof(T))
        return E_INVALIDARG;
    *(T *)c->pData = v;
    return S_OK;
}

/* Feature level 11_0 and shader model 6.0 (vkd3d-proton offers 6.2 and up only with separate denormal modes for 32 bits, which PanVK lacks), all
 * optional features off. compare_caps() says where the device could do more. */
static const D3D12DDI_SHADER_MODEL shader_models[] = {D3D12DDI_SHADER_MODEL_5_1_RELEASE_0011, D3D12DDI_SHADER_MODEL_6_0_RELEASE_0011};
#define WAVE_LANES 16

HRESULT refused(HRESULT hr, const char *call)
{
    const bool gone = hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG || hr == D3DDDIERR_DEVICEREMOVED;
    say("%s: 0x%08lx, the runtime gets \"%s\"", call, hr, gone ? "device removed" : "out of memory");
    return gone ? D3DDDIERR_DEVICEREMOVED : E_OUTOFMEMORY;
}

HRESULT get_caps(Adapter *a, const D3D12DDIARG_GETCAPS *c)
{
    switch (c->Type) {
    case D3D12DDICAPS_TYPE_0081_3DPIPELINESUPPORT1: {
        auto *p = (D3D12DDI_3DPIPELINESUPPORT1_DATA_0081 *)c->pData;
        p->MaximumDriverSupportedFeatureLevel = D3D12DDI_3DPIPELINELEVEL_11_0;
        return S_OK;
    }
    case D3D12DDICAPS_TYPE_3DPIPELINESUPPORT: return put(c, D3D12DDI_3DPIPELINELEVEL_11_0);
    case D3D12DDICAPS_TYPE_D3D12_OPTIONS: {
        D3D12DDI_D3D12_OPTIONS_DATA_0089 o = {};
        o.ResourceBindingTier = D3D12DDI_RESOURCE_BINDING_TIER_3;
        o.ResourceHeapTier = D3D12DDI_RESOURCE_HEAP_TIER_2;
        o.OutputMergerLogicOp = TRUE;
        o.WriteBufferImmediateQueueFlags = (D3D12DDI_COMMAND_QUEUE_FLAGS)(D3D12DDI_COMMAND_QUEUE_FLAG_3D | D3D12DDI_COMMAND_QUEUE_FLAG_COMPUTE | D3D12DDI_COMMAND_QUEUE_FLAG_COPY);
        return put(c, o);
    }
    case D3D12DDICAPS_TYPE_SHADER: {
        D3D12DDI_SHADER_CAPS_0084 s = {};
        s.WaveOps = TRUE;
        s.WaveLaneCountMin = s.WaveLaneCountMax = WAVE_LANES;
        s.TotalLaneCount = 4 * 2 * WAVE_LANES;
        s.Int64Ops = TRUE;
        return put(c, s);
    }
    case D3D12DDICAPS_TYPE_0011_SHADER_MODELS: {
        auto *m = (D3D12DDI_D3D12_SHADER_MODELS_DATA_0011 *)c->pData;
        if (m->pShaderModelsSupported)
            for (UINT i = 0; i < *m->pNumShaderModelsSupported && i < ARRAYSIZE(shader_models); i++)
                m->pShaderModelsSupported[i] = shader_models[i];
        else
            *m->pNumShaderModelsSupported = ARRAYSIZE(shader_models);
        return S_OK;
    }
    case D3D12DDICAPS_TYPE_MEMORY_ARCHITECTURE: {
        D3D12DDI_MEMORY_ARCHITECTURE_CAPS_0041 m = {};
        m.UMA = TRUE;
#ifdef _M_ARM64EC
        /* In an x64 process the runtime makes no device without this. Nothing depends on it here: all memory a program maps is coherent without it. */
        m.IOCoherent = TRUE;
#endif
        return put(c, m);
    }
    case D3D12DDICAPS_TYPE_TEXTURE_LAYOUT_SETS: {
        D3D12DDI_ROW_MAJOR_LAYOUT_CAPS r = {};
        r.SubCaps[0] = {16, 512, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
        return put(c, r);
    }
    /* The runtime refuses a zero. Vulkan buffers here end below 4 GB. */
    case D3D12DDICAPS_TYPE_GPUVA_CAPS: return put(c, D3D12DDI_GPUVA_CAPS_0004{32});
    case D3D12DDICAPS_TYPE_OPTIONS_0110: return put(c, D3D12DDI_OPTIONS_DATA_0110{D3D12DDI_EXECUTE_INDIRECT_TIER_1_0});
    case D3D12DDICAPS_TYPE_ARCHITECTURE_INFO: return put(c, D3D12DDI_ARCHITECTURE_INFO_DATA{TRUE});
    case D3D12DDICAPS_TYPE_OPTIONS_0102: {
        D3D12DDI_OPTIONS_DATA_0102 o = {};
        o.SupportedSampleCountsWithNoOutputs = 1;
        o.MaxSamplerDescriptorHeapSize = 4000;
        o.MaxSamplerDescriptorHeapSizeWithStaticSamplers = 2048;
        o.MaxViewDescriptorHeapSize = 1000000;
        return put(c, o);
    }
    default:
        /* Not offered: every structure of these questions means "no" when it is zero. */
        if (c->pData && c->DataSize)
            memset(c->pData, 0, c->DataSize);
        NOTE("caps %d (%u bytes): zero", (int)c->Type, c->DataSize);
        return S_OK;
    }
}

void compare_caps(ID3D12Device10 *dev)
{
    D3D12_FEATURE_DATA_D3D12_OPTIONS o = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS1 w = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS19 s = {};
    D3D12_FEATURE_DATA_SHADER_MODEL m = {D3D_SHADER_MODEL_6_8};
    D3D12_FEATURE_DATA_ARCHITECTURE1 a = {};
    HRESULT hr = dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof(o));
    dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &w, sizeof(w));
    dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS19, &s, sizeof(s));
    dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &m, sizeof(m));
    dev->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE1, &a, sizeof(a));
    NOTE("device has: options 0x%08lx, binding tier %d, heap tier %d, tiled %d, logic op %d, ROV %d, stencil ref %d, typed UAV %d, doubles %d, min precision %d", hr,
         o.ResourceBindingTier, o.ResourceHeapTier, o.TiledResourcesTier, o.OutputMergerLogicOp, o.ROVsSupported, o.PSSpecifiedStencilRefSupported,
         o.TypedUAVLoadAdditionalFormats, o.DoublePrecisionFloatShaderOps, o.MinPrecisionSupport);
    NOTE("device has: waves %d (%u to %u of %u), int64 %d, shader model 0x%x, UMA %d coherent %d, samplers %u (%u with static), views %u", w.WaveOps, w.WaveLaneCountMin,
         w.WaveLaneCountMax, w.TotalLaneCount, w.Int64ShaderOps, m.HighestShaderModel, a.UMA, a.CacheCoherentUMA, s.MaxSamplerDescriptorHeapSize,
         s.MaxSamplerDescriptorHeapSizeWithStaticSamplers, s.MaxViewDescriptorHeapSize);
    if (o.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3 || o.ResourceHeapTier < D3D12_RESOURCE_HEAP_TIER_2 || !w.WaveOps || w.WaveLaneCountMin != WAVE_LANES ||
        w.WaveLaneCountMax != WAVE_LANES || !w.Int64ShaderOps || !o.OutputMergerLogicOp || m.HighestShaderModel < D3D_SHADER_MODEL_6_0)
        say("the adapter reports more than the device has");
}

/* What is not written yet: does nothing, answers "out of memory" where a result is expected (see refused), and says so once. */
template <int K> static uintptr_t APIENTRY refusal()
{
    static bool said;
    if (!said)
        say("call %d of table %d is not there yet", K & 255, K >> 8);
    said = true;
    return (uintptr_t)(intptr_t)E_OUTOFMEMORY;
}
template <int K> struct Refusals {
    static void put(void **t, int n) { if ((K & 255) < n && !t[K & 255]) t[K & 255] = (void *)refusal<K>; if constexpr ((K & 255) != 0) Refusals<K - 1>::put(t, n); }
};
static_assert(sizeof(D3D12DDI_DEVICE_FUNCS_CORE_0109) <= 140 * sizeof(void *) && sizeof(D3D12DDI_COMMAND_LIST_FUNCS_3D_0108) <= 100 * sizeof(void *) &&
              sizeof(D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001) <= 16 * sizeof(void *), "more calls than refusals");
void fill_refusals(void **table, size_t bytes, const char *name)
{
    int n = (int)(bytes / sizeof(void *)), missing = 0;
    for (int i = 0; i < n; i++)
        missing += !table[i];
    NOTE("table %s: %d of %d calls", name, n - missing, n);
    if (*name == 'd') Refusals<0x000 + 139>::put(table, n);
    else if (*name == 'l') Refusals<0x100 + 99>::put(table, n);
    else if (*name == 'q') Refusals<0x200 + 15>::put(table, n);
    else Refusals<0x300 + 31>::put(table, n);
}

static HRESULT APIENTRY no_extended_features(D3D12DDI_HDEVICE, D3D12DDI_FEATURE_0020, UINT32 *count, D3D12DDI_FEATURE_0020 *) { *count = 0; return S_OK; }

template <class T, class F> static HRESULT table(void *out, SIZE_T size, F fill, const char *name)
{
    T t = {};
    fill(&t);
    fill_refusals((void **)&t, sizeof(t), name);
    if (size < sizeof(t))
        say("table %s: %u bytes wanted, %u written before", name, (unsigned)size, (unsigned)sizeof(t));
    memcpy(out, &t, size < sizeof(t) ? size : sizeof(t));
    return S_OK;
}

static HRESULT APIENTRY FillTable(D3D12DDI_HADAPTER h, D3D12DDI_TABLE_TYPE type, void *out, SIZE_T size, UINT number, D3D12DDI_HRTTABLE rt)
{
    Adapter *a = obj<Adapter>(h);
    NOTE("table %d number %u, %u bytes", (int)type, number, (unsigned)size);
    switch (type) {
    case D3D12DDI_TABLE_TYPE_DEVICE_CORE: return table<D3D12DDI_DEVICE_FUNCS_CORE_0109>(out, size, fill_device, "device");
    case D3D12DDI_TABLE_TYPE_COMMAND_LIST_3D:
        if (number < 2)
            a->lists[number] = rt;
        return table<D3D12DDI_COMMAND_LIST_FUNCS_3D_0108>(out, size, fill_list, "list");
    case D3D12DDI_TABLE_TYPE_COMMAND_QUEUE_3D: return table<D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001>(out, size, fill_queue, "queue");
    case D3D12DDI_TABLE_TYPE_0096_EXTENDED_FEATURES:
        return table<D3D12DDI_EXTENDED_FEATURES_FUNCS_0096>(out, size, [](auto *t) { t->pfnGetSupportedExtendedFeatures = no_extended_features; }, "extended");
    case D3D12DDI_TABLE_TYPE_DXGI: {
        void *t[32] = {};
        if (size > sizeof(t))
            return E_INVALIDARG;
        fill_refusals(t, size, "x");
        memcpy(out, t, size);
        return S_OK;
    }
    default:
        say("table %d is not known", (int)type);
        return E_NOTIMPL;
    }
}

static HRESULT APIENTRY NoOptionalTables(D3D12DDI_HADAPTER, UINT32 *count, D3D12DDI_TABLE_REQUEST *) { *count = 0; return S_OK; }

static HRESULT APIENTRY Versions(D3D12DDI_HADAPTER, UINT32 *count, UINT64 *versions)
{
    if (versions && *count)
        versions[0] = D3D12DDI_SUPPORTED_0110;
    *count = 1;
    return S_OK;
}

static HRESULT APIENTRY Caps(D3D12DDI_HADAPTER h, const D3D12DDIARG_GETCAPS *c) { return get_caps(obj<Adapter>(h), c); }

static void release(Adapter *a) { if (!--a->refs) delete a; }
static HRESULT APIENTRY CloseAdapter12(D3D12DDI_HADAPTER h) { release(obj<Adapter>(h)); return S_OK; }

static SIZE_T APIENTRY DeviceSize(D3D12DDI_HADAPTER, const D3D12DDIARG_CALCPRIVATEDEVICESIZE *) { return sizeof(Device); }

static HRESULT APIENTRY CreateDevice(D3D12DDI_HADAPTER h, const D3D12DDIARG_CREATEDEVICE_0109 *a)
{
    Device *d = new (a->hDrvDevice.pDrvPrivate) Device{};
    d->adapter = obj<Adapter>(h);
    d->adapter->refs++;
    HRESULT hr = device_open(d, a);
    if (FAILED(hr)) {
        say("no device: 0x%08lx", hr);
        release(d->adapter);
        d->~Device();
    }
    return hr;
}

static void APIENTRY DestroyDevice(D3D12DDI_HDEVICE h)
{
    Device *d = obj<Device>(h);
    Adapter *a = d->adapter;
    device_close(d);
    d->~Device();
    release(a);
}

/* x64 programs load an ARM64EC build of both. */
#ifdef _M_ARM64EC
#define VULKAN_FILE L"malid3d12_vk_x64.dll"
#else
#define VULKAN_FILE L"malid3d12_vk_arm64.dll"
#endif

/* PanVK beside this DLL, bound to the runtime's device through our copy of its callbacks. */
typedef void (*VirtualMode)(unsigned);
typedef int (*Bind)(void *, void *, const void *, const void *);
typedef void (*BindDone)(void);
typedef void (*Unbind)(void *);

HRESULT device_open(Device *d, const D3D12DDIARG_CREATEDEVICE_0109 *a)
{
    WCHAR path[MAX_PATH + 32];
    HMODULE self;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (const WCHAR *)&talkative, &self);
    GetModuleFileNameW(self, path, MAX_PATH);
    wcscpy(wcsrchr(path, L'\\') + 1, VULKAN_FILE);
    /* Submissions stay on the thread that makes them: PanVK's C runtime copies the environment when it is loaded. */
    WCHAR was[8];
    bool set = GetEnvironmentVariableW(L"MESA_VK_ENABLE_SUBMIT_THREAD", was, 8) != 0;
    if (!set)
        SetEnvironmentVariableW(L"MESA_VK_ENABLE_SUBMIT_THREAD", L"0");
    d->vulkan = LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!set)
        SetEnvironmentVariableW(L"MESA_VK_ENABLE_SUBMIT_THREAD", nullptr);
    if (!d->vulkan) {
        say("no %ls beside the driver: error %lu", VULKAN_FILE, GetLastError());
        return E_FAIL;
    }
    auto mode = (VirtualMode)(void *)GetProcAddress(d->vulkan, "malikm_virtual_mode");
    auto bind = (Bind)(void *)GetProcAddress(d->vulkan, "malikm_bind_d3dddi");
    auto done = (BindDone)(void *)GetProcAddress(d->vulkan, "malikm_bind_done");
    d->unbind = (Unbind)(void *)GetProcAddress(d->vulkan, "malikm_unbind_d3dddi");
    void *gipa = (void *)GetProcAddress(d->vulkan, "vk_icdGetInstanceProcAddr");
    if (!mode || !bind || !done || !d->unbind || !gipa) {
        say("%ls has no calls to bind it to a runtime's device", VULKAN_FILE);
        FreeLibrary(d->vulkan);
        return E_FAIL;
    }
    binding_init(&d->bind, a);
    mode(d->adapter->mode | 0x40000000u); /* MALIKM_VIRTUAL_FREE_WAITS: vkd3d-proton waits on a thread of its own */
    HRESULT hr = E_FAIL;
    unsigned id[2] = {};
    if (bind(d->adapter->rt.handle, a->hRTDevice.handle, &d->bind.shown, nullptr)) {
        say("PanVK did not take the runtime's device");
    } else {
        hr = glue_device(surface_instance_proc(gipa), &d->instance, (void **)&d->dev, id);
        done();
        if (FAILED(hr))
            d->unbind(a->hRTDevice.handle);
    }
    NOTE("device: 0x%08lx, vendor %x device %x, %u submissions so far", hr, id[0], id[1], d->bind.submits.load());
    if (FAILED(hr)) {
        binding_fini(&d->bind);
        FreeLibrary(d->vulkan);
        return hr;
    }
    compare_caps(d->dev);
    return S_OK;
}

void device_close(Device *d)
{
    ULONG left = d->dev->Release();
    NOTE("device closed, %lu references left; %u submissions, %u from other threads, %u GPU waits", left, d->bind.submits.load(), d->bind.foreign.load(), d->bind.waits.load());
    glue_instance_release(d->instance);
    d->unbind(d->bind.rt.handle);
    binding_fini(&d->bind);
    /* The library stays loaded: its worker threads and caches belong to the process. */
}

extern "C" __declspec(dllexport) HRESULT APIENTRY OpenAdapter12(D3D12DDIARG_OPENADAPTER *o)
{
    Adapter *a = new (std::nothrow) Adapter;
    if (!a)
        return E_OUTOFMEMORY;
    a->rt = o->hRTAdapter;
    a->cb = *o->pAdapterCallbacks;
    AdapterInfo info = {};
    D3DDDICB_QUERYADAPTERINFO q = {};
    q.pPrivateDriverData = &info;
    q.PrivateDriverDataSize = sizeof(info);
    HRESULT hr = a->cb.pfnQueryAdapterInfoCb(a->rt.handle, &q);
    if (FAILED(hr) || info.Magic != ADAPTER_INFO_MAGIC || info.Size < offsetof(AdapterInfo, KmdBuild) || !(info.VirtualMode & 1)) {
        say("not our kernel driver, or without GPU virtual addresses: 0x%08lx, mode 0x%x", hr, info.VirtualMode);
        delete a;
        return E_NOINTERFACE;
    }
    a->mode = info.VirtualMode;
    D3D12DDI_ADAPTERFUNCS_0109 f = {};
    f.pfnCalcPrivateDeviceSize = DeviceSize;
    f.pfnCreateDevice = CreateDevice;
    f.pfnCloseAdapter = CloseAdapter12;
    f.pfnGetSupportedVersions = Versions;
    f.pfnGetCaps = Caps;
    f.pfnGetOptionalDDITables = NoOptionalTables;
    f.pfnFillDDITable = FillTable;
    f.pfnDestroyDevice = DestroyDevice;
    static_assert(sizeof(f) == sizeof(*o->pAdapterFuncs), "adapter table");
    memcpy(o->pAdapterFuncs, &f, sizeof(f));
    o->hAdapter.pDrvPrivate = a;
    NOTE("adapter open, kernel driver %u, mode 0x%x", info.KmdBuild, info.VirtualMode);
    return S_OK;
}
