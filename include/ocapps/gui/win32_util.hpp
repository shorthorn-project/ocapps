#pragma once

#ifdef _WIN32
#include <windows.h>
#include <cstdint>
#include <string>
#include <string_view>

namespace ocapps::gui::win32 {

    bool is_app_themed();
    COLORREF page_bg_color();
    HBRUSH page_bg_brush();
    void enable_tab_theme(HWND page);
    void exclude_opaque_children(HWND parent, HDC hdc);

    void apply_font(HWND hwnd, HFONT font);
    std::wstring get_window_text(HWND hwnd);
    void center_dialog(HWND dlg, HWND parent, int w, int h);
    bool copy_to_clipboard(HWND owner, const std::wstring& text);

    std::wstring format_bytes(uint64_t bytes);
    std::wstring format_speed_bps(double bps);
    void append_edit_log(HWND edit, const std::wstring& line);

    bool is_safe_http_url_w(std::wstring_view url);
    void attach_cli_console();

} // namespace ocapps::gui::win32
#endif
