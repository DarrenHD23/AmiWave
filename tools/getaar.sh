#!/bin/sh
# Fetches the AAR SDK (BlitterStudio/aar, MIT) at the revision the ZZ9000
# firmware pins, into $1 (default /tmp/aar).
d=${1:-/tmp/aar}
rev=3728bb85abf8e1b8d5537961a71892f0dc525528
[ -f "$d/mk/aar.mk" ] && exit 0
mkdir -p "$d" && cd "$d" || exit 1
curl -sfL "https://codeload.github.com/BlitterStudio/aar/tar.gz/$rev" | tar xz --strip-components=1
ls mk/aar.mk client/include/proto/aar.h
