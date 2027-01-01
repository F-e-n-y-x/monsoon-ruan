#!/bin/bash
# kb-bt-v13.sh <make targets...>: build $W/bt-v13/src (this source tree) into $W/bt-v13/out, with clang in
# $W/clang-r563880c. Only bt-v13 is writable, the toolchain is read-only. ruan-kbuild:1 is a plain container with the
# usual kernel build tools.
W=${W:?set W to the folder that holds bt-v13 and clang-r563880c}; R=$W/bt-v13
if docker ps --format '{{.Image}}' | grep -q '^ruan-kbuild'; then echo "another ruan-kbuild container runs" >&2; exit 1; fi
exec docker run --rm --network none --cpus ${CPUS:-6} --cpu-shares 256 --memory 16g --memory-swap 16g -u $(id -u):$(id -g) -v $R:$R -v $W/clang-r563880c:$W/clang-r563880c:ro -w $R/src -e KBUILD_BUILD_USER=ruan -e KBUILD_BUILD_HOST=monsoon -e PATH=$W/clang-r563880c/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin ruan-kbuild:1 nice -n 15 make O=$R/out ARCH=arm64 LLVM=1 LLVM_IAS=1 CLANG_AUTOFDO_PROFILE=$R/src/android/gki/aarch64/afdo/kernel.afdo -j${CPUS:-6} "$@"
