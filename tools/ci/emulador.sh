#!/bin/bash
# emulador.sh APK ISO SALIDA: arranca un AVD (Vulkan por SwiftShader), instala, captura y pulsa X.
set -euxo pipefail
APK=$1 ISO=$2 OUT=$3 PKG=com.yotakon.pes2011recomp
SDK=$ANDROID_HOME
export ANDROID_AVD_HOME=$RUNNER_TEMP/avd
mkdir -p "$ANDROID_AVD_HOME"
IMG="system-images;android-30;google_apis;x86_64"
yes | "$SDK/cmdline-tools/latest/bin/sdkmanager" --install emulator platform-tools "$IMG" >/dev/null || true
echo no | "$SDK/cmdline-tools/latest/bin/avdmanager" create avd -n t -k "$IMG" --force
printf 'disk.dataPartition.size=8G\nhw.ramSize=4096\nhw.lcd.width=1280\nhw.lcd.height=720\nhw.lcd.density=240\n' >> "$ANDROID_AVD_HOME/t.avd/config.ini"
"$SDK/emulator/emulator" -avd t -no-window -no-audio -no-boot-anim -no-snapshot -gpu swiftshader_indirect > "$OUT/emulator.log" 2>&1 &
REAL_ADB=$SDK/platform-tools/adb
# Ninguna orden de adb puede quedarse colgada: a los 7 min falla y se recogen los registros.
ADB=$RUNNER_TEMP/adb
printf '#!/bin/sh\nexec timeout 420 "%s" "$@"\n' "$REAL_ADB" > "$ADB"
chmod +x "$ADB"
trap '"$ADB" logcat -d 2>/dev/null | grep -E "pes2011|ge_vk|DEBUG|AndroidRuntime" | tail -150 > "$OUT/logcat.txt" || true; "$ADB" emu kill || true' EXIT
"$ADB" wait-for-device
timeout 600 bash -c "until [ \"\$($ADB shell getprop sys.boot_completed | tr -d '\r')\" = 1 ]; do sleep 5; done"
"$ADB" shell settings put secure immersive_mode_confirmations confirmed
# Registro en vivo: queda aunque el emulador se cuelgue después.
"$REAL_ADB" logcat -v time | grep --line-buffered -E "pes2011|ge_vk|DEBUG|AndroidRuntime|ANR " > "$OUT/logcat-vivo.txt" &
"$ADB" install -r "$APK"
"$ADB" shell appops set $PKG MANAGE_EXTERNAL_STORAGE allow
"$ADB" shell mkdir -p /sdcard/PES2011Recomp
"$ADB" push "$ISO" /sdcard/PES2011Recomp/PES2011.iso
"$ADB" shell touch /sdcard/PES2011Recomp/volcar_video
"$ADB" shell am start -n $PKG/.LauncherActivity
shot() { "$ADB" exec-out screencap -p > "$OUT/$1.png"; }
sleep 20; shot 0-launcher
"$ADB" shell input keyevent 66     # "Iniciar juego", la casilla marcada
# La pantalla principal del juego pide X: se pulsa antes de la primera captura.
sleep 30
"$ADB" shell input swipe 1142 619 1142 619 600
sleep 30; shot 1-arranque
# X táctil: x = ancho - 52k, y = 234k, con k = alto/272 (pantalla 1280x720)
"$ADB" shell input swipe 1142 619 1142 619 600
sleep 20; shot 2-tras-x
# Sin más pulsaciones (una X saltaría el video): capturas cada 10 s para verlo en pantalla.
for i in 01 02 03 04 05 06 07 08 09 10 11 12; do sleep 10; shot "video-$i"; done
shot 3-mas-tarde
"$ADB" pull /sdcard/PES2011Recomp/log.txt "$OUT/log-juego.log" || true
sleep 60   # margen para que los videos lleguen al fotograma volcado
for f in $("$ADB" shell ls /sdcard/PES2011Recomp/ | tr -d '\r' | grep '^movie_' | head -3); do
    "$ADB" pull "/sdcard/PES2011Recomp/$f" "$OUT/$f"
done
"$ADB" shell pidof $PKG > "$OUT/vivo.txt" || { echo muerto > "$OUT/vivo.txt"; exit 1; }
grep -q ge_vk "$OUT/log-juego.log"
# El recorrido del jugador hasta "Introduce el nombre del jugador": X hasta que el juego pida el
# teclado, escribir, aceptar, y la app tiene que seguir viva.
pide() { "$ADB" shell grep -c "osk..asking" /sdcard/PES2011Recomp/log.txt | tr -d '\r' || true; }
for i in $(seq 45); do
    [ "$(pide)" != 0 ] && break
    "$ADB" shell input swipe 1142 619 1142 619 600
    sleep 8
done
sleep 8; shot nombre-teclado
"$ADB" shell input text AB
"$ADB" shell input keyevent 66
sleep 20; shot nombre-aceptado
"$ADB" pull /sdcard/PES2011Recomp/log.txt "$OUT/log-nombre.log" || true
"$ADB" shell pidof $PKG > "$OUT/vivo.txt" || { echo muerto > "$OUT/vivo.txt"; exit 1; }
grep -q "\[osk\] typed" "$OUT/log-nombre.log"
# Menú de partidas y teclado, abiertos por la app en modo de prueba.
"$ADB" shell am force-stop $PKG
"$ADB" shell touch /sdcard/PES2011Recomp/probar_menus
"$ADB" shell am start -n $PKG/android.app.NativeActivity
sleep 30; shot menu-partidas
"$ADB" shell input tap 952 609     # botón VOLVER
sleep 8; shot teclado
"$ADB" shell input text AB
"$ADB" shell input keyevent 66
sleep 5; shot teclado-cerrado
"$ADB" pull /sdcard/PES2011Recomp/log.txt "$OUT/log-menus.log" || true
"$ADB" shell rm /sdcard/PES2011Recomp/probar_menus
grep -q "menú abierto" "$OUT/log-menus.log"
grep -q "\[teclado\] respuesta: 1" "$OUT/log-menus.log"
# La pantalla del juego no puede estar en negro: se mira el centro, donde no hay botones táctiles.
python3 - "$OUT" <<'PY'
import sys
from PIL import Image
for n in ("1-arranque", "2-tras-x", "3-mas-tarde"):
    px = Image.open(f"{sys.argv[1]}/{n}.png").convert("L").crop((300, 0, 980, 720)).getdata()
    lit = sum(v > 40 for v in px) / len(px)
    print(n, f"{lit:.4f}")
    if lit > 0.003:
        sys.exit(0)
sys.exit("pantalla en negro: no se publica")
PY
# Los videos tienen que decodificarse: al menos un fotograma volcado que no sea negro.
python3 - "$OUT" <<'PY'
import glob, sys
from PIL import Image
fs = glob.glob(sys.argv[1] + "/movie_*.ppm")
if not any(Image.open(f).convert("L").getextrema()[1] > 60 for f in fs):
    sys.exit(f"sin fotograma de video decodificado ({len(fs)} volcados)")
PY
