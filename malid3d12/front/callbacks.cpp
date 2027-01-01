/* SPDX-License-Identifier: MIT
 * The runtime's callbacks as PanVK's libdrm layer gets them. The layer knows one context a device; a Direct3D 12 queue must submit on the context the
 * runtime made for it, or the runtime's own fence signals and waits have no order with the work. So:
 *   - a submission from a queue's submission thread goes to that queue's context, after a GPU wait for work of the device's own context it has not seen;
 *   - the layer's completion fence value is signalled on a fence of the context that did the work, so no fence ever goes backwards;
 *   - a CPU wait for the layer's fence waits for the newest value of every context (the layer takes "newest done" as "all done");
 *   - allocations go through the core layer, which wants to know of every one. */
#include "front.h"
#include <atomic>
#include <stdio.h>
#include <stdlib.h>

static thread_local int thread_ctx;
static thread_local Binding *thread_binding;
void context_of_this_thread(int index) { thread_ctx = index; }

/* The layer hands its callbacks the runtime's device only: find ours by it. */
static std::mutex all_lock;
static std::vector<Binding *> all;
static Binding *find(HANDLE rt)
{
    Binding *b = thread_binding;
    if (b && b->rt.handle == rt)
        return b;
    std::lock_guard<std::mutex> g(all_lock);
    for (Binding *k : all)
        if (k->rt.handle == rt)
            return k;
    return nullptr;
}

/* MALID3D12_TIME=1: how often and how long each step of a submission took, said when the process ends (a program need not close its device). The log itself would change the times. */
static std::atomic<uint64_t> stage_ticks[STAGES], stage_most[STAGES], stage_count[STAGES];
static void stages_say();
static bool timed() { static const bool on = getenv("MALID3D12_TIME") && !atexit(stages_say); return on; }
static uint64_t ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (uint64_t)t.QuadPart; }
Stage::Stage(int s) : stage(s), from(timed() ? ticks() : 0) {}
Stage::~Stage()
{
    if (!from)
        return;
    const uint64_t t = ticks() - from;
    stage_ticks[stage] += t;
    stage_count[stage]++;
    uint64_t most = stage_most[stage];
    while (t > most && !stage_most[stage].compare_exchange_weak(most, t))
        ;
}
static void stages_say()
{
    static const char *const names[STAGES] = {"execute", "submit callback", "signal callback", "CPU wait callback", "GPU wait"};
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    for (int i = 0; i < STAGES; i++)
        fprintf(stderr, "malid3d12: %s: %llu times, %.1f us each, longest %.2f ms\n", names[i], (unsigned long long)stage_count[i].load(),
                stage_count[i] ? stage_ticks[i] * 1e6 / hz.QuadPart / stage_count[i] : 0.0, stage_most[i] * 1e3 / hz.QuadPart);
}

static HRESULT wait_gpu(Binding *b, HANDLE context, D3DKMT_HANDLE fence, UINT64 value)
{
    D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMGPU w = {};
    w.hContext = context;
    w.ObjectCount = 1;
    w.ObjectHandleArray = &fence;
    w.MonitoredFenceValueArray = &value;
    b->waits++;
    Stage stage(STAGE_GPU_WAIT);
    return b->real.pfnWaitForSynchronizationObjectFromGpuCb(b->rt.handle, &w);
}

static HRESULT APIENTRY cb_create_context(HANDLE rt, D3DDDICB_CREATECONTEXTVIRTUAL *c)
{
    Binding *b = find(rt);
    HRESULT hr = b->real.pfnCreateContextVirtualCb(rt, c);
    if (SUCCEEDED(hr) && !b->ctx[0].used)
        b->ctx[0] = {c->hContext, 0, 0, true};
    NOTE("device context %p: 0x%08lx", c->hContext, hr);
    return hr;
}

static HRESULT APIENTRY cb_create_fence(HANDLE rt, D3DDDICB_CREATESYNCHRONIZATIONOBJECT2 *s)
{
    Binding *b = find(rt);
    HRESULT hr = b->real.pfnCreateSynchronizationObject2Cb(rt, s);
    if (SUCCEEDED(hr) && !b->ctx[0].fence)
        b->ctx[0].fence = s->hSyncObject;
    return hr;
}

