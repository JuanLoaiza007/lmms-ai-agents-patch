# Qué cambia el parche y cómo se hizo

LMMS-IA añade dos cosas a LMMS 1.2.2:

1. [Proyectos modulares](#1-proyectos-modulares): la canción se guarda en archivos pequeños.
2. [Edición a la vez](#2-edición-a-la-vez): los cambios en esos archivos llegan a la canción abierta.

El motor de sonido, los instrumentos y las ventanas de LMMS no cambian, salvo las opciones de *Guardar como*.

El código nuevo está en `src/` y se compila dentro de LMMS. `patches/zz-lmms-ia.patch` solo añade las llamadas a ese código. Así el parche es pequeño y se puede revisar de una vez.

## 1. Proyectos modulares

### El problema

LMMS guarda cada canción en un solo XML. Una canción normal pasa de 6.000 líneas, y para cambiar una nota una IA tiene que leer gran parte del archivo.

### Cómo se hizo

LMMS abre y guarda los proyectos por un solo punto. Ahí se conectó un traductor (`ModularProject`):

- **Al abrir:** si el `.mmp` es un índice modular, junta sus archivos en memoria. LMMS recibe el XML completo de siempre y no nota la diferencia.
- **Al guardar:** toma el XML que LMMS iba a escribir y lo reparte en archivos JSON. Solo escribe los que cambiaron.

Lo que se edita a menudo va en JSON: notas, perillas, volúmenes, ritmos y efectos. El resto del XML se guarda en `internal/`, con un hueco (`@`) donde va cada valor del JSON.

### Cómo se evita perder datos

- **Comprobación:** después de repartir la canción, la vuelve a juntar y la compara con la original.
- **Pista que no encaja:** se guarda entera, como la escribe LMMS.
- **Canción que no encaja:** se guarda en un solo archivo, y LMMS avisa.
- **Escritura:** cada archivo se reemplaza de una vez, para que un corte no lo deje a medias.
- **Errores:** el traductor indica el archivo y, cuando puede, la línea.

### Cambios en LMMS

| Archivo | Cambio |
|---|---|
| `DataFile.cpp` | Junta los archivos al abrir un índice |
| `Song.cpp` | Guarda en archivos los proyectos modulares. Si un proyecto no abre, LMMS ya no se queda en estado de carga |
| `MainWindow.cpp` | *Guardar como* ofrece proyecto modular o archivo único |
| `main.cpp` | Comandos `split`, `join`, `check` y `sync` |

## 2. Edición a la vez

### El problema

LMMS solo lee el proyecto al abrirlo. Un cambio hecho por fuera obligaba a cerrar y abrir la canción, y al guardar desde LMMS se perdía.

### Cómo se hizo

`LiveSync` mira los archivos cada 300 ms. Cuando cambian:

1. Espera a que dejen de cambiar, porque una IA suele escribir varios seguidos. Tampoco actúa mientras hay un botón del ratón pulsado.
2. Revisa los archivos. Si hay un error, avisa y no toca la canción.
3. Compara cuatro versiones: cómo estaban la canción y los archivos la última vez que coincidieron, y cómo están ahora. Con eso sabe qué cambió cada uno.
4. Une los cambios y aplica solo la diferencia. Un cambio de volumen mueve ese volumen; una nota nueva actualiza su bloque.

Guardar en LMMS hace primero lo mismo, para no pisar lo que la IA acaba de escribir.

### Choques

Si los dos cambiaron lo mismo, queda la versión de la persona. La de la IA se copia en `conflicts/`, y LMMS pregunta cuál usar sin bloquear el trabajo.

Los bloques se identifican por el compás donde empiezan. Por eso cambiar bloques distintos de una misma pista no es un choque.

### El comando `sync`

La IA no ve lo que la persona aún no ha guardado. `lmms-ia sync` deja una petición en `.sync/`; el LMMS abierto toma los cambios de los archivos, guarda los de la persona y responde con los errores y los choques.

### Mientras suena

El sonido se calcula en otro hilo, y cambiar notas a la vez puede cerrar el programa. Cada cambio usa el mecanismo de espera que LMMS ya tenía. *Deshacer* no lo usaba, así que también se corrigió.

### Deshacer

Los cambios entran en el historial de LMMS. Al restaurar un instrumento o un efecto, cada perilla anotaba su propio paso; ahora se anota uno solo por todo el cambio.

### Cambios en LMMS

| Archivo | Cambio |
|---|---|
| `main.cpp` | Inicia la vigilancia al abrir la ventana |
| `Song.h` | Da a `LiveSync` acceso al tempo, el volumen y el tono generales |
| `ProjectJournal.cpp` | Deshacer y rehacer esperan al motor de sonido |

## Cambios comunes

| Archivo | Cambio |
|---|---|
| `ConfigManager` | Configuración propia (`~/.lmms-iarc.xml`) y archivo de recuperación propio. La primera vez copia la del LMMS oficial, y nunca la modifica |
| `CMakeLists.txt` | Compila el código nuevo y su prueba. Permite compilar sin las herramientas de traducción |

`cmake-4`, `lmms-carla-export` y `lmms-1.2.2-kf5widgetsaddon` son arreglos de Arch Linux para compilar la 1.2.2 con programas actuales.

## Cómo se comprueba

| Prueba | Qué hace |
|---|---|
| `tests/roundtrip.py` | Convierte proyectos a modular y de vuelta, y los compara con su propio código, sin usar el del parche |
| `tests/live.cpp` | Abre el LMMS real sin ventana y cambia la canción por dentro y por fuera: choques, archivos rotos, deshacer y cambios mientras suena |
| `tests/schema.py` | Compara los archivos con el esquema JSON |

Las dos primeras corren con `./build.sh --test`.

## Decisiones

- **LMMS 1.2.2 y no 1.3:** es la versión estable.
- **Parche y no fork:** solo se mantiene lo que cambia.
- **JSON y no texto propio:** los errores se detectan y cualquier herramienta lo lee.
- **Los `.mmp` normales siguen igual:** solo pasan a modular si la persona lo pide.
- **El `.mmp` sigue siendo el archivo que se abre:** la forma de trabajar no cambia.
