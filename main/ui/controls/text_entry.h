// Full-screen text entry: a title, a field, the keyboard and Cancel, presented as
// a modal that hands the text back. What callers that need a password or a search
// term use instead of placing a TextField and Keyboard themselves.
#pragma once

#include <functional>
#include <string>

#include "ui/sheet.h"

namespace ui {

struct TextEntryOptions {
    std::string title{};
    std::string placeholder{};
    std::string text{};         // initial content
    std::string returnLabel{};  // empty: "Done"
    bool secure = false;
    size_t maxLength = 64;
    size_t minLength = 0;     // the return key is disabled below this
};

// Presents the entry on `host` (default: ModalHost::current()). `onDone` gets the
// text when the user presses return; it is not called on Cancel. Returns the
// modal (null without a host), whose onDismiss fires either way.
Modal* presentTextEntry(TextEntryOptions options, std::function<void(const std::string&)> onDone,
                        ModalHost* host = nullptr);

}  // namespace ui
