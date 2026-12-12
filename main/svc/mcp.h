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
    // The tool lined up something the conversation would hold back (music): the
    // assistant ends the conversation once the reply has been spoken.
    bool endsConversation = false;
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

// The shell sets this to show a screen: an app by id ("clock", "home" for the
// Home app, ...) with an optional route ("timer", "wifi", ...), or "" for the app
// grid and "standby" for StandBy. It is called on the UI thread and returns
// nothing because the tool has already answered.
void setOpenApp(std::function<void(const std::string& app, const std::string& route)> open);

// Handles one JSON-RPC request. Returns the response, or Null when none is due
// (notifications and requests without an id). `endsConversation`, when given, is
// set when the call asks for the conversation to end after the reply.
core::Json handle(const core::Json& request, bool* endsConversation = nullptr);

}  // namespace svc::mcp
