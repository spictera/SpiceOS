#!/bin/sh
# Build the Linux CPU worker from the Whisper sources prepared by build_whisper.py.
set -eu
cd "$(dirname "$0")/.."
source=build/whisper/source
output=build/whisper-host
test -f "$source/whisper.h" || { echo 'Prepare build/whisper/source with tools/build_whisper.py first.' >&2; exit 1; }
mkdir -p "$output"
pids=
for unit in ggml ggml-alloc ggml-backend ggml-quants; do
    "${CC:-cc}" -D_GNU_SOURCE -O3 -march=native -pthread -I "$source" -c "$source/$unit.c" -o "$output/$unit.o" &
    pids="$pids $!"
done
"${CXX:-c++}" -O2 -march=native -pthread -I "$source" -c "$source/whisper.cpp" -o "$output/whisper.o" &
pids="$pids $!"
for pid in $pids; do wait "$pid"; done
"${CXX:-c++}" -O2 -pthread -I "$source" tools/whisper_host.cpp "$output"/*.o -o "$output/transcribe"
