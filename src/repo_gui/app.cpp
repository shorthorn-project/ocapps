#ifdef _WIN32
#include "internal.hpp"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "ocapps/core/parser.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/core/version.hpp"
#include "ocapps/gui/i18n.hpp"
#include "ocapps/repo_gui/app.hpp"
#include "../../resources/repo_resource.h"

namespace fs = std::filesystem;

namespace ocapps::repo_gui {

    using namespace ocapps::gui::i18n;

    namespace {

        constexpr wchar_t kMainClass[] = L"OcappsRepoMainWnd";
        constexpr wchar_t kPageClass[] = L"OcappsRepoPageWnd";
        constexpr wchar_t kPromptClass[] = L"OcappsRepoPromptDlg";
        constexpr wchar_t kDepDlgClass[] = L"OcappsRepoDepDlg";
        constexpr wchar_t kTomlClass[] = L"OcappsRepoTomlDlg";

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

        void exclude_opaque_children(HWND parent, HDC hdc) {
            for (HWND ch = GetWindow(parent, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT)) {
                if (!IsWindowVisible(ch)) continue;
                wchar_t cls[32]{};
                GetClassNameW(ch, cls, 32);
                const DWORD style = static_cast<DWORD>(GetWindowLongW(ch, GWL_STYLE));
                if (_wcsicmp(cls, L"Static") == 0) continue;
                if (_wcsicmp(cls, L"SysTabControl32") == 0) continue;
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

        struct PromptState {
            bool two_fields = false;
            bool second_optional = false;
            bool accepted = false;
            bool done = false;
            std::wstring lbl1;
            std::wstring lbl2;
            std::wstring val1;
            std::wstring val2;
            HWND ed1 = nullptr;
            HWND ed2 = nullptr;
            HFONT font = nullptr;
        };

        LRESULT CALLBACK prompt_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
            auto* st = reinterpret_cast<PromptState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
                case WM_CREATE: {
                    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                    st = static_cast<PromptState*>(cs->lpCreateParams);
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
                    int y = 12;
                    HWND l1 = CreateWindowExW(0, L"STATIC", st->lbl1.c_str(), WS_CHILD | WS_VISIBLE,
                                              14, y, 320, 18, hwnd, nullptr, cs->hInstance, nullptr);
                    SendMessageW(l1, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), FALSE);
                    y += 20;
                    st->ed1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st->val1.c_str(),
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                              14, y, 330, 22, hwnd, reinterpret_cast<HMENU>(101), cs->hInstance, nullptr);
                    SendMessageW(st->ed1, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), FALSE);
                    y += 30;
                    if (st->two_fields) {
                        HWND l2 = CreateWindowExW(0, L"STATIC", st->lbl2.c_str(), WS_CHILD | WS_VISIBLE,
                                                  14, y, 320, 18, hwnd, nullptr, cs->hInstance, nullptr);
                        SendMessageW(l2, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), FALSE);
                        y += 20;
                        st->ed2 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st->val2.c_str(),
                                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                                  14, y, 330, 22, hwnd, reinterpret_cast<HMENU>(102), cs->hInstance, nullptr);
                        SendMessageW(st->ed2, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), FALSE);
                        y += 32;
                    }
                    const std::wstring ok_txt = tr(IDS_DLG_OK);
                    const std::wstring cancel_txt = tr(IDS_BTN_CANCEL);
                    HWND bok = CreateWindowExW(0, L"BUTTON", ok_txt.c_str(),
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                               186, y, 76, 24, hwnd, reinterpret_cast<HMENU>(IDOK), cs->hInstance, nullptr);
                    HWND bcn = CreateWindowExW(0, L"BUTTON", cancel_txt.c_str(),
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                               268, y, 76, 24, hwnd, reinterpret_cast<HMENU>(IDCANCEL), cs->hInstance, nullptr);
                    SendMessageW(bok, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), FALSE);
                    SendMessageW(bcn, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), FALSE);
                    SetFocus(st->ed1);
                    SendMessageW(st->ed1, EM_SETSEL, 0, -1);
                    return 0;
                }
                case WM_COMMAND: {
                    if (LOWORD(wp) == IDOK && st) {
                        wchar_t buf[512]{};
                        GetWindowTextW(st->ed1, buf, 512);
                        st->val1 = buf;
                        if (st->two_fields && st->ed2) {
                            GetWindowTextW(st->ed2, buf, 512);
                            st->val2 = buf;
                        }
                        if (st->val1.empty() || (st->two_fields && !st->second_optional && st->val2.empty())) {
                            MessageBeep(MB_ICONWARNING);
                            return 0;
                        }
                        st->accepted = true;
                        st->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    if (LOWORD(wp) == IDCANCEL && st) {
                        st->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    break;
                }
                case WM_CLOSE:
                    if (st) st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        struct DepDlgState {
            std::vector<std::string> known_ids;
            model::DepSpec spec;
            bool accepted = false;
            bool done = false;
            HWND cmb_id = nullptr;
            HWND cmb_op = nullptr;
            HWND ed_ver = nullptr;
            HFONT font = nullptr;
        };

        LRESULT CALLBACK dep_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
            auto* st = reinterpret_cast<DepDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
                case WM_CREATE: {
                    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                    st = static_cast<DepDlgState*>(cs->lpCreateParams);
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

                    auto mk = [&](const wchar_t* cls, const std::wstring& txt, DWORD style, DWORD ex, int x, int y,
                                  int w, int h, int id) {
                        HWND c = CreateWindowExW(ex, cls, txt.c_str(), WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                                                 hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                                 cs->hInstance, nullptr);
                        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), FALSE);
                        return c;
                    };

                    mk(L"STATIC", tr(IDS_LBL_ID), 0, 0, 14, 12, 320, 18, 0);
                    st->cmb_id = mk(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL, 0, 14, 32, 330, 180, 101);
                    for (const auto& kid : st->known_ids) {
                        SendMessageW(st->cmb_id, CB_ADDSTRING, 0,
                                     reinterpret_cast<LPARAM>(utf8_to_wide(kid).c_str()));
                    }
                    if (!st->spec.id.empty()) {
                        SetWindowTextW(st->cmb_id, utf8_to_wide(st->spec.id).c_str());
                    }

                    mk(L"STATIC", tr(IDS_LBL_OPERATOR), 0, 0, 14, 64, 320, 18, 0);
                    st->cmb_op = mk(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0,
                                    14, 84, 130, 140, 102);
                    const std::wstring any_v = tr(IDS_DEP_ANY_VER);
                    SendMessageW(st->cmb_op, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(any_v.c_str()));
                    const wchar_t* ops[] = {L">=", L"==", L">", L"<=", L"<"};
                    for (const wchar_t* op : ops) {
                        SendMessageW(st->cmb_op, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(op));
                    }

                    st->ed_ver = mk(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, 152, 84, 192, 22, 103);

                    int op_sel = 0;
                    std::string ver_init;
                    const std::string c = trim_copy(st->spec.constraint);
                    if (!c.empty()) {
                        if (c.rfind(">=", 0) == 0) { op_sel = 1; ver_init = trim_copy(c.substr(2)); }
                        else if (c.rfind("==", 0) == 0) { op_sel = 2; ver_init = trim_copy(c.substr(2)); }
                        else if (c.rfind("<=", 0) == 0) { op_sel = 4; ver_init = trim_copy(c.substr(2)); }
                        else if (c[0] == '>') { op_sel = 3; ver_init = trim_copy(c.substr(1)); }
                        else if (c[0] == '<') { op_sel = 5; ver_init = trim_copy(c.substr(1)); }
                        else { op_sel = 1; ver_init = c; }
                    }
                    SendMessageW(st->cmb_op, CB_SETCURSEL, op_sel, 0);
                    SetWindowTextW(st->ed_ver, utf8_to_wide(ver_init).c_str());
                    EnableWindow(st->ed_ver, op_sel > 0 ? TRUE : FALSE);

                    mk(L"BUTTON", tr(IDS_DLG_OK), WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 186, 122, 76, 24, IDOK);
                    mk(L"BUTTON", tr(IDS_BTN_CANCEL), WS_TABSTOP | BS_PUSHBUTTON, 0, 268, 122, 76, 24, IDCANCEL);
                    SetFocus(st->cmb_id);
                    return 0;
                }
                case WM_COMMAND: {
                    if (!st) break;
                    if (LOWORD(wp) == 102 && HIWORD(wp) == CBN_SELCHANGE) {
                        const int sel = static_cast<int>(SendMessageW(st->cmb_op, CB_GETCURSEL, 0, 0));
                        EnableWindow(st->ed_ver, sel > 0 ? TRUE : FALSE);
                        return 0;
                    }
                    if (LOWORD(wp) == IDOK) {
                        wchar_t id_buf[256]{};
                        GetWindowTextW(st->cmb_id, id_buf, 256);
                        const std::string id_u8 = trim_copy(wide_to_utf8(id_buf));
                        if (!is_valid_id(id_u8)) {
                            MessageBoxW(hwnd, tr(IDS_MSG_INVALID_ID).c_str(), tr(IDS_DLG_DEP_TITLE).c_str(),
                                        MB_ICONWARNING);
                            return 0;
                        }
                        st->spec.id = id_u8;
                        const int op_sel = static_cast<int>(SendMessageW(st->cmb_op, CB_GETCURSEL, 0, 0));
                        wchar_t ver_buf[128]{};
                        GetWindowTextW(st->ed_ver, ver_buf, 128);
                        const std::string ver_u8 = trim_copy(wide_to_utf8(ver_buf));
                        static constexpr const char* kOps[] = {"", ">=", "==", ">", "<=", "<"};
                        if (op_sel > 0 && op_sel < 6 && !ver_u8.empty()) {
                            st->spec.constraint = std::string(kOps[op_sel]) + " " + ver_u8;
                        } else {
                            st->spec.constraint.clear();
                        }
                        st->accepted = true;
                        st->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    if (LOWORD(wp) == IDCANCEL) {
                        st->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    break;
                }
                case WM_CLOSE:
                    if (st) st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        struct TomlDlgState {
            std::wstring content;
            HFONT mono = nullptr;
            HFONT ui = nullptr;
            HWND edit = nullptr;
            HWND btn_copy = nullptr;
            HWND btn_close = nullptr;
            bool done = false;
        };

        LRESULT CALLBACK toml_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
            auto* st = reinterpret_cast<TomlDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
                case WM_CREATE: {
                    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                    st = static_cast<TomlDlgState*>(cs->lpCreateParams);
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
                    st->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st->content.c_str(),
                                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
                                               ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                                               10, 10, 560, 380, hwnd, reinterpret_cast<HMENU>(101), cs->hInstance, nullptr);
                    SendMessageW(st->edit, WM_SETFONT, reinterpret_cast<WPARAM>(st->mono), FALSE);
                    const std::wstring cp = tr(IDS_BTN_COPY);
                    const std::wstring cl = tr(IDS_DLG_OK);
                    st->btn_copy = CreateWindowExW(0, L"BUTTON", cp.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                                   406, 398, 80, 24, hwnd, reinterpret_cast<HMENU>(102), cs->hInstance, nullptr);
                    st->btn_close = CreateWindowExW(0, L"BUTTON", cl.c_str(),
                                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                                    492, 398, 78, 24, hwnd, reinterpret_cast<HMENU>(IDOK), cs->hInstance, nullptr);
                    SendMessageW(st->btn_copy, WM_SETFONT, reinterpret_cast<WPARAM>(st->ui), FALSE);
                    SendMessageW(st->btn_close, WM_SETFONT, reinterpret_cast<WPARAM>(st->ui), FALSE);
                    return 0;
                }
                case WM_SIZE: {
                    if (st && st->edit) {
                        const int w = LOWORD(lp);
                        const int h = HIWORD(lp);
                        MoveWindow(st->edit, 10, 10, std::max(100, w - 20), std::max(80, h - 54), TRUE);
                        MoveWindow(st->btn_copy, w - 178, h - 34, 80, 24, TRUE);
                        MoveWindow(st->btn_close, w - 90, h - 34, 80, 24, TRUE);
                    }
                    return 0;
                }
                case WM_COMMAND:
                    if (LOWORD(wp) == 102 && st) {
                        copy_text_to_clipboard(hwnd, st->content);
                        return 0;
                    }
                    if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
                        if (st) st->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    break;
                case WM_CLOSE:
                    if (st) st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        LRESULT CALLBACK page_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
            auto* app = reinterpret_cast<RepoApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (msg == WM_CREATE) {
                auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                return 0;
            }
            if (!app) return DefWindowProcW(hwnd, msg, wp, lp);

            if (msg == WM_COMMAND) {
                if (hwnd == app->page_packages) {
                    handle_packages_command(*app, LOWORD(wp), HIWORD(wp), reinterpret_cast<HWND>(lp));
                    return 0;
                }
                if (hwnd == app->page_inspector) {
                    handle_inspector_command(*app, LOWORD(wp), HIWORD(wp));
                    return 0;
                }
                if (hwnd == app->page_repository) {
                    handle_repository_command(*app, LOWORD(wp), HIWORD(wp));
                    return 0;
                }
            }
            if (msg == WM_MEASUREITEM && hwnd == app->page_packages) {
                auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
                if (mis && mis->CtlID == IDC_DEP_CMB_MIN_OCA) {
                    mis->itemHeight = 18;
                    return TRUE;
                }
            }
            if (msg == WM_DRAWITEM && hwnd == app->page_packages) {
                auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
                if (dis && dis->CtlID == IDC_DEP_CMB_MIN_OCA) {
                    const bool selected = (dis->itemState & ODS_SELECTED) != 0;
                    const COLORREF bg = GetSysColor(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW);
                    HBRUSH br = CreateSolidBrush(bg);
                    FillRect(dis->hDC, &dis->rcItem, br);
                    DeleteObject(br);
                    if (static_cast<int>(dis->itemID) >= 0) {
                        wchar_t text[256]{};
                        SendMessageW(dis->hwndItem, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(text));
                        const LRESULT tag = SendMessageW(dis->hwndItem, CB_GETITEMDATA, dis->itemID, 0);
                        COLORREF fg = GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT);
                        if (!selected) {
                            if (tag == 2) fg = RGB(0, 128, 0);
                            else if (tag == 3) fg = RGB(0, 88, 200);
                            else if (tag == 1) fg = GetSysColor(COLOR_GRAYTEXT);
                        }
                        const int saved = SaveDC(dis->hDC);
                        SelectObject(dis->hDC, app->font);
                        SetBkMode(dis->hDC, TRANSPARENT);
                        SetTextColor(dis->hDC, fg);
                        RECT trc = dis->rcItem;
                        trc.left += 4;
                        trc.right -= 4;
                        DrawTextW(dis->hDC, text, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                        RestoreDC(dis->hDC, saved);
                    }
                    if (dis->itemState & ODS_FOCUS) DrawFocusRect(dis->hDC, &dis->rcItem);
                    return TRUE;
                }
            }
            if (msg == WM_NOTIFY) {
                auto* nm = reinterpret_cast<NMHDR*>(lp);
                if (hwnd == app->page_packages) return handle_packages_notify(*app, nm);
                if (hwnd == app->page_repository) return handle_repository_notify(*app, nm);
            }
            if (msg == WM_SETCURSOR && hwnd == app->page_packages && LOWORD(lp) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                if (pt.x >= app->splitter_x - 3 && pt.x <= app->splitter_x + 9 &&
                    pt.y >= app->splitter_top && pt.y <= app->splitter_bot) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
            }
            if (msg == WM_LBUTTONDOWN && hwnd == app->page_packages) {
                const int mx = static_cast<short>(LOWORD(lp));
                const int my = static_cast<short>(HIWORD(lp));
                if (mx >= app->splitter_x - 3 && mx <= app->splitter_x + 9 &&
                    my >= app->splitter_top && my <= app->splitter_bot) {
                    app->dragging_splitter = true;
                    SetCapture(hwnd);
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return 0;
                }
            }
            if (msg == WM_MOUSEMOVE && hwnd == app->page_packages && app->dragging_splitter) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int mx = static_cast<short>(LOWORD(lp));
                const int max_w = std::max(160, static_cast<int>(rc.right) - 380);
                const int next_w = std::clamp(mx - 8, 150, max_w);
                if (next_w != app->settings.tree_width) {
                    app->settings.tree_width = next_w;
                    layout_packages_tab(*app, rc.right, rc.bottom);
                    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
                }
                return 0;
            }
            if (msg == WM_LBUTTONUP && hwnd == app->page_packages && app->dragging_splitter) {
                app->dragging_splitter = false;
                ReleaseCapture();
                app->save_settings();
                return 0;
            }
            if (msg == WM_CAPTURECHANGED && app->dragging_splitter) {
                app->dragging_splitter = false;
                return 0;
            }
            if (msg == WM_PAINT && hwnd == app->page_packages) {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                RECT gr{app->splitter_x + 3, app->splitter_top + 4, app->splitter_x + 5, app->splitter_bot - 4};
                DrawEdge(hdc, &gr, EDGE_ETCHED, BF_LEFT);
                EndPaint(hwnd, &ps);
                return 0;
            }
            if (msg == WM_ERASEBKGND) {
                auto* hdc = reinterpret_cast<HDC>(wp);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int saved = SaveDC(hdc);
                exclude_opaque_children(hwnd, hdc);
                FillRect(hdc, &rc, page_bg_brush());
                RestoreDC(hdc, saved);
                return 1;
            }
            if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
                auto* hdc = reinterpret_cast<HDC>(wp);
                auto* ctrl = reinterpret_cast<HWND>(lp);
                const int cid = GetDlgCtrlID(ctrl);
                if (cid == IDC_BLD_LBL_DETECTED) {
                    SetTextColor(hdc, RGB(0, 128, 0));
                } else if (cid == IDC_INSP_LBL_TIP || cid == IDC_OCA_LBL_TGT_HINT || cid == IDC_INSP_LBL_DIM) {
                    SetTextColor(hdc, GetSysColor(COLOR_GRAYTEXT));
                } else if (cid == IDC_BLD_DROP_LBL && app->loaded_source_text.empty()) {
                    SetTextColor(hdc, GetSysColor(COLOR_GRAYTEXT));
                } else {
                    SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
                }
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, page_bg_color());
                return reinterpret_cast<LRESULT>(page_bg_brush());
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
            auto* app = reinterpret_cast<RepoApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
                case WM_CREATE: {
                    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                    app = static_cast<RepoApp*>(cs->lpCreateParams);
                    app->hwnd = hwnd;
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));

                    NONCLIENTMETRICSW ncm{};
                    ncm.cbSize = sizeof(ncm);
                    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
                        app->font = CreateFontIndirectW(&ncm.lfMessageFont);
                        LOGFONTW bf = ncm.lfMessageFont;
                        bf.lfWeight = FW_BOLD;
                        app->font_bold = CreateFontIndirectW(&bf);
                    } else {
                        app->font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
                        app->font_bold = app->font;
                    }
                    app->font_mono = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                                 FIXED_PITCH | FF_MODERN, L"Courier New");

                    app->tab_ctrl = CreateWindowExW(0, WC_TABCONTROLW, L"",
                                                    WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_TABS,
                                                    0, 0, 100, 100, hwnd,
                                                    reinterpret_cast<HMENU>(IDC_MAIN_TAB), app->instance, nullptr);
                    SendMessageW(app->tab_ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(app->font), FALSE);

                    TCITEMW ti{};
                    ti.mask = TCIF_TEXT;
                    std::wstring t0 = tr(IDS_TAB_PACKAGES);
                    std::wstring t1 = tr(IDS_TAB_INSPECTOR);
                    std::wstring t2 = tr(IDS_TAB_REPOSITORY);
                    ti.pszText = t0.data();
                    TabCtrl_InsertItem(app->tab_ctrl, 0, &ti);
                    ti.pszText = t1.data();
                    TabCtrl_InsertItem(app->tab_ctrl, 1, &ti);
                    ti.pszText = t2.data();
                    TabCtrl_InsertItem(app->tab_ctrl, 2, &ti);

                    app->status_bar = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
                                                      WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                                      0, 0, 0, 0, hwnd,
                                                      reinterpret_cast<HMENU>(IDC_STATUS_BAR), app->instance, nullptr);

                    app->page_packages = CreateWindowExW(WS_EX_CONTROLPARENT, kPageClass, L"",
                                                         WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                                         0, 0, 100, 100, hwnd, nullptr, app->instance, app);
                    app->page_inspector = CreateWindowExW(WS_EX_CONTROLPARENT, kPageClass, L"",
                                                          WS_CHILD | WS_CLIPSIBLINGS,
                                                          0, 0, 100, 100, hwnd, nullptr, app->instance, app);
                    app->page_repository = CreateWindowExW(WS_EX_CONTROLPARENT, kPageClass, L"",
                                                           WS_CHILD | WS_CLIPSIBLINGS,
                                                           0, 0, 100, 100, hwnd, nullptr, app->instance, app);

                    create_packages_tab(*app);
                    create_inspector_tab(*app);
                    create_repository_tab(*app);

                    SetWindowPos(app->tab_ctrl, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    SetWindowPos(app->page_packages, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

                    DragAcceptFiles(hwnd, TRUE);
                    app->rebuild_menu();
                    app->update_title();
                    app->update_status_bar();
                    app->layout();
                    return 0;
                }
                case WM_GETMINMAXINFO: {
                    auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
                    mmi->ptMinTrackSize.x = 640;
                    mmi->ptMinTrackSize.y = 460;
                    return 0;
                }
                case WM_SIZE:
                    if (app && wp != SIZE_MINIMIZED) app->layout();
                    return 0;
                case WM_DROPFILES: {
                    if (!app) break;
                    auto* hdrop = reinterpret_cast<HDROP>(wp);
                    POINT pt{};
                    DragQueryPoint(hdrop, &pt);
                    ClientToScreen(hwnd, &pt);
                    wchar_t path_buf[MAX_PATH * 2]{};
                    if (DragQueryFileW(hdrop, 0, path_buf, static_cast<UINT>(std::size(path_buf))) > 0) {
                        const fs::path dropped(path_buf);
                        if (fs::is_directory(dropped) && fs::exists(dropped / "index.toml")) {
                            if (maybe_confirm_unsaved_pkg(*app)) {
                                app->open_repo(dropped);
                            }
                        } else if (dropped.filename() == "index.toml" && fs::is_regular_file(dropped)) {
                            if (maybe_confirm_unsaved_pkg(*app)) {
                                app->open_repo(dropped.parent_path());
                            }
                        } else if (app->active_tab == 1) {
                            start_inspect_path(*app, dropped);
                        } else if (app->active_tab == 0) {
                            handle_packages_drop(*app, dropped, pt);
                        } else {
                            app->switch_tab(1);
                            start_inspect_path(*app, dropped);
                        }
                    }
                    DragFinish(hdrop);
                    return 0;
                }
                case WM_NOTIFY: {
                    if (!app) break;
                    auto* nm = reinterpret_cast<NMHDR*>(lp);
                    if (nm->idFrom == IDC_MAIN_TAB && nm->code == TCN_SELCHANGE) {
                        app->switch_tab(TabCtrl_GetCurSel(app->tab_ctrl));
                        return 0;
                    }
                    break;
                }
                case WM_COMMAND: {
                    if (!app) break;
                    const WORD id = LOWORD(wp);
                    if (id == IDM_FILE_NEW) {
                        if (!maybe_confirm_unsaved_pkg(*app)) return 0;
                        fs::path dir;
                        if (!browse_folder_dialog(hwnd, tr(IDS_DLG_NEW_REPO_TITLE), dir)) return 0;
                        std::wstring rname = L"My Repository";
                        std::wstring rauth = L"maintainer";
                        if (prompt_two_fields_dialog(hwnd, tr(IDS_DLG_NEW_REPO_TITLE), tr(IDS_LBL_NAME),
                                                     tr(IDS_LBL_AUTHOR), rname, rauth)) {
                            app->init_new_repo(dir, wide_to_utf8(rname), wide_to_utf8(rauth));
                        }
                        return 0;
                    }
                    if (id == IDM_FILE_OPEN) {
                        if (!maybe_confirm_unsaved_pkg(*app)) return 0;
                        fs::path dir;
                        if (browse_folder_dialog(hwnd, tr(IDS_MSG_OPEN_REPO_HINT), dir)) {
                            app->open_repo(dir);
                        }
                        return 0;
                    }
                    if (id >= IDM_FILE_RECENT_BASE && id < IDM_FILE_RECENT_BASE + 10) {
                        const size_t idx = static_cast<size_t>(id - IDM_FILE_RECENT_BASE);
                        if (idx < app->settings.recent_repos.size() && maybe_confirm_unsaved_pkg(*app)) {
                            app->open_repo(fs::path(app->settings.recent_repos[idx]));
                        }
                        return 0;
                    }
                    if (id == IDM_FILE_SAVE) {
                        save_current_package(*app);
                        return 0;
                    }
                    if (id == IDM_FILE_REINDEX) {
                        if (!app->repo_loaded) {
                            MessageBoxW(hwnd, tr(IDS_MSG_NO_REPO_OPEN).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONINFORMATION);
                            return 0;
                        }
                        app->reindex_repo(true);
                        refresh_repository_view(*app);
                        refresh_packages_tree(*app);
                        app->update_title();
                        app->update_status_bar(tr_fmt(IDS_SB_REINDEXED, {std::to_wstring(app->index.revision)}));
                        return 0;
                    }
                    if (id == IDM_FILE_EXIT) {
                        SendMessageW(hwnd, WM_CLOSE, 0, 0);
                        return 0;
                    }
                    if (id == IDM_ACT_ADD_CAT) {
                        app->switch_tab(0);
                        handle_packages_command(*app, IDC_PKG_BTN_ADD_CAT, BN_CLICKED, nullptr);
                        return 0;
                    }
                    if (id == IDM_ACT_ADD_PKG) {
                        app->switch_tab(0);
                        handle_packages_command(*app, IDC_PKG_BTN_ADD_PKG, BN_CLICKED, nullptr);
                        return 0;
                    }
                    if (id == IDM_ACT_DUP_PKG) {
                        if (app->repo_loaded && app->has_edit_pkg && !app->sel_cat_id.empty()) {
                            std::wstring new_id = utf8_to_wide(app->edit_pkg.id + "-copy");
                            if (prompt_one_field_dialog(hwnd, tr(IDS_MENU_ACT_DUP_PKG), tr(IDS_LBL_ID), new_id)) {
                                const std::string uid = trim_copy(wide_to_utf8(new_id));
                                if (!is_valid_id(uid)) {
                                    MessageBoxW(hwnd, tr(IDS_MSG_INVALID_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
                                    return 0;
                                }
                                const int cidx = app->find_category_index(app->sel_cat_id);
                                if (cidx >= 0) {
                                    if (app->find_package(app->sel_cat_id, uid)) {
                                        MessageBoxW(hwnd, tr(IDS_MSG_DUP_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
                                        return 0;
                                    }
                                    model::Package dup = app->edit_pkg;
                                    dup.id = uid;
                                    app->categories[static_cast<size_t>(cidx)].packages.push_back(std::move(dup));
                                    app->save_category_and_reindex(static_cast<size_t>(cidx));
                                    refresh_packages_tree(*app);
                                    refresh_repository_view(*app);
                                    load_package_into_editor(*app, app->sel_cat_id, uid);
                                }
                            }
                        }
                        return 0;
                    }
                    if (id == IDM_ACT_DEL) {
                        app->switch_tab(0);
                        handle_packages_command(*app, IDC_PKG_BTN_DEL, BN_CLICKED, nullptr);
                        return 0;
                    }
                    if (id == IDM_ACT_FETCH_URL) {
                        app->switch_tab(0);
                        start_fetch_url(*app);
                        return 0;
                    }
                    if (id == IDM_ACT_VERIFY_URLS) {
                        app->switch_tab(2);
                        start_verify_urls(*app);
                        return 0;
                    }
                    if (id == IDM_OPT_AUTO_ICON) {
                        app->settings.auto_extract_icon = !app->settings.auto_extract_icon;
                        app->save_settings();
                        app->rebuild_menu();
                        return 0;
                    }
                    if (id == IDM_OPT_LANG_AUTO) {
                        app->settings.language = 0;
                        set_language(0);
                        app->save_settings();
                        app->refresh_all_texts();
                        return 0;
                    }
                    if (id >= IDM_OPT_LANG_BASE && id < IDM_OPT_LANG_BASE + 16) {
                        const auto langs = available_languages();
                        const size_t idx = static_cast<size_t>(id - IDM_OPT_LANG_BASE);
                        if (idx < langs.size()) {
                            app->settings.language = langs[idx].id;
                            set_language(langs[idx].id);
                            app->save_settings();
                            app->refresh_all_texts();
                        }
                        return 0;
                    }
                    if (id == IDM_HELP_CLI) {
                        MessageBoxW(hwnd, tr(IDS_MSG_CLI_HELP).c_str(), tr(IDS_MENU_HELP_CLI).c_str(), MB_ICONINFORMATION);
                        return 0;
                    }
                    if (id == IDM_HELP_ABOUT) {
                        MessageBoxW(hwnd, tr(IDS_ABOUT_TEXT).c_str(), tr(IDS_ABOUT_TITLE).c_str(), MB_ICONINFORMATION);
                        return 0;
                    }
                    break;
                }
                case WM_APP_FETCH_PROGRESS:
                case WM_APP_FETCH_DONE:
                case WM_APP_OCA_LATEST_DONE:
                    if (app) handle_packages_async(*app, msg, wp, lp);
                    return 0;
                case WM_APP_INSPECT_DONE:
                    if (app) handle_inspector_async(*app, msg, wp, lp);
                    return 0;
                case WM_APP_VERIFY_ROW:
                case WM_APP_VERIFY_DONE:
                    if (app) handle_repository_async(*app, msg, wp, lp);
                    return 0;
                case WM_CLOSE:
                    if (app && !maybe_confirm_unsaved_pkg(*app)) return 0;
                    DestroyWindow(hwnd);
                    return 0;
                case WM_DESTROY:
                    if (app) {
                        app->fetch_cancel.store(true);
                        app->oca_latest_cancel.store(true);
                        app->verify_cancel.store(true);
                        if (app->fetch_thread.joinable()) app->fetch_thread.join();
                        if (app->oca_latest_thread.joinable()) app->oca_latest_thread.join();
                        if (app->insp_thread.joinable()) app->insp_thread.join();
                        if (app->verify_thread.joinable()) app->verify_thread.join();
                        if (app->pkg_icon_bmp) DeleteObject(app->pkg_icon_bmp);
                        if (app->ss_preview_bmp) DeleteObject(app->ss_preview_bmp);
                        if (app->insp_icon_bmp) DeleteObject(app->insp_icon_bmp);
                        if (app->tree_icons) ImageList_Destroy(app->tree_icons);
                        if (app->font_mono) DeleteObject(app->font_mono);
                        if (app->font_bold && app->font_bold != app->font) DeleteObject(app->font_bold);
                        if (app->font) DeleteObject(app->font);
                    }
                    PostQuitMessage(0);
                    return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

    } // namespace

    HBITMAP create_checker_dib(const icon_extract::RgbaBitmap& bmp, int dst_w, int dst_h, bool checkerboard,
                               COLORREF bg_color) {
        if (bmp.width <= 0 || bmp.height <= 0 || bmp.pixels.empty() || dst_w <= 0 || dst_h <= 0) return nullptr;

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = dst_w;
        bmi.bmiHeader.biHeight = -dst_h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HDC hdc = GetDC(nullptr);
        HBITMAP hbm = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, hdc);
        if (!hbm || !bits) return nullptr;

        auto* dst = static_cast<uint8_t*>(bits);
        const double sx = static_cast<double>(dst_w) / static_cast<double>(bmp.width);
        const double sy = static_cast<double>(dst_h) / static_cast<double>(bmp.height);
        const double scale = std::min(sx, sy);
        const int draw_w = std::max(1, static_cast<int>(std::lround(bmp.width * scale)));
        const int draw_h = std::max(1, static_cast<int>(std::lround(bmp.height * scale)));
        const int ox = (dst_w - draw_w) / 2;
        const int oy = (dst_h - draw_h) / 2;

        const uint8_t bgr = GetRValue(bg_color);
        const uint8_t bgg = GetGValue(bg_color);
        const uint8_t bgb = GetBValue(bg_color);

        for (int y = 0; y < dst_h; ++y) {
            for (int x = 0; x < dst_w; ++x) {
                uint8_t br = bgr, bg = bgg, bb = bgb;
                if (checkerboard) {
                    const bool light = (((x / 8) + (y / 8)) & 1) == 0;
                    br = bg = bb = light ? 226u : 190u;
                }
                uint8_t fr = br, fg = bg, fb = bb;
                if (x >= ox && x < ox + draw_w && y >= oy && y < oy + draw_h) {
                    const int src_x = std::clamp(static_cast<int>((x - ox) / scale), 0, bmp.width - 1);
                    const int src_y = std::clamp(static_cast<int>((y - oy) / scale), 0, bmp.height - 1);
                    const size_t si = (static_cast<size_t>(src_y) * static_cast<size_t>(bmp.width) +
                                       static_cast<size_t>(src_x)) * 4u;
                    const uint32_t a = bmp.pixels[si + 3];
                    const uint32_t inv = 255u - a;
                    fr = static_cast<uint8_t>((bmp.pixels[si + 0] * a + br * inv + 127u) / 255u);
                    fg = static_cast<uint8_t>((bmp.pixels[si + 1] * a + bg * inv + 127u) / 255u);
                    fb = static_cast<uint8_t>((bmp.pixels[si + 2] * a + bb * inv + 127u) / 255u);
                }
                const size_t di = (static_cast<size_t>(y) * static_cast<size_t>(dst_w) + static_cast<size_t>(x)) * 4u;
                dst[di + 0] = fb;
                dst[di + 1] = fg;
                dst[di + 2] = fr;
                dst[di + 3] = 255;
            }
        }
        return hbm;
    }

    HICON create_hicon_from_rgba(const icon_extract::RgbaBitmap& bmp, int size) {
        HBITMAP color = create_checker_dib(bmp, size, size, false, GetSysColor(COLOR_WINDOW));
        if (!color) return nullptr;
        HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
        ICONINFO ii{};
        ii.fIcon = TRUE;
        ii.hbmColor = color;
        ii.hbmMask = mask;
        HICON hico = CreateIconIndirect(&ii);
        DeleteObject(color);
        DeleteObject(mask);
        return hico;
    }

    std::wstring format_bytes_human(int64_t bytes) {
        if (bytes < 0) return L"-";
        wchar_t buf[64]{};
        if (bytes >= 1024ll * 1024ll) {
            std::swprintf(buf, 64, L"%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        } else if (bytes >= 1024ll) {
            std::swprintf(buf, 64, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
        } else {
            std::swprintf(buf, 64, L"%lld B", static_cast<long long>(bytes));
        }
        return buf;
    }

    std::wstring cpu_human_name(model::CpuLevel cpu) {
        switch (cpu) {
            case model::CpuLevel::Auto:     return L"Auto";
            case model::CpuLevel::I586:     return L"Pentium (i586)";
            case model::CpuLevel::Pentium2: return L"Pentium II";
            case model::CpuLevel::Mmx:      return L"MMX";
            case model::CpuLevel::Sse:      return L"SSE";
            case model::CpuLevel::Sse2:     return L"SSE2";
            case model::CpuLevel::Sse3:     return L"SSE3";
            case model::CpuLevel::Ssse3:    return L"SSSE3";
            case model::CpuLevel::Sse4_1:   return L"SSE 4.1";
            case model::CpuLevel::Sse4_2:   return L"SSE 4.2";
            case model::CpuLevel::Avx:      return L"AVX";
            case model::CpuLevel::Avx2:     return L"AVX2";
        }
        return L"Auto";
    }

    std::string trim_copy(std::string_view s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
        return std::string(s);
    }

    bool is_valid_id(std::string_view id) {
        if (id.empty()) return false;
        for (char c : id) {
            const bool ok = std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_';
            if (!ok) return false;
        }
        return true;
    }

    std::vector<std::string> split_csv(std::string_view raw) {
        std::vector<std::string> out;
        size_t pos = 0;
        while (pos <= raw.size()) {
            const size_t comma = raw.find(',', pos);
            std::string item = trim_copy(comma == std::string_view::npos ? raw.substr(pos) : raw.substr(pos, comma - pos));
            if (!item.empty()) out.push_back(std::move(item));
            if (comma == std::string_view::npos) break;
            pos = comma + 1;
        }
        return out;
    }

    std::string join_csv(const std::vector<std::string>& items) {
        std::string out;
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) out += ", ";
            out += items[i];
        }
        return out;
    }

    std::string deps_to_csv(const std::vector<model::DepSpec>& deps) {
        std::string out;
        for (size_t i = 0; i < deps.size(); ++i) {
            if (i > 0) out += ", ";
            out += deps[i].id;
            if (!deps[i].constraint.empty()) {
                out += " ";
                out += deps[i].constraint;
            }
        }
        return out;
    }

    std::vector<model::DepSpec> csv_to_deps(std::string_view raw) {
        std::vector<model::DepSpec> out;
        for (const auto& s : split_csv(raw)) {
            out.push_back(version::parse_dep_spec(s));
        }
        return out;
    }

    void copy_text_to_clipboard(HWND owner, const std::wstring& text) {
        if (!OpenClipboard(owner)) return;
        EmptyClipboard();
        const size_t bytes = (text.size() + 1u) * sizeof(wchar_t);
        HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hmem) {
            void* ptr = GlobalLock(hmem);
            if (ptr) {
                std::memcpy(ptr, text.c_str(), bytes);
                GlobalUnlock(hmem);
                SetClipboardData(CF_UNICODETEXT, hmem);
            } else {
                GlobalFree(hmem);
            }
        }
        CloseClipboard();
    }

    bool browse_folder_dialog(HWND owner, const std::wstring& title, std::filesystem::path& out) {
        BROWSEINFOW bi{};
        bi.hwndOwner = owner;
        bi.lpszTitle = title.c_str();
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
        if (!pidl) return false;
        wchar_t buf[MAX_PATH * 2]{};
        const bool ok = SHGetPathFromIDListW(pidl, buf) != FALSE;
        CoTaskMemFree(pidl);
        if (ok) out = fs::path(buf);
        return ok;
    }

    bool open_file_dialog(HWND owner, const wchar_t* filter, std::filesystem::path& out) {
        wchar_t buf[MAX_PATH * 2]{};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = owner;
        ofn.lpstrFilter = filter;
        ofn.lpstrFile = buf;
        ofn.nMaxFile = static_cast<DWORD>(std::size(buf));
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
        if (!GetOpenFileNameW(&ofn)) return false;
        out = fs::path(buf);
        return true;
    }

    bool save_file_dialog(HWND owner, const wchar_t* filter, const wchar_t* def_ext, const std::wstring& def_name,
                          std::filesystem::path& out) {
        wchar_t buf[MAX_PATH * 2]{};
        wcsncpy(buf, def_name.c_str(), std::size(buf) - 1);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = owner;
        ofn.lpstrFilter = filter;
        ofn.lpstrDefExt = def_ext;
        ofn.lpstrFile = buf;
        ofn.nMaxFile = static_cast<DWORD>(std::size(buf));
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (!GetSaveFileNameW(&ofn)) return false;
        out = fs::path(buf);
        return true;
    }

    bool prompt_two_fields_dialog(HWND owner, const std::wstring& title, const std::wstring& lbl1,
                                  const std::wstring& lbl2, std::wstring& val1, std::wstring& val2,
                                  bool second_optional) {
        PromptState st;
        st.two_fields = true;
        st.second_optional = second_optional;
        st.lbl1 = lbl1;
        st.lbl2 = lbl2;
        st.val1 = val1;
        st.val2 = val2;
        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        st.font = SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)
            ? CreateFontIndirectW(&ncm.lfMessageFont)
            : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

        RECT rc{};
        GetWindowRect(owner, &rc);
        const int dw = 368, dh = 196;
        const int x = rc.left + (rc.right - rc.left - dw) / 2;
        const int y = rc.top + (rc.bottom - rc.top - dh) / 2;

        EnableWindow(owner, FALSE);
        HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, kPromptClass, title.c_str(),
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                   x, y, dw, dh, owner, nullptr, GetModuleHandleW(nullptr), &st);
        MSG m{};
        while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(dlg, &m)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
        if (st.font && st.font != GetStockObject(DEFAULT_GUI_FONT)) DeleteObject(st.font);
        if (st.accepted) {
            val1 = st.val1;
            val2 = st.val2;
        }
        return st.accepted;
    }

    bool prompt_one_field_dialog(HWND owner, const std::wstring& title, const std::wstring& lbl, std::wstring& val) {
        PromptState st;
        st.two_fields = false;
        st.lbl1 = lbl;
        st.val1 = val;
        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        st.font = SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)
            ? CreateFontIndirectW(&ncm.lfMessageFont)
            : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

        RECT rc{};
        GetWindowRect(owner, &rc);
        const int dw = 368, dh = 142;
        const int x = rc.left + (rc.right - rc.left - dw) / 2;
        const int y = rc.top + (rc.bottom - rc.top - dh) / 2;

        EnableWindow(owner, FALSE);
        HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, kPromptClass, title.c_str(),
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                   x, y, dw, dh, owner, nullptr, GetModuleHandleW(nullptr), &st);
        MSG m{};
        while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(dlg, &m)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
        if (st.font && st.font != GetStockObject(DEFAULT_GUI_FONT)) DeleteObject(st.font);
        if (st.accepted) val = st.val1;
        return st.accepted;
    }

    bool prompt_dep_dialog(HWND owner, const std::vector<std::string>& known_ids, model::DepSpec& spec) {
        DepDlgState st;
        st.known_ids = known_ids;
        st.spec = spec;
        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        st.font = SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)
            ? CreateFontIndirectW(&ncm.lfMessageFont)
            : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

        RECT rc{};
        GetWindowRect(owner, &rc);
        const int dw = 368, dh = 192;
        const int x = rc.left + (rc.right - rc.left - dw) / 2;
        const int y = rc.top + (rc.bottom - rc.top - dh) / 2;

        EnableWindow(owner, FALSE);
        HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, kDepDlgClass, tr(IDS_DLG_DEP_TITLE).c_str(),
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                   x, y, dw, dh, owner, nullptr, GetModuleHandleW(nullptr), &st);
        MSG m{};
        while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(dlg, &m)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
        if (st.font && st.font != GetStockObject(DEFAULT_GUI_FONT)) DeleteObject(st.font);
        if (st.accepted) spec = st.spec;
        return st.accepted;
    }

    void show_toml_preview_dialog(HWND owner, const std::wstring& title, const std::string& text) {
        std::string crlf;
        crlf.reserve(text.size() + 64);
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r')) crlf.push_back('\r');
            crlf.push_back(text[i]);
        }

        TomlDlgState st;
        st.content = utf8_to_wide(crlf);
        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        st.ui = SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)
            ? CreateFontIndirectW(&ncm.lfMessageFont)
            : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        st.mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                              FIXED_PITCH | FF_MODERN, L"Courier New");

        RECT rc{};
        GetWindowRect(owner, &rc);
        const int dw = 600, dh = 468;
        const int x = rc.left + (rc.right - rc.left - dw) / 2;
        const int y = rc.top + (rc.bottom - rc.top - dh) / 2;

        EnableWindow(owner, FALSE);
        HWND dlg = CreateWindowExW(0, kTomlClass, title.c_str(),
                                   WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                   x, y, dw, dh, owner, nullptr, GetModuleHandleW(nullptr), &st);
        MSG m{};
        while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(dlg, &m)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
        if (st.mono) DeleteObject(st.mono);
        if (st.ui && st.ui != GetStockObject(DEFAULT_GUI_FONT)) DeleteObject(st.ui);
    }

    void RepoApp::load_settings() {
        wchar_t exe_buf[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
        ini_path = fs::path(exe_buf).parent_path() / "ocapps-repo.ini";
        const std::wstring ini = ini_path.wstring();

        settings.language = static_cast<LANGID>(GetPrivateProfileIntW(L"General", L"Language", 0, ini.c_str()));
        settings.auto_extract_icon = GetPrivateProfileIntW(L"General", L"AutoExtractIcon", 1, ini.c_str()) != 0;
        settings.tree_width = std::clamp<int>(
            static_cast<int>(GetPrivateProfileIntW(L"General", L"TreeWidth", 240, ini.c_str())), 150, 480);
        settings.recent_repos.clear();
        for (int i = 0; i < 5; ++i) {
            const std::wstring key = L"Path" + std::to_wstring(i);
            wchar_t val[MAX_PATH * 2]{};
            GetPrivateProfileStringW(L"Recent", key.c_str(), L"", val, static_cast<DWORD>(std::size(val)), ini.c_str());
            if (val[0]) settings.recent_repos.emplace_back(val);
        }
    }

    void RepoApp::save_settings() {
        if (ini_path.empty()) return;
        const std::wstring ini = ini_path.wstring();
        WritePrivateProfileStringW(L"General", L"Language", std::to_wstring(settings.language).c_str(), ini.c_str());
        WritePrivateProfileStringW(L"General", L"AutoExtractIcon", settings.auto_extract_icon ? L"1" : L"0", ini.c_str());
        WritePrivateProfileStringW(L"General", L"TreeWidth", std::to_wstring(settings.tree_width).c_str(), ini.c_str());
        for (int i = 0; i < 5; ++i) {
            const std::wstring key = L"Path" + std::to_wstring(i);
            const wchar_t* v = (static_cast<size_t>(i) < settings.recent_repos.size())
                ? settings.recent_repos[static_cast<size_t>(i)].c_str()
                : L"";
            WritePrivateProfileStringW(L"Recent", key.c_str(), v, ini.c_str());
        }
    }

    void RepoApp::add_recent_repo(const fs::path& dir) {
        const std::wstring wdir = dir.wstring();
        settings.recent_repos.erase(std::remove(settings.recent_repos.begin(), settings.recent_repos.end(), wdir),
                                    settings.recent_repos.end());
        settings.recent_repos.insert(settings.recent_repos.begin(), wdir);
        if (settings.recent_repos.size() > 5) settings.recent_repos.resize(5);
        save_settings();
        rebuild_menu();
    }

    bool RepoApp::open_repo(const fs::path& dir) {
        std::error_code abs_ec;
        const fs::path abs_dir = fs::absolute(dir, abs_ec);
        const fs::path target_dir = abs_ec ? dir : abs_dir;
        const fs::path index_path = target_dir / "index.toml";
        if (!fs::exists(index_path)) {
            MessageBoxW(hwnd, tr(IDS_MSG_OPEN_REPO_HINT).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
            return false;
        }
        try {
            model::RepoIndex idx = parser::parse_index_file(index_path);
            std::vector<model::Category> cats;
            for (const auto& ref : idx.categories) {
                const fs::path cp = target_dir / ref.file;
                if (fs::exists(cp)) {
                    cats.push_back(parser::parse_category_file(ref.id, cp));
                } else {
                    model::Category empty_cat;
                    empty_cat.id = ref.id;
                    empty_cat.name = ref.id;
                    cats.push_back(std::move(empty_cat));
                }
            }
            repo_dir = target_dir;
            index = std::move(idx);
            categories = std::move(cats);
            repo_loaded = true;
            sel_cat_id.clear();
            sel_pkg_id.clear();
            has_edit_pkg = false;
            pkg_dirty = false;
            verify_rows.clear();
            add_recent_repo(target_dir);
            refresh_packages_tree(*this);
            refresh_repository_view(*this);
            update_title();
            update_status_bar(tr(IDS_SB_READY));
            return true;
        } catch (const std::exception& e) {
            MessageBoxW(hwnd, utf8_to_wide(e.what()).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONERROR);
            return false;
        }
    }

    bool RepoApp::init_new_repo(const fs::path& dir, const std::string& name, const std::string& author) {
        try {
            fs::create_directories(dir);
            model::RepoIndex idx;
            idx.name = name.empty() ? "Repository" : name;
            idx.author = author.empty() ? "maintainer" : author;
            idx.revision = 1;
            idx.updated_at = utils::utc_now_iso8601();
            parser::write_file_atomic(dir / "index.toml", parser::serialize_index(idx));
            return open_repo(dir);
        } catch (const std::exception& e) {
            MessageBoxW(hwnd, utf8_to_wide(e.what()).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONERROR);
            return false;
        }
    }

    bool RepoApp::reindex_repo(bool force_bump) {
        if (!repo_loaded) return false;
        const std::string now = utils::utc_now_iso8601();
        bool changed = force_bump;
        for (auto& ref : index.categories) {
            const fs::path cp = repo_dir / ref.file;
            if (!fs::exists(cp)) continue;
            const std::string sha = net::sha256_file(cp);
            if (sha != ref.sha256) {
                ref.sha256 = sha;
                ref.updated_at = now;
                changed = true;
            }
        }
        if (changed) {
            index.revision = std::max<int64_t>(1, index.revision + 1);
            index.updated_at = now;
            parser::write_file_atomic(repo_dir / "index.toml", parser::serialize_index(index));
        }
        return changed;
    }

    bool RepoApp::save_category_and_reindex(size_t cat_idx) {
        if (!repo_loaded || cat_idx >= categories.size() || cat_idx >= index.categories.size()) return false;
        const std::string now = utils::utc_now_iso8601();
        categories[cat_idx].updated_at = now;
        const fs::path cp = repo_dir / index.categories[cat_idx].file;
        parser::write_file_atomic(cp, parser::serialize_category(categories[cat_idx]));
        reindex_repo(true);
        return true;
    }

    int RepoApp::find_category_index(const std::string& cat_id) const {
        for (size_t i = 0; i < categories.size(); ++i) {
            if (categories[i].id == cat_id) return static_cast<int>(i);
        }
        return -1;
    }

    model::Category* RepoApp::find_category(const std::string& cat_id) {
        const int idx = find_category_index(cat_id);
        return idx >= 0 ? &categories[static_cast<size_t>(idx)] : nullptr;
    }

    model::Package* RepoApp::find_package(const std::string& cat_id, const std::string& pkg_id) {
        auto* cat = find_category(cat_id);
        if (!cat) return nullptr;
        for (auto& p : cat->packages) {
            if (p.id == pkg_id) return &p;
        }
        return nullptr;
    }

    void RepoApp::rebuild_menu() {
        HMENU bar = CreateMenu();

        HMENU m_file = CreatePopupMenu();
        AppendMenuW(m_file, MF_STRING, IDM_FILE_NEW, tr(IDS_MENU_FILE_NEW).c_str());
        AppendMenuW(m_file, MF_STRING, IDM_FILE_OPEN, tr(IDS_MENU_FILE_OPEN).c_str());

        HMENU m_recent = CreatePopupMenu();
        if (settings.recent_repos.empty()) {
            AppendMenuW(m_recent, MF_STRING | MF_GRAYED, 0, tr(IDS_MENU_RECENT_EMPTY).c_str());
        } else {
            for (size_t i = 0; i < settings.recent_repos.size(); ++i) {
                AppendMenuW(m_recent, MF_STRING, IDM_FILE_RECENT_BASE + static_cast<UINT>(i),
                            settings.recent_repos[i].c_str());
            }
        }
        AppendMenuW(m_file, MF_POPUP, reinterpret_cast<UINT_PTR>(m_recent), tr(IDS_MENU_FILE_RECENT).c_str());
        AppendMenuW(m_file, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m_file, MF_STRING, IDM_FILE_SAVE, tr(IDS_MENU_FILE_SAVE).c_str());
        AppendMenuW(m_file, MF_STRING, IDM_FILE_REINDEX, tr(IDS_MENU_FILE_REINDEX).c_str());
        AppendMenuW(m_file, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m_file, MF_STRING, IDM_FILE_EXIT, tr(IDS_MENU_FILE_EXIT).c_str());

        HMENU m_act = CreatePopupMenu();
        AppendMenuW(m_act, MF_STRING, IDM_ACT_ADD_CAT, tr(IDS_MENU_ACT_ADD_CAT).c_str());
        AppendMenuW(m_act, MF_STRING, IDM_ACT_ADD_PKG, tr(IDS_MENU_ACT_ADD_PKG).c_str());
        AppendMenuW(m_act, MF_STRING, IDM_ACT_DUP_PKG, tr(IDS_MENU_ACT_DUP_PKG).c_str());
        AppendMenuW(m_act, MF_STRING, IDM_ACT_DEL, tr(IDS_MENU_ACT_DEL).c_str());
        AppendMenuW(m_act, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m_act, MF_STRING, IDM_ACT_FETCH_URL, tr(IDS_MENU_ACT_FETCH_URL).c_str());
        AppendMenuW(m_act, MF_STRING, IDM_ACT_VERIFY_URLS, tr(IDS_MENU_ACT_VERIFY_URLS).c_str());

        HMENU m_opt = CreatePopupMenu();
        AppendMenuW(m_opt, MF_STRING | (settings.auto_extract_icon ? MF_CHECKED : 0),
                    IDM_OPT_AUTO_ICON, tr(IDS_MENU_OPT_AUTO_ICON).c_str());
        HMENU m_lang = CreatePopupMenu();
        AppendMenuW(m_lang, MF_STRING | (settings.language == 0 ? MF_CHECKED : 0),
                    IDM_OPT_LANG_AUTO, tr(IDS_LANG_AUTO).c_str());
        const auto langs = available_languages();
        for (size_t i = 0; i < langs.size(); ++i) {
            AppendMenuW(m_lang, MF_STRING | (settings.language == langs[i].id ? MF_CHECKED : 0),
                        IDM_OPT_LANG_BASE + static_cast<UINT>(i), langs[i].name.c_str());
        }
        AppendMenuW(m_opt, MF_POPUP, reinterpret_cast<UINT_PTR>(m_lang), tr(IDS_MENU_OPT_LANG).c_str());

        HMENU m_help = CreatePopupMenu();
        AppendMenuW(m_help, MF_STRING, IDM_HELP_CLI, tr(IDS_MENU_HELP_CLI).c_str());
        AppendMenuW(m_help, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m_help, MF_STRING, IDM_HELP_ABOUT, tr(IDS_MENU_HELP_ABOUT).c_str());

        AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_file), tr(IDS_MENU_FILE).c_str());
        AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_act), tr(IDS_MENU_ACTIONS).c_str());
        AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_opt), tr(IDS_MENU_OPTIONS).c_str());
        AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_help), tr(IDS_MENU_HELP).c_str());

        HMENU old = GetMenu(hwnd);
        SetMenu(hwnd, bar);
        if (old) DestroyMenu(old);
        DrawMenuBar(hwnd);
    }

    void RepoApp::refresh_all_texts() {
        rebuild_menu();
        TCITEMW ti{};
        ti.mask = TCIF_TEXT;
        std::wstring t0 = tr(IDS_TAB_PACKAGES);
        std::wstring t1 = tr(IDS_TAB_INSPECTOR);
        std::wstring t2 = tr(IDS_TAB_REPOSITORY);
        ti.pszText = t0.data();
        TabCtrl_SetItem(tab_ctrl, 0, &ti);
        ti.pszText = t1.data();
        TabCtrl_SetItem(tab_ctrl, 1, &ti);
        ti.pszText = t2.data();
        TabCtrl_SetItem(tab_ctrl, 2, &ti);

        refresh_packages_texts(*this);
        refresh_inspector_texts(*this);
        refresh_repository_texts(*this);
        update_title();
        update_status_bar();
        layout();
    }

    void RepoApp::update_title() {
        std::wstring title = repo_loaded
            ? tr_fmt(IDS_APP_TITLE_OPEN, {utf8_to_wide(index.name)})
            : tr(IDS_APP_TITLE);
        if (pkg_dirty) title += L" *";
        SetWindowTextW(hwnd, title.c_str());
    }

    void RepoApp::update_status_bar(const std::wstring& left_msg) {
        if (!status_bar) return;
        const std::wstring left = left_msg.empty() ? tr(IDS_SB_READY) : left_msg;
        SendMessageW(status_bar, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(left.c_str()));
        if (repo_loaded) {
            size_t total_pkgs = 0;
            for (const auto& c : categories) total_pkgs += c.packages.size();
            const std::wstring mid = tr_fmt(IDS_SB_REPO_FMT, {utf8_to_wide(index.name), std::to_wstring(index.revision)});
            const std::wstring right = tr_fmt(IDS_SB_PKGS_FMT, {std::to_wstring(total_pkgs)});
            SendMessageW(status_bar, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(mid.c_str()));
            SendMessageW(status_bar, SB_SETTEXTW, 2, reinterpret_cast<LPARAM>(right.c_str()));
        } else {
            const std::wstring no_r = tr(IDS_SB_NO_REPO);
            SendMessageW(status_bar, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(no_r.c_str()));
            SendMessageW(status_bar, SB_SETTEXTW, 2, reinterpret_cast<LPARAM>(L""));
        }
    }

    void RepoApp::layout() {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int cw = rc.right - rc.left;
        const int ch = rc.bottom - rc.top;

        SendMessageW(status_bar, WM_SIZE, 0, 0);
        RECT sb_rc{};
        GetWindowRect(status_bar, &sb_rc);
        const int sb_h = sb_rc.bottom - sb_rc.top;
        int parts[3] = {std::max(180, cw - 340), std::max(280, cw - 120), -1};
        SendMessageW(status_bar, SB_SETPARTS, 3, reinterpret_cast<LPARAM>(parts));

        const int pad = 6;
        const int tab_w = std::max(100, cw - pad * 2);
        const int tab_h = std::max(100, ch - sb_h - pad * 2);
        MoveWindow(tab_ctrl, pad, pad, tab_w, tab_h, TRUE);

        RECT prc{pad, pad, pad + tab_w, pad + tab_h};
        TabCtrl_AdjustRect(tab_ctrl, FALSE, &prc);
        const int px = prc.left + 2;
        const int py = prc.top + 2;
        const int pw = std::max(80, static_cast<int>(prc.right - prc.left) - 4);
        const int ph = std::max(80, static_cast<int>(prc.bottom - prc.top) - 4);

        MoveWindow(page_packages, px, py, pw, ph, TRUE);
        MoveWindow(page_inspector, px, py, pw, ph, TRUE);
        MoveWindow(page_repository, px, py, pw, ph, TRUE);
        SetWindowPos(tab_ctrl, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        layout_packages_tab(*this, pw, ph);
        layout_inspector_tab(*this, pw, ph);
        layout_repository_tab(*this, pw, ph);
        HWND cur = (active_tab == 0) ? page_packages : (active_tab == 1 ? page_inspector : page_repository);
        RedrawWindow(cur, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }

    void RepoApp::switch_tab(int idx) {
        if (idx < 0 || idx > 2) return;
        active_tab = idx;
        TabCtrl_SetCurSel(tab_ctrl, idx);
        ShowWindow(page_packages, idx == 0 ? SW_SHOW : SW_HIDE);
        ShowWindow(page_inspector, idx == 1 ? SW_SHOW : SW_HIDE);
        ShowWindow(page_repository, idx == 2 ? SW_SHOW : SW_HIDE);
        HWND cur = (idx == 0) ? page_packages : (idx == 1 ? page_inspector : page_repository);
        SetWindowPos(tab_ctrl, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(cur, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        RedrawWindow(cur, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        if (idx == 2) refresh_repository_view(*this);
    }

    int run(HINSTANCE instance, int show_cmd, const std::filesystem::path& initial_repo) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        INITCOMMONCONTROLSEX icc{};
        icc.dwSize = sizeof(icc);
        icc.dwICC = ICC_WIN95_CLASSES | ICC_TAB_CLASSES | ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES |
            ICC_BAR_CLASSES | ICC_PROGRESS_CLASS;
        InitCommonControlsEx(&icc);

        RepoApp app;
        app.instance = instance ? instance : GetModuleHandleW(nullptr);
        app.load_settings();
        init(app.instance, app.settings.language);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = main_wnd_proc;
        wc.hInstance = app.instance;
        wc.hIcon = LoadIconW(app.instance, MAKEINTRESOURCEW(IDI_REPO_APP));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kMainClass;
        RegisterClassExW(&wc);

        WNDCLASSEXW pc{};
        pc.cbSize = sizeof(pc);
        pc.lpfnWndProc = page_wnd_proc;
        pc.hInstance = app.instance;
        pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        pc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        pc.lpszClassName = kPageClass;
        RegisterClassExW(&pc);

        WNDCLASSEXW dc{};
        dc.cbSize = sizeof(dc);
        dc.lpfnWndProc = prompt_wnd_proc;
        dc.hInstance = app.instance;
        dc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        dc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        dc.lpszClassName = kPromptClass;
        RegisterClassExW(&dc);

        WNDCLASSEXW depc{};
        depc.cbSize = sizeof(depc);
        depc.lpfnWndProc = dep_dlg_proc;
        depc.hInstance = app.instance;
        depc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        depc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        depc.lpszClassName = kDepDlgClass;
        RegisterClassExW(&depc);

        WNDCLASSEXW tc{};
        tc.cbSize = sizeof(tc);
        tc.lpfnWndProc = toml_wnd_proc;
        tc.hInstance = app.instance;
        tc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        tc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        tc.lpszClassName = kTomlClass;
        RegisterClassExW(&tc);

        RECT wa{0, 0, 1024, 768};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        const int init_w = std::clamp(920, 640, std::max(640, static_cast<int>(wa.right - wa.left) - 40));
        const int init_h = std::clamp(620, 460, std::max(460, static_cast<int>(wa.bottom - wa.top) - 40));

        const std::wstring title = tr(IDS_APP_TITLE);
        HWND hwnd = CreateWindowExW(0, kMainClass, title.c_str(),
                                    WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                    CW_USEDEFAULT, CW_USEDEFAULT, init_w, init_h,
                                    nullptr, nullptr, app.instance, &app);
        if (!hwnd) {
            CoUninitialize();
            return 1;
        }

        ACCEL accels[2]{};
        accels[0] = {FVIRTKEY | FCONTROL, 'S', IDM_FILE_SAVE};
        accels[1] = {FVIRTKEY, VK_F5, IDM_FILE_REINDEX};
        app.accel = CreateAcceleratorTableW(accels, 2);

        ShowWindow(hwnd, show_cmd);
        UpdateWindow(hwnd);

        if (!initial_repo.empty() && fs::exists(initial_repo / "index.toml")) {
            app.open_repo(initial_repo);
        } else if (!app.settings.recent_repos.empty()) {
            const fs::path recent(app.settings.recent_repos.front());
            if (fs::exists(recent / "index.toml")) {
                app.open_repo(recent);
            }
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (app.accel && TranslateAcceleratorW(hwnd, app.accel, &msg)) continue;
            if (!IsDialogMessageW(hwnd, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        if (app.accel) DestroyAcceleratorTable(app.accel);
        CoUninitialize();
        return static_cast<int>(msg.wParam);
    }

} // namespace ocapps::repo_gui
#endif
