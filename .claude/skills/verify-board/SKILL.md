---
name: verify-board
description: Prove on the real board that a firmware change works, by flashing it, running the end-to-end test and exercising the changed behaviour. Use during development when a change under main/, components/ or third_party/ is ready to try, when asked whether something works on the board, and from step 4 of the commit skill.
---

# Verify on the board

For a change the simulator can show, run its UI scenario in `tests/ui/` first: it needs no board.

1. `tools/idf.sh build`, then `tools/idf.sh -p /dev/ttyACM0 erase-otadata` and `tools/idf.sh -p /dev/ttyACM0 app-flash`. `app-flash` writes only `ota_0`; after an OTA update the board may boot `ota_1`, and so the old image, until otadata is erased. Erasing otadata keeps NVS and the settings.
2. `tools/env.sh python tests/board/test_board.py`: every step must pass. Add `--alarm` when alarms, ringing or audio changed. To repeat one step, name it (`... test_board.py memory`).
3. Exercise the changed behaviour itself: the real XiaoZhi service for assistant changes, a 120 s play per stream for radio changes, a broken network for OTA changes. Note the numbers (times, bytes, heap and stack headroom from `stat`).
4. Look at the captures in `build/board/shots/`, and report each step's result with the numbers from item 3. A step that was not run is reported as not run.

When `/dev/ttyACM0` is missing, say so: the change is not verified on the board.
