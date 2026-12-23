#ifdef _WIN32
#include "ocapps/gui/i18n.hpp"

#include <algorithm>
#include "../../../resources/resource.h"

namespace ocapps::gui::i18n {

    namespace {

        HINSTANCE g_instance = nullptr;
        LANGID g_configured = 0;
        LANGID g_active = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);

        constexpr LANGID kFallbackEn = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);

        std::wstring read_string_for_lang(UINT id, LANGID lang) {
            const UINT block = (id / 16u) + 1u;
            const UINT index = id % 16u;
            HRSRC res = FindResourceExW(g_instance, RT_STRING, MAKEINTRESOURCEW(block), lang);
            if (!res) {
                return {};
            }
            HGLOBAL mem = LoadResource(g_instance, res);
            if (!mem) {
                return {};
            }
            const auto* ptr = static_cast<const WORD*>(LockResource(mem));
            const DWORD byte_size = SizeofResource(g_instance, res);
            if (!ptr || byte_size < 2) {
                return {};
            }
            const auto* end = ptr + (byte_size / sizeof(WORD));
            for (UINT i = 0; i <= index && ptr < end; ++i) {
                const WORD len = *ptr++;
                if (ptr + len > end) {
                    return {};
                }
                if (i == index) {
                    return std::wstring(reinterpret_cast<const wchar_t*>(ptr), len);
                }
                ptr += len;
            }
            return {};
        }

        LANGID resolve_lang(LANGID requested) {
            LANGID target = requested;
            if (target == 0) {
                target = GetUserDefaultUILanguage();
            }
            if (!read_string_for_lang(IDS_LANG_NAME, target).empty()) {
                return target;
            }
            const LANGID prim = MAKELANGID(PRIMARYLANGID(target), SUBLANG_DEFAULT);
            if (!read_string_for_lang(IDS_LANG_NAME, prim).empty()) {
                return prim;
            }
            for (const auto& entry : available_languages()) {
                if (PRIMARYLANGID(entry.id) == PRIMARYLANGID(target)) {
                    return entry.id;
                }
            }
            return kFallbackEn;
        }

        BOOL CALLBACK enum_lang_proc(HMODULE, LPCWSTR, LPCWSTR, WORD lang_id, LONG_PTR param) {
            auto* out = reinterpret_cast<std::vector<LangEntry>*>(param);
            std::wstring name = read_string_for_lang(IDS_LANG_NAME, lang_id);
            if (!name.empty()) {
                out->push_back(LangEntry{lang_id, std::move(name)});
            }
            return TRUE;
        }

    } // namespace

    void init(HINSTANCE instance, LANGID configured_lang) {
        g_instance = instance ? instance : GetModuleHandleW(nullptr);
        set_language(configured_lang);
    }

    void set_language(LANGID configured_lang) {
        g_configured = configured_lang;
        g_active = resolve_lang(configured_lang);
    }

    LANGID configured_language() { return g_configured; }
    LANGID active_language() { return g_active; }

    std::vector<LangEntry> available_languages() {
        std::vector<LangEntry> out;
        if (!g_instance) {
            g_instance = GetModuleHandleW(nullptr);
        }
        const UINT block = (IDS_LANG_NAME / 16u) + 1u;
        EnumResourceLanguagesW(g_instance, RT_STRING, MAKEINTRESOURCEW(block), enum_lang_proc,
                               reinterpret_cast<LONG_PTR>(&out));
        std::sort(out.begin(), out.end(), [](const LangEntry& a, const LangEntry& b) {
            if (a.id == kFallbackEn) return true;
            if (b.id == kFallbackEn) return false;
            return a.name < b.name;
        });
        return out;
    }

    std::wstring tr(UINT id) {
        std::wstring s = read_string_for_lang(id, g_active);
        if (!s.empty()) {
            return s;
        }
        if (g_active != kFallbackEn) {
            s = read_string_for_lang(id, kFallbackEn);
            if (!s.empty()) {
                return s;
            }
        }
        return L"#" + std::to_wstring(id);
    }

    std::wstring tr_fmt(UINT id, std::initializer_list<std::wstring_view> args) {
        std::wstring text = tr(id);
        size_t idx = 0;
        for (std::wstring_view val : args) {
            const std::wstring token = L"{" + std::to_wstring(idx++) + L"}";
            size_t pos = 0;
            while ((pos = text.find(token, pos)) != std::wstring::npos) {
                text.replace(pos, token.size(), val);
                pos += val.size();
            }
        }
        return text;
    }

    std::wstring utf8_to_wide(std::string_view s) {
        if (s.empty()) {
            return {};
        }
        const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (needed <= 0) {
            return {};
        }
        std::wstring out(static_cast<size_t>(needed), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
        return out;
    }

    std::string wide_to_utf8(std::wstring_view s) {
        if (s.empty()) {
            return {};
        }
        const int needed = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
        if (needed <= 0) {
            return {};
        }
        std::string out(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed, nullptr, nullptr);
        return out;
    }

} // namespace ocapps::gui::i18n
#endif
