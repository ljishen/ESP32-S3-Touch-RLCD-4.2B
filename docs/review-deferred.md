# Deferred review findings

Findings the user chose to fix later, one line each, so `tools/review.sh` can list them for the files a change touches. Delete a line in the commit that fixes it.


- `main/svc/battery.cpp`:103 Booted while already charging a cell whose lifted reading is under 4100 mV, charging is never shown that session (no step to see), the level reads high by the lift, and a low cell may raise the Low Battery banner and refuse OTA while on the charger (important, 2026-12-16, deferred by the user)
