#!/bin/sh
# AmiWave for iPhone and iPad: an unsigned .ipa (sideload it with
# AltStore or Sideloadly, which sign it with your Apple ID).
#   ios/build-ios.sh <SDL2 source> <deps prefix (curl, mbedTLS)> <build number>
set -e
SDL=$1; DEPS=$2; NUM=${3:-1}
TOP=$(cd "$(dirname "$0")/.." && pwd)
B=$TOP/ios/build
MIN=14.0
mkdir -p "$B"
SDK=$(xcrun --sdk iphoneos --show-sdk-path)
CC="xcrun --sdk iphoneos clang -arch arm64 -miphoneos-version-min=$MIN -isysroot $SDK"

# SDL2, static
if [ ! -f "$B/sdl/lib/libSDL2.a" ]; then
    cmake -S "$SDL" -B "$B/sdlb" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=iOS \
        -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN -DCMAKE_INSTALL_PREFIX="$B/sdl" \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF
    cmake --build "$B/sdlb" -j4
    cmake --install "$B/sdlb"
fi

OBJ=""
for f in desktop/dmain.c desktop/dplayer.c desktop/dsource.c desktop/dradio.c desktop/dtext.c desktop/dfiles.c \
         src/hqrender.c src/rgbgfx.c src/viz.c src/vis.c src/skin.c src/skinwin.c src/inflate.c src/fontdata.c src/mp3info.c; do
    o=$B/$(echo $f | tr / _).o
    $CC -O2 -Wno-pointer-sign -DCURL_STATICLIB -I"$TOP/desktop" -I"$TOP/src" -I"$TOP/libmad" \
        -I"$B/sdl/include/SDL2" -I"$DEPS/include" -c -o "$o" "$TOP/$f"
    OBJ="$OBJ $o"
done
for f in bit fixed frame huffman layer12 layer3 stream synth timer version; do
    o=$B/mad_$f.o
    $CC -O2 -w -DHAVE_CONFIG_H -DFPM_64BIT -DOPT_ACCURACY -I"$TOP/libmad" -c -o "$o" "$TOP/libmad/$f.c"
    OBJ="$OBJ $o"
done

APP=$B/Payload/AmiWave.app
rm -rf "$B/Payload"
mkdir -p "$APP/skins"
$CC -o "$APP/AmiWave" $OBJ -Wl,-ObjC "$B/sdl/lib/libSDL2main.a" "$B/sdl/lib/libSDL2.a" \
    "$DEPS/lib/libcurl.a" "$DEPS/lib/libmbedtls.a" "$DEPS/lib/libmbedx509.a" "$DEPS/lib/libmbedcrypto.a" \
    -framework AVFoundation -framework AudioToolbox -framework CoreAudio -framework CoreGraphics \
    -framework CoreMotion -framework Foundation -framework GameController -framework Metal \
    -framework OpenGLES -framework QuartzCore -framework UIKit -framework CoreHaptics \
    -framework CoreBluetooth -framework CoreFoundation -framework Security -framework SystemConfiguration \
    -liconv -lm
xcrun strip -x "$APP/AmiWave" || true

sed "s/BUILDNUMBER/$NUM/" "$TOP/ios/Info.plist" > "$APP/Info.plist"
plutil -convert binary1 "$APP/Info.plist"
printf 'APPL????' > "$APP/PkgInfo"
cp "$TOP"/skins/*.wsz "$APP/skins/"
cp "$B/cacert.pem" "$APP/cacert.pem"
python3 - "$TOP/desktop/icon/amiwave-square.png" "$APP" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB')
for name, px in [('AppIcon60x60@2x', 120), ('AppIcon60x60@3x', 180), ('AppIcon76x76~ipad', 76),
                 ('AppIcon76x76@2x~ipad', 152), ('AppIcon83.5x83.5@2x~ipad', 167)]:
    im.resize((px, px), Image.LANCZOS).save('%s/%s.png' % (sys.argv[2], name))
PY
(cd "$B" && rm -f AmiWave.ipa && zip -qr -9 AmiWave.ipa Payload)
ls -la "$B/AmiWave.ipa"
