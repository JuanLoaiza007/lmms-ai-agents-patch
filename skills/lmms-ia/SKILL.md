---
name: lmms-ia
description: Edit or check LMMS songs stored as modular projects (a .mmp index with a .parts folder of JSON files) using the lmms-ia commands, even while the person has the song open. Use for any change to notes, beats, knobs, effects or mix in an LMMS project, and to convert an .mmp to or from the modular format.
---

# Editing LMMS songs with LMMS-IA

`song.mmp` is only an index. The song is in `song.parts/`, and the person may have it open in LMMS while you edit: your changes appear there without reloading.

| File | Contents |
|---|---|
| `song.json` | Tempo, volume and track order. **Start here** |
| `tracks/*.json` | One track: volume, knobs, effects and the notes of each block |
| `beats.json` | Drum beats and the bars where they play |
| `drums/*.json` | Knobs of each drum |
| `mixer.json` | Mixer channels and their effects |
| `internal/`, `conflicts/`, `.sync/` | Used by LMMS. **Do not edit or read** |

Track files are named after the track, in lowercase and without accents: "Rhythm Guitar 1" is `rhythm-guitar-1.json`. The names inside belong to the user: do not translate them.

## Before you start

- **`.mmp` without a `.parts` folder:** it is an ordinary LMMS project. Do not edit its XML. Offer to convert a copy: `lmms-ia split song.mmp modular.mmp`. The original is not touched, and an existing file is never overwritten.
- **Back to the official LMMS:** `lmms-ia join modular.mmp single.mmp`.
- **`lmms-ia` not found:** see https://github.com/JuanLoaiza007/lmms-ai-agents-patch. Do not install it without asking.

## Workflow

1. `lmms-ia sync song.mmp`: LMMS saves what the person has not saved yet. If it answers `no LMMS has this project open`, that is fine: skip step 5.
2. Read `song.json` and open only the files you need.
3. Edit the JSON files.
4. `lmms-ia check song.mmp`: prints `ok`, or the file, line and error. Fix errors before going on.
5. `lmms-ia sync song.mmp`: applies the changes in the open LMMS and prints conflicts.
6. Tell the person what changed, with track names and bars, so they can listen to it. You cannot hear the song: never claim that it sounds good.

## Rules

- In a conflict the person's version stays. Tell them; do not write yours again.
- Change only what was asked. Keep names, order and values you were not asked to change.
- Never close LMMS or open another copy of the song.
- `lmms-ia render song.mmp -f wav -o out.wav` exports the audio. It uses most of the processor: ask first if the person is playing.

## Notes in a block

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

## Knobs, effects and mixer

Change the values that are already there; the range of each knob is the one shown in LMMS. Effects, mixer channels, drums and instruments can only be added or removed in LMMS: ask the person to do it.

## New tracks

Create the file in `tracks/` and add it to `tracks` in `song.json`. It must use the instrument of an existing track, with the same number of effects: LMMS copies the rest from that track. To remove a track, delete its file and its line.

The full schema is [project.schema.json](https://github.com/JuanLoaiza007/lmms-ai-agents-patch/blob/main/schema/project.schema.json).
