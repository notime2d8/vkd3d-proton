#!/bin/bash
# build.sh <vkd3d|dxgi|d3d11|vulkan|front|x64> ...: parts of a lab folder made by setup.sh, through slot.sh.
#   vkd3d: vkd3d-proton for ARM64 and its tests (the kit of tests/suite.sh)   dxgi: DXVK's dxgi.dll for ARM64, for plain vkd3d-proton in a window
#   vulkan: PanVK with the Nova's speed profile   front: malid3d12.dll and the programs in tri
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd); L=$(cd "$H/../.." && pwd); N=$HOME/windows/work/nova/graphics; T=$HOME/windows/work/toolchain
export J=${J:-3} TMPDIR=/tmp
for part in "$@"; do case $part in
vkd3d)
  bash $H/build-vkd3d.sh arm64
  cp $L/out/arm64/*.dll $L/out/arm64/tests/d3d12.exe $L/kit/arm64/;;
dxgi)
  O=$L/out/dxgi; D=$HOME/windows/work/graphics/dxvk; export PATH=$D/build-tools/bin:$T/bin:$PATH; mkdir -p $O; cd $D/dxvk-src
  sed -E -e "s|/clang:-mtune=cortex-a53'|/clang:-march=armv8.2-a+crc+aes+sha2+lse+rdm+dotprod+fp16+rcpc', '/clang:-mtune=cortex-a55'|g" -e 's/lldltojobs=8/lldltojobs=3/g' \
    -e "s#@DIRNAME@/(\.\./)+toolchain#$T#g" -e "s|/arm64ec/|/arm64/|g; s|MACHINE:ARM64EC|MACHINE:ARM64|g; s|^cpu = .*|cpu = 'aarch64'|; s|^ar = .*|ar = '/usr/lib/llvm-22/bin/llvm-lib'|" \
    $D/dxvk-src-build/cross-arm64ec-clangcl.ini > $O/cross.ini
  [ -f $O/b/build.ninja ] || meson setup --cross-file $O/cross.ini --buildtype release -Db_ndebug=true -Db_vscrt=mt -Denable_d3d8=false -Denable_d3d9=false -Denable_d3d10=false \
    -Denable_d3d11=false $O/b . > $O/setup.txt 2>&1 || { tail -n 20 $O/setup.txt; exit 1; }
  nice -n 10 ninja -j$J -C $O/b src/dxgi/dxgi.dll > $O/build.txt 2>&1 || { command grep -m3 -A12 'FAILED:' $O/build.txt; exit 1; }
  cp $O/b/src/dxgi/dxgi.dll $O/;;
d3d11)      # DXVK's, after dxgi: only to compare
  O=$L/out/dxgi; D=$HOME/windows/work/graphics/dxvk; export PATH=$D/build-tools/bin:$T/bin:$PATH; cd $D/dxvk-src
  [ -f $O/b11/build.ninja ] || meson setup --cross-file $O/cross.ini --buildtype release -Db_ndebug=true -Db_vscrt=mt -Denable_d3d8=false -Denable_d3d9=false -Denable_d3d10=false \
    $O/b11 . > $O/setup11.txt 2>&1 || { tail -n 20 $O/setup11.txt; exit 1; }
  nice -n 10 ninja -j$J -C $O/b11 src/d3d11/d3d11.dll > $O/build11.txt 2>&1 || { command grep -m3 -A12 'FAILED:' $O/build11.txt; exit 1; }
  cp $O/b11/src/d3d11/d3d11.dll $O/;;
x64)        # for x64 programs, all of it: ARM64EC code, and the ARM64X file that sends each program to its own build
  bash $H/build-vkd3d.sh arm64ec; bash $L/front/build.sh arm64ec; O=$L/out/front-arm64ec
  PGO=use BUILDTYPE=release bash $L/nova/build-vk.sh vk arm64ec; cp $L/nova/out-vk/malivk_arm64ec-kraid-release-pgo.dll $O/malivk_x64.dll
  t=$(mktemp -d); clang-22 --target=aarch64-pc-windows-msvc -c $H/fwd/a.s -o $t/a.obj; clang-22 --target=arm64ec-pc-windows-msvc -c $H/fwd/ec.s -o $t/ec.obj
  lld-link-22 /nologo /Brepro /dll /noentry /machine:arm64x /defArm64Native:$H/fwd/arm64.def /def:$H/fwd/x64.def $t/a.obj $t/ec.obj /out:$O/malid3d12_fwd.dll /noimplib; rm -r $t; ls -la $O;;
vulkan) PGO=use BUILDTYPE=release bash $L/nova/build-vk.sh vk arm64; cp $L/nova/out-vk/malivk_arm64-kraid-release-pgo.dll $L/out/front/malivk_arm64.dll;;
front) bash $L/front/build.sh; [ ! -d $L/tri ] || bash $L/tri/build.sh;;
tests) bash $L/tri/build.sh;;
esac
echo "$part built"; done
