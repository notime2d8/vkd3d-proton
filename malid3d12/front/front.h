/* SPDX-License-Identifier: MIT
 * Direct3D 12 driver front: the runtime's driver interface (DDI build 0110) answered by a Direct3D 12 device that is linked in (vkd3d-proton) and
 * runs on PanVK. Objects of the runtime hold the public-interface object of the same kind; most calls only change the spelling of a structure. */
#pragma once
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
typedef LONG NTSTATUS;
#include <d3d9types.h>
#include <d3dkmthk.h>
#include <d3dumddi.h>
#include <d3d10umddi.h>
#include <d3d12umddi.h>
#include <stdint.h>
#include <atomic>
#include <mutex>
#include <vector>

#define FRONT_CONTEXTS 32

void say(const char *format, ...);            /* always, to the debugger; to stderr too with MALID3D12_LOG */
bool talkative();
enum { STAGE_EXECUTE, STAGE_SUBMIT, STAGE_SIGNAL, STAGE_CPU_WAIT, STAGE_GPU_WAIT, STAGES };
struct Stage { int stage; uint64_t from; explicit Stage(int s); ~Stage(); };
#define NOTE(...) do { if (talkative()) say(__VA_ARGS__); } while (0)

/* The runtime takes only two failures from a driver, "out of memory" and "device removed". Any other code makes it remove the device, so what this
   driver cannot do is answered with the first: the program's call fails, and the device lives on. */
HRESULT refused(HRESULT hr, const char *call);
template <auto F> struct Guard;
template <class... A, HRESULT (APIENTRY *F)(A...)> struct Guard<F> { template <const char *const *N> static HRESULT APIENTRY call(A... a) { const HRESULT hr = F(a...); return SUCCEEDED(hr) ? hr : refused(hr, *N); } };
#define GUARDED(f) []() { static constexpr const char *name = #f; return &Guard<&f>::template call<&name>; }()

struct Adapter {
    D3D12DDI_HRTADAPTER rt;
    D3DDDI_ADAPTERCALLBACKS cb;
    unsigned mode = 0;                        /* MW_UMD_ADAPTER_INFO.VirtualMode */
    D3D12DDI_HRTTABLE lists[2] = {};
    std::atomic<int> refs{1};
};

/* One virtual context of the kernel driver and the last value its own fence was told to reach. */
struct Context { HANDLE handle; D3DKMT_HANDLE fence; uint64_t last; bool used; };

/* The runtime's callbacks as PanVK's libdrm layer sees them (callbacks.cpp). */
struct Binding {
    D3DDDI_DEVICECALLBACKS real, shown;
    D3D12DDI_CORELAYER_DEVICECALLBACKS_0062 core;
    D3D12DDI_HRTDEVICE rt;
    std::mutex lock;
    Context ctx[FRONT_CONTEXTS] = {};         /* 0: the device's own, made by the layer */
    uint64_t seen_device[FRONT_CONTEXTS] = {};/* work of context 0 a queue's context already waits for */
    std::atomic<uint32_t> submits{0}, foreign{0}, waits{0};
};
void binding_init(Binding *b, const D3D12DDIARG_CREATEDEVICE_0109 *a);
void binding_fini(Binding *b);
HRESULT context_open(Binding *b, D3D12DDI_HRTCOMMANDQUEUE rt, int *index);
void context_close(Binding *b, D3D12DDI_HRTCOMMANDQUEUE rt, int index);
void context_of_this_thread(int index);       /* called once on a queue's submission thread */
void binding_thread(Binding *b);

