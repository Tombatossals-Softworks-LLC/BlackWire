# Black Wire · The Cicero Tapes · V18

[Disco de Amiga](../release/blackwire.adf) · [Controles](../release/README.md) · [Galería de escenarios](ART_V17.md)

**15 de diciembre de 2026** · Amiga 500 PAL · Juego en inglés

![Pantalla de título de la V18](screenshots/title.png)

## Cambios desde la V17

- En Patrol y Detective, la cabecera WIRE indica el canal y el tiempo que falta para la próxima escucha obligatoria. C2 -00:15 significa que quedan quince segundos para la cita del canal 2. El avance ×4 se corta con al menos cinco segundos de margen. Si escuchas el canal equivocado aparece un aviso. Los objetivos ocultos siguen en secreto.
- La alarma de control directo deja visibles los dos relojes y el nivel de alerta. El informe separa FIELD OP y COURT. El agente puede salir ileso y el tribunal descartar las pruebas. El epílogo muestra los puntos acumulados en lugar del resto de experiencia que queda tras mejorar las aptitudes.
- Sparrow anuncia cuándo deja una orden para refugiarse. Al volver a trabajar abandona la postura de ocultación. Tampoco puede esconderse por instinto con la caja a cuestas.
- Tanto por radio como en control directo, llegar antes de tiempo a X ya no deja la extracción marcada para el resto de la operación. Si Deacon va detrás, espera en X. Alejarte cancela esa espera. En Lower Wacker primero se entrega la caja y después se comprueba la salida.
- Al volver al expediente tras superar una operación se selecciona la siguiente si está disponible y sin jugar.

![La cuenta atrás del canal 2 en The Fundraiser](screenshots/fundraiser.png)
![La intervención y el dictamen separados](screenshots/debrief.png)

## Recorrido de prueba

El recorrido de [playthrough.h](../tools/playthrough.h) parte de una partida nueva en Detective. Introduce órdenes de ratón y teclado en el controlador de estados. No modifica el reloj, el inventario, el azar ni las posiciones. En la compilación de prueba de Amiga se ejecutan todos los pasos de simulación y se omiten repintados entre órdenes. La grabación y la alarma siguen activas. La partida de prueba se escribe por separado.

| Operación | Objetivo comprobado | Reloj de la simulación al salir |
|---|---|---:|
| 01 · Warehouse on Cermak | Micro, foto de Malone y cinta del trato | 4 min 49 s |
| 02 · The Social Club | Cerradura, micro, Scafidi y escucha | 3 min 53 s |
| 03 · Municipal Records | Recuperar la copia oficial y salir sin dejar rastro | 26 s |
| 04 · The Union Man | Mantener el enlace con Deacon | 2 min 28 s |
| 05 · The Kedzie Exchange | Fotografiar al objetivo y salir | 17 s |
| 06 · Carini's Basement | Abrir el archivo y recuperar el documento dentro de plazo | 35 s |
| 07 · The Packinghouse | Liberar a Deacon y esperarle en la salida | 31 s |
| 08 · The Fundraiser | Foto del sucesor y grabación en C2 | 3 min 07 s |
| 09 · Lower Wacker | Sacar el carrete de 1968 por el muelle | 36 s |
| 10 · The Quiet Rooms | Grabar a Vale y elegir The Verdict | 2 min 31 s |

Los tiempos corresponden a esta ruta y excluyen menús y carga. En el banco de audio se dejaron las palabras censuradas sin certificar. Cada informe registró SUCCESS en la operación. El valor judicial de las pruebas varió.

## Verificación

- `make test` ejecuta 345 comprobaciones, la campaña completa con entradas programadas y la validación estática de las diez operaciones. El recorrido falla si falta un éxito. Se verificó C89 estricto en las dos variantes de escritorio.
- Emulación con PUAE, perfil A500 PAL y Kickstart 3.1. Para repetir la prueba de 68000 añade `-DBW_REPLAY` solo al ejecutable de pruebas y empaquétalo en un disco aparte. La ruta acaba en el epílogo. Recompila sin esa opción para jugar.
- El ADF normal se probó por separado con arranque, entrada en Cermak, pausa, reanudación, avance rápido y grabación. Sus 21 archivos de juego coinciden byte a byte con la compilación. La imagen mide 901 120 bytes.
- Esta prueba cubre una ruta de campaña en emulador. Quedan fuera el hardware físico, las demás dificultades y las variantes de todas las decisiones.

SHA-256 del ADF antes de guardar una partida

`fc363c93adc7f260e23d58b179ad5925e24e163f04679c873a6ccf43e5fd3837`
