# Black Wire — Auditoría creativa y paquete de concept art

Esta auditoría resume qué es el juego a partir del código, los datos y la biblia creativa, y deja un primer paquete visual para orientar arte, caja física y personajes.

## Lectura del juego

**BLACK WIRE: The Cicero Tapes** es un thriller táctico de vigilancia para Amiga 500 ambientado en Chicago, 1988. El jugador no entra al edificio: es **Kessler / NEST**, el handler en una furgoneta sin distintivos. Desde ahí dirige a **Adam Wróbel / SPARROW**, monitoriza canales de micrófonos, decide qué grabar con cinta finita y convierte esas pruebas en cargos que sobrevivan en un tribunal.

El núcleo emocional no es “ganar un tiroteo”, sino sostener una investigación legal mientras un novato arriesga la vida por órdenes que sólo llegan por radio. El juego puede permitir una extracción limpia y aun así perder el caso si la cadena de custodia, la corroboración o la cinta fallan.

## Qué hace el código

- `src/main.c` organiza el estado global, la semilla RNG determinista y la máquina de estados principal: splash, intro, título, briefing, van, acción directa, Wire Bench, debrief, campaña, Case Board, elección final y game over.
- `include/blackwire.h` fija las constantes de plataforma: 320×256 PAL, 4 bitplanes en juego, 16 colores, tick lógico a 25 Hz, tiles de 16×16 y límites de actores, evidencias, rutas, eventos y objetivos.
- `src/wire.c`, `src/bench.c`, `src/counts.c` y `src/vanheat.c` sostienen las mecánicas distintivas del Director's Cut: canales de escucha, limpieza/certificación de cinta, cargos por elementos y calor de la furgoneta.
- `data/missions/*.mission` y `data/maps/*.map` definen las operaciones y sus espacios; `tools/bwmission.py` valida que las misiones sean compilables y ganables.
- `tools/gen*.py` y el renderer host ya funcionan como pipeline de revisión: generan assets, pantallas y PNGs para validar composición antes del build Amiga.

## Identidad visual deducida

La regla de arte canónica es **equipo, clima y papel**. Las imágenes nuevas respetan:

- **No neon:** la luz es fósforo CRT, ámbar de papel/cinta, sodio de calle y concreto frío.
- **Una sola alerta roja:** el rojo queda reservado para REC, alarma, sangre o fallo legal.
- **El cable negro como motivo:** debe aparecer como presencia física o amenaza narrativa.
- **Verticalidad y lluvia:** pilares del L, lluvia, cables, ventanas y presión urbana.
- **Corrupción como comodidad:** la ley es furgoneta fría y papel manila; el poder corrupto debe verse más cálido y cómodo.

## Concept art generado

> Nota: estas piezas son bocetos SVG procedurales en baja paleta, pensados como guía visual inicial y no como arte final pintado.

### 1. Furgoneta de vigilancia / fantasía principal

![Concept van surveillance](concept_art/concept_van_surveillance.svg)

Uso previsto: mood key para menú, manual o splash secundario. Reúne los monitores de la van, la lectura de cinta, la lluvia y el cable negro que atraviesa la composición.

### 2. SPARROW — hoja de personaje

![Character Sparrow sheet](concept_art/character_sparrow_sheet.svg)

Uso previsto: guía de silueta y estados emocionales. Mantiene el personaje pequeño, frágil y legible: verde/operativo, herido y pánico.

### 3. Case Board + Wire Bench

![Case Board and Wire Bench](concept_art/concept_caseboard_wirebench.svg)

Uso previsto: concept combinado para la interfaz de acusación y la máquina Meridian 5-40. Contrapone corcho/papel/hilo rojo con fósforo y audio forense.

### 4. Caja física Amiga

![Physical box mockup](concept_art/box_mockup_physical_release.svg)

Uso previsto: dirección de portada para una hipotética edición física. Prioriza logo grande, subtitle, lluvia, barrotes/pilares verticales, cable colgante y taglines de caja.

## Recomendaciones de arte siguientes

1. Convertir la caja en una ilustración final 5-bitplane con skyline de Chicago, L elevado, van y cable visible.
2. Crear portraits 64×48 para Sloan, Carini, Adler, DEACON y Vale con la regla “nadie sonríe con dientes”.
3. Hacer una hoja de props: reel 1968, grabadora Meridian 5-40, micrófonos, sobres manila, fotos Polaroid, caja de evidencia.
4. Separar la furgoneta en una composición de marketing y una composición UI in-engine para que el arte final no confunda fantasía con pantalla jugable.
5. Usar estos SVG como placeholders documentales, no como assets Amiga finales: el pipeline final debería pasar por la paleta y herramientas descritas en `docs/04_ASSETS.md`.
