# Editar una canción modular

`cancion.mmp` es solo el índice. La canción está en `cancion.parts/`:

| Archivo | Contenido |
|---|---|
| `song.json` | Tempo, volumen y orden de las pistas. **Empezar por aquí** |
| `tracks/*.json` | Una pista: volumen, perillas, efectos y notas por bloque |
| `beats.json` | Los ritmos de batería y los compases donde suenan |
| `drums/*.json` | Perillas de cada tambor |
| `mixer.json` | Canales de mezcla y sus efectos |
| `internal/`, `conflicts/`, `.sync/` | De LMMS. **No editar ni leer** |

## Cómo trabajar

1. `lmms-ia sync cancion.mmp`: LMMS guarda lo que la persona tenga sin guardar. Si no lo tiene abierto, lo dice y se puede editar igual.
2. Leer `song.json` y abrir solo las pistas necesarias.
3. Editar.
4. `lmms-ia check cancion.mmp`: dice archivo, línea y error.
5. `lmms-ia sync cancion.mmp`: aplica los cambios en el LMMS abierto y avisa de los choques. En un choque queda la versión de la persona: contárselo, no insistir.

## Notas

`[inicio, nota, duración, volumen]`, y opcionalmente paneo de -100 a 100.

```json
[4, "E4", 2, 125]
```

- **Inicio y duración:** en semicorcheas. El inicio se cuenta desde 0 y desde el principio del bloque; en 4/4, el compás 2 empieza en 16.
- **`"2+6"`:** dos semicorcheas y 6 ticks. Una semicorchea son 12 ticks.
- **Nota:** `C4` es el do central; el La de 440 Hz es `A4`. Solo sostenidos: `D#4`, no `Eb4`.
- **Volumen:** de 0 a 200; 100 es lo normal.

## Bloques

`"bar"` es el compás donde empieza, contando desde 1. Se puede añadir, quitar o mover bloques.

## Ritmos

```json
{
  "hits": { "x": 90, "X": 115 },
  "beats": [
    { "name": "Rock", "bars": ["1-3", 5], "steps": { "bombo": "x... .... x.x. ....", "caja": ".... X... .... X..." } }
  ]
}
```

- Cada letra es un golpe con el volumen que dice `hits`; el punto es silencio y los espacios no cuentan.
- Los nombres son los archivos de `drums/`. Lo que no suena se omite.
- Un ritmo nuevo va al final de la lista.

## Pistas nuevas

Crear el archivo en `tracks/` y añadirlo a `tracks` en `song.json`. Debe usar el instrumento de una pista que ya exista, con la misma cantidad de efectos: LMMS copia de ella lo que falta. Para quitar una pista, borrar el archivo y su línea.

El esquema completo está en `schema/project.schema.json`.
