# Deferred review findings

Findings the user chose to fix later, one line each, so `tools/review.sh` can list them for the files a change touches. Delete a line in the commit that fixes it.

- `main/wasm/screen.cpp`:197 makeRoot reads app.wasm (up to kMaxModuleBytes) and loads and compiles it on the UI thread inside Shell::launch; load it with sys::async behind a loading screen when the firmware builds main/wasm (important, 2026-12-12, deferred by the user)
