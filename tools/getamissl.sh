#!/bin/sh
# Fetches the AmiSSL 5 SDK (for https://) into $1 (default /tmp/amissl).
# Build with: make TARGET=... AMISSL=$1/AmiSSL/Developer
d=${1:-/tmp/amissl}
v=5.27
mkdir -p "$d" && cd "$d" || exit 1
[ -f AmiSSL/Developer/include/openssl/ssl.h ] && exit 0
curl -sfL -o sdk.lha "https://github.com/jens-maus/amissl/releases/download/$v/AmiSSL-$v-SDK.lha" || { echo "AmiSSL SDK download failed"; exit 0; }
if command -v lha >/dev/null; then lha xq sdk.lha >/dev/null 2>&1; fi
if [ ! -f AmiSSL/Developer/include/openssl/ssl.h ]; then
  command -v lhasa >/dev/null || (apt-get update -qq && apt-get install -y -qq lhasa >/dev/null 2>&1) || true
  command -v lhasa >/dev/null && lhasa xq sdk.lha
fi
ls AmiSSL/Developer/include/openssl/ssl.h
