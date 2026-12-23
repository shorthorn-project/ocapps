#ifdef _WIN32
#include "internal.hpp"

#include <shellapi.h>
#include <cwchar>

namespace ocapps::gui {

    namespace {

        constexpr UINT kTrayIconId = 1;

        NOTIFYICONDATAW make_nid(const AppState& st) {
            NOTIFYICONDATAW nid{};
            nid.cbSize = sizeof(NOTIFYICONDATAW);
            nid.hWnd = st.main_hwnd;
            nid.uID = kTrayIconId;
            return nid;
        }

        void copy_trunc(wchar_t* dst, size_t cap, const std::wstring& src) {
            if (cap == 0) return;
            const size_t n = (src.size() < cap - 1) ? src.size() : (cap - 1);
            if (n > 0) wmemcpy(dst, src.data(), n);
            dst[n] = L'\0';
        }

    } // namespace

    void tray_ensure(AppState& st) {
        if (st.tray_added || !st.main_hwnd) return;
        NOTIFYICONDATAW nid = make_nid(st);
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        nid.hIcon = st.app_icon_sm ? st.app_icon_sm : LoadIconW(st.hinst, MAKEINTRESOURCEW(IDI_APP));
        copy_trunc(nid.szTip, sizeof(nid.szTip) / sizeof(wchar_t), i18n::tr(IDS_TRAY_TIP));
        if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            st.tray_added = true;
        }
    }

    void tray_remove(AppState& st) {
        if (!st.tray_added || !st.main_hwnd) return;
        NOTIFYICONDATAW nid = make_nid(st);
        Shell_NotifyIconW(NIM_DELETE, &nid);
        st.tray_added = false;
    }

    void tray_update_tip(AppState& st) {
        if (!st.tray_added || !st.main_hwnd) return;
        NOTIFYICONDATAW nid = make_nid(st);
        nid.uFlags = NIF_TIP;
        copy_trunc(nid.szTip, sizeof(nid.szTip) / sizeof(wchar_t), i18n::tr(IDS_TRAY_TIP));
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    void tray_show_balloon(AppState& st, const std::wstring& title, const std::wstring& body, int target_tab) {
        if (!st.main_hwnd) return;
        tray_ensure(st);
        if (!st.tray_added) return;
        st.balloon_target_tab = target_tab;

        NOTIFYICONDATAW nid = make_nid(st);
        nid.uFlags = NIF_INFO;
        nid.dwInfoFlags = NIIF_INFO;
        nid.uTimeout = 10000;
        copy_trunc(nid.szInfoTitle, sizeof(nid.szInfoTitle) / sizeof(wchar_t), title);
        copy_trunc(nid.szInfo, sizeof(nid.szInfo) / sizeof(wchar_t), body);
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    void restore_from_tray(AppState& st, int target_tab) {
        if (!st.main_hwnd) return;
        ShowWindow(st.main_hwnd, IsIconic(st.main_hwnd) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(st.main_hwnd);
        if (target_tab >= 0 && target_tab < kTabCount) {
            switch_to_tab(st, target_tab);
        }
    }

    void tray_on_message(AppState& st, LPARAM lParam) {
        const UINT ev = static_cast<UINT>(LOWORD(lParam));
        switch (ev) {
        case WM_LBUTTONDBLCLK:
            restore_from_tray(st);
            break;
        case NIN_BALLOONUSERCLICK:
            restore_from_tray(st, st.balloon_target_tab);
            break;
        case WM_RBUTTONUP: {
            POINT pt{};
            GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN, i18n::tr(IDS_TRAY_MENU_OPEN).c_str());
            SetMenuDefaultItem(menu, IDM_TRAY_OPEN, FALSE);
            AppendMenuW(menu, MF_STRING, IDM_TRAY_OCA, i18n::tr(IDS_TRAY_MENU_OCA).c_str());
            AppendMenuW(menu, MF_STRING, IDM_TRAY_CHECK, i18n::tr(IDS_TRAY_MENU_CHECK).c_str());
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, i18n::tr(IDS_TRAY_MENU_EXIT).c_str());
            SetForegroundWindow(st.main_hwnd);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, st.main_hwnd, nullptr);
            PostMessageW(st.main_hwnd, WM_NULL, 0, 0);
            DestroyMenu(menu);
            break;
        }
        default:
            break;
        }
    }

} // namespace ocapps::gui
#endif
