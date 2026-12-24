#!/bin/bash
# APK sin datos del juego: la app saca el EBOOT de la ISO del jugador.
# Uso: ABI=arm64-v8a tools/android_build.sh   (antes: tools/gen.sh)
# Firma: KEYSTORE y KS_PASS (alias pes2011) para publicar; sin ellos, una clave de depuración.
# Requiere ANDROID_HOME (build-tools y platform 34) y ANDROID_NDK_HOME. KEYSTORE opcional.
set -euo pipefail
ABI=${ABI:-arm64-v8a}
cd "$(dirname "$0")/.."
BT=$(ls -d "$ANDROID_HOME"/build-tools/* | sort -V | tail -1)
JAR=$ANDROID_HOME/platforms/android-34/android.jar
OUT=$PWD/build/android
rm -rf "$OUT/pkg"; mkdir -p "$OUT/pkg/lib/$ABI" "$OUT/pkg/assets"
cp LICENSE "$OUT/pkg/assets/LICENSE.txt"; cp NOTICE "$OUT/pkg/assets/NOTICE.txt"
cp third_party/psprecomp/LICENSE "$OUT/pkg/assets/LICENSE-psprecomp.txt"
cmake -S runtime/android -B "$OUT/$ABI" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-30
ninja -C "$OUT/$ABI" -j"${JOBS:-2}" pes2011
"$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/llvm-strip -o "$OUT/pkg/lib/$ABI/libpes2011.so" "$OUT/$ABI/libpes2011.so"
rm -f "$OUT/res.zip"
"$BT/aapt2" compile --dir runtime/android/res -o "$OUT/res.zip"
"$BT/aapt2" link -o "$OUT/base.apk" -I "$JAR" "$OUT/res.zip" --manifest runtime/android/AndroidManifest.xml \
    --replace-version --version-code "${VNUM:-1}" --version-name "0.${VNUM:-1}-alfa"
# El Java (menú principal y diálogo del teclado): classes.dex en la raíz del APK.
rm -rf "$OUT/classes" "$OUT/dex"; mkdir -p "$OUT/classes" "$OUT/dex"
javac --release 8 -cp "$JAR" -d "$OUT/classes" $(find runtime/android/java -name '*.java')
"$BT/d8" --release --min-api 30 --lib "$JAR" --output "$OUT/dex" $(find "$OUT/classes" -name '*.class')
cp "$OUT/dex/classes.dex" "$OUT/pkg/classes.dex"
cp runtime/common/ui_font.OFL.txt "$OUT/pkg/assets/LICENSE-Montserrat.txt"
(cd "$OUT/pkg" && zip -qr ../base.apk classes.dex lib assets)
"$BT/zipalign" -f -p 4 "$OUT/base.apk" "$OUT/aligned.apk"
APK="$OUT/PES2011-Recomp-$ABI.apk"
if [ -n "${KEYSTORE:-}" ]; then
    "$BT/apksigner" sign --ks "$KEYSTORE" --ks-key-alias pes2011 --ks-pass env:KS_PASS --key-pass env:KS_PASS \
        --out "$APK" "$OUT/aligned.apk"
else
    KS=$OUT/debug.keystore
    [ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias debug \
        -dname "CN=debug" -keyalg RSA -keysize 2048 -validity 10000
    "$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android --out "$APK" "$OUT/aligned.apk"
fi
"$BT/apksigner" verify --print-certs "$APK"
rm "$OUT/base.apk" "$OUT/aligned.apk"
if unzip -Z1 "$OUT/PES2011-Recomp-$ABI.apk" | grep -Eiq '\.(iso|cso|elf|prx|pbp|cpk|bin)$|EBOOT'; then
    echo "error: el APK lleva datos del juego" >&2; rm "$OUT/PES2011-Recomp-$ABI.apk"; exit 1
fi
