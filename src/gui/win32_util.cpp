#ifdef _WIN32
#include "ocapps/gui/win32_util.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>

namespace ocapps::gui::win32 {

    namespace {
        constexpr DWORD kEtdtEnableTab = 0x00000006u;
        constexpr DWORD kAttachParentProcess = static_cast<DWORD>(-1);

        bool starts_with_ci_w(std::wstring_view s, std::wstring_view prefix) {
            if (s.size() < prefix.size()) return false;
            for (size_t i = 0; i < prefix.size(); ++i) {
                if (std::towlower(s[i]) != std::towlower(prefix[i])) return false;
            }
            return true;
        }
    } // namespace

    bool is_app_themed() {
        HMODULE uxt = LoadLibraryW(L"uxtheme.dll");
        if (!uxt) return false;
        using IsAppThemed_t = BOOL(WINAPI*)();
        auto fn = reinterpret_cast<IsAppThemed_t>(reinterpret_cast<void*>(GetProcAddress(uxt, "IsAppThemed")));
        const bool themed = fn ? (fn() != FALSE) : false;
        FreeLibrary(uxt);
        return themed;
    }

    COLORREF page_bg_color() {
        static const bool themed = is_app_themed();
        return GetSysColor(themed ? COLOR_WINDOW : COLOR_BTNFACE);
    }

    HBRUSH page_bg_brush() {
        static const bool themed = is_app_themed();
        return GetSysColorBrush(themed ? COLOR_WINDOW : COLOR_BTNFACE);
    }

    void enable_tab_theme(HWND page) {
        HMODULE uxt = LoadLibraryW(L"uxtheme.dll");
        if (!uxt) return;
        using EnableThemeDialogTexture_t = HRESULT(WINAPI*)(HWND, DWORD);
        auto fn = reinterpret_cast<EnableThemeDialogTexture_t>(
            reinterpret_cast<void*>(GetProcAddress(uxt, "EnableThemeDialogTexture")));
        if (fn) fn(page, kEtdtEnableTab);
        FreeLibrary(uxt);
    }

    void exclude_opaque_children(HWND parent, HDC hdc) {
        for (HWND ch = GetWindow(parent, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT)) {
            if (!IsWindowVisible(ch)) continue;
            wchar_t cls[32]{};
            GetClassNameW(ch, cls, 32);
            const DWORD style = static_cast<DWORD>(GetWindowLongW(ch, GWL_STYLE));
            if (_wcsicmp(cls, L"Static") == 0 || _wcsicmp(cls, L"SysTabControl32") == 0) continue;
            if (_wcsicmp(cls, L"Button") == 0) {
                const DWORD btype = style & BS_TYPEMASK;
                if (btype == BS_GROUPBOX || btype == BS_AUTOCHECKBOX || btype == BS_CHECKBOX ||
                    ((btype == BS_AUTORADIOBUTTON || btype == BS_RADIOBUTTON) && !(style & BS_PUSHLIKE))) {
                    continue;
                }
            }
            RECT r{};
            GetWindowRect(ch, &r);
            MapWindowPoints(nullptr, parent, reinterpret_cast<LPPOINT>(&r), 2);
            if (_wcsicmp(cls, L"ComboBox") == 0) {
                const int bar_h = static_cast<int>(SendMessageW(ch, CB_GETITEMHEIGHT, static_cast<WPARAM>(-1), 0)) + 6;
                r.bottom = r.top + std::max(20, bar_h);
            }
            ExcludeClipRect(hdc, r.left, r.top, r.right, r.bottom);
        }
    }

    void apply_font(HWND hwnd, HFONT font) {
        if (hwnd && font) {
            SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        }
    }

    std::wstring get_window_text(HWND hwnd) {
        if (!hwnd) return {};
        const int len = GetWindowTextLengthW(hwnd);
        if (len <= 0) return {};
        std::wstring out(static_cast<size_t>(len), L'\0');
        GetWindowTextW(hwnd, out.data(), len + 1);
        return out;
    }

