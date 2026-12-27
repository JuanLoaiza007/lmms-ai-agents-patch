# LMMS-IA

Parche para LMMS 1.2.2: una persona edita una canción en LMMS mientras una IA edita los archivos de la misma canción. La interfaz es la de siempre.

- **Proyectos modulares:** el `.mmp` es un índice corto y la canción vive en archivos JSON pequeños.
- **Edición a la vez:** lo que cambia en los archivos aparece en la canción abierta, sin recargarla. Se deshace con Ctrl+Z.
- **Ida y vuelta** con el LMMS oficial, sin perder nada.

## Instalar

```
sudo pacman -S --needed lmms cmake ninja boost lv2 stk carla qt5-tools
./build.sh
```

Queda como `lmms-ia`, junto al LMMS oficial y con su propia configuración (`~/.lmms-iarc.xml`). Sin `qt5-tools` funciona igual, con los menús en inglés.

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
- Ctrl+Z no recupera una pista borrada, igual que en LMMS.
- Sin plugins VST: se compila sin ellos.

## Para una IA

Leer [docs/formato.md](docs/formato.md).

## Desarrollo

- `src/`: el código nuevo. `ModularProject` convierte; `LiveSync` mantiene al día la canción abierta.
- `patches/`: los tres primeros son los arreglos de Arch para compilar la 1.2.2; `zz-lmms-ia.patch` conecta `src/` con LMMS.
- `schema/`: esquema JSON de los archivos.
- `./build.sh --test`: convierte los proyectos de ejemplo ida y vuelta, y edita una canción por dentro y por fuera en el LMMS real, sin ventana.

Para cambiar el parche: editar `build/lmms`, y luego `git -C build/lmms diff > patches/zz-lmms-ia.patch`.

Licencia: GPL 2 o posterior, como LMMS.
