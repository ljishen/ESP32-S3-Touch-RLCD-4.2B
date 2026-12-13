# Deferred review findings

Findings the user chose to fix later, one line each, so `tools/review.sh` can list them for the files a change touches. Delete a line in the commit that fixes it.

- `main/apps/registry.cpp`:77 Installed apps are no longer capped, so the assistant's `self.screen.open` description and `app` enum (shell.cpp, `svc::mcp::addScreenTool`) grow by one entry per installed app, about 166 at most on a full /data; the size XiaoZhi accepts for tools/list is unknown (important, 2026-12-13, deferred by the user)
