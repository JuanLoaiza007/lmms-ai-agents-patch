#!/bin/bash
# Runs the live test on a copy of a project: live.sh <build folder> <single-file project>
set -e
out=$(realpath "$1") song=$(realpath "$2") work=$(mktemp -d "${TMPDIR:-/tmp}/lmms-ia.XXXXXX")
trap 'rm -rf "$work"' EXIT
cat > "$work/rc.xml" <<XML
<?xml version="1.0"?>
<!DOCTYPE lmms-config-file>
<lmms version="1.2.2">
 <app configured="1" nommpz="1"/>
 <mixer audiodev="Dummy (no sound output)" mididev="Dummy (no MIDI support)"/>
 <paths workingdir="$work/" datadir="data:/"/>
 <ui enableautosave="0"/>
</lmms>
XML
export QT_QPA_PLATFORM=offscreen
"$out/lmms" split "$song" "$work/song.mmp"
timeout 50 "$out/lmms-live-test" "$work/song.mmp" "$work/rc.xml" 2>"$work/err" ||
  { echo "The live test failed or LMMS was left waiting on a dialog"; tail -15 "$work/err"; exit 1; }
"$out/lmms" check "$work/song.mmp"
