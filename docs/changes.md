# What the patch changes and how it was made

LMMS-IA adds three things to LMMS 1.2.2:

1. [Modular projects](#1-modular-projects): the song is stored in small files.
2. [Live editing](#2-live-editing): changes to those files reach the open song.
3. [Instruments](#3-instruments): agents can add and create them.

The sound engine, the instruments and the windows of LMMS stay the same, except for the *Save as* options.

The new code is in `src/` and is compiled into LMMS. `patches/zz-lmms-ia.patch` only adds the calls to that code, so the patch is small enough to review in one sitting.

## 1. Modular projects

### The problem

LMMS stores each song in a single XML file. It can take thousands of lines, and an AI agent has to read much of it to change one note.

### How it was made

LMMS opens and saves projects through a single point in its code. A translator (`ModularProject`) was connected there:

- **Opening:** if the `.mmp` is a modular index, its files are joined in memory. LMMS receives the usual complete XML.
- **Saving:** the XML that LMMS was about to write is split into JSON files. Only the ones that changed are written.

What is edited often goes in JSON: notes, knobs, volumes, beats and effects. The rest of the XML is kept in `internal/`, with a hole (`@`) where each JSON value goes.

### How data loss is avoided

- **Verification:** after splitting the song, it is joined again and compared with the original.
- **A track that does not fit:** it is kept whole, as LMMS writes it.
- **A song that does not fit:** it is saved in a single file, and LMMS says so.
- **Writing:** each file is replaced in one step, so an interruption cannot leave it half written.
- **Errors:** they give the file and, when possible, the line.

### Changes in LMMS

| File | Change |
|---|---|
| `DataFile.cpp` | Joins the files when opening an index |
| `Song.cpp` | Saves modular projects as files. LMMS no longer stays in its loading state when a project cannot be opened |
| `MainWindow.cpp` | *Save as* offers a modular project or a single file |
| `main.cpp` | The commands. XML attributes keep the same order in every run, so Git only shows real changes |

## 2. Live editing

### The problem

LMMS only reads the project when opening it. An outside change meant closing and reopening the song, and saving from LMMS discarded it.

### How it was made

`LiveSync` looks at the files every 300 ms. When they change:

1. It waits until they stop changing, because an agent often writes several in a row. It also does nothing while a mouse button is pressed.
2. It checks the files. If there is an error, it says so and leaves the song alone.
3. It compares four versions: the song and the files as they were when they last agreed, and as they are now. That shows what each side changed.
4. It merges the changes and applies only the difference. A volume change moves that volume; a new note updates its block.

Saving in LMMS does the same first, so it does not overwrite what the agent has just written.

### Conflicts

If both sides changed the same thing, the person's version stays. The agent's is copied to `conflicts/`, and LMMS asks which one to use without blocking the work.

Blocks are identified by the position where they start, so changing different blocks of the same track is not a conflict.

### The `sync` command

The agent cannot see what the person has not saved yet. `lmms-ia sync` leaves a request in `.sync/`; the open LMMS takes the changes in the files, saves the person's and answers with the errors and conflicts.

### During playback

Sound is computed in another thread, and changing notes at the same time can crash the program. Every change uses the waiting mechanism LMMS already had. *Undo* and *redo* did not use it, so that was fixed too.

### Undo

Changes go into the LMMS history. When an instrument or effect was restored, each of its knobs recorded a step of its own; now the whole change is a single step.

### Changes in LMMS

| File | Change |
|---|---|
| `main.cpp` | Starts watching the files when the window opens |
| `Song.h` | Gives `LiveSync` access to the tempo, master volume and master pitch |
| `ProjectJournal.cpp` | Undo and redo wait for the sound engine |

## 3. Instruments

### The problem

An instrument has dozens of values that only LMMS knows, so a file written from outside could not add one. And a plugin that is compiled again is not noticed until LMMS is restarted.

### How it was made

- **Catalog** (`PluginCatalog`): LMMS starts each instrument or effect once, in a separate process, stores its initial state and moves every knob to learn its name and range. The answer is kept in `~/.cache/lmms-ia`. LV2 plugins already describe themselves, so their description is read.
- **Adding:** what the JSON leaves out is taken from the catalog.
- **Compiling** (`InstrumentBuilder`): `faust2lv2` compiles in a temporary folder. Before installing, three notes are played and measured; an instrument that is silent, too loud or broken is discarded. The new folder replaces the old one in two renames.

### Rebuilt instruments in an open song

`LiveSync` watches the LV2 instruments used by the song. When one changes, its tracks load it again. Two things were in the way:

- **Carla lists the plugins only once.** LMMS loads a second copy of the Carla library, which lists them again. Earlier copies stay in memory until LMMS closes, because other tracks may be using them.
- **The system does not load the same library twice.** Each compilation gives its library a different file name. The identity of the plugin does not change, so songs still find it.

Knob values are kept by name, because Faust renumbers them when one is added. The same is done when opening a song that was saved before the instrument was rebuilt.

### Changes in LMMS

| File | Change |
|---|---|
| `carlabase/carla.cpp` | Loads a new copy of Carla when a plugin was installed or rebuilt |
| `main.cpp` | `plugins` and `instrument` commands |
| `DataFile.cpp` | Adapts the knobs of rebuilt instruments when opening |
| `CMakeLists.txt` | Uses `lilv` to read the LV2 descriptions |

## Shared changes

| File | Change |
|---|---|
| `ConfigManager` | Its own settings (`~/.lmms-iarc.xml`) and recovery file. It copies the official LMMS settings the first time, and never changes them |
| `CMakeLists.txt` | Compiles the new code and its test. Allows building without the translation tools |

`cmake-4`, `lmms-carla-export` and `lmms-1.2.2-kf5widgetsaddon` are Arch Linux fixes to compile 1.2.2 with current software.

## How it is tested

| Test | What it does |
|---|---|
| `tests/roundtrip.py` | Converts projects to modular and back, and compares them with its own code instead of the patch's |
| `tests/live.cpp` | Opens the real LMMS without a window and changes the song from inside and outside: conflicts, broken files, undo and changes during playback. It also adds instruments, effects, drums and channels, and compiles an instrument twice while it plays |
| `tests/schema.py` | Compares the files with the JSON schema |

`./build.sh --test` runs the first two.

## Decisions

- **LMMS 1.2.2, not 1.3:** it is the stable version.
- **A patch, not a fork:** only the changes need maintaining.
- **JSON, not a custom text format:** errors are detected and any tool can read it.
- **Ordinary `.mmp` files stay as they are:** they only become modular if the person asks.
- **The `.mmp` is still the file you open:** the way of working does not change.
