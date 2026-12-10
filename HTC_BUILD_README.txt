defconfig file: vendor/K82066AA1-open-perf_defconfig

Download:
========
Download the corresponding official android toolchain:

linux-x86:
git clone https://android.googlesource.com/platform/prebuilts/gcc/linux-x86/aarch64/aarch64-linux-android-4.9

Download LLVM8.0 toolchain:
(https://developer.qualcomm.com/software/snapdragon-llvm-compiler-android/tools)
- llvm-arm-toolchain-ship/8.0/

Download mkbooting:
git clone https://android.googlesource.com/platform/system/core/mkbooting

Build the kernel:
=================
set the following environment variables:

$ mkdir -p out
$ make ARCH=arm64 COMPILE_OPENSOURCE=y CROSS_COMPILE=<path-to-toolchain>/bin/aarch64-linux-android- REAL_CC=<path-to-llvm>/bin/clang CLANG_TRIPLE=aarch64-linux-gnu- O=out vendor/K82066AA1-open-perf_defconfig
$ make ARCH=arm64 COMPILE_OPENSOURCE=y CROSS_COMPILE=<path-to-toolchain>/bin/aarch64-linux-android- REAL_CC=<path-to-llvm>/bin/clang CLANG_TRIPLE=aarch64-linux-gnu- O=out  -j8

Output binary files:
====================
After the build process finishes, the kernel image will be located at out/arch/arm64/boot/Image


For additional information:
===========================
http://htcdev.com
