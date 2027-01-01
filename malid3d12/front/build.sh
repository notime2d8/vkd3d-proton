#!/bin/bash
# build.sh [arm64|arm64ec] [check]: arm64ec is for x64 programs. check: compiles the front only. Else: front, glue and malid3d12.dll with vkd3d-proton's libraries (../build-vkd3d.sh with the same name first).
# Run it through slot.sh. Result: ../out/front/malid3d12.dll or ../out/front-arm64ec/malid3d12.dll, without build paths.
set -euo pipefail
cd "$(dirname "$0")"; L=$(cd .. && pwd); T=$HOME/windows/work/toolchain; a=arm64; case ${1:-} in arm64|arm64ec) a=$1; shift;; esac; O=$L/out/front; [ $a = arm64 ] || O=$L/out/front-$a; mkdir -p $O/obj; bad=0
for f in callbacks adapter device shader list surface; do
  $T/$a/clang-cl /nologo /c /O2 /MT /EHsc /std:c++20 /DNDEBUG -Wno-everything -I$T/wdkinc/um -I$T/wdkinc/shared -I../../khronos/Vulkan-Headers/include $f.cpp /Fo:$O/obj/$f.obj || { echo "FAILED $f"; bad=1; }
done
[ $bad = 0 ] || exit 1
echo "front compiles"; [ "${1:-}" != check ] || exit 0
python3 -I link.py $L/out/build-$a $L $O
python3 -I $T/../../vita-toolchain/scripts/strippaths.py $O/malid3d12.dll
if strings -a $O/malid3d12.dll | command grep -m3 '/home/\|/tmp/'; then echo "build paths inside"; exit 1; fi
llvm-readobj-22 --coff-exports $O/malid3d12.dll | command grep Name:; ls -la $O/malid3d12.dll; echo "malid3d12 ok"
