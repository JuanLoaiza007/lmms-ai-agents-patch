# Creating instruments with Faust

An instrument is a `.dsp` file written in [Faust](https://faustdoc.grame.fr). `lmms-ia instrument` compiles it to an LV2 plugin, which a track plays through `carlarack`. It needs `faust2lv2`, from the `faust` package.

First check whether something installed already does the job: `lmms-ia plugins`.

## Workflow

1. **Agree on the sound.** Ask what it is for: bass, lead, chords, drum. Keep the `.dsp` with the song or where the person keeps theirs, not in a temporary folder.
2. **Write it** from the template below.
3. **Compile it:** `lmms-ia instrument Pluck.dsp`. It plays C2, C4 and C6, prints their level and installs the plugin in `~/.lv2`. If it does not compile, is silent or is dangerously loud, it is not installed and the previous version stays.
4. **Put it in the song:** a track with `"instrument": "carlarack"` and `"plugin": "Pluck"`, as explained in "New tracks" of [SKILL.md](SKILL.md).
5. **Ask the person to listen.** You only have numbers: never claim that it sounds good.
6. **Adjust it:** edit the `.dsp` and run step 3 again.

## Editing it while the person plays

After step 3, every track of the open song that uses the instrument loads the new version by itself, even during playback. A note that is sounding is cut, and an open Carla window closes.

- **Knobs keep the value the person gave them**, matched by name. If you rename a knob, its value is lost and it starts at the default.
- **To change a value, do not recompile:** edit the knob in the track file. Defaults in the `.dsp` only affect new tracks.
- Run `lmms-ia sync song.mmp` before reading the knobs, because the person may have moved them.
- **Other songs that use the instrument change too**, the next time they are opened. If the person only wants the change here, copy the `.dsp` under another name.
- Recompiling cannot be undone with Ctrl+Z: keep the previous `.dsp`, or use Git.

## Template

```faust
declare name "Pluck";
declare options "[midi:on][nvoices:8]";
import("stdfaust.lib");

freq = hslider("freq", 440, 20, 20000, 0.01);
gain = hslider("gain", 0.5, 0, 1, 0.01);
gate = button("gate");

bright = hslider("Brightness", 2000, 200, 8000, 1) : si.smoo;
release = hslider("Release", 0.2, 0.01, 3, 0.01);

envelope = en.adsr(0.005, 0.2, 0.3, release, gate);
process = os.sawtooth(freq) * envelope * gain * 0.3 : fi.lowpass(2, bright) <: _, _;
```

- **`freq`, `gain` and `gate`** are the note, its volume and whether it is held. They must have exactly these names. The other controls are the knobs the person sees.
- **`nvoices`** is how many notes sound at once: 1 to 4 for a bass or a lead, 8 to 12 for chords with a long tail. Each one costs processor time.
- **Two outputs:** end with `<: _, _` if the sound is mono.
- **File name:** letters, digits and `_`. It is the name of the plugin, so changing it creates another instrument.
- **Knob names:** in the person's language, short and all different.

## Rules

- **Always use an envelope** controlled by `gate`, with at least 2 ms of attack and 10 ms of release. Without it, each note clicks.
- **Level:** a peak between 0.1 and 0.4 per note leaves room for chords. The rest is adjusted with the track volume.
- **Limit what can blow up:** keep filter cutoffs below 20000 Hz, feedback below 1, and do not divide by a knob that reaches 0.
- **Smooth** with `si.smoo` the knobs that are moved while playing.
- **Reverb and delay** go in the effects of the track or the mixer, not in the instrument: there would be one per voice.
- For harsh high notes, use the band-limited oscillators (`os.sawtooth`, `os.square`, `os.triangle`), not a wave made by hand.

## Useful pieces

| For | Use |
|---|---|
| Waves | `os.osc`, `os.sawtooth`, `os.square`, `os.triangle`, `no.noise` |
| Filters | `fi.lowpass(2, f)`, `fi.highpass(2, f)`, `fi.resonlp(f, q, 1)` |
| Envelopes | `en.adsr(a, d, s, r, gate)`, `en.ar(a, r, gate)` |
| Thickness | Two oscillators a few cents apart: `freq * 1.003` and `freq * 0.997` |
| Distortion | `ma.tanh(x * drive)` |
| Drum | A sine whose pitch falls quickly: `os.osc(50 + 150 * en.ar(0.001, 0.05, gate))` |
| Metal and bells | FM: `os.osc(freq + amount * os.osc(freq * 1.41))` |
| Plucked string | `pm.ks` and the other models in `physmodels.lib` |
