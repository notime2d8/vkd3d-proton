#!/bin/bash
# setup.sh <lab folder>: a lab folder again from nothing, after `git worktree add` of <lab>/vkd3d-proton (refs/lab/d3d12) and <lab>/nova/mesa-vk
# (refs/lab/d3d12-panvk). Then, each through slot.sh: build.sh vkd3d | dxgi | vulkan | front, in this folder.
set -euo pipefail
L=$(cd "$1" && pwd); H=$(cd "$(dirname "$0")" && pwd); N=$HOME/windows/work/nova/graphics; G=$HOME/windows/work/graphics
for m in subprojects/dxil-spirv khronos/SPIRV-Headers khronos/Vulkan-Headers; do
  [ -n "$(ls $L/vkd3d-proton/$m)" ] || (cd $G/vkd3d-proton/$m && tar c --exclude=.git .) | tar x -C $L/vkd3d-proton/$m
done
command grep -q start_col $L/vkd3d-proton/subprojects/dxil-spirv/dxil_spirv_c.h || patch -s -p1 -d $L/vkd3d-proton/subprojects/dxil-spirv < $H/patches/dxil-spirv-stream-output.patch
command grep -q add_pass_through $L/vkd3d-proton/subprojects/dxil-spirv/llvm_bitcode_parser.cpp || patch -s -p1 -d $L/vkd3d-proton/subprojects/dxil-spirv < $H/patches/dxil-spirv-pass-through-hull.patch
for f in front glue tri tests; do [ ! -d $H/$f ] || ln -sfn $H/$f $L/$f; done
cp -a --update=none $N/mesa-vk/subprojects/. $L/nova/mesa-vk/subprojects/
cp $N/build-vk.sh $N/kraid-env.sh $N/pgo-env.sh $L/nova/; ln -sfn $N/pgo $L/nova/pgo
mkdir -p $L/nova/out-vk $L/out/front $L/kit/arm64; rm -rf $L/nova/out-vk/{kit,host}; cp -a $N/out-vk/kit $L/nova/out-vk/; mkdir -p $L/nova/out-vk/host; cp -a $N/out-vk/host/{bin,key} $L/nova/out-vk/host/
echo "setup ok"
