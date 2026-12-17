// The debug console: a line protocol shared by the board's USB serial port and the
// simulator's stdin (see ARCHITECTURE.md, "Debug console"). Transport-independent:
// the transport calls feed() with each received line, on the UI thread.
//
// Every command answers with exactly one line that starts with OK, ERR, PONG,
// STATE or PERF; `shot` answers SHOT <w> <h> <crc32>, base64 rows, then END.
// Gestures answer "OK <ms>": they are scheduled with sys::after and take that long
// to play, so the caller waits that long (the simulator advances virtual time).
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace sys::console {

class Writer {
public:
    virtual void line(std::string_view text) = 0;

protected:
    ~Writer() = default;
};

// args[0] is the command name; the rest are the whitespace-separated arguments.
using Args = std::vector<std::string_view>;
using Handler = std::function<void(const Args& args, Writer& out)>;

// Adds a command or replaces one of the same name. The handler must write exactly
// one status line (see above).
void registerCommand(std::string name, Handler handler);

// Builds the flat JSON object of the `state` reply.
class Fields {
public:
    void number(std::string_view key, long long value);
    void flag(std::string_view key, bool value);
    void text(std::string_view key, std::string_view value);
    const std::string& json() const { return json_; }

private:
    std::string json_;
    void key(std::string_view key);
};
// Each hook adds fields to the `state` reply (the shell: scene, app, screen,
// overlays). Hooks live for the rest of the program; adding one again does nothing,
// so an app adds its own each time it opens.
using StateHook = void (*)(Fields&);
void addStateHook(StateHook hook);

// Runs one command line. Blank lines are ignored.
void feed(const char* line, Writer& out);

// Integer argument parsing for handlers. Returns false if `text` is not a number.
bool parseInt(std::string_view text, int& out);

}  // namespace sys::console
