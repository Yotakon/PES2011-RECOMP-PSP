# Online de PES 2011 Recomp

## Objetivo

Jugar solo entre instancias de **este Recomp**: el protocolo de juego acepta únicamente clientes
de la app (misma versión y mismo protocolo). No se busca compatibilidad con PSP real, PPSSPP ni
con el online original de Konami.

**Alcance por el momento: misma red local (LAN).** Sin servidor externo, VPS ni internet: las
instancias se descubren y hablan directamente por UDP en la misma red (difusión/difusión dirigida
y pares explícitos para pruebas en localhost).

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
  `online.c`): protocolo UDP propio y descubrimiento en LAN que no habla con PSP/PPSSPP. Sirve de
  referencia de arquitectura, pero las direcciones, el flujo de menús y el protocolo de partido de
  PES 2011 hay que verificarlos en sus binarios.

## Enfoque

1. **HLE de red propio** en el runtime para `sceNet*`, `sceNetAdhoc*`, `sceNetAdhocctl*` y
   `sceNetAdhocMatching*`, con un formato de cable propio de este Recomp (magic/versión propios) y
   un identificador de instancia; los clientes ajenos no pueden interpretarlo ni entrar.
2. **Descubrimiento y transporte en LAN**: sockets UDP en la red local (difusión y pares
   explícitos), sin servidor de salas externo; misma versión/protocolo obligatoria.
3. **Panel Online** en el menú previo (nombre, estado y miembros locales), conectado al mismo socket.
4. **Prueba con dos instancias headless** en la misma máquina y después en dos dispositivos en la
   misma WiFi con la APK firmada.

Estado: pendiente de implementar; el primer paso técnico es mapear en `netlib.ovl`/EBOOT el flujo
exacto de llamadas de red de PES 2011 y el orden de inicialización que espera el juego.
