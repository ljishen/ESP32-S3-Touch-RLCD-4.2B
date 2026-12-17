// Device tools offered to the assistant: a small registry and the JSON-RPC
// (Model Context Protocol) dispatcher that serves it. Thread-safe.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/json.h"

namespace svc::mcp {

struct Result {
    std::string text;
    bool isError = false;
    // The tool lined up something the conversation would hold back (music): the
    // assistant ends the conversation once the reply has been spoken.
    bool endsConversation = false;
    // When set, the call needs an HTTP transfer, which this makes: its result is the answer.
    std::function<Result()> transfer{};
};

struct Tool {
    std::string name;
    std::string description;
    core::Json inputSchema;  // JSON Schema of the arguments object
    std::function<Result(const core::Json& arguments)> handler;
};

// Adds a tool, replacing one with the same name.
void add(Tool tool);
// Registers the device's own tools (status, volume, alarms, timer, music,
// appearance, weather, the app store).
void addDeviceTools();

// An app the assistant can open, and its routes ("timer", "wifi", ...).
struct App {
    std::string id;
    std::string name;  // as on Home, so that the model can match what the user says
    std::vector<std::string> routes;
};
// Registers self.screen.open with `apps` and their routes, plus the app grid and
// StandBy. The shell passes its app table, so a new app or route needs no edit
// here. `open` shows an app by id with a route or "", "" for the app grid and
// "standby" for StandBy. It is called on the UI thread and returns nothing
// because the tool has already answered. `unlisted` installed apps are left
// out of `apps` (the list is bounded); the description says they open from Home.
void addScreenTool(std::vector<App> apps, size_t unlisted,
                   std::function<void(const std::string& app, const std::string& route)> open);

// Handles one JSON-RPC request. Returns the response, or Null when none is due
// (notifications and requests without an id). `endsConversation`, when given, is
// set when the call asks for the conversation to end after the reply.
// A call that needs an HTTP transfer returns Null too: it runs through sys::transfer,
// behind those before it, and `later` gets the response, on a worker. Without `later`
// the call waits for it.
core::Json handle(const core::Json& request, bool* endsConversation = nullptr,
                  std::function<void(core::Json)> later = {});

}  // namespace svc::mcp
