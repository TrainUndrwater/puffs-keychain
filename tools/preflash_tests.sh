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
MODS="test_claude_limit test_chat_draft test_chat_alerts test_weather_place test_seed_test_watches test_alert_buttons test_alert_context test_bridge test_tools test_retry test_handoff test_mail test_jobs test_sync test_music test_music_features test_answer_budget test_paths test_mac_app test_fw_lock test_audit_fixes test_bridge_sandbox test_voice_sandbox test_ble test_model_switch test_openai_brain test_chatgpt_auth test_live test_live_draw_rule test_selftest test_camera_bursts test_live_link test_live_memory test_sonos_find test_sonos_rooms test_llm test_draw test_household test_place test_caldav test_collect_recordings test_vnotes test_daily test_tell_puffs_whole test_away test_draw_cost test_panel test_picture"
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
