// Device tools offered to the assistant: a small registry and the JSON-RPC
// (Model Context Protocol) dispatcher that serves it. Thread-safe.
#pragma once

#include <functional>
#include <string>

#include "core/json.h"

namespace svc::mcp {

struct Result {
    std::string text;
    bool isError = false;
};

struct Tool {
    std::string name;
    std::string description;
    core::Json inputSchema;  // JSON Schema of the arguments object
    std::function<Result(const core::Json& arguments)> handler;
};

// Adds a tool, replacing one with the same name.
void add(Tool tool);
// Registers the device's own tools (status, volume, alarms, timer, music, screen,
// appearance, weather).
void addDeviceTools();

// The shell sets this to open an app by id ("clock", "weather", ...); it is called
// on the UI thread and returns nothing because the tool has already answered.
void setOpenApp(std::function<void(const std::string& app)> open);

// Handles one JSON-RPC request. Returns the response, or Null when none is due
// (notifications and requests without an id).
core::Json handle(const core::Json& request);

}  // namespace svc::mcp
