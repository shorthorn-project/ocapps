#!/bin/bash

# you must provide the WRAPPER_DIR environment variable before running this script
# and OPENSSL_DIR too
# for example:
# > export WRAPPER_DIR="/run/media/nixxo/data/projects/cpp/ocapps/mingw/bin"
# > export OPENSSL_DIR="/run/media/nixxo/84644F56644F49DE/build_libcpr/openssl-dist"
# > ./build_openssl3.sh

# export WRAPPER_DIR="/run/media/nixxo/data/projects/cpp/ocapps/mingw/bin"

CC="${WRAPPER_DIR}/i686-w64-mingw32-gcc-wrapper" \
CXX="${WRAPPER_DIR}/i686-w64-mingw32-g++-wrapper" \
AR="${WRAPPER_DIR}/i686-w64-mingw32-ar-wrapper" \
RANLIB="${WRAPPER_DIR}/i686-w64-mingw32-ranlib-wrapper" \
RC="${WRAPPER_DIR}/i686-w64-mingw32-windres-wrapper" \
./Configure mingw no-asm no-shared no-async no-tests no-capieng \
  -D_WIN32_WINNT=0x0501 \
  -march=i586 -mno-sse -mno-sse2 -mfpmath=387 \
  --prefix="${OPENSSL_DIR}"

make -j$(nproc)
make install_sw
