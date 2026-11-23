#!/bin/sh
# Play tests/opening.txt on both builds and compare their transcripts.
# usage: tests/run.sh [build-dir]   (default build/Release)
set -e
cd "$(dirname "$0")/.."
B=${1:-build/Release}
mkdir -p work/t
fail=0
for t in opening troll; do
  "$B/zork_z" --game game/zork1 --script tests/$t.txt --transcript work/t/$t-z.txt >/dev/null
  "$B/zork_dos" --game game/zork1 --script tests/$t.txt --transcript work/t/$t-dos.txt >/dev/null
  if cmp -s work/t/$t-z.txt work/t/$t-dos.txt; then echo "PASS $t: A and B identical ($(wc -l < work/t/$t-z.txt) lines)"
  else diff work/t/$t-z.txt work/t/$t-dos.txt | head -20; echo "FAIL $t"; fail=1; fi
done
exit $fail
