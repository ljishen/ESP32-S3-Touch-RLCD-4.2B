#include "core/l10n.h"

#include <atomic>

namespace core {

namespace {
// Read from every thread that formats text; written only when the setting changes.
std::atomic<Language> gLanguage{Language::Chinese};
}  // namespace

Language language() {
    return gLanguage.load(std::memory_order_relaxed);
}

void setLanguage(Language language) {
    gLanguage.store(language, std::memory_order_relaxed);
}

}  // namespace core