    void center_dialog(HWND dlg, HWND parent, int w, int h) {
        RECT wa{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        int x = wa.left + ((wa.right - wa.left) - w) / 2;
        int y = wa.top + ((wa.bottom - wa.top) - h) / 2;
        RECT prc{};
        if (parent && GetWindowRect(parent, &prc)) {
            x = prc.left + ((prc.right - prc.left) - w) / 2;
            y = prc.top + ((prc.bottom - prc.top) - h) / 2;
        }
        x = std::clamp(x, static_cast<int>(wa.left), std::max<int>(wa.left, wa.right - w));
        y = std::clamp(y, static_cast<int>(wa.top), std::max<int>(wa.top, wa.bottom - h));
        SetWindowPos(dlg, nullptr, x, y, w, h, SWP_NOZORDER);
    }

    bool copy_to_clipboard(HWND owner, const std::wstring& text) {
        if (!OpenClipboard(owner)) return false;
        EmptyClipboard();
        const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        bool ok = false;
        if (mem) {
            void* ptr = GlobalLock(mem);
            if (ptr) {
                std::memcpy(ptr, text.c_str(), bytes);
                GlobalUnlock(mem);
                if (SetClipboardData(CF_UNICODETEXT, mem)) {
                    ok = true;
                    mem = nullptr;
                }
            }
            if (mem) GlobalFree(mem);
        }
        CloseClipboard();
        return ok;
    }

    std::wstring format_bytes(uint64_t bytes) {
        wchar_t buf[64]{};
        if (bytes >= 1024ull * 1024ull * 1024ull) {
            std::swprintf(buf, 64, L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
        } else if (bytes >= 1024ull * 1024ull) {
            std::swprintf(buf, 64, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        } else if (bytes >= 1024ull) {
            std::swprintf(buf, 64, L"%.0f KB", static_cast<double>(bytes) / 1024.0);
        } else {
            std::swprintf(buf, 64, L"%llu B", static_cast<unsigned long long>(bytes));
        }
        return buf;
    }

    std::wstring format_speed_bps(double bps) {
        wchar_t buf[48]{};
        if (bps >= 1024.0 * 1024.0) {
            std::swprintf(buf, 48, L"%.1f MB/s", bps / (1024.0 * 1024.0));
        } else if (bps >= 1024.0) {
            std::swprintf(buf, 48, L"%.0f KB/s", bps / 1024.0);
        } else {
            std::swprintf(buf, 48, L"%.0f B/s", bps);
        }
        return buf;
    }

    void append_edit_log(HWND edit, const std::wstring& line) {
        if (!edit) return;
        const LRESULT cur_limit = SendMessageW(edit, EM_GETLIMITTEXT, 0, 0);
        if (cur_limit > 0 && cur_limit < 262144) {
            SendMessageW(edit, EM_SETLIMITTEXT, 262144, 0);
        }
        const int len = GetWindowTextLengthW(edit);
        std::wstring chunk;
        if (len > 0) chunk = L"\r\n";
        chunk += line;
        SendMessageW(edit, EM_SETSEL, len, len);
        SendMessageW(edit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(chunk.c_str()));
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
    }

    bool is_safe_http_url_w(std::wstring_view url) {
        return starts_with_ci_w(url, L"http://") || starts_with_ci_w(url, L"https://");
    }

    void attach_cli_console() {
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        const DWORD outType =
            (hOut && hOut != INVALID_HANDLE_VALUE) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
        if (outType == FILE_TYPE_PIPE || outType == FILE_TYPE_DISK) {
            return;
        }
        bool attached = false;
        if (HMODULE k32 = GetModuleHandleW(L"kernel32.dll")) {
            using AttachConsole_t = BOOL(WINAPI*)(DWORD);
            auto fn = reinterpret_cast<AttachConsole_t>(
                reinterpret_cast<void*>(GetProcAddress(k32, "AttachConsole")));
            if (fn && fn(kAttachParentProcess)) {
                attached = true;
            }
        }
        if (!attached) {
            attached = (AllocConsole() != FALSE);
        }
        if (attached) {
            FILE* f = nullptr;
            f = std::freopen("CONOUT$", "w", stdout);
            (void)f;
            f = std::freopen("CONOUT$", "w", stderr);
            (void)f;
            f = std::freopen("CONIN$", "r", stdin);
            (void)f;
        }
    }

} // namespace ocapps::gui::win32
#endif
