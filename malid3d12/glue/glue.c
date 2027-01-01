/*
 * What the driver front needs from inside vkd3d-proton.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */
#define VKD3D_DBG_CHANNEL VKD3D_DBG_CHANNEL_API
#include "vkd3d_private.h"
#include "vkd3d_core_interface.h"

/* d3d12core.dll's main.c has these for the test suite's debug interface, which a driver does not offer. */
bool vkd3d_debug_control_is_test_suite(void) { return false; }
bool vkd3d_debug_control_mute_message_id(const char *vuid) { return false; }
bool vkd3d_debug_control_explode_on_vvl_error(void) { return false; }
bool vkd3d_debug_control_has_out_of_spec_test_behavior(VKD3D_DEBUG_CONTROL_OUT_OF_SPEC_BEHAVIOR behavior) { return false; }
VKD3D_DEBUG_CONTROL_BEHAVIOR_FLAGS vkd3d_debug_control_get_behavior_flags(void) { return 0; }

HRESULT glue_device(void *get_instance_proc_addr, void **instance_out, void **device_out, unsigned int vendor_device[2])
{
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)get_instance_proc_addr;
    struct vkd3d_instance_create_info instance_info = {0};
    struct vkd3d_device_create_info device_info = {0};
    PFN_vkGetPhysicalDeviceProperties properties;
    PFN_vkEnumeratePhysicalDevices enumerate;
    VkPhysicalDeviceProperties props;
    struct vkd3d_instance *instance;
    VkPhysicalDevice physical;
    uint32_t count = 1;
    VkInstance vk;
    HRESULT hr;

    instance_info.pfn_vkGetInstanceProcAddr = gipa;
    if (FAILED(hr = vkd3d_create_instance(&instance_info, &instance)))
        return hr;
    /* vkd3d-proton keeps a shader cache in the working folder, which is a game's own. This is in every program, Windows' too: no file there.
     * PanVK's cache in the user's folder stays. */
    vkd3d_config_flag_global_add(VKD3D_CONFIG_FLAG(PIPELINE_LIBRARY_APP_CACHE_ONLY));
    vk = vkd3d_instance_get_vk_instance(instance);
    enumerate = (PFN_vkEnumeratePhysicalDevices)gipa(vk, "vkEnumeratePhysicalDevices");
    properties = (PFN_vkGetPhysicalDeviceProperties)gipa(vk, "vkGetPhysicalDeviceProperties");
    if (enumerate(vk, &count, &physical) < 0 || !count)
    {
        vkd3d_instance_decref(instance);
        return DXGI_ERROR_UNSUPPORTED;
    }
    properties(physical, &props);
    vendor_device[0] = props.vendorID;
    vendor_device[1] = props.deviceID;

    device_info.minimum_feature_level = D3D_FEATURE_LEVEL_11_0;
    device_info.instance = instance;
    device_info.vk_physical_device = physical;
    device_info.independent = true;
    if (FAILED(hr = vkd3d_create_device(&device_info, &IID_ID3D12Device10, device_out)))
    {
        vkd3d_instance_decref(instance);
        return hr;
    }
    *instance_out = instance;
    return S_OK;
}

void glue_instance_release(void *instance)
{
    vkd3d_instance_decref(instance);
}

void glue_on_submit_thread(ID3D12CommandQueue *queue, void (*fn)(void *), void *arg)
{
    d3d12_command_queue_enqueue_callback((struct d3d12_command_queue *)queue, fn, arg);
}

/* From here on whoever executes work submits it: nothing waits for the submission thread, which stays for the queue's end. */
void glue_drain(ID3D12CommandQueue *queue);
HRESULT glue_inline(ID3D12CommandQueue *queue)
{
    glue_drain(queue);
    return d3d12_command_queue_enable_inline_submission((struct d3d12_command_queue *)queue);
}

/* Everything given to the queue has been submitted when this returns; it does not wait for the GPU. */
void glue_drain(ID3D12CommandQueue *queue)
{
    vkd3d_acquire_vk_queue(queue);
    vkd3d_release_vk_queue(queue);
}

HRESULT glue_root_signature(const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *desc, ID3DBlob **blob)
{
    return vkd3d_serialize_versioned_root_signature(desc, blob, NULL);
}

/* The root constants of a cleared list are 0; the rest of the root arguments has to be set again before it is used. */
void glue_clear_constants(ID3D12GraphicsCommandList *iface)
{
    struct d3d12_command_list *list = d3d12_command_list_from_iface((ID3D12CommandList *)iface);
    memset(list->graphics_bindings.root_constants, 0, sizeof(list->graphics_bindings.root_constants));
    memset(list->compute_bindings.root_constants, 0, sizeof(list->compute_bindings.root_constants));
}
