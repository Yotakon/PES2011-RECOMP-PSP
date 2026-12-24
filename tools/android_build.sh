#!/bin/bash
# APK sin datos del juego: la app saca el EBOOT de la ISO del jugador.
# Uso: ABI=arm64-v8a tools/android_build.sh   (antes: tools/gen.sh)
# Requiere ANDROID_HOME (build-tools y platform 34) y ANDROID_NDK_HOME. KEYSTORE opcional.
set -euo pipefail
ABI=${ABI:-arm64-v8a}
cd "$(dirname "$0")/.."
BT=$(ls -d "$ANDROID_HOME"/build-tools/* | sort -V | tail -1)
JAR=$ANDROID_HOME/platforms/android-34/android.jar
OUT=$PWD/build/android
rm -rf "$OUT/pkg"; mkdir -p "$OUT/pkg/lib/$ABI"
cmake -S runtime/android -B "$OUT/$ABI" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-30
ninja -C "$OUT/$ABI" -j"${JOBS:-2}" pes2011
"$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/llvm-strip -o "$OUT/pkg/lib/$ABI/libpes2011.so" "$OUT/$ABI/libpes2011.so"
"$BT/aapt2" link -o "$OUT/base.apk" -I "$JAR" --manifest runtime/android/AndroidManifest.xml
(cd "$OUT/pkg" && zip -qr ../base.apk lib)
"$BT/zipalign" -f -p 4 "$OUT/base.apk" "$OUT/aligned.apk"
KS=${KEYSTORE:-$OUT/debug.keystore}
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias debug \
    -dname "CN=debug" -keyalg RSA -keysize 2048 -validity 10000
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
    --out "$OUT/PES2011-Recomp-$ABI.apk" "$OUT/aligned.apk"
rm "$OUT/base.apk" "$OUT/aligned.apk"
if unzip -Z1 "$OUT/PES2011-Recomp-$ABI.apk" | grep -Eiq '\.(iso|cso|elf|prx|pbp|cpk|bin)$|EBOOT'; then
    echo "error: el APK lleva datos del juego" >&2; rm "$OUT/PES2011-Recomp-$ABI.apk"; exit 1
fi
