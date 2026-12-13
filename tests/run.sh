#!/usr/bin/env bash
# Plumb scenario tests against the running PipeWire, with throwaway nodes only.
#
# Each scenario builds a small graph the way real apps do (players, recorders,
# filter chains, per-app captures, screen shares), asks Plumb what the matrix shows,
# and checks that against what PipeWire actually carries. Nothing of the user's own
# routing is touched: every node is named pt-*, players never reach a real device,
# and Plumb runs with its own empty config.
#
#   tests/run.sh            build the probe if needed, run everything
#   PLUMB_BUILD=dir tests/run.sh   use another build dir (default: ./build)
set -o pipefail

here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
build=${PLUMB_BUILD:-$root/build}
export PLUMB_IMPORT=$build/bin
probe_build=$build/probe
work=$(mktemp -d)
export XDG_CONFIG_HOME=$work/cfg
mkdir -p "$XDG_CONFIG_HOME"

if [[ ! -x $probe_build/plumbprobe || $here/probe/main.cpp -nt $probe_build/plumbprobe ]]; then
    cmake -S "$here/probe" -B "$probe_build" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build "$probe_build" >/dev/null || {
        echo "could not build the probe"; exit 2; }
fi
[[ -f $PLUMB_IMPORT/de/labystudio/plumb/private/qmldir ]] || { echo "no Plumb plugin in $PLUMB_IMPORT: build Plumb first"; exit 2; }

pids=()
modules=()
fxpid=
cleanup() {
    [[ -n $fxpid ]] && kill $fxpid 2>/dev/null
    for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done
    for m in "${modules[@]}"; do pactl unload-module "$m" 2>/dev/null; done
    rm -rf "$work"
}
trap cleanup EXIT

pass=0 fail=0
ok() { echo "  ok   $*"; ((pass++)); }
bad() { echo "  FAIL $*"; ((fail++)); }