static HRESULT APIENTRY cb_submit(HANDLE rt, const D3DDDICB_SUBMITCOMMAND *s)
{
    Stage stage(STAGE_SUBMIT);
    Binding *b = find(rt);
    int k = thread_ctx;
    b->submits++;
    if (!k) {
        b->foreign++;
        return b->real.pfnSubmitCommandCb(rt, s);
    }
    std::lock_guard<std::mutex> g(b->lock);
    Context &c = b->ctx[k];
    if (b->ctx[0].last > b->seen_device[k]) {
        HRESULT hr = wait_gpu(b, c.handle, b->ctx[0].fence, b->ctx[0].last);
        if (FAILED(hr))
            say("queue context %d cannot wait for the device's: 0x%08lx", k, hr);
        else
            b->seen_device[k] = b->ctx[0].last;
    }
    D3DDDICB_SUBMITCOMMAND own = *s;
    own.BroadcastContextCount = 1;
    own.BroadcastContext[0] = c.handle;
    return b->real.pfnSubmitCommandCb(rt, &own);
}

static HRESULT APIENTRY cb_signal(HANDLE rt, const D3DDDICB_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 *s)
{
    Stage stage(STAGE_SIGNAL);
    Binding *b = find(rt);
    if (s->ObjectCount != 1 || s->ObjectHandleArray[0] != b->ctx[0].fence)
        return b->real.pfnSignalSynchronizationObjectFromGpu2Cb(rt, s);
    std::lock_guard<std::mutex> g(b->lock);
    Context &c = b->ctx[thread_ctx];
    D3DDDICB_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 own = *s;
    own.ObjectHandleArray = &c.fence;
    own.BroadcastContextCount = 1;
    own.BroadcastContextArray = &c.handle;
    HRESULT hr = b->real.pfnSignalSynchronizationObjectFromGpu2Cb(rt, &own);
    if (SUCCEEDED(hr))
        c.last = s->MonitoredFenceValueArray[0];
    return hr;
}

static HRESULT APIENTRY cb_wait_cpu(HANDLE rt, const D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMCPU *w)
{
    Stage stage(STAGE_CPU_WAIT);
    Binding *b = find(rt);
    if (w->ObjectCount != 1 || w->ObjectHandleArray[0] != b->ctx[0].fence)
        return b->real.pfnWaitForSynchronizationObjectFromCpuCb(rt, w);
    D3DKMT_HANDLE fences[FRONT_CONTEXTS];
    UINT64 values[FRONT_CONTEXTS];
    D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMCPU own = *w;
    own.ObjectCount = 0;
    {   /* not held over the wait, which may block and need another queue's submission */
        std::lock_guard<std::mutex> g(b->lock);
        for (const Context &c : b->ctx)
            if (c.used && c.last) {
                fences[own.ObjectCount] = c.fence;
                values[own.ObjectCount++] = c.last;
            }
    }
    if (!own.ObjectCount)
        return b->real.pfnWaitForSynchronizationObjectFromCpuCb(rt, w);
    own.ObjectHandleArray = fences;
    own.FenceValueArray = values;
    return b->real.pfnWaitForSynchronizationObjectFromCpuCb(rt, &own);
}

static HRESULT APIENTRY cb_allocate(HANDLE rt, D3DDDICB_ALLOCATE *a)
{
    Binding *b = find(rt);
    std::vector<D3D12DDI_ALLOCATION_INFO_0022> info(a->NumAllocations);
    for (UINT i = 0; i < a->NumAllocations; i++) {
        const D3DDDI_ALLOCATIONINFO &from = a->pAllocationInfo[i];
        info[i] = {};
        info[i].pSystemMem = from.pSystemMem;
        info[i].pPrivateDriverData = from.pPrivateDriverData;
        info[i].PrivateDriverDataSize = from.PrivateDriverDataSize;
        info[i].VidPnSourceId = from.VidPnSourceId;
        info[i].Flags = from.Flags.Primary ? D3D12DDI_ALLOCATION_INFO_FLAGS_0022_PRIMARY : D3D12DDI_ALLOCATION_INFO_FLAGS_0022_NONE;
    }
    D3D12DDICB_ALLOCATE_0022 to = {};
    to.pPrivateDriverData = a->pPrivateDriverData;
    to.PrivateDriverDataSize = a->PrivateDriverDataSize;
    to.hResource = a->hResource;
    to.NumAllocations = a->NumAllocations;
    to.pAllocationInfo = info.data();
    HRESULT hr = b->core.pfnAllocateCb(b->rt, &to);
    for (UINT i = 0; i < a->NumAllocations; i++)
        a->pAllocationInfo[i].hAllocation = info[i].hAllocation;
    a->hKMResource = to.hKMResource;
    if (FAILED(hr))
        say("allocation refused: 0x%08lx", hr);
    return hr;
}

