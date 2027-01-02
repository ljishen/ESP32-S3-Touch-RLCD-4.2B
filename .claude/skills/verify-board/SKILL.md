---
name: verify-board
description: Prove on the real board that a firmware change works, after approval for the device operations. Use during development when a change under main/, components/ or third_party/ is ready to try, when asked whether something works on the board, and from step 4 of the commit skill.
---

# Verify on the board

For evidence questions, read the checks below and answer only. Otherwise run applicable `tests/ui/` scenarios in the simulator first.

## Before touching a board

Confirm the board and port. Use the same port for `ESPPORT`, flashing and testing (default `/dev/ttyACM0`). Check the selected steps and firmware for side effects. Explain those that apply, including the risks below. Get explicit approval for the planned operations, including boot selection erasure, flashing, reboot and any risk of data loss. Without approval, stop and report the verification gap.

- Erasing boot selection can change which image boots. Flashing overwrites firmware. Even an interrupted over-the-air update can overwrite the spare image.
- Reboot clears running or paused timers, stopwatch state and laps, and pending snoozes. Startup can remove obsolete store packages. A failed mount can trigger formatting of `/data`.
- The default [board test](../../../tests/board/test_board.py) reboots and can install the counter app. Even opening Store can refresh the catalog, uninstall revoked versions and delete saved data for apps with no installed, listed or developer copy.
- The default run saves the widgets StandBy page and light appearance, overriding automatic mode. Interrupted checks can leave Do Not Disturb or Low Power changed. Even a single failed step can switch to light mode and return home.
- The timer test replaces a running or paused timer and saves a one-second preset that can displace another. The optional alarm test adds a `Test` alarm that stays enabled until it fires, then remains disabled. Either test could dismiss a user's alarm.
- The audio check plays a tone and samples the microphone. It shares the audio queue with XiaoZhi, so an active conversation can transmit those samples. Photos can write thumbnails to the card. Screenshots may contain private content and replace earlier captures. Radio playback saves the station.
- Online services can send location or device IDs. XiaoZhi activation can change or clear its binding. Live conversations send microphone audio to the remote service and can invoke device tools. Get explicit consent for those transmissions and actions.

## Verify the change

1. Export `ESPPORT` with the confirmed port. Run `tools/idf.sh build`, then `tools/idf.sh -p "$ESPPORT" erase-otadata` and `tools/idf.sh -p "$ESPPORT" app-flash`. `app-flash` writes only `ota_0`. After an OTA update the board may boot the old image in `ota_1` until otadata is erased. Erasing otadata leaves the settings partition intact.
2. Run `tools/env.sh python tests/board/test_board.py`. Every step must pass. Add `--alarm` when alarms, ringing or audio changed. To repeat one step, name it (`... test_board.py memory`).
3. Follow the [evidence requirements](../../../REVIEW.md#evidence-a-change-needs) for each change, including upgrades and migrations. For radio changes, play each stream for the specified duration and verify the playback queue never runs dry. Test assistant changes with the real XiaoZhi service and OTA changes with a broken network. Note the numbers (times, bytes, heap and stack headroom from `stat`).
4. Look at the captures in `build/board/shots/`, and report each step's result with the numbers from item 3. A step that was not run is reported as not run.

If the confirmed port is missing, report that board verification is still pending.
