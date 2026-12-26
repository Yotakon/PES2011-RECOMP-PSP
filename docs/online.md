# Online de PES 2011 Recomp

## Objetivo

Jugar solo entre instancias de **este Recomp**: el servidor y el protocolo de juego aceptan
únicamente clientes de la app (misma versión y mismo protocolo). No se busca compatibilidad con
PSP real, PPSSPP ni con el online original de Konami.

## Punto de partida en PES 2011 (ULUS10553)

- La casilla **Online** del menú previo (`LauncherActivity.java`) sustituye a `MODS` y todavía no
  abre panel.
- El EBOOT importa las librerías de red de PSP: `sceNet` (4), `sceWlanDrv` (2), `sceNetAdhoc` (14),
  `sceNetAdhocctl` (7), `sceNetAdhocMatching` (12), `sceNetInet` (9) y `sceNetApctl` (6); los NID y
  nombres están en `docs/firmware-faltante-inicial.txt`.
- `netlib.ovl` (id `0x1C`, base `0x08E51000`) llama a los stubs de EBOOT de red; el EBOOT conserva
  el middleware ad hoc (`Mod_AdhocMatching`, `adhocMatching*`, `ADHOC_*` en sus cadenas) y
  `select1.ovl`/`party.ovl` tienen el lobby y la selección de equipo ad hoc. Hay además
  `adhoc_lobby.ovl` (`0x2E`), `com_lobby.ovl` (`0x2C`) y llamadas a `sceNetInet*`/`sceNetApctl*`.
- `PES6-RECOMP-PSP` ya tiene un online propio funcional para otro juego (`runtime/common/net.c`,
  `online.c`, `server/`): protocolo UDP propio y servidor de salas que no habla con PSP/PPSSPP.
  Sirve de referencia de arquitectura, pero las direcciones, el flujo de menús y el protocolo de
  partido de PES 2011 hay que verificarlos en sus binarios.

## Enfoque

1. **HLE de red propio** en el runtime para `sceNet*`, `sceNetAdhoc*`, `sceNetAdhocctl*` y
   `sceNetAdhocMatching*`, con un formato de cable propio de este Recomp (magic/versión propios) y
   un identificador de instancia; los clientes ajenos no pueden interpretarlo ni entrar.
2. **Servidor de salas** propio (UDP) que filtre por versión/protocolo del Recomp y coordine
   PUNCH/PONG, salas y reenvío solo entre clientes válidos.
3. **Panel Online** en el menú previo (nombre, salas, miembros y estado), conectado al mismo socket.
4. **Prueba con dos instancias headless** en la misma máquina y después en dos dispositivos con la
   APK firmada.

Estado: pendiente de implementar; el primer paso técnico es mapear en `netlib.ovl`/EBOOT el flujo
exacto de llamadas de red de PES 2011 y el orden de inicialización que espera el juego.
