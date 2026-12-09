// Two-language user-visible text. Write strings where they are used:
//   label.setText(L("设置", "Settings"));
#pragma once

namespace core {

enum class Language : unsigned char { Chinese, English };

Language language();
void setLanguage(Language language);

inline const char* pick(const char* zh, const char* en) {
    return language() == Language::Chinese ? zh : en;
}

}  // namespace core

#define L(zh, en) (::core::pick((zh), (en)))
