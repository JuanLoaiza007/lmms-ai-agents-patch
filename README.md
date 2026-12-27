# LMMS AI Agents Patch

An unofficial patch for LMMS 1.2.2 that lets a person edit a song in LMMS while an AI agent edits the files of the same song. The interface stays the same.

- **Modular projects:** the `.mmp` is a short index and the song lives in small JSON files.
- **Live editing:** changes to the files appear in the open song without reloading it, and Ctrl+Z undoes them.
- **Instruments:** the agent can add any installed instrument or effect, and create new ones in [Faust](https://faust.grame.fr). When it compiles one again, the open song plays the new version and keeps your knobs.
- **Both ways:** songs convert to and from the official LMMS without losing anything.

This is not a fork: the repository only holds the changes. `build.sh` downloads LMMS from its official release, verifies the download, applies the patch and installs the result as a separate program, `lmms-ia`.

## Install

Tested on CachyOS; it should work the same on Arch Linux.

```
git clone https://github.com/JuanLoaiza007/lmms-ai-agents-patch.git
cd lmms-ai-agents-patch
sudo pacman -S --needed lmms cmake ninja boost lv2 lilv stk carla faust qt5-tools
./build.sh
```

Open it from the menu or with `lmms-ia`. It sits beside the official LMMS and keeps its own settings in `~/.lmms-iarc.xml`. Without `qt5-tools` it works the same, with menus in English only. `faust` is only needed to create instruments.

To uninstall it, delete `~/.local/opt/lmms-ia`, `~/.local/bin/lmms-ia` and `~/.local/share/applications/lmms-ia.desktop`.

## Use

| To | Do this |
|---|---|
| Create a modular song | Save it: new projects are modular by default |
| Make an LMMS song modular | *Save as* > *Modular project*, or `lmms-ia split old.mmp new.mmp` |
| Take it back to the official LMMS | *Save as* > *Single file, for any LMMS*, or `lmms-ia join modular.mmp single.mmp` |
| Check the files | `lmms-ia check song.mmp` |
| See instruments and effects, or the knobs of one | `lmms-ia plugins`, `lmms-ia plugins kicker` |
| Compile an instrument written in Faust | `lmms-ia instrument Pluck.dsp`: tests it and installs it in `~/.lv2` |
| Give the agent your unsaved changes | `lmms-ia sync song.mmp`: LMMS takes the changes in the files and saves yours |

- An ordinary `.mmp` opens and saves as always. It only becomes modular if you ask.
- To move a song, take the `.mmp` and its `.parts` folder.
- The official LMMS cannot open a modular index: convert it first.
- Tracks, knobs and sections keep the names you give them, in any language.

### If you both change the same thing

Your version stays and LMMS asks whether you prefer the agent's, which is kept in `.parts/conflicts/`. A file with errors changes nothing in the song.

### Limits

- Mixer channels are removed in LMMS, and so are changes to sends and to the envelope, filter and arpeggio tabs of a track.
- An open song only loads a rebuilt instrument by itself if it is modular and the instrument was compiled with `lmms-ia instrument`. The note that is sounding is cut.
- Changing an effect cuts its echo or reverb for a moment.
- Each change by the agent is one Ctrl+Z step, except for mixer channels and effects, rebuilt instruments, and tracks and beats that were added or removed.
- VST plugins and ZynAddSubFX are not included in the build.

## For AI agents

The skill in [skills/lmms-ia](skills/lmms-ia/SKILL.md) teaches an agent the format, how to work with a song that is open and how to create instruments. Install it for Claude Code, OpenCode and others:

```
npx skills add JuanLoaiza007/lmms-ai-agents-patch
```

## Development

What changes in LMMS, how it was made and why: [docs/changes.md](docs/changes.md).

- `src/`: the new code. `ModularProject` converts; `LiveSync` keeps the open song up to date; `PluginCatalog` knows the instruments and effects; `InstrumentBuilder` compiles the ones written in Faust.
- `patches/`: three fixes from Arch Linux to compile 1.2.2, and `zz-lmms-ia.patch`, which connects `src/` to LMMS.
- `schema/`: JSON schema of the files.
- `./build.sh --test`: converts the demo projects both ways, and edits a song from inside and outside the real LMMS, without a window.

To change the patch, edit `build/lmms` and run `./build.sh --export && ./build.sh --test`.

## License and credits

GPL 2 or later, like LMMS. [LMMS](https://lmms.io) is the work of its authors, who are not involved in this patch: report `lmms-ia` bugs here, not to them. The three build fixes come from the [Arch Linux package](https://gitlab.archlinux.org/archlinux/packaging/packages/lmms).
