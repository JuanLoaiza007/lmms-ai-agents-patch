#!/bin/bash
# Runs the live tests on copies of a project: live.sh <build folder> <single-file project>
out=$(realpath "$1") song=$(realpath "$2") work=$(mktemp -d "${TMPDIR:-/tmp}/lmms-ia.XXXXXX")
trap 'rm -rf "$work"' EXIT
# instruments compiled by the test are installed here, not in the real home
export QT_QPA_PLATFORM=offscreen LV2_PATH="$work/home/.lv2:$HOME/.lv2:/usr/local/lib/lv2:/usr/lib/lv2"
export XDG_CACHE_HOME="$work/cache" HOME="$work/home"
mkdir -p "$HOME"

part() {
  local dir="$work/$1"
  mkdir "$dir"
  cat > "$dir/rc.xml" <<XML
<?xml version="1.0"?>
<!DOCTYPE lmms-config-file>
<lmms version="1.2.2">
 <app configured="1" nommpz="1"/>
 <mixer audiodev="Dummy (no sound output)" mididev="Dummy (no MIDI support)"/>
 <paths workingdir="$dir/" datadir="data:/"/>
 <ui enableautosave="0"/>
</lmms>
XML
  "$out/lmms" split "$song" "$dir/song.mmp" &&
    timeout 80 "$out/lmms-live-test" "$dir/song.mmp" "$dir/rc.xml" "$1" 2> "$dir/err" &&
    "$out/lmms" check "$dir/song.mmp" && return
  echo "\"$1\" failed or LMMS was left waiting on a dialog"
  tail -15 "$dir/err"
  return 1
}

part editing > "$work/editing.log" & first=$!
part instruments > "$work/instruments.log" & second=$!
wait $first; one=$?
wait $second; two=$?
cat "$work/editing.log" "$work/instruments.log"
exit $((one || two))
