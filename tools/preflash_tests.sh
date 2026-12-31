#!/bin/bash
# The preflash tests, side by side (27 Dec: the build was slow): the host regression tests and
# each of the Mac bridge's test modules in its own process, up to 6 at once (they ran one after another: ~4 min).
# A pass is stamped with the commit's tree; `--reuse` skips the run when the stamp matches this clean checkout, so
# fullflash can run them during the compile and preflash still refuses anything they didn't pass.
set -e
cd "$(dirname "$0")/.."
STAMP=.preflash-tests-ok
tree=$(git rev-parse HEAD^{tree})
clean=$( [ -z "$(git status --porcelain --untracked-files=no)" ] && echo y || echo n )
if [ "$1" = "--reuse" ] && [ "$clean" = y ] && [ -f "$STAMP" ] && [ "$(cat "$STAMP")" = "$tree" ]; then
    echo "tests: passed for this tree earlier in this build (stamp $tree)"; exit 0
fi
rm -f "$STAMP"
MODS=$(cd companion/tests && ls test_*.py | sed 's/\.py$//')
[ -n "$MODS" ] || { echo "FAIL: no bridge tests found"; exit 1; }
LOGD=$(mktemp -d)
run() {   # one job: "host" or a companion module; its output to its own file, its result as the exit code
    if [ "$1" = host ]; then companion/.venv-voice/bin/python -I -m unittest discover -s tests/host > "$LOGD/host" 2>&1
    else (cd companion && python3 -m unittest "tests.$1") > "$LOGD/$1" 2>&1; fi
}
export -f run; export LOGD
export PUFFS_NEED_LVGL=1   # the build checkout has LVGL's source: the tests that read it may not skip here
fail=0
printf '%s\n' host $MODS | xargs -P 6 -I{} bash -c 'run {} || echo {} >> "$LOGD/FAILED"'
for f in "$LOGD"/*; do [ "$(basename "$f")" = FAILED ] || cat "$f"; done
if [ -s "$LOGD/FAILED" ]; then echo "FAIL: tests failed: $(tr '\n' ' ' < "$LOGD/FAILED")"; rm -rf "$LOGD"; exit 1; fi
rm -rf "$LOGD"
[ "$clean" = y ] && echo "$tree" > "$STAMP"
echo "tests: all passed"
