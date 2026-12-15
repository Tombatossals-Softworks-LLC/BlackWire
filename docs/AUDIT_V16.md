# Black Wire · Auditoría de la versión 16

[Versión actual y galería](ART_V17.md) · [Controles](screenshots/controls.png) · [Ficha de la primera misión](screenshots/brief.png)

La prueba decisiva fue abrir el almacén de Cermak, enviar a Sparrow a la oficina, conseguir la foto, grabar la conversación y sacarlo por el muelle. La simulación completa ahora ese recorrido con siete clics, patrullas activas y sin alterar el reloj. La conversación llega a la mesa de análisis.

![Puesto de escucha durante la primera misión](screenshots/van.png)

## Primera partida

Arranca una copia del ADF en DF0 con un Amiga 500 PAL de 1 MiB. La configuración probada usa Kickstart 3.1. Busca **V16** en la esquina superior derecha de la portada. En la selección de expedientes, izquierda y derecha cambian la dificultad. Recomiendo **Patrol** para aprender a manejar la radio.

1. Lleva a Sparrow hacia la oficina del nordeste. Puedes pulsar en el suelo o elegir un destino lejano en el radar. La ruta atraviesa el edificio en tiempo real, con el riesgo de cruzarse con una patrulla.
2. Cuando aparezca **BUG**, pulsa sobre Sparrow o usa **B**. Selecciona a Malone cuando esté a la vista o pulsa la cámara. **ON FILE** confirma que ya tienes la foto.
3. Pon a Sparrow a cubierto mientras esperas. **F2** o el reloj aceleran la vigilancia tranquila. Una voz en un canal activo, una alarma o una amenaza devuelven el ritmo normal.
4. Cuando salga la conversación que necesitas, selecciona su canal y pulsa **Espacio** o **REC**. La barra muestra cuánto falta. **FILED** indica que el fragmento ya cuenta como prueba. Vuelve a pulsar para ahorrar cinta. **M** marca la frase una sola vez.
5. Pulsa la salida para retirarte. En la mesa de análisis, ajusta los filtros para recuperar las palabras tapadas.

**F1** y la cabecera **OBJECTIVES** detienen el reloj y la cinta. Puedes consultar las tareas opcionales y volver a la acción sin perder una frase.

![Pausa y objetivos completos](screenshots/hold.png)

## Qué cambió y por qué

| Hallazgo | Cambio en V16 |
|---|---|
| Un clic en el plano siempre ordenaba caminar. Algunos clics en el panel enviaban al agente al destino anterior. | El juego distingue suelo, radar, agente, puerta, sospechoso, salida y controles del equipo. Un clic vacío no emite una orden. |
| En el Amiga emulado, las pulsaciones de teclado se perdían aunque el ratón respondía. | AmigaOS entrega las pulsaciones al juego mediante input.device. Se ignoran las repeticiones y las pulsaciones durante la carga del disco. |
| En Cermak la patrulla de la oficina podía encerrar al agente mientras instalaba el micrófono. | La patrulla vigila el acceso sur. La ruta norte da margen para trabajar y hay más cobertura en el almacén. |
| Las esperas eran largas y no quedaba claro cuándo dejar de gastar cinta. | Avance de cuatro pasos por ciclo, actividad por canal, progreso hasta el 60 % de la frase y confirmación de captura. El reloj se detiene al tener que elegir entre mantener la posición y trasladar la furgoneta. |
| Los barridos podían descubrir un canal antes de que el jugador reaccionase. | En barridos de ocho segundos o más hay cuatro segundos para apagar el canal indicado con **D**. Después, cualquier emisión en la sala puede delatarlo. |
| Dos expedientes en la misma sala podían intercambiarse. Algunas cerraduras exigían estar encima de una puerta bloqueada. | Cada documento conserva sus coordenadas. Buscar en su casilla lo recupera una vez. La habilidad acorta la búsqueda. Las cerraduras se abren desde una casilla contigua. |
| La salida de Sparrow podía contar como rescate de Deacon. Era posible sumar fotos idénticas. | La extracción identifica al personaje correcto. Cada sospechoso aporta una fotografía. Las grabaciones también pasan por los controles de legalidad de las pruebas. |
| El micrófono del salón de gala era imposible de instalar y carecía de conversación propia. | En la misión 8 se puede grabar un brindis opcional en C1 que da una pista sobre la cinta de 1968. |
| Los expedientes repetían verbos genéricos y 30 mensajes de radio superaban el espacio disponible. | Las diez operaciones tienen pistas y objetivos concretos. La apertura sigue el rastro de un estibador desaparecido. Se reescribieron los mensajes largos y el compilador avisa si se supera el límite. |
| Era difícil orientarse y distinguir el estado de los instrumentos. | En Patrol y Detective se ve la estructura del edificio sin revelar a los guardias ocultos. Hay iluminación, sombras, mobiliario, señalización y cuatro sonidos nuevos para arrancar y parar la cinta, detectar una voz y avisar de un barrido. |

## Comprobaciones y límites

- **339 comprobaciones correctas** en el motor de escritorio, incluida la partida de Cermak. Compilación C89 estricta y compilación para el Motorola 68000.
- Las **10 misiones** pasan las comprobaciones de rutas, objetivos y tiempos. Se probaron situaciones concretas de las demás operaciones. Queda pendiente jugar la campaña entera de principio a fin.
- Arranque en **PUAE con perfil A500 PAL y Kickstart 3.1**. Se comprobó la entrada al almacén, la pausa y reanudación con F1, el avance con F2, la grabación con Espacio y el uso del ratón. No se ha probado en un Amiga físico.
- En la escena de reposo de Cermak, la media de caracteres redibujados pasó de 72 a 25,4 al optimizar la interfaz de V16. Es una medición del trabajo de dibujo. La velocidad efectiva depende de la carga del 68000.
- Se regeneraron en una carpeta vacía 22 recursos idénticos. Se verificaron el bloque de arranque, la secuencia de inicio y el contenido de los 21 archivos del juego en el ADF de 901 120 bytes.

Se ha conservado el inglés del juego, la estética de Chicago en 1988 y la campaña de diez operaciones. La versión nueva ocupa un único disquete.
