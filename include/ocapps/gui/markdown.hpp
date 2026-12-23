#pragma once

#ifdef _WIN32
#include <windows.h>
#include <string_view>

namespace ocapps::gui::markdown {

    bool ensure_loaded();
    HWND create_view(HWND parent, HINSTANCE hinst, UINT id);
    void set_document(HWND re, std::wstring_view title, std::wstring_view md, std::wstring_view footer_url = {});
    bool handle_notify(HWND owner, NMHDR* hdr);

} // namespace ocapps::gui::markdown
#endif
