# Deferred review findings

Findings the user chose to fix later, one line each, so `tools/review.sh` can list them for the files a change touches. Delete a line in the commit that fixes it.


- `main/svc/battery.cpp`:122 Booted already charging with a reading of 4000..4100 mV (resting about 67..82 %), or under 4100 mV on a charger or power bank without USB data, charging is never shown that session: under 4000 mV a USB host shows it, above that a stopped charger on a full cell reads the same, and the board has no other signal of VBUS (important, 2026-12-16, narrowed 2026-12-18)
- `main/apps/store/store_app.cpp`:622 The screenshot preview has no route of its own (app/<id>/preview): the assistant can open an app's page but not its preview, and route() gives the page under it (important, 2026-12-17, deferred by the user)
