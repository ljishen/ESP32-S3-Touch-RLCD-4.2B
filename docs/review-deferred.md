# Deferred review findings

Findings the user chose to fix later, one line each, so `tools/review.sh` can list them for the files a change touches. Delete a line in the commit that fixes it.


- `main/svc/battery.cpp`:130 Charging below 4131 mV on a charger or power bank without USB data is never shown, and neither is external power: a heavy load stopping on battery steps the reading as much as a plug, and the board has no other signal of VBUS. The same charger put back within a few minutes of an unplug from full is not shown either: the reading fell only 15-21 mV at first, and the trace's replug rose 33-39 mV, under the 40 mV step (restarting the average at the unplug does not reach it, and locks in a level a load sags at the unplug). Booted already charging below the charger's band (4155 mV) on a USB host with a reading of 4000..4154 mV, charging is not shown that session either, since a charger stopped long ago reads the same. The 4000 mV recharge threshold and the 66 mV lift a boot mid-charge is read with are estimates: no charge from low has been recorded (important, 2026-12-16; narrowed for USB hosts and widened for chargers without data 2026-12-18)
