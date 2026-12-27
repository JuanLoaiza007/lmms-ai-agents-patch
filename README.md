# LMMS AI Agents Patch

> **English:** an unofficial patch for LMMS 1.2.2, not a fork. It splits songs into small JSON files and applies file changes to the open song, so a person and an AI agent can work on it at the same time. The documentation is in Spanish; commands and messages are in English.

Parche no oficial para LMMS 1.2.2: una persona edita una canción en LMMS mientras una IA edita los archivos de la misma canción. La interfaz es la de siempre.

No es un fork: aquí solo están los cambios. `build.sh` descarga LMMS de su sitio oficial, comprueba la descarga, aplica el parche e instala el resultado como un programa aparte, `lmms-ia`.

- **Proyectos modulares:** el `.mmp` es un índice corto y la canción vive en archivos JSON pequeños.
- **Edición a la vez:** lo que cambia en los archivos aparece en la canción abierta, sin recargarla. Se deshace con Ctrl+Z.
- **Ida y vuelta** con el LMMS oficial, sin perder nada.

## Instalar

Probado en CachyOS; en Arch Linux debería funcionar igual.

```
git clone https://github.com/JuanLoaiza007/lmms-ai-agents-patch.git
cd lmms-ai-agents-patch
sudo pacman -S --needed lmms cmake ninja boost lv2 stk carla qt5-tools
./build.sh
```

Se abre desde el menú o con `lmms-ia`, y queda junto al LMMS oficial y con su propia configuración (`~/.lmms-iarc.xml`). Para quitarlo, borrar `~/.local/opt/lmms-ia`, `~/.local/bin/lmms-ia` y `~/.local/share/applications/lmms-ia.desktop`. Sin `qt5-tools` funciona igual, con los menús en inglés.

## Usar

| Quiero | Cómo |
|---|---|
| Crear una canción modular | Guardarla: es lo normal en proyectos nuevos |
| Pasar una canción de LMMS a modular | Archivo > Guardar como > *Modular project*, o `lmms-ia split vieja.mmp nueva.mmp` |
| Pasarla a LMMS oficial | Guardar como > *Single file, for any LMMS*, o `lmms-ia join modular.mmp completa.mmp` |
| Comprobar los archivos | `lmms-ia check cancion.mmp` |
| Que la IA reciba lo que no has guardado | `lmms-ia sync cancion.mmp`: LMMS toma los cambios de los archivos y guarda los tuyos |

- Un `.mmp` normal se abre y se guarda como siempre; solo cambia si lo pides.
- Para mover una canción, llevar el `.mmp` y su carpeta `.parts`.
- El LMMS oficial no abre el índice modular: hay que convertirlo antes.

### Si los dos cambian lo mismo

Se queda tu versión y LMMS pregunta si prefieres la de la IA. La suya se guarda en `.parts/conflicts/`. Un archivo con errores no cambia nada en la canción.

### Límites

- Los efectos, canales de mezcla e instrumentos se añaden y quitan en LMMS; en los archivos se cambian sus valores.
- Al cambiar un efecto, su eco o reverberación se corta un instante.
- Cada cambio de la IA es un paso de Ctrl+Z, con dos excepciones: los efectos de la mezcla, y las pistas y ritmos añadidos o borrados.
- Sin plugins VST ni ZynAddSubFX: se compila sin ellos.

## Para una IA

Leer [docs/formato.md](docs/formato.md).

## Desarrollo

Qué cambia en LMMS, cómo se hizo y por qué: [docs/cambios.md](docs/cambios.md).

- `src/`: el código nuevo. `ModularProject` convierte; `LiveSync` mantiene al día la canción abierta.
- `patches/`: los tres primeros son los arreglos de Arch para compilar la 1.2.2; `zz-lmms-ia.patch` conecta `src/` con LMMS.
- `schema/`: esquema JSON de los archivos.
- `./build.sh --test`: convierte los proyectos de ejemplo ida y vuelta, y edita una canción por dentro y por fuera en el LMMS real, sin ventana.

Para cambiar el parche: editar `build/lmms`, compilar con `./build.sh --export && ./build.sh --test`.

## Licencia y créditos

GPL 2 o posterior, como LMMS. [LMMS](https://lmms.io) es obra de sus autores, que no participan en este parche: los fallos de `lmms-ia` se avisan aquí, no a ellos. Los tres arreglos de compilación vienen del [paquete de Arch Linux](https://gitlab.archlinux.org/archlinux/packaging/packages/lmms).
