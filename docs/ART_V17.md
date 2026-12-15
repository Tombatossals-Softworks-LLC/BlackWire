# Black Wire · The Cicero Tapes · V17

[Disco de Amiga](../release/blackwire.adf) · [Cómo jugar](#primera-partida) · [Auditoría de jugabilidad de la V16](AUDIT_V16.md)

![Portada de Black Wire](screenshots/title.png)
![El puesto de vigilancia](screenshots/van.png)

## Primera partida

Arranca una copia del disco en DF0 con el perfil Amiga 500 PAL, 1 MiB de memoria y tu propia ROM. En la portada aparece **V17** a la derecha de «The Cicero Tapes». Se conservan el inglés, la ambientación en Chicago en 1988 y las diez operaciones.

Pulsa **Return** o el botón de disparo para avanzar. En la lista de casos elige **Patrol** con izquierda o derecha para aprender con más cinta y menos presión. Entra en **Warehouse on Cermak** y lee el expediente. Haz clic en el suelo o en el radar para trazar la ruta. La orden disponible se indica junto a **Orders**.

| Tecla | Función |
|---|---|
| F1 | Pausar y consultar todos los objetivos conocidos |
| F2 | Acelerar una espera tranquila |
| 1–4 | Elegir canal |
| Espacio | Grabar y parar la cinta. Espera a ver FILED |
| Tab | Abrir las órdenes en la furgoneta o el tablero desde la campaña |
| M | Marcar una frase |
| D | Apagar el canal durante un barrido y volver a encenderlo después |

## Qué se corrigió

| Problema | Cambio |
|---|---|
| El visor de escritorio reservaba 24 576 bytes para 34 562 bytes de personajes. | Ahora lee los 216 fotogramas. Ambas versiones validan las longitudes de los bancos de personajes, retratos e iconos. |
| Un personaje podía invadir la barra del reloj o la de objetivos durante un paso. | El dibujo se recorta en los cuatro límites del mapa. Una prueba comprueba los bordes superior e inferior. |
| En las transiciones podía aparecer información del caso anterior. | Se espera a leer la misión. La tarjeta de carga sigue visible mientras se prepara el nuevo expediente. |
| El cursor ocultaba texto y los avisos parpadeantes borraban partes del marco. | Las escenas estáticas aceptan clics en toda la pantalla y ocultan la flecha. Las indicaciones cambian de color sin borrar el fondo. |
| Había nombres cortados, cifras fuera del panel y opciones bloqueadas casi ilegibles. | Se redibujaron las letras, los iconos y las pantallas de gestión. El tablero reserva una línea por cargo. |
| Las tareas completadas ocupaban el espacio de las pendientes. | En las listas de más de cuatro tareas visibles se da prioridad a las que siguen abiertas. F1 conserva el orden original. |
| La radio podía perder el nombre del interlocutor o partir una palabra al final de línea. | Las 42 intervenciones caben en tres líneas. Se ajustaron seis frases conservando las pistas. |
| La derrota siempre anunciaba una muerte. | El titular distingue pérdida de pruebas, tiempo agotado, captura, pérdida del testigo y caída del agente. |

## Del arranque al primer caso

![Chicago](screenshots/splash.png)
![El primer aviso](screenshots/intro.png)
![Manual](screenshots/controls.png)
![Código de caso](screenshots/code.png)
![Campaña](screenshots/campaign.png)
![Dificultad](screenshots/skill.png)
![Lectura de disco](screenshots/loading.png)
![Orden de vigilancia](screenshots/brief.png)

## Los diez escenarios

Cada operación tiene su propio banco de 65 piezas. El mapa conserva los límites de visibilidad de la dificultad elegida. En Patrol y Detective, la penumbra permite reconocer la estructura del edificio.

| Operación | Operación |
|---|---|
| 01 · Almacén de Cermak | 02 · Club social |
| ![Cermak](screenshots/van.png) | ![Club](screenshots/club.png) |
| 03 · Archivo municipal | 04 · Sede sindical |
| ![Archivo](screenshots/records.png) | ![Sindicato](screenshots/union.png) |
| 05 · Central de Kedzie | 06 · Sótano de Carini |
| ![Kedzie](screenshots/kedzie.png) | ![Carini](screenshots/carini.png) |
| 07 · Matadero | 08 · Recepción benéfica |
| ![Matadero](screenshots/packinghouse.png) | ![Recepción](screenshots/fundraiser.png) |
| 09 · Lower Wacker | 10 · Los salones privados |
| ![Lower Wacker](screenshots/wacker.png) | ![Salones](screenshots/quiet.png) |

## Vigilancia y análisis

![Pausa](screenshots/hold.png)
![Control directo](screenshots/action.png)
![Alarma](screenshots/gunfire.png)
![Han descubierto la furgoneta](screenshots/vanmade.png)
![Cambio de posición](screenshots/blackout.png)
![Banco de audio](screenshots/bench.png)
![Informe y cadena de custodia](screenshots/debrief.png)
![Tablero de acusaciones](screenshots/caseboard.png)
![Mensajes](screenshots/wireroom.png)
![Expediente](screenshots/dossier.png)

## Comprobaciones y límites

- **341 comprobaciones** del motor de escritorio, entre ellas la operación de Cermak hasta la mesa de análisis, los diez expedientes, las pantallas de dificultad, las cinco causas de derrota y las tres ramas finales.
- Las diez operaciones pasan la validación de rutas, objetivos y tiempos. Las siete ilustraciones y los once retratos coinciden píxel a píxel con los originales indexados tras su conversión.
- El disco ocupa **901 120 bytes**. Se verificaron la suma de control del arranque y los 21 archivos del juego. Las siete escenas caben en los cuatro bancos de imagen existentes.
- Arranque y prueba en PUAE con perfil A500 PAL, Kickstart 3.1 y lectura acelerada del disquete. Se revisaron la portada, la campaña, la carga, el expediente, el almacén, la pausa, la aceleración y la grabación.
- Las imágenes de esta galería proceden del motor de escritorio. Quedan sin comprobar el recorrido manual completo de las diez operaciones y el funcionamiento en un Amiga físico.

<details>
<summary>Ver la derrota, la decisión final y los tres desenlaces</summary>

![Derrota](screenshots/defeat.png)
![Decisión](screenshots/finalchoice.png)
![El veredicto](screenshots/ending_verdict.png)
![El incendio](screenshots/ending_fire.png)
![La habitación silenciosa](screenshots/ending_quietroom.png)

</details>