static HRESULT APIENTRY cb_deallocate(HANDLE rt, const D3DDDICB_DEALLOCATE *a)
{
    Binding *b = find(rt);
    D3D12DDICB_DEALLOCATE_0022 to = {};
    to.hResource = a->hResource;
    to.NumAllocations = a->NumAllocations;
    to.HandleList = a->HandleList;
    return b->core.pfnDeallocateCb(b->rt, &to);
}

void binding_thread(Binding *b) { thread_binding = b; }

void binding_init(Binding *b, const D3D12DDIARG_CREATEDEVICE_0109 *a)
{
    b->rt = a->hRTDevice;
    b->real = b->shown = *a->pKTCallbacks;
    b->core = *a->p12UMCallbacks_0062;
    b->shown.pfnCreateContextVirtualCb = cb_create_context;
    b->shown.pfnCreateSynchronizationObject2Cb = cb_create_fence;
    b->shown.pfnSubmitCommandCb = cb_submit;
    b->shown.pfnSignalSynchronizationObjectFromGpu2Cb = cb_signal;
    b->shown.pfnWaitForSynchronizationObjectFromCpuCb = cb_wait_cpu;
    b->shown.pfnAllocateCb = cb_allocate;
    b->shown.pfnDeallocateCb = cb_deallocate;
    std::lock_guard<std::mutex> g(all_lock);
    all.push_back(b);
}

void binding_fini(Binding *b)
{
    std::lock_guard<std::mutex> g(all_lock);
    for (size_t i = 0; i < all.size(); i++)
        if (all[i] == b)
            all.erase(all.begin() + i--);
    if (thread_binding == b)
        thread_binding = nullptr;
}

/* The context of a Direct3D 12 queue, with the private data the layer gives its own (MW_VCONTEXT_CREATE: magic, version). */
HRESULT context_open(Binding *b, D3D12DDI_HRTCOMMANDQUEUE rt, int *index)
{
    UINT create[2] = {0x3143564d, 1};        /* the kernel writes it back: read-only memory here is an invalid parameter */
    int k = 1;
    std::lock_guard<std::mutex> g(b->lock);
    while (k < FRONT_CONTEXTS && b->ctx[k].used)
        k++;
    if (k == FRONT_CONTEXTS)
        return E_OUTOFMEMORY;
    D3DDDICB_CREATECONTEXTVIRTUAL c = {};
    c.EngineAffinity = 1;
    c.pPrivateDriverData = create;
    c.PrivateDriverDataSize = sizeof(create);
    HRESULT hr = b->core.pfnCreateContextVirtualCb(rt, &c);
    if (FAILED(hr)) {
        say("queue context refused: 0x%08lx", hr);
        return hr;
    }
    D3DDDICB_CREATESYNCHRONIZATIONOBJECT2 s = {};
    s.Info.Type = D3DDDI_MONITORED_FENCE;
    s.Info.MonitoredFence.EngineAffinity = 1;
    hr = b->real.pfnCreateSynchronizationObject2Cb(b->rt.handle, &s);
    if (FAILED(hr)) {
        D3DDDICB_DESTROYCONTEXT d = {c.hContext};
        say("queue fence refused: 0x%08lx", hr);
        (void)b->core.pfnDestroyContextCb(rt, &d);
        return hr;
    }
    b->ctx[k] = {c.hContext, s.hSyncObject, 0, true};
    b->seen_device[k] = 0;
    *index = k;
    NOTE("queue context %d: %p, fence 0x%x", k, c.hContext, (unsigned)s.hSyncObject);
    return S_OK;
}

void context_close(Binding *b, D3D12DDI_HRTCOMMANDQUEUE rt, int k)
{
    Context c = b->ctx[k];
    if (c.last) {
        /* Events that wait for this fence are armed: let it reach its last value before it goes. */
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMCPU w = {};
        w.ObjectCount = 1;
        w.ObjectHandleArray = &c.fence;
        w.FenceValueArray = &c.last;
        w.hAsyncEvent = done;
        if (FAILED(b->real.pfnWaitForSynchronizationObjectFromCpuCb(b->rt.handle, &w)) || WaitForSingleObject(done, 5000))
            say("queue context %d closed with work left", k);
        CloseHandle(done);
    }
    std::lock_guard<std::mutex> g(b->lock);
    b->ctx[k].used = false;
    D3DDDICB_DESTROYSYNCHRONIZATIONOBJECT s = {};
    s.hSyncObject = c.fence;
    (void)b->real.pfnDestroySynchronizationObjectCb(b->rt.handle, &s);
    D3DDDICB_DESTROYCONTEXT d = {c.handle};
    (void)b->core.pfnDestroyContextCb(rt, &d);
}
