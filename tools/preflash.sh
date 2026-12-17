#!/bin/bash
# The gate before every flash (owner, 11 Dec): the host regression tests and the
# Mac bridge's tests. Any failure stops here, and nothing gets flashed.
set -e
cd "$(dirname "$0")/.."
# the build folder about to be flashed keeps the chosen settings (argument; default build/mem)
python3 tools/check_build_config.py "${1:-firmware/build/mem}"
companion/.venv-voice/bin/python -I -m unittest discover -s tests/host
(cd companion && for t in test_chat_draft test_chat_alerts test_weather_place test_seed_test_watches test_alert_buttons test_alert_context test_bridge test_tools test_retry test_handoff test_mail test_jobs test_sync test_music test_music_features test_answer_budget; do
   python3 -m unittest tests.$t; done)
echo "preflash: all passed"
