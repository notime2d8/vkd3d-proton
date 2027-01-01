#!/bin/bash
# Build vkd3d-proton, Direct3D 12 on Vulkan (work/graphics/vkd3d-proton: release tag v3.2 + the ARM changes in its working
# tree) into out-vkd3d/<arch>/: d3d12.dll and d3d12core.dll, and vkd3d-proton's own tests in out-vkd3d/<arch>/tests.
#   ./build-vkd3d.sh [arm64ec] [x86] [arm64] [x64]
# arm64ec loads into x64 programs. DXVK's dxgi.dll must be beside them (build-dxvk.sh). Release, no asserts, no ThinLTO on ARM.
set -euo pipefail
G=$(cd "$(dirname "$0")/../.." && pwd); O=$G/out; W=$HOME/windows/work/graphics; D=$W/dxvk
T=$HOME/windows/work/toolchain; WIDL=$HOME/windows/vita-toolchain/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64/bin
export TMPDIR=/tmp PATH=$D/build-tools/bin:$T/bin:$PATH; mkdir -p $O; cd $G/vkd3d-proton
# llvm-rc takes one include folder here and wants the spelling windows.h, which the SDK does not have; the .rc files only
# need the version constants.
S=$T/sdkinc/10.0.26100.0; mkdir -p $O/rc; echo '#include <verrsrc.h>' > $O/rc/windows.h; export INCLUDE=$O/rc
ln -sf $S/um/verrsrc.h $S/shared/winapifamily.h $S/shared/winpackagefamily.h $O/rc/
for a in ${*:-arm64ec x86}; do
  from=$a; [ $a != arm64 ] || from=arm64ec
  sed -e "s|/clang:-mtune=cortex-a53'|/clang:-march=armv8.2-a+crc+aes+sha2+lse+rdm+dotprod+fp16+rcpc', '/clang:-mtune=cortex-a55'|g" -e 's/lldltojobs=8/lldltojobs=2/g' \
      -e "s|, '-I[^']*/inc-d3d8'||; s|'-I[^']*/inc-d3d8', ||; s|, '-DWINBOOL=BOOL', '-DDXVK_D3D8_MINGW_HEADERS'||; s|'-DWINBOOL=BOOL', '-DDXVK_D3D8_MINGW_HEADERS', ||; s|, '-DDXVK_NO_HOTPATCH'||" \
      -e "s|^\[binaries\]|&\nwidl = '$WIDL/x86_64-w64-mingw32-widl'|" $D/dxvk-src-build/cross-$from-clangcl.ini > $O/cross-$a.new
  [ $a != arm64 ] || sed -i -e "s|/arm64ec/|/arm64/|g; s|MACHINE:ARM64EC|MACHINE:ARM64|g; s|^cpu = .*|cpu = 'aarch64'|; s|^ar = .*|ar = '/usr/lib/llvm-22/bin/llvm-lib'|" $O/cross-$a.new
  sed -i "s|@DIRNAME@/../../../toolchain|$T|g" $O/cross-$a.new   # this copy lies elsewhere
  # The x86 atomics are inline functions here (macros elsewhere) and take LONG * for uint32_t *: the same size on Windows.
  case $a in x*) sed -i "s|^c_args = \[|&'-Wno-incompatible-pointer-types', |" $O/cross-$a.new;; esac
  # A changed cross file needs a new setup; --reconfigure does not read it.
  cmp -s $O/cross-$a.new $O/cross-$a.ini || rm -rf $O/build-$a
  mv $O/cross-$a.new $O/cross-$a.ini
  [ -f $O/build-$a/build.ninja ] || meson setup --cross-file $O/cross-$a.ini --buildtype release -Db_ndebug=true -Db_vscrt=mt -Denable_tests=true $O/build-$a . > $O/setup-$a.txt 2>&1 || { tail -20 $O/setup-$a.txt; exit 1; }
  nice -n 19 ionice -c3 ninja -j${J:-2} -C $O/build-$a > $O/build-$a.txt 2>&1 || { grep -m3 -A12 'FAILED:' $O/build-$a.txt; exit 1; }
  mkdir -p $O/$a/tests; for f in d3d12 d3d12core; do cp $O/build-$a/libs/$f/$f.dll $O/$a/; done; cp $O/build-$a/tests/d3d12.exe $O/$a/tests/
  if strings -a $O/$a/*.dll | command grep -m3 -E '/home/|Z:\\[^%]'; then echo "$a: build paths inside"; exit 1; fi
  echo "$a ok $(git describe --always --tags --dirty=+)"; ls $O/$a
done
