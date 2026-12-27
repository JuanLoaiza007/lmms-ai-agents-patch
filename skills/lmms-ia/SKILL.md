---
name: lmms-ia
description: Edit or check LMMS songs stored as modular projects (a .mmp index with a .parts folder of JSON files) using the lmms-ia commands, even while the person has the song open. Use for any change to notes, beats, knobs, effects or mix in an LMMS project, to create or edit instruments, and to convert an .mmp to or from the modular format.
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

## Project folder

One folder per song, with **a single `.mmp`**:

```
my-song/
  my-song.mmp       the only .mmp: the one the person opens
  my-song.parts/    the song; always beside its .mmp
  instruments/      .dsp files made for this song, if any
```

- Do not leave copies, versions, tests or conversions (`song-v2.mmp`, `song-backup.mmp`) in the folder: nobody would know which one is the song. Previous versions belong in Git.
- Put temporary files outside the project and delete them when you finish.
- A copy for the official LMMS goes in another folder, for example `exports/`.
- If you find several `.mmp` files, ask which one is the song. Do not delete or move any without permission.

## Before you start

- **`.mmp` without a `.parts` folder:** it is an ordinary LMMS project. Do not edit its XML. Offer to convert a copy: `lmms-ia split song.mmp ../song-modular/song.mmp`. The original is not touched, and an existing file is never overwritten.
- **Back to the official LMMS:** `lmms-ia join song.mmp exports/song.mmp`.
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

- **What there is:** `lmms-ia plugins` lists the instruments and effects; `lmms-ia plugins reverb` searches. With an exact name, such as `lmms-ia plugins kicker`, it prints each knob with its default and range. Do not guess names or ranges.
- **Effects:** `effects` is the chain, in order. Add `{ "name": "reverbsc" }`, remove or sort them. The knobs you leave out get their default.
- **Mixer channel:** add it at the end of `mixer.json` with the next number: `{ "number": 5, "name": "Lead", "effects": [] }`. It is sent to the master. A track uses it with `"channel": 5`.
- **Only in LMMS:** removing mixer channels, sends between channels, and the envelope, filter and arpeggio tabs of a track. Ask the person to do it.

## New tracks

Create the file in `tracks/` and add it to `tracks` in `song.json`. For a drum, use `drums/`, the `drums` list and no `blocks`. To remove one, delete its file and its line; a removed drum must also leave `beats.json`.

```json
{ "name": "Lead", "type": "instrument", "instrument": "tripleoscillator", "volume": 80, "channel": 5, "blocks": [] }
```

- What you leave out is copied from a track with the same instrument, or gets its default if there is none.
- **LV2 plugin:** `"instrument": "carlarack"` and its name in `"plugin"`.
- **Sound file or SoundFont:** `"file"` is its path, in `audiofileprocessor` or `sf2player`.
- **Another instrument for a track:** change `instrument` (and `plugin`) and replace `knobs`. The notes stay.
- **Automation and sample tracks** need an existing one to copy; otherwise the person adds the first in LMMS.

## Creating instruments

To create an instrument or change how one is made, read [instruments.md](instruments.md). To change only its knobs, you do not need it.

The full schema is [project.schema.json](https://github.com/JuanLoaiza007/lmms-ai-agents-patch/blob/main/schema/project.schema.json).
