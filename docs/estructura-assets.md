# Estructura de `assets/` (datos del juego, ignorados por git)

Creada el 2026-12-26. `tools/estructura_assets.py` crea y comprueba el árbol
(`--check`); los archivos grandes nunca se suben (`/assets/` está en `.gitignore`).

```
assets/
  body/                  cuerpos de jugador PES 2011 PS2 .p11m (+ manos_deformables.p11m, manos_deformables_frio.p11m, guantes_portero_deformables.p11m, guantes_portero_estaticos.p11m) (<ID>.p11m; 73, jugador_ps2_a_p11m.py, textura piel 0 + kit 6685 Manchester United + botin + inner PES 6 adaptado (0x65 c54/c55 + textura), filtro manga larga/media larga; los que llevan bloque PSPM, de cuerpo_ps2_pack.py, son los que dibuja el juego: en Android, `PES2011Recomp/assets/body`)
  animations/
    body/                animaciones PS2 .p11m (212, solo SKEL + ANIM v2, sin geometria)
  stadiums/              estadios convertidos .p11m (<ID>.p11m)
  players/
    faces/               caras .p11m (<ID>.p11m)
    hair/                pelo .p11m (<ID>.p11m)
    bodies/              cuerpos .p11m (<ID>.p11m)
    kits/               equipaciones .p11m
  players_ps2/
    bodies/              cuerpos PS2 .p11m sin texturas (73)
    animations/          animaciones PS2 .p11m (212)
    faces/               caras PS2 .p11m (1681: 1501-3100 + 8699-8779)
    hair/                pelos PS2 .p11m (1600: 3568-5167)
  textures/              texturas sueltas compartidas (PNG/RGBA)
  balls/                 balones .p11m
  audio/                 audio convertido
  packs/                 packs .p11p
  source/
    cpk/                 CPK originales (0TEXT.cpk, ...)
    extractions/         entradas extraidas sin convertir
    inventory/           inventarios TSV y resumenes
  reference/
    ge/                  capturas de referencia del GE actual
    textures/            texturas decodificadas de muestra
```

Uso:

```sh
python3 tools/estructura_assets.py
python3 tools/estructura_assets.py --check
```

Correspondencia actual: `0TEXT.cpk` en `source/cpk/`, listados e inventarios en
`source/inventory/`, muestra extraida en `source/extractions/smoke/`, 52 estadios en
`stadiums/<ID>.p11m`, captura base en `reference/ge/` y texturas de muestra del
estadio 8885 en `reference/textures/estadio8885/`.
