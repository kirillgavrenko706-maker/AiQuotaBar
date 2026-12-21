#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>

namespace i18n {

inline bool detect_default_russian() {
    LANGID lang = GetUserDefaultUILanguage();
    WORD primary = PRIMARYLANGID(lang);
    return primary == LANG_RUSSIAN || primary == LANG_UKRAINIAN || primary == LANG_BELARUSIAN;
}

inline const wchar_t* tr(bool ru, const wchar_t* ruStr, const wchar_t* enStr) {
    return ru ? ruStr : enStr;
}

} // namespace i18n
