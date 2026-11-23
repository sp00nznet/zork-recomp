#!/bin/sh
# Play tests/opening.txt on both builds and compare their transcripts.
# usage: tests/run.sh [build-dir]   (default build/Release)
set -e
cd "$(dirname "$0")/.."
B=${1:-build/Release}
mkdir -p work/t
"$B/zork_z" --game game/zork1 --script tests/opening.txt --transcript work/t/z.txt >/dev/null
"$B/zork_dos" --game game/zork1 --script tests/opening.txt --transcript work/t/dos.txt >/dev/null
if cmp -s work/t/z.txt work/t/dos.txt; then echo "PASS: A and B transcripts identical ($(wc -l < work/t/z.txt) lines)"
else diff work/t/z.txt work/t/dos.txt | head -20; echo "FAIL"; exit 1; fi