struct Device {
    Adapter *adapter;
    Binding bind;
    HMODULE vulkan;
    void *instance;
    ID3D12Device10 *dev;
    void (*unbind)(void *);
};
struct Heap;
/* A linear texture in memory the CPU can reach (surface.cpp). */
struct LinearImage { void *dev; uint64_t image; };
struct Resource { ID3D12Resource *res; Heap *heap; UINT64 offset; D3D12_RESOURCE_DESC1 desc; D3DKMT_HANDLE allocation; void *rt; LinearImage linear; };
#define HEAP_FLAG_ALONE ((D3D12_HEAP_FLAGS)0x40000000)       /* VKD3D_HEAP_FLAG_NO_SUBALLOCATION */
struct Heap { ID3D12Heap *heap; D3D12DDI_HEAP_FLAGS flags; Resource whole; void *map; bool cpu; };
struct Pool { ID3D12CommandAllocator *alloc; };
struct Recorder { Pool *pool; };
struct List { ID3D12GraphicsCommandList9 *cl; ID3D12CommandAllocator *own; D3D12_COMMAND_LIST_TYPE type; Device *dev; D3D12DDI_HRTCOMMANDLIST rt; bool open; FLOAT blend[4]; };
struct Queue { ID3D12CommandQueue *queue; Device *dev; D3D12DDI_HRTCOMMANDQUEUE rt; int ctx; };
struct Stream { std::vector<D3D12_SO_DECLARATION_ENTRY> entries; std::vector<UINT> strides; UINT rasterized; };
struct Shader { void *code; size_t size; Stream *stream; };
struct Layout { UINT count; D3D12_INPUT_ELEMENT_DESC e[D3D12_IA_VERTEX_INPUT_STRUCTURE_ELEMENT_COUNT]; };

template <class T, class H> static inline T *obj(H h) { return (T *)h.pDrvPrivate; }
static inline ID3D12Device10 *d3d(D3D12DDI_HDEVICE h) { return obj<Device>(h)->dev; }

void fill_device(D3D12DDI_DEVICE_FUNCS_CORE_0109 *t);
void fill_list(D3D12DDI_COMMAND_LIST_FUNCS_3D_0108 *t);
void fill_queue(D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001 *t);
void fill_refusals(void **table, size_t bytes, const char *name);
HRESULT get_caps(Adapter *a, const D3D12DDIARG_GETCAPS *c);
void compare_caps(ID3D12Device10 *dev);

/* Swap chain buffers (surface.cpp). */
void *surface_instance_proc(void *real);
bool surface_fits(const D3D12_RESOURCE_DESC1 *r);
UINT64 surface_size(const D3D12_RESOURCE_DESC1 *r);
enum Caller { CALLER_PROGRAM, CALLER_DXGI, CALLER_UNKNOWN };
Caller caller();
bool surface_begin_open(Device *d, void *runtime_resource, const D3D12DDIARG_OPENHEAP_0003 *a, D3D12_RESOURCE_DESC1 *r);
void surface_begin(Device *d, void *runtime_resource, const D3D12_RESOURCE_DESC1 *r, bool primary, bool shown);
D3DKMT_HANDLE surface_end(Device *d);
void surface_images(bool linear);
bool linear_image(LinearImage *out);
void linear_layout(const LinearImage &i, const D3D12_RESOURCE_DESC1 &d, UINT sub, UINT64 *offset, UINT64 *size, UINT64 *row, UINT64 *slice);
void surface_destroy(Device *d, void *runtime_resource);
void APIENTRY surface_present(D3D12DDI_HCOMMANDLIST, D3D12DDI_HCOMMANDQUEUE, const D3D12DDIARG_PRESENT_0001 *, D3D12DDI_PRESENT_0051 *, D3D12DDI_PRESENT_CONTEXTS_0051 *,
                              D3D12DDI_PRESENT_HWQUEUES_0051 *);

HRESULT device_open(Device *d, const D3D12DDIARG_CREATEDEVICE_0109 *a);
void device_close(Device *d);
void shader_stream(Shader *s, const D3D12DDIARG_CREATE_GEOMETRY_SHADER_WITH_STREAM_OUTPUT_0026 *a);
void shader_container(Shader *s, const D3D12DDIARG_CREATE_SHADER_0026 *a, bool patch);

/* The linked-in Direct3D 12 (glue/glue.c). */
extern "C" {
HRESULT glue_device(void *get_instance_proc_addr, void **instance, void **device, unsigned vendor_device[2]);
void glue_instance_release(void *instance);
void glue_on_submit_thread(ID3D12CommandQueue *queue, void (*fn)(void *), void *arg);
void glue_drain(ID3D12CommandQueue *queue);
HRESULT glue_inline(ID3D12CommandQueue *queue);
void glue_clear_constants(ID3D12GraphicsCommandList *list);
HRESULT glue_root_signature(const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *desc, ID3DBlob **blob);
}
