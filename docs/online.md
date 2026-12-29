# Online de PES 2011 Recomp

## Objetivo

Jugar solo entre instancias de **este Recomp**: el protocolo de juego acepta únicamente clientes
de la app (misma versión y mismo protocolo). No se busca compatibilidad con PSP real, PPSSPP ni
con el online original de Konami.

**Alcance por el momento: misma red local (LAN).** Sin servidor externo, VPS ni internet: las
instancias se descubren y hablan directamente por UDP en la misma red (difusión/difusión dirigida
y pares explícitos para pruebas en localhost).

## Implementación

- `runtime/common/net.c|h`: HLE de `sceNet*`, `sceWlanDrv`, `sceNetAdhocctl*`, PDP
  (`sceNetAdhocPdp*`), Matching (`sceNetAdhocMatching*`) y stubs de Inet/Apctl/PTP (no usados por
  Ad hoc). Protocolo de cable propio sobre UDP con magic **`P11N2`**; instancias ajenas no lo
  interpretan. El saludo incluye el **nombre del dispositivo** (16 caracteres ASCII, elegido en el
  lanzador; `PES11_NET_NAME`/`ajustes.txt` (`lan_nombre`) en escritorio).
- Transporte en LAN: socket UDP (por defecto puerto **27620**, `PES11_NET_PORT` para cambiarlo),
  saludos `P11N2` de adhocctl cada 500 ms a difusión/difusión dirigida y a `PES11_NET_PEERS`
  (`ip[:puerto],...` para pruebas en localhost), y paquetes propios para PDP (tipo 2), Matching
  (tipo 3) y datos de juego (comprobado en partido real).
- `pes11_net_tick()` se llama en cada vblank desde el hilo del juego (Android y host de
  escritorio): entrega asíncronamente los callbacks de `sceNetAdhocctl` y `sceNetAdhocMatching` y
  bombea el socket sin depender de que el juego llame a otra API.
- **Grupos**: adhocctl agrupa el lobby (`LOBBY`) y el partido (`GAME%03X`, p. ej. `GAME9C7`). Los
  paquetes PDP/Matching solo se envían y aceptan entre pares del mismo grupo; los saludos
  `P11N2` sí se difunden para descubrir el grupo nuevo al cambiar.
- **Matching**: modos 1 (anfitrión) y 2 (cliente), puerto 1443, máximo 4; `optlen` **1172**
  exacto (no truncar: el callback del juego rechaza otro tamaño). `MatchingGetMembers` devuelve
  primero la propia consola y luego los pares unidos, como lista enlazada
  `{ next(puntero huésped), mac[6], pad[2] }` de 12 B. `MatchingStop` no envía BYE a los pares:
  el anfitrión para el matching del lobby al iniciar el partido y los clientes cambian al grupo
  `GAME...` con el mensaje de sincronización previo.
- Datos del juego: van por `sceNetAdhocMatchingSendData`/evento DATA (paquetes SNP/AM del propio
  juego: sincronización de sala, configuración personal, equipo, uniforme y configuración
  general) y por **PDP** (socket de puerto **3658** en el partido).
- **Panel Configuración LAN** en el lanzador (`LauncherActivity.java`): la casilla del menú es
  **Online** con icono de globo terráqueo (reescrita en `launcher_ui.png`; antes decía «Mods» con un puzle), y
  abre «CONFIGURACIÓN LAN» con el nombre del dispositivo editable arriba a la derecha (diálogo con
  teclado; se guarda en `ajustes.txt` (`lan_nombre`)), los pasos (Partido → Ad hoc o Leyendas → Ad hoc, Crear
  sala/Buscar salón) y los botones **Iniciar juego** y **Volver** alineados en dos casillas de
  420 px centradas igual que **Actualizar**/**Volver** del panel de actualización.
- **Leyendas**: el menú «Leyendas» está verificado (entrada y submenús); sus modos («Partido con
  Equipo de leyendas», «Competencia con equipos originales», «Torneo de Leyendas») piden un
  jugador del modo **Ser una Leyenda** asociado en la tarjeta (`No hay ningún Jugador del modo SER
  UNA LEYENDA asociado a esta Tarjeta(s) de amigo`), por lo que no se pudo completar la prueba de
  partido con el guardado actual. El EBOOT tiene pasos `MOD_ADHOC_STEP_LEGENDS_*` dentro del mismo
  modo Ad hoc (`LOBBY`/`GAME...`/PDP): es el mismo flujo de red y la única dependencia es tener un
  jugador del modo Ser una Leyenda asociado; no requiere código de red adicional.

## Flujo real verificado (dos instancias en headless con Vulkan/lavapipe)

1. Menú principal → **Partido** → **Ad hoc** (los modos de **Leyendas** comparten el mismo modo Ad hoc; ver arriba).
2. Aviso PSP-1000 → **Crear sala** (anfitrión) o **Buscar salón de juego** (cliente).
3. El cliente ve «Lista de organizadores» con el nombre del anfitrión y pulsa X; la sala muestra
   «Lista de participantes 2/4» con el Director.
4. Anfitrión: **Siguiente partido** → ambos en **Configuración personal** (60 s) → **OK**.
5. Selección de equipo y uniforme → **Config. generales** (anfitrión confirma) → carga de
   `game.ovl`/`training_free.ovl` → espera de sincronización (cuenta atrás) → **partido en juego**
   en ambos: marcador 0-0, reloj avanzando, mismo estado de jugadores/HUD (probado Austria vs
   North London; a los 1:13/1:15 de partido las posiciones y tarjetas coincidían).
6. Llamadas registradas: `sceNetInit`, `sceWlanGetEtherAddr`, `sceNetAdhocctlAddHandler(0x08A89370)`,
   `sceNetAdhocctlConnect("LOBBY")`, `sceNetGetLocalEtherAddr`,
   `sceNetAdhocMatchingCreate`/`Start`/`SetHelloOpt`, `SelectTarget`, eventos JOIN (2), ACCEPT (6),
   COMPLETE (7), DATA (11), DATA_CONFIRM (12), mensajes de 712/48/96/72/12 B del juego,
   `MatchingStop`, `MatchingDelete`, `sceNetAdhocctlConnect("GAME...")`, `PdpCreate(3658)` y
   tráfico PDP en ambos sentidos.
7. No se llamó `sceNetAdhocPtp*` ni `sceNetInet*` ni `sceNetApctl*` en este flujo; quedan como
   stubs para otros modos (p. ej. `party.ovl`/PTP).

## Pruebas

- Host de escritorio: dos instancias con `PES11_NET_PORT` distintos y `PES11_NET_PEERS` cruzados
  (p. ej. 27620↔27621 en `127.0.0.1`), `PES11_NET_LOG=1` para el registro de red. `PES11_CTL`
  permite controlar pulsaciones y capturas en vivo. El partido se probó con Vulkan/lavapipe; en
  APK Android falta la prueba en dos dispositivos de la misma WiFi.
