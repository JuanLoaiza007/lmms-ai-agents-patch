# Qué cambia el parche en LMMS

Base: LMMS 1.2.2. Todo lo demás queda igual, incluidos el motor de sonido, los instrumentos y la interfaz.

## Código nuevo (`src/`)

| Pieza | Qué hace |
|---|---|
| `ModularProject` | Convierte entre el proyecto de LMMS y los archivos JSON. Revisa los archivos, une cambios de dos lados y ofrece `split`, `join`, `check` y `sync` |
| `LiveSync` | Vigila los archivos de la canción abierta, aplica solo lo que cambió y pregunta si hay un choque |

## Conexión con LMMS (`patches/zz-lmms-ia.patch`)

| Parte de LMMS | Cambio |
|---|---|
| Abrir un proyecto (`DataFile`) | Si el `.mmp` es un índice modular, junta sus archivos en memoria. LMMS recibe el proyecto completo de siempre |
| Guardar (`Song`) | Los proyectos nuevos y los modulares se guardan en archivos; los demás, como antes |
| Guardar como (`MainWindow`) | Ofrece proyecto modular o archivo único |
| Deshacer (`ProjectJournal`) | Espera al motor de sonido antes de restaurar, para poder deshacer mientras suena |
| Configuración (`ConfigManager`) | Usa `~/.lmms-iarc.xml` y su propio archivo de recuperación. La primera vez copia la configuración del LMMS oficial; nunca la modifica |
| Arranque (`main`) | Añade los comandos nuevos e inicia la vigilancia |
| Compilación (`CMakeLists`) | Añade los archivos nuevos y la prueba, y permite compilar sin las herramientas de traducción |

## Decisiones

- **Sin pérdidas:** lo que el formato no sabe representar se guarda tal como lo escribe LMMS. Cada conversión se deshace y se compara antes de darla por buena; si algo no coincide, se guarda en un archivo único y se avisa.
- **Gana la persona:** en un choque queda lo que está en pantalla, y la otra versión se guarda aparte.
- **Archivos completos o nada:** un archivo con errores no se aplica, y cada escritura reemplaza el archivo de una vez.

## Arreglos de compilación

`cmake-4`, `lmms-carla-export` y `lmms-1.2.2-kf5widgetsaddon` son de Arch Linux. Permiten compilar la 1.2.2 con programas actuales y no cambian funciones.
