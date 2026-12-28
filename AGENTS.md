# Reglas de trabajo — PES2011-RECOMP-PSP

## Objetivo
Mejorar, depurar y avanzar la recompilación estática de Pro Evolution Soccer 2011 (PSP / MIPS Allegrex) manteniendo el código limpio, compilable y sin regresiones en lo ya funcional.

## Objetivo final: motor nativo propio (2026-12-26)
Sustituir el motor por uno propio en este orden: **1) GPU**, con motor gráfico y assets propios (modelos `.p11m`, texturas, empaquetado `.p11p`); **2) CPU**, con lógica nativa propia (IA, física, animación, bucle de juego); **3) audio**, con motor de audio propio.

- El motor solo lee `.p11m`/`.p11p`; los datos de PES 2011 PSP, PS2, PES 2011/2013 PC y PES 2021 se convierten offline a nuestro formato. Primero se trabaja con el juego base (`0TEXT.cpk`).
- Alcance gráfico: partido y menús nativos; mallas de mayor poligonía solo para jugadores (caras/cuerpos convertidos; texturas de jugador hasta 512x512); estadios PS2 equivalentes con texturas originales; sombras, lluvia/nieve, pasto simple interactivo con pies/balón y calidad escalable por GPU (Adreno 610 como caso mínimo, 650 como objetivo de margen).
- Plan por fases y especificación en `docs/fase0-base.md` y `docs/p11m-formato.md`.

## Reglas generales
- Todos los procesos se realizarán sin aproximaciones, sin heurísticas ni invenciones.
- Responder siempre de forma concisa y directo al grano: máximo 3 viñetas cortas cuando aplique, sin introducciones, saludos innecesarios ni conclusiones; priorizar datos o pasos concretos sin relleno.

## Flujo de análisis y código (MIPS -> C/C++)
1. **Antes de editar, ubica con precisión:** Usa `grep` o `glob` para localizar la dirección de memoria (`0x08...`), función recompilada o syscall `sce*` antes de leer archivos extensos.
2. **Fidelidad al binario PSP:**
   - Respeta el orden de ejecución de los *branch delay slots* de MIPS.
   - Verifica alineación de memoria, aritmética con/sin signo (`int32_t` vs `uint32_t`) y registros flotantes/VFPU antes de simplificar código generado.
   - Al implementar o corregir HLE/syscalls de PSP (`sceGe`, `sceKernel`, `sceDisplay`, `sceCtrl`, `sceIo`), comprueba siempre los valores de retorno esperados por el juego (ej. `0` en éxito) y el manejo de punteros traducidos del espacio de memoria PSP.
3. **Cambios atómicos y verificables:** Realiza un cambio funcional a la vez, compila y comprueba que no se rompa el flujo existente (menús, carga de archivos o renderizado) antes de pasar al siguiente bloque.

## Control de Shell y compilación
- **No satures el contexto con logs:** Al compilar o generar el APK, redirige toda la salida a `/tmp/build.log` (`> /tmp/build.log 2>&1`) y muestra únicamente las últimas 40 líneas (`tail -n 40 /tmp/build.log`) si ocurre un error.
- **Sin bucles de espera largos:** Nunca ejecutes bucles tipo `seq 1 180` esperando procesos; ejecuta comandos síncronos o consulta el estado directamente una sola vez.
- **Higiene de Git:** Antes de hacer commit o generar notas de versión, revisa `git diff` y `git status` para asegurar que no se incluyan binarios temporales ni logs.

## Notas de versión y commits (regla de compilación)
1. **Resultado final, no historial:** cada versión describe cómo queda respecto a la última publicada. Los pasos intermedios, revertidos o descartados no se mencionan.
2. **Una línea por apartado** (Menú, Audio, Gráficos, Controles, Datos, Actualizaciones, Juego, Diagnóstico). Varios cambios sobre lo mismo se funden en una sola frase.
   - **Nombra la mecánica o el sistema ajustado, no el caso concreto.** Varios arreglos a la cara de un jugador de PES 21 → "Ajuste en la carga de modelos de PES 21", no "Se ajustó la cara de Ronaldinho".
   - Toda versión publicada lleva su nota de cambios.
3. **Antes de compilar**, reescribe `NOTAS.md` (no acumules versiones anteriores): `apk.yml` lo publica como notas de la release.
4. **Un commit por entrega:** une los commits locales sin subir en uno, con el mismo criterio.
5. No presentes como comprobado lo que no se haya probado.
## Formato de modelos
- Todo modelo que se añada (caras, cabellos, cuerpos, estadios) va en `.p11m` (`docs/p11m-formato.md`; bloques nuevos si hace falta). No se crean formatos propios aparte.

## Datos en Android
- Todo dato que la app lea o escriba (ajustes, opciones, caché, partidas, paquetes) va en la carpeta `PES2011Recomp`; en ninguna otra.

## PES 2011 no es PES 6
PES 6 es solo referencia de infraestructura (Vulkan/port). No heredar formatos, direcciones, cámaras, materiales ni lógica de PES 6 como verdad: cada pieza se valida contra el binario/datos de PES 2011 (ULUS10553) y, si aplica, PPSSPP como oráculo. Los supuestos vivos del motor están en `docs/motor-3d.md` ("Supuestos implementados").
