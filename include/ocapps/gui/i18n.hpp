#pragma once

#ifdef _WIN32
#include <windows.h>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace ocapps::gui::i18n {

    struct LangEntry {
        LANGID id = 0;
        std::wstring name;
    };

    void init(HINSTANCE instance, LANGID configured_lang);
    void set_language(LANGID configured_lang);
    LANGID configured_language();
    LANGID active_language();

    std::vector<LangEntry> available_languages();

    std::wstring tr(UINT id);
    std::wstring tr_fmt(UINT id, std::initializer_list<std::wstring_view> args);

    std::wstring utf8_to_wide(std::string_view s);
    std::string wide_to_utf8(std::wstring_view s);

} // namespace ocapps::gui::i18n
#endif
