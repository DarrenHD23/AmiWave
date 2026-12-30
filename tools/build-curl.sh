#!/bin/sh
# Builds static mbedTLS and libcurl (http and https only) for a phone.
#   build-curl.sh <src dir with the unpacked mbedtls-* and curl-*> <install prefix> <cmake args...>
# The cmake args choose the target (the Android NDK's toolchain file and
# ABI, or CMAKE_SYSTEM_NAME=iOS).
set -e
SRC=$1; OUT=$2; shift 2
MB=$(ls -d "$SRC"/mbedtls-* | head -1)
CU=$(ls -d "$SRC"/curl-* | head -1)
B=$(mktemp -d)
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

cmake -S "$MB" -B "$B/mbedtls" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release "$@" \
    -DCMAKE_INSTALL_PREFIX="$OUT" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
    -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON -DMBEDTLS_FATAL_WARNINGS=OFF
cmake --build "$B/mbedtls" -j4
cmake --install "$B/mbedtls"

cmake -S "$CU" -B "$B/curl" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release "$@" \
    -DCMAKE_INSTALL_PREFIX="$OUT" -DCMAKE_FIND_ROOT_PATH="$OUT" -DCMAKE_PREFIX_PATH="$OUT" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF \
    -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF \
    -DHTTP_ONLY=ON -DCURL_DISABLE_LDAP=ON -DENABLE_UNIX_SOCKETS=OFF \
    -DCURL_USE_OPENSSL=OFF -DCURL_USE_MBEDTLS=ON -DCURL_USE_SECTRANSP=OFF \
    -DMBEDTLS_INCLUDE_DIR="$OUT/include" -DMBEDTLS_INCLUDE_DIRS="$OUT/include" \
    -DMBEDTLS_LIBRARY="$OUT/lib/libmbedtls.a" -DMBEDX509_LIBRARY="$OUT/lib/libmbedx509.a" \
    -DMBEDCRYPTO_LIBRARY="$OUT/lib/libmbedcrypto.a" \
    -DCURL_USE_LIBPSL=OFF -DUSE_LIBIDN2=OFF -DCURL_USE_LIBSSH2=OFF -DCURL_USE_LIBSSH=OFF \
    -DCURL_ZLIB=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_NGHTTP2=OFF -DUSE_NGHTTP3=OFF \
    -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none -DCURL_DISABLE_ALTSVC=ON -DCURL_DISABLE_HSTS=ON
cmake --build "$B/curl" -j4
cmake --install "$B/curl"
rm -rf "$B"
ls -la "$OUT/lib"
