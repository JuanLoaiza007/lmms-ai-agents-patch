# Editing a modular song

`song.mmp` is only the index. The song is in `song.parts/`:

| File | Contents |
|---|---|
| `song.json` | Tempo, volume and track order. **Start here** |
| `tracks/*.json` | One track: volume, knobs, effects and the notes of each block |
| `beats.json` | Drum beats and the bars where they play |
| `drums/*.json` | Knobs of each drum |
| `mixer.json` | Mixer channels and their effects |
| `internal/`, `conflicts/`, `.sync/` | Used by LMMS. **Do not edit or read** |

Track files are named after the track, in lowercase and without accents: "Rhythm Guitar 1" is `rhythm-guitar-1.json`. The names inside belong to the user: do not translate them.

## Workflow

1. `lmms-ia sync song.mmp`: LMMS saves what the person has not saved yet. If the song is not open, it says so and you can edit anyway.
2. Read `song.json` and open only the tracks you need.
3. Edit.
4. `lmms-ia check song.mmp`: reports the file, line and error.
5. `lmms-ia sync song.mmp`: applies the changes in the open LMMS and reports conflicts. In a conflict the person's version stays: tell them, do not insist.

## Notes

`[start, note, length, volume]`, and optionally a pan from -100 to 100.

```json
[4, "E4", 2, 125]
```

- **Start and length:** in sixteenth notes. The start counts from 0 at the beginning of the block; in 4/4, bar 2 starts at 16.
- **`"2+6"`:** two sixteenth notes and 6 ticks. A sixteenth note is 12 ticks.
- **Note:** `C4` is middle C; the 440 Hz A is `A4`. Sharps only: `D#4`, not `Eb4`.
- **Volume:** from 0 to 200; 100 is normal.

## Blocks

`"bar"` is the bar where the block starts, counting from 1. Blocks can be added, removed or moved.

## Beats

```json
{
  "hits": { "x": 90, "X": 115 },
  "beats": [
    { "name": "Rock", "bars": ["1-3", 5], "steps": { "kick": "x... .... x.x. ....", "snare": ".... X... .... X..." } }
  ]
}
```

- Each letter is a hit with the volume given in `hits`; a dot is silence and spaces do not count.
- Row names are the files in `drums/`. Leave out the drums that do not play.
- A new beat goes at the end of the list.

## New tracks

Create the file in `tracks/` and add it to `tracks` in `song.json`. It must use the instrument of an existing track, with the same number of effects: LMMS copies the rest from that track. To remove a track, delete its file and its line.

The full schema is in `schema/project.schema.json`.
