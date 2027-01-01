# malid3d12: a Direct3D 12 driver for the Mali-G610

Windows' own Direct3D 12 calls this driver, so ordinary programs, Store apps and
Windows itself can use it. It answers the runtime's driver interface (`front/`) with
vkd3d-proton, which draws through our Vulkan driver.

Feature level 11_0, for ARM64 and x64 programs, not for 32-bit ones. 32 of 587
vkd3d-proton tests still crash.

| File | From |
| --- | --- |
| `malid3d12_arm64.dll`, `malid3d12_x64.dll` | `front/`, `glue/` and vkd3d-proton |
| `malid3d12.dll` | `fwd/`: sends each program to its own of the two |
| `malid3d12_vk_*.dll` | Mesa with `mesa-nova/direct3d12` of [wddm-mali](https://github.com/notime2d8/wddm-mali) |

`patches/` are for the submodule `subprojects/dxil-spirv`. `setup.sh`, then `build.sh
vkd3d`, `vulkan`, `front` and `x64` are the scripts we build with; the paths at their
top are our PC's (clang-cl 22, Microsoft's SDK, WDK and CRT, DXVK's cross files).

`front/` is MIT, the rest LGPL-2.1 as vkd3d-proton.
