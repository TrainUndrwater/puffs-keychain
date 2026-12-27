#!/bin/bash
# The gate before every flash (owner, 11 Dec): the host regression tests and the
# Mac bridge's tests. Any failure stops here, and nothing gets flashed.
set -e
cd "$(dirname "$0")/.."
# the image is there and was built from this checkout's commit
python3 tools/check_image_fresh.py "${1:-firmware/build/mem}"
# the build folder about to be flashed keeps the chosen settings (argument; default build/mem)
python3 tools/check_build_config.py "${1:-firmware/build/mem}"
# ...and a fresh build folder gives the same sdkconfig (18 Dec): no setting lives only in the build folder
python3 tools/check_regen.py "${1:-firmware/build/mem}" ${PUFFS_SECRETS:+"$PUFFS_SECRETS"}
# the downloaded firmware components are still the ones pinned in git (audit, 18 Dec)
python3 tools/check_fw_lock.py
companion/.venv-voice/bin/python -I -m unittest discover -s tests/host
(cd companion && for t in test_claude_limit test_chat_draft test_chat_alerts test_weather_place test_seed_test_watches test_alert_buttons test_alert_context test_bridge test_tools test_retry test_handoff test_mail test_jobs test_sync test_music test_music_features test_answer_budget test_paths test_mac_app test_fw_lock test_audit_fixes test_bridge_sandbox test_voice_sandbox test_ble test_model_switch test_openai_brain test_chatgpt_auth test_live test_live_draw_rule test_selftest test_camera_bursts test_live_link test_live_memory test_sonos_find test_llm test_draw test_household test_place test_caldav test_collect_recordings test_vnotes test_daily test_tell_puffs_whole test_away; do
   python3 -m unittest tests.$t; done)
# real use: how smooth each screen was on the keychain, per build (owner, 19 Dec 11:39 AM: mine the
# usage logs, proactively). Information only: never stops a flash.
python3 tools/fps_report.py --brief 2>/dev/null || true
echo "preflash: all passed"
