# LMMS-IA

A patch for LMMS 1.2.2. What it does and how to build it: `README.md`. What it changes in LMMS: `docs/changes.md`, updated along with the patch. Project format and how agents use it: `skills/lmms-ia/SKILL.md`, and `instruments.md` beside it; update it when the format or the commands change.

- Everything in this repository is in English: documentation, code, comments, messages, generated structures and commits (Conventional Commits). Names given by the user inside a song are never translated.
- New code goes in `src/`. `patches/zz-lmms-ia.patch` only connects it to LMMS: the smaller, the better.
- **Never lose the person's work:** when in doubt, what they have open wins, and what is discarded is kept aside.
- Whatever the format does not understand is kept as LMMS wrote it. A change of format raises `FormatVersion`.
- Before committing: `./build.sh --test`. The tests use copies and open no windows.
- Do not touch the official LMMS or `~/.lmmsrc.xml`.
- No AI attribution in commits.