# --- graph helpers -----------------------------------------------------------
dumpjson() { pw-dump 2>/dev/null; }
serial() { dumpjson | python3 -c '
import json,sys
for o in json.load(sys.stdin):
    p=o.get("info",{}).get("props",{}) or {}
    if o["type"].endswith("Node") and p.get("node.name")==sys.argv[1]: print(p["object.serial"]); break' "$1"; }
# links from node $1 to node $2 (by node.name)
links() { dumpjson | python3 -c '
import json,sys
d=json.load(sys.stdin)
names={o["id"]:o["info"]["props"].get("node.name") for o in d if o["type"].endswith("Node")}
print(sum(1 for o in d if o["type"].endswith("Link") and names.get(o["info"]["output-node-id"])==sys.argv[1] and names.get(o["info"]["input-node-id"])==sys.argv[2]))' "$1" "$2"; }
wait_node() { for _ in $(seq 50); do [[ -n $(serial "$1") ]] && return 0; sleep 0.1; done; echo "  node $1 never appeared"; return 1; }

play() { # play <node.name> <app id> [extra props]
    pw-cat -p -P "{ node.name=$1 application.id=$2 application.name=$2 target.object=pt-sink ${3:-} }" "$work/silence.wav" >/dev/null 2>&1 &
    pids+=($!); wait_node "$1"; }
record() { # record <node.name> <app id> [extra props]
    pw-record -P "{ node.name=$1 application.id=$2 application.name=$2 ${3:-} }" /dev/null >/dev/null 2>&1 &
    pids+=($!); wait_node "$1"; }
stop() { kill "${pids[-1]}" 2>/dev/null; unset 'pids[-1]'; sleep 0.5; }

# --- Plumb helpers -----------------------------------------------------------
probe() { "$probe_build/plumbprobe" "$here/probe/probe.qml" "$@" 2>&1 | sed -n 's/^.*qml: //p'; }
dump() { probe > "$work/dump"; }
toggle() { probe toggle "$1" "$2" >/dev/null; sleep 0.5; }
row() { grep -P "^FLOW\t$1\t$2\t" "$work/dump"; }
expect_on() { if row "$1" "$2" >/dev/null; then ok "$3"; else bad "$3 (shown off)"; fi; }
expect_off() { if row "$1" "$2" >/dev/null; then bad "$3 (shown on)"; else ok "$3"; fi; }
expect_field() { if row "$1" "$2" | grep -qF -- "$3"; then ok "$4"; else bad "$4 (row: $(row "$1" "$2"))"; fi; }
expect_dst() { if grep -qP "^DST\t$1\t.*\t$2\$" "$work/dump"; then ok "$3"; else bad "$3 ($(grep -P "^DST\t$1" "$work/dump" || echo missing))"; fi; }
expect_links() { local n; n=$(links "$1" "$2"); if [[ $n == "$3" ]]; then ok "$4"; else bad "$4 ($n links, want $3)"; fi; }

# --- setup ---------------------------------------------------------------------
python3 - "$work/silence.wav" <<'EOF'
import sys, wave
w = wave.open(sys.argv[1], "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000)
w.writeframes(b"\0" * 48000 * 4 * 120); w.close()
EOF
modules+=($(pactl load-module module-null-sink sink_name=pt-sink sink_properties=device.description=pt-sink))
wait_node pt-sink || exit 2

# --- scenarios -----------------------------------------------------------------
echo "direct playback"
play pt-a pta
dump
expect_on app:pta dev:pt-sink "an app playing into a device is shown on"
toggle app:pta dev:pt-sink; dump
expect_links pt-a pt-sink 0 "unticking removes the links"
expect_off app:pta dev:pt-sink "and it is shown off"
echo "remembered choice when the app comes back"
stop; play pt-a pta; dump
expect_links pt-a pt-sink 0 "a restarted app is kept away from a device the user unticked"
toggle app:pta dev:pt-sink; dump
expect_links pt-a pt-sink 2 "ticking links both channels again"
stop

echo "through a filter chain (loopback)"
pw-loopback -n pt-fx --capture-props='node.name=pt-fx media.class=Audio/Sink' --playback-props='node.name=pt-fx-out target.object=pt-sink' >/dev/null 2>&1 &
fxpid=$!; wait_node pt-fx
play pt-b ptb "target.object=pt-fx"
dump
expect_on app:ptb dev:pt-sink "audio reaching a device through an effect is shown on"
expect_field app:ptb dev:pt-sink "Through" "with the effect named on the way"
pactl set-sink-mute pt-fx 1; sleep 0.5; dump
expect_field app:ptb dev:pt-sink "muted=true" "muting the effect shows the path as muted"
pactl set-sink-mute pt-fx 0
toggle app:ptb dev:pt-sink; dump
expect_off app:ptb dev:pt-sink "unticking cuts it although the app is linked to the effect only"
stop; kill $fxpid 2>/dev/null

echo "per-app capture (how Discord's screen share and recorders take one app's sound)"
play pt-c ptc
record pt-mic ptrec "node.autoconnect=false"
record pt-cap ptrec "target.object=$(serial pt-c)"
sleep 1; dump
expect_dst app:ptrec "[^\t]*" "the app's ordinary input keeps its own column"
expect_dst 'app:ptrec#capture' "Audio capture" "its capture of another app gets a column of its own"
expect_on app:ptc 'app:ptrec#capture' "the captured app is shown going into the capture"
expect_off app:ptc app:ptrec "and not into the app's microphone input"
toggle app:ptc 'app:ptrec#capture'; sleep 2; dump
expect_links pt-c pt-cap 0 "unticking cuts the capture and the session manager does not restore it"
expect_off app:ptc 'app:ptrec#capture' "and it is shown off"
toggle app:ptc app:ptrec; dump
expect_links pt-c pt-mic 2 "ticking the microphone column feeds only the microphone input"
expect_links pt-c pt-cap 0 "not the capture next to it"

echo "several per-app captures"
play pt-d ptd
record pt-cap2 ptrec "target.object=$(serial pt-d)"
play pt-e pte
sleep 1; dump
expect_on app:ptd 'app:ptrec#capture' "an app reaching its own capture is fully on, not half"
toggle app:pte 'app:ptrec#capture'; dump
expect_links pt-e pt-cap 2 "an app without its own capture goes into each of a recorder's captures"
expect_links pt-e pt-cap2 2 "(both of them)"

echo "screen share (the app also sends video)"
# Stands in for the video stream a call app records while sharing: only its class and
# owner matter.
pw-cli -m create-node adapter '{ factory.name=support.null-audio-sink node.name=pt-video media.class=Stream/Input/Video application.id=ptrec application.name=ptrec }' >/dev/null 2>&1 &
pids+=($!)
if wait_node pt-video; then
    toggle app:pte 'app:ptrec#capture'; sleep 0.5; dump
    expect_dst 'app:ptrec#capture' "Screen share" "the capture column of an app sending video is called a screen share"
    toggle app:pte 'app:ptrec#capture'; dump
    n=$(( $(links pt-e pt-cap) + $(links pt-e pt-cap2) ))
    if [[ $n == 2 ]]; then ok "an app without its own capture goes into just one capture of a share"; else bad "an app without its own capture goes into just one capture of a share ($n links)"; fi
fi

echo "volume"
play pt-v ptv
probe volume dev:pt-sink dst 42 >/dev/null; sleep 0.3
if pactl get-sink-volume pt-sink | grep -q " 42% "; then ok "setting a device's volume reaches PipeWire"; else bad "setting a device's volume reaches PipeWire ($(pactl get-sink-volume pt-sink | head -1))"; fi
probe volume app:ptv src 30 >/dev/null; probe volume app:ptv src mute >/dev/null; sleep 0.3; dump
if grep -qP "^LEVEL\tsrc\tapp:ptv\t30\ttrue$" "$work/dump"; then ok "an app's volume and mute are set and read back"; else bad "an app's volume and mute are set and read back ($(grep -P 'LEVEL\tsrc\tapp:ptv' "$work/dump"))"; fi
if grep -qP "^LEVEL\tdst\tdev:pt-sink\t42\tfalse$" "$work/dump"; then ok "a device's volume is read back"; else bad "a device's volume is read back ($(grep -P 'LEVEL\tdst\tdev:pt-sink' "$work/dump"))"; fi
stop

echo "speaker recording"
record pt-mon ptmon "stream.capture.sink=true target.object=pt-sink"
sleep 1; dump
expect_dst 'app:ptmon#capture' "Audio capture" "recording a device's output is a capture column too"

echo
echo "$pass passed, $fail failed"
[[ $fail == 0 ]]
