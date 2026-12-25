#ifdef _WIN32
#include "ocapps/gui/app.hpp"
#include "internal.hpp"

#include <ole2.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include "ocapps/core/version.hpp"

namespace ocapps::gui {

    namespace {

        constexpr const wchar_t* kMainClass = L"OCAppsMainWindow";
        constexpr const wchar_t* kPageClass = L"OCAppsTabPage";
        constexpr const wchar_t* kSingleInstanceMutex = L"Local\\OCAppsSingleInstance";
        constexpr UINT kBcmSetShield = 0x160Cu;
        UINT g_taskbar_created_msg = 0;

        HMENU build_main_menu() {
            HMENU bar = CreateMenu();

            HMENU file_m = CreatePopupMenu();
            AppendMenuW(file_m, MF_STRING, IDM_FILE_SYNC, i18n::tr(IDS_MENU_FILE_SYNC).c_str());
            AppendMenuW(file_m, MF_STRING, IDM_FILE_TUI, i18n::tr(IDS_MENU_FILE_TUI).c_str());
            AppendMenuW(file_m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(file_m, MF_STRING, IDM_FILE_EXIT, i18n::tr(IDS_MENU_FILE_EXIT).c_str());
            AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file_m), i18n::tr(IDS_MENU_FILE).c_str());

            HMENU act_m = CreatePopupMenu();
            AppendMenuW(act_m, MF_STRING, IDM_ACT_INSTALL, i18n::tr(IDS_MENU_ACT_INSTALL).c_str());
            AppendMenuW(act_m, MF_STRING, IDM_ACT_DOWNLOAD, i18n::tr(IDS_MENU_ACT_DOWNLOAD).c_str());
            AppendMenuW(act_m, MF_STRING, IDM_ACT_UNINSTALL, i18n::tr(IDS_MENU_ACT_UNINSTALL).c_str());
            AppendMenuW(act_m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(act_m, MF_STRING, IDM_ACT_UPDATES, i18n::tr(IDS_MENU_ACT_UPDATES).c_str());
            AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(act_m), i18n::tr(IDS_MENU_ACTIONS).c_str());

            HMENU opt_m = CreatePopupMenu();
            AppendMenuW(opt_m, MF_STRING, IDM_OPT_SILENT, i18n::tr(IDS_MENU_OPT_SILENT).c_str());
            AppendMenuW(opt_m, MF_STRING, IDM_OPT_NORESTART, i18n::tr(IDS_MENU_OPT_NORESTART).c_str());
            AppendMenuW(opt_m, MF_STRING, IDM_OPT_FORCE, i18n::tr(IDS_MENU_OPT_FORCE).c_str());
            AppendMenuW(opt_m, MF_SEPARATOR, 0, nullptr);
            HMENU arch_m = CreatePopupMenu();
            AppendMenuW(arch_m, MF_STRING, IDM_OPT_ARCH_AUTO, i18n::tr(IDS_MENU_OPT_ARCH_AUTO).c_str());
            AppendMenuW(arch_m, MF_STRING, IDM_OPT_ARCH_X86, L"x86");
            AppendMenuW(arch_m, MF_STRING, IDM_OPT_ARCH_X64, L"x64");
            AppendMenuW(opt_m, MF_POPUP, reinterpret_cast<UINT_PTR>(arch_m), i18n::tr(IDS_MENU_OPT_ARCH).c_str());
            AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(opt_m), i18n::tr(IDS_MENU_OPTIONS).c_str());

            HMENU help_m = CreatePopupMenu();
            AppendMenuW(help_m, MF_STRING, IDM_HELP_SYSINFO, i18n::tr(IDS_MENU_HELP_SYSINFO).c_str());
            AppendMenuW(help_m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(help_m, MF_STRING, IDM_HELP_ABOUT, i18n::tr(IDS_MENU_HELP_ABOUT).c_str());
            AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(help_m), i18n::tr(IDS_MENU_HELP).c_str());

            return bar;
        }

        HIMAGELIST create_folder_icons() {
            HIMAGELIST list = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 2, 2);
            if (!list) return nullptr;
            SHFILEINFOW sfi{};
            if (SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                               SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) &&
                sfi.hIcon) {
                ImageList_AddIcon(list, sfi.hIcon);
                DestroyIcon(sfi.hIcon);
            }
            if (SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                               SHGFI_ICON | SHGFI_SMALLICON | SHGFI_OPENICON | SHGFI_USEFILEATTRIBUTES) &&
                sfi.hIcon) {
                ImageList_AddIcon(list, sfi.hIcon);
                DestroyIcon(sfi.hIcon);
            }
            return list;
        }

        void layout_main_window(AppState& st) {
            RECT rc{};
            GetClientRect(st.main_hwnd, &rc);
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;

            SendMessageW(st.status_hwnd, WM_SIZE, 0, 0);
            RECT sb_rc{};
            GetWindowRect(st.status_hwnd, &sb_rc);
            const int sb_h = sb_rc.bottom - sb_rc.top;

            const int pad = 6;
            const int tab_w = std::max(200, w - 2 * pad);
            const int tab_h = std::max(150, h - sb_h - 2 * pad);
            SetWindowPos(st.tab_hwnd, HWND_BOTTOM, pad, pad, tab_w, tab_h, SWP_NOACTIVATE);

            RECT page_rc{0, 0, tab_w, tab_h};
            TabCtrl_AdjustRect(st.tab_hwnd, FALSE, &page_rc);
            const int px = pad + page_rc.left;
            const int py = pad + page_rc.top;
            const int pw = std::max(100, static_cast<int>(page_rc.right - page_rc.left));
            const int ph = std::max(100, static_cast<int>(page_rc.bottom - page_rc.top));

            for (int i = 0; i < kTabCount; ++i) {
                if (st.pages[i]) {
                    SetWindowPos(st.pages[i], HWND_TOP, px, py, pw, ph, SWP_NOACTIVATE);
                }
            }
            catalog_layout(st, pw, ph);
            installed_layout(st, pw, ph);
            oca_layout(st, pw, ph);
            repos_layout(st, pw, ph);
            settings_layout(st, pw, ph);
            update_status_bar(st);
        }

        LRESULT CALLBACK page_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* st = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_COMMAND:
                if (st) {
                    const WORD id = LOWORD(wParam);
                    const WORD code = HIWORD(wParam);
                    HWND ctrl = reinterpret_cast<HWND>(lParam);
                    if (hwnd == st->pages[kTabCatalog] && catalog_on_command(*st, id, code, ctrl)) return 0;
                    if (hwnd == st->pages[kTabInstalled] && installed_on_command(*st, id, code, ctrl)) return 0;
                    if (hwnd == st->pages[kTabOca] && oca_on_command(*st, id, code, ctrl)) return 0;
                    if (hwnd == st->pages[kTabRepos] && repos_on_command(*st, id, code, ctrl)) return 0;
                    if (hwnd == st->pages[kTabSettings] && settings_on_command(*st, id, code, ctrl)) return 0;
                }
                break;
            case WM_NOTIFY:
                if (st) {
                    auto* hdr = reinterpret_cast<NMHDR*>(lParam);
                    LRESULT res = 0;
                    if (hwnd == st->pages[kTabCatalog] && catalog_on_notify(*st, hdr, res)) return res;
                    if (hwnd == st->pages[kTabInstalled] && installed_on_notify(*st, hdr, res)) return res;
                    if (hwnd == st->pages[kTabOca] && oca_on_notify(*st, hdr, res)) return res;
                    if (hwnd == st->pages[kTabRepos] && repos_on_notify(*st, hdr, res)) return res;
                }
                break;
            case WM_SETCURSOR:
                if (st && hwnd == st->pages[0] && !st->details_open && LOWORD(lParam) == HTCLIENT) {
                    POINT pt{};
                    GetCursorPos(&pt);
                    ScreenToClient(hwnd, &pt);
                    if (pt.x >= st->splitter_x - 2 && pt.x <= st->splitter_x + 10 && pt.y >= st->splitter_top &&
                        pt.y <= st->splitter_bot) {
                        SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                        return TRUE;
                    }
                }
                break;
            case WM_LBUTTONDOWN:
                if (st && hwnd == st->pages[0] && !st->details_open) {
                    const int mx = static_cast<short>(LOWORD(lParam));
                    const int my = static_cast<short>(HIWORD(lParam));
                    if (mx >= st->splitter_x - 2 && mx <= st->splitter_x + 10 && my >= st->splitter_top &&
                        my <= st->splitter_bot) {
                        st->dragging_splitter = true;
                        SetCapture(hwnd);
                        SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                        return 0;
                    }
                }
                break;
            case WM_MOUSEMOVE:
                if (st && hwnd == st->pages[0] && st->dragging_splitter) {
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    const int mx = static_cast<short>(LOWORD(lParam));
                    const int max_w = std::max(150, static_cast<int>(rc.right) - 280);
                    const int next_w = std::clamp(mx - 8, 130, max_w);
                    if (next_w != st->settings.tree_w) {
                        st->settings.tree_w = next_w;
                        catalog_layout_split(*st, rc.right, rc.bottom);
                    }
                    return 0;
                }
                break;
            case WM_LBUTTONUP:
                if (st && hwnd == st->pages[0] && st->dragging_splitter) {
                    st->dragging_splitter = false;
                    ReleaseCapture();
                    save_settings(st->settings);
                    return 0;
                }
                break;
            case WM_CAPTURECHANGED:
                if (st && st->dragging_splitter) {
                    st->dragging_splitter = false;
                }
                break;
            case WM_CONTEXTMENU:
                if (st && hwnd == st->pages[0]) {
                    catalog_on_context_menu(*st, reinterpret_cast<HWND>(wParam), static_cast<short>(LOWORD(lParam)),
                                            static_cast<short>(HIWORD(lParam)));
                    return 0;
                }
                break;
            case WM_ERASEBKGND: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int saved = SaveDC(hdc);
                win32::exclude_opaque_children(hwnd, hdc);
                FillRect(hdc, &rc, win32::page_bg_brush());
                RestoreDC(hdc, saved);
                return 1;
            }
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                HWND ctl = reinterpret_cast<HWND>(lParam);
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, win32::page_bg_color());
                if (st && ctl) {
                    const int cid = GetDlgCtrlID(ctl);
                    if (cid == IDC_CAT_DET_WARN) {
                        const int sel = st->catalog_focused_row;
                        const bool incompat = (sel >= 0 && static_cast<size_t>(sel) < st->catalog_rows.size() &&
                                               !st->catalog_rows[static_cast<size_t>(sel)].compat.compatible);
                        SetTextColor(hdc, incompat ? RGB(180, 24, 24) : GetSysColor(COLOR_GRAYTEXT));
                    } else if (cid == IDC_SET_VAL_OCA || cid == IDC_OCA_VAL_INST) {
                        SetTextColor(hdc, st->sys.oca_installed ? RGB(0, 128, 0) : GetSysColor(COLOR_GRAYTEXT));
                    } else if (cid == IDC_OCA_VAL_STABLE) {
                        SetTextColor(hdc, RGB(0, 70, 180));
                    } else if (cid == IDC_OCA_VAL_CANARY) {
                        SetTextColor(hdc, RGB(192, 90, 0));
                    } else if (cid == IDC_OCA_LBL_SRC) {
                        SetTextColor(hdc, GetSysColor(COLOR_GRAYTEXT));
                    }
                }
                return reinterpret_cast<LRESULT>(win32::page_bg_brush());
            }
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        void save_window_placement(AppState& st) {
            WINDOWPLACEMENT wp{};
            wp.length = sizeof(wp);
            if (GetWindowPlacement(st.main_hwnd, &wp)) {
                st.settings.maximized = (wp.showCmd == SW_SHOWMAXIMIZED);
                st.settings.win_x = wp.rcNormalPosition.left;
                st.settings.win_y = wp.rcNormalPosition.top;
                st.settings.win_w = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
                st.settings.win_h = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
                save_settings(st.settings);
            }
        }

        LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* st = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (st && g_taskbar_created_msg != 0 && msg == g_taskbar_created_msg) {
                if (st->tray_added) {
                    st->tray_added = false;
                    tray_ensure(*st);
                }
                return 0;
            }
            switch (msg) {
            case WM_GETMINMAXINFO: {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
                mmi->ptMinTrackSize.x = 720;
                mmi->ptMinTrackSize.y = 540;
                return 0;
            }
            case WM_SIZE:
                if (st && wParam != SIZE_MINIMIZED) {
                    layout_main_window(*st);
                }
                return 0;
            case WM_NOTIFY:
                if (st) {
                    auto* hdr = reinterpret_cast<NMHDR*>(lParam);
                    if (hdr->idFrom == IDC_MAIN_TAB && hdr->code == TCN_SELCHANGE) {
                        switch_to_tab(*st, TabCtrl_GetCurSel(st->tab_hwnd));
                        return 0;
                    }
                }
                break;
            case WM_COMMAND:
                if (st) {
                    switch (LOWORD(wParam)) {
                    case IDM_FILE_SYNC:
                    case IDM_ACT_UPDATES:
                        start_repo_sync(*st, true, false);
                        start_oca_fetch(*st, true, false);
                        return 0;
                    case IDM_FILE_TUI: {
                        wchar_t exe[MAX_PATH]{};
                        if (GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
                            std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --tui";
                            STARTUPINFOW si{};
                            si.cb = sizeof(si);
                            PROCESS_INFORMATION pi{};
                            if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr,
                                               nullptr, &si, &pi)) {
                                CloseHandle(pi.hThread);
                                CloseHandle(pi.hProcess);
                            }
                        }
                        return 0;
                    }
                    case IDM_FILE_EXIT:
                    case IDM_TRAY_EXIT:
                        st->force_exit = true;
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                        return 0;
                    case IDM_TRAY_OPEN:
                        restore_from_tray(*st);
                        return 0;
                    case IDM_TRAY_OCA:
                        restore_from_tray(*st, kTabOca);
                        return 0;
                    case IDM_TRAY_CHECK:
                        if (!st->sources.empty()) start_repo_sync(*st, true, true);
                        start_oca_fetch(*st, true, true);
                        return 0;
                    case IDM_ACT_INSTALL:
                        SendMessageW(st->pages[kTabCatalog], WM_COMMAND, MAKEWPARAM(IDC_CAT_INSTALL, BN_CLICKED), 0);
                        return 0;
                    case IDM_ACT_DOWNLOAD:
                        SendMessageW(st->pages[kTabCatalog], WM_COMMAND, MAKEWPARAM(IDC_CAT_DOWNLOAD, BN_CLICKED), 0);
                        return 0;
                    case IDM_ACT_UNINSTALL:
                        switch_to_tab(*st, kTabInstalled);
                        SendMessageW(st->pages[kTabInstalled], WM_COMMAND, MAKEWPARAM(IDC_INS_UNINSTALL, BN_CLICKED), 0);
                        return 0;
                    case IDM_OPT_SILENT:
                        st->settings.silent = !st->settings.silent;
                        save_settings(st->settings);
                        sync_menu_checks(*st);
                        refresh_all_tabs(*st, false);
                        return 0;
                    case IDM_OPT_NORESTART:
                        st->settings.norestart = !st->settings.norestart;
                        save_settings(st->settings);
                        sync_menu_checks(*st);
                        refresh_all_tabs(*st, false);
                        return 0;
                    case IDM_OPT_FORCE:
                        st->settings.force = !st->settings.force;
                        save_settings(st->settings);
                        sync_menu_checks(*st);
                        refresh_all_tabs(*st, false);
                        return 0;
                    case IDM_OPT_ARCH_AUTO:
                        st->settings.preferred_arch = model::Arch::Any;
                        save_settings(st->settings);
                        sync_menu_checks(*st);
                        refresh_all_tabs(*st, false);
                        return 0;
                    case IDM_OPT_ARCH_X86:
                        st->settings.preferred_arch = model::Arch::X86;
                        save_settings(st->settings);
                        sync_menu_checks(*st);
                        refresh_all_tabs(*st, false);
                        return 0;
                    case IDM_OPT_ARCH_X64:
                        st->settings.preferred_arch = model::Arch::X64;
                        save_settings(st->settings);
                        sync_menu_checks(*st);
                        refresh_all_tabs(*st, false);
                        return 0;
                    case IDM_HELP_SYSINFO:
                        switch_to_tab(*st, kTabSettings);
                        return 0;
                    case IDM_HELP_ABOUT:
                        MessageBoxW(hwnd, i18n::tr(IDS_ABOUT_TEXT).c_str(), i18n::tr(IDS_ABOUT_TITLE).c_str(),
                                    MB_ICONINFORMATION | MB_OK);
                        return 0;
                    default:
                        break;
                    }
                }
                break;
            case WM_APP_TRAY:
                if (st) tray_on_message(*st, lParam);
                return 0;
            case WM_APP_RESTORE:
                if (st) restore_from_tray(*st);
                return 0;
            case WM_APP_MEDIA_READY: {
                auto* src = reinterpret_cast<std::string*>(lParam);
                if (st && src) {
                    catalog_on_media_ready(*st, *src);
                    details_view_on_media_ready(*st, *src);
                }
                delete src;
                return 0;
            }
            case WM_APP_UNINST_DONE: {
                auto* payload = reinterpret_cast<UninstallDonePayload*>(lParam);
                if (st && payload) {
                    st->uninstalling.store(false);
                    if (st->uninstall_thread.joinable()) {
                        st->uninstall_thread.join();
                    }
                    if (!payload->result.ok) {
                        const auto err = i18n::tr_fmt(IDS_UNINSTALL_FAIL,
                                                      {i18n::utf8_to_wide(payload->display_name),
                                                       i18n::utf8_to_wide(payload->result.error)});
                        MessageBoxW(st->main_hwnd, err.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                                    MB_ICONERROR | MB_OK);
                    } else if (payload->show_ok_box) {
                        MessageBoxW(st->main_hwnd,
                                    i18n::tr_fmt(IDS_UNINSTALL_OK, {i18n::utf8_to_wide(payload->display_name)}).c_str(),
                                    i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONINFORMATION | MB_OK);
                    }
                    refresh_all_tabs(*st, true);
                }
                delete payload;
                return 0;
            }
            case WM_TIMER:
                if (st) {
                    if (wParam == kTimerSearchDebounce) {
                        KillTimer(hwnd, kTimerSearchDebounce);
                        catalog_on_search_timer(*st);
                        return 0;
                    }
                    if (wParam == kTimerStartupCheck) {
                        KillTimer(hwnd, kTimerStartupCheck);
                    }
                    if (wParam == kTimerStartupCheck || wParam == kTimerPeriodicCheck) {
                        if (!st->sources.empty()) start_repo_sync(*st, true, true);
                        start_oca_fetch(*st, true, true);
                        return 0;
                    }
                }
                break;
            case WM_APP_SYNC_PROGRESS: {
                auto* text = reinterpret_cast<std::wstring*>(lParam);
                if (st && text) {
                    repos_append_log(*st, *text);
                    SendMessageW(st->status_hwnd, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text->c_str()));
                }
                delete text;
                return 0;
            }
            case WM_APP_SYNC_DONE: {
                auto* payload = reinterpret_cast<SyncDonePayload*>(lParam);
                if (st && payload) {
                    st->syncing.store(false);
                    if (st->sync_thread.joinable()) {
                        st->sync_thread.join();
                    }
                    if (!payload->cancelled) {
                        st->repos = std::move(payload->repos);
                        st->search_idx_dirty = true;
                        for (const auto& err : payload->stats.errors) {
                            repos_append_log(*st, L"[!] " + i18n::utf8_to_wide(err));
                        }
                        repos_append_log(*st, i18n::tr_fmt(IDS_SYNC_DONE,
                                                           {std::to_wstring(st->repos.size()),
                                                            std::to_wstring(payload->stats.categories_downloaded),
                                                            std::to_wstring(payload->stats.categories_skipped)}));
                        refresh_all_tabs(*st, true);
                        if (payload->silent_check) {
                            check_and_notify_updates(*st);
                        }
                    }
                    EnableWindow(GetDlgItem(st->pages[kTabCatalog], IDC_CAT_SYNC), TRUE);
                    EnableWindow(GetDlgItem(st->pages[kTabRepos], IDC_REP_SYNC_ALL), TRUE);
                    EnableWindow(GetDlgItem(st->pages[kTabRepos], IDC_REP_CLEAR_CACHE), TRUE);
                    EnableWindow(GetDlgItem(st->pages[kTabRepos], IDC_REP_ADD), TRUE);
                    EnableWindow(GetDlgItem(st->pages[kTabRepos], IDC_REP_REMOVE), TRUE);
                }
                delete payload;
                return 0;
            }
            case WM_APP_OCA_DONE: {
                auto* payload = reinterpret_cast<OcaDonePayload*>(lParam);
                if (st && payload) {
                    st->oca_fetching.store(false);
                    if (st->oca_thread.joinable()) {
                        st->oca_thread.join();
                    }
                    if (!payload->cancelled) {
                        if (!payload->stable.releases.empty()) {
                            st->oca_stable = std::move(payload->stable.releases);
                        }
                        if (!payload->canary.releases.empty()) {
                            st->oca_canary = std::move(payload->canary.releases);
                        }
                        const auto& cur_res = (st->oca_view_channel == oca_releases::Channel::Canary) ? payload->canary
                                                                                                      : payload->stable;
                        st->oca_last_error = (cur_res.releases.empty() && !cur_res.error.empty()) ? cur_res.error : "";
                        oca_refresh(*st);
                        update_status_bar(*st);
                        if (payload->silent_check) {
                            check_and_notify_updates(*st);
                        }
                    }
                    EnableWindow(GetDlgItem(st->pages[kTabOca], IDC_OCA_CHECK), TRUE);
                }
                delete payload;
                return 0;
            }
            case WM_CLOSE:
                if (st && !st->force_exit && st->settings.minimize_to_tray) {
                    tray_ensure(*st);
                    ShowWindow(hwnd, SW_HIDE);
                    return 0;
                }
                if (st) {
                    save_window_placement(*st);
                    ShowWindow(hwnd, SW_HIDE);
                    KillTimer(hwnd, kTimerStartupCheck);
                    KillTimer(hwnd, kTimerPeriodicCheck);
                    KillTimer(hwnd, kTimerSearchDebounce);
                    st->sync_cancel.store(true);
                    catalog_clear_icon_refs(*st);
                    details_view_clear_icon_refs(*st);
                    tray_remove(*st);
                }
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

    } // namespace

    bool is_process_elevated() {
        SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
        PSID admin_group = nullptr;
        if (!AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0,
                                      0, &admin_group)) {
            return true;
        }
        BOOL is_member = FALSE;
        const BOOL ok = CheckTokenMembership(nullptr, admin_group, &is_member);
        FreeSid(admin_group);
        return ok ? (is_member != FALSE) : true;
    }

    bool needs_vista_uac(const AppState& st) { return st.sys.os_major >= 6 && !st.elevated; }

    void set_button_shield(HWND btn, bool show) {
        if (btn) {
            SendMessageW(btn, kBcmSetShield, 0, show ? TRUE : FALSE);
        }
    }

    bool prompt_relaunch_elevated(AppState& st) {
        if (MessageBoxW(st.main_hwnd, i18n::tr(IDS_MSG_UAC_PROMPT).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                        MB_YESNO | MB_ICONWARNING) != IDYES) {
            return false;
        }
        wchar_t exe[MAX_PATH]{};
        if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
            return false;
        }
        if (st.single_instance_mutex) {
            CloseHandle(st.single_instance_mutex);
            st.single_instance_mutex = nullptr;
        }
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.hwnd = st.main_hwnd;
        sei.lpVerb = L"runas";
        sei.lpFile = exe;
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) {
            st.force_exit = true;
            PostMessageW(st.main_hwnd, WM_CLOSE, 0, 0);
            return true;
        }
        st.single_instance_mutex = CreateMutexW(nullptr, FALSE, kSingleInstanceMutex);
        return false;
    }

    void run_uninstall_flow(AppState& st, const std::string& pkg_id, const std::string& display_name,
                            const std::string& version, bool show_ok_box) {
        if (st.uninstalling.load()) return;
        if (needs_vista_uac(st)) {
            prompt_relaunch_elevated(st);
            return;
        }
        const auto msg = i18n::tr_fmt(IDS_CONFIRM_UNINSTALL,
                                      {i18n::utf8_to_wide(display_name), i18n::utf8_to_wide(version)});
        if (MessageBoxW(st.main_hwnd, msg.c_str(), i18n::tr(IDS_APP_TITLE).c_str(), MB_YESNO | MB_ICONQUESTION) !=
            IDYES) {
            return;
        }
        if (st.uninstalling.exchange(true)) return;
        if (st.uninstall_thread.joinable()) st.uninstall_thread.join();

        HWND target = st.main_hwnd;
        const auto db_path = st.ctx.db_path;
        SendMessageW(st.status_hwnd, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(i18n::tr(IDS_BTN_UNINSTALL).c_str()));

        st.uninstall_thread = std::thread([target, db_path, pkg_id, display_name, show_ok_box]() {
            auto* payload = new UninstallDonePayload();
            payload->display_name = display_name;
            payload->show_ok_box = show_ok_box;
            try {
                db::StateDB worker_db(db_path);
                payload->result = installer::uninstall_package(pkg_id, worker_db);
            } catch (const std::exception& e) {
                payload->result.ok = false;
                payload->result.error = e.what();
            }
            PostMessageW(target, WM_APP_UNINST_DONE, 0, reinterpret_cast<LPARAM>(payload));
        });
    }

    void set_lv_column(HWND lv, int idx, const std::wstring& text, int width) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.iSubItem = idx;
        col.cx = width;
        std::wstring copy = text;
        col.pszText = copy.data();
        ListView_InsertColumn(lv, idx, &col);
    }

    void update_status_bar(AppState& st) {
        std::wstring p0;
        if (st.syncing.load()) {
            p0 = i18n::tr(IDS_SB_SYNCING);
        } else if (st.oca_fetching.load()) {
            p0 = i18n::tr(IDS_OCA_CHECKING);
        } else if (st.active_tab == kTabInstalled) {
            p0 = i18n::tr_fmt(IDS_SB_INSTALLED_COUNT,
                              {std::to_wstring(st.installed_rows.size()), std::to_wstring(installed_count_updates(st))});
        } else if (!st.selected_keys.empty()) {
            p0 = i18n::tr_fmt(IDS_SB_READY_SEL, {std::to_wstring(st.selected_keys.size())});
        } else {
            p0 = i18n::tr(IDS_SB_READY);
        }

        std::wstring os_short = i18n::utf8_to_wide(st.sys.os_name);
        if (const size_t sp = os_short.find(L"Service Pack "); sp != std::wstring::npos) {
            os_short.replace(sp, 13, L"SP");
        }
        const std::wstring arch_w = i18n::utf8_to_wide(model::arch_to_string(st.sys.os_arch));
        if (os_short.find(arch_w) == std::wstring::npos) {
            os_short += L" " + arch_w;
        }
        std::wstring p2 = i18n::tr_fmt(IDS_SB_REPOS_COUNT, {std::to_wstring(st.repos.size())});

        RECT rc{};
        GetClientRect(st.main_hwnd, &rc);
        const int w = std::max(300, static_cast<int>(rc.right - rc.left));
        auto measure_w = [&](const std::wstring& s, int pad_px) {
            HDC hdc = GetDC(st.status_hwnd);
            HGDIOBJ old = hdc ? SelectObject(hdc, st.ui_font) : nullptr;
            SIZE sz{};
            if (hdc) GetTextExtentPoint32W(hdc, s.c_str(), static_cast<int>(s.size()), &sz);
            if (old) SelectObject(hdc, old);
            if (hdc) ReleaseDC(st.status_hwnd, hdc);
            return static_cast<int>(sz.cx) + pad_px;
        };
        const int p2_w = std::max(72, measure_w(p2, 28));
        const int p1_w = std::max(120, measure_w(os_short, 18));
        const int p0_end = std::max(120, w - p2_w - p1_w);
        const int p1_end = std::max(p0_end + 80, w - p2_w);
        const int parts[3] = {p0_end, p1_end, -1};
        SendMessageW(st.status_hwnd, SB_SETPARTS, 3, reinterpret_cast<LPARAM>(parts));

        SendMessageW(st.status_hwnd, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(p0.c_str()));
        SendMessageW(st.status_hwnd, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(os_short.c_str()));
        SendMessageW(st.status_hwnd, SB_SETTEXTW, 2, reinterpret_cast<LPARAM>(p2.c_str()));
    }

    void switch_to_tab(AppState& st, int idx) {
        if (idx < 0 || idx >= kTabCount) return;
        st.active_tab = idx;
        if (TabCtrl_GetCurSel(st.tab_hwnd) != idx) {
            TabCtrl_SetCurSel(st.tab_hwnd, idx);
        }
        for (int i = 0; i < kTabCount; ++i) {
            ShowWindow(st.pages[i], (i == idx) ? SW_SHOW : SW_HIDE);
        }
        SetWindowPos(st.pages[idx], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (idx == kTabInstalled) installed_refresh(st);
        else if (idx == kTabOca) oca_refresh(st);
        else if (idx == kTabRepos) repos_refresh(st);
        else if (idx == kTabSettings) settings_refresh(st);
        update_status_bar(st);
    }

    void start_repo_sync(AppState& st, bool force_update, bool silent_check) {
        if (st.syncing.exchange(true)) {
            return;
        }
        if (st.sync_thread.joinable()) {
            st.sync_thread.join();
        }
        st.sources = repo::load_sources_config(st.ctx.config_path);
        EnableWindow(GetDlgItem(st.pages[kTabCatalog], IDC_CAT_SYNC), FALSE);
        EnableWindow(GetDlgItem(st.pages[kTabRepos], IDC_REP_SYNC_ALL), FALSE);
        EnableWindow(GetDlgItem(st.pages[kTabRepos], IDC_REP_CLEAR_CACHE), FALSE);
        EnableWindow(GetDlgItem(st.pages[kTabRepos], IDC_REP_ADD), FALSE);
        EnableWindow(GetDlgItem(st.pages[kTabRepos], IDC_REP_REMOVE), FALSE);
        repos_append_log(st, i18n::tr_fmt(IDS_SYNC_RUNNING, {std::to_wstring(st.sources.size())}));
        update_status_bar(st);

        HWND target = st.main_hwnd;
        const auto cache_dir = st.ctx.cache_dir;
        const auto sources = st.sources;
        repo::SyncOptions opts;
        opts.force_update = force_update;
        opts.insecure = st.settings.insecure;
        opts.ca_override = st.ctx.app_dir / "curl-ca-bundle.crt";
        opts.base_dir = st.ctx.app_dir;
        opts.cancel = &st.sync_cancel;
        opts.on_progress = [target](std::string_view repo_id, std::string_view item) {
            auto* msg = new std::wstring(L"[" + i18n::utf8_to_wide(repo_id) + L"] " + i18n::utf8_to_wide(item));
            PostMessageW(target, WM_APP_SYNC_PROGRESS, 0, reinterpret_cast<LPARAM>(msg));
        };

        st.sync_thread = std::thread([target, cache_dir, sources, opts, silent_check, &cancel = st.sync_cancel]() mutable {
            auto* payload = new SyncDonePayload();
            payload->repos = repo::load_cache(cache_dir, sources, opts, &payload->stats);
            payload->cancelled = cancel.load();
            payload->silent_check = silent_check;
            PostMessageW(target, WM_APP_SYNC_DONE, 0, reinterpret_cast<LPARAM>(payload));
        });
    }

    void start_oca_fetch(AppState& st, bool force_refresh, bool silent_check) {
        if (st.oca_fetching.exchange(true)) {
            return;
        }
        if (st.oca_thread.joinable()) {
            st.oca_thread.join();
        }
        EnableWindow(GetDlgItem(st.pages[kTabOca], IDC_OCA_CHECK), FALSE);
        update_status_bar(st);

        HWND target = st.main_hwnd;
        const auto cache_dir = st.ctx.cache_dir;
        const bool insecure = st.settings.insecure;
        const auto ca_override = st.ctx.app_dir / "curl-ca-bundle.crt";

        st.oca_thread = std::thread(
            [target, cache_dir, insecure, ca_override, force_refresh, silent_check, &cancel = st.sync_cancel]() {
                oca_releases::FetchOptions opts;
                opts.force_refresh = force_refresh;
                opts.insecure = insecure;
                opts.ca_override = ca_override;
                opts.cancel = &cancel;
                auto* payload = new OcaDonePayload();
                payload->stable = oca_releases::fetch_releases(oca_releases::Channel::Stable, cache_dir, opts);
                if (!cancel.load()) {
                    payload->canary = oca_releases::fetch_releases(oca_releases::Channel::Canary, cache_dir, opts);
                }
                payload->cancelled = cancel.load();
                payload->silent_check = silent_check;
                PostMessageW(target, WM_APP_OCA_DONE, 0, reinterpret_cast<LPARAM>(payload));
            });
    }

    void update_periodic_timer(AppState& st) {
        if (!st.main_hwnd) return;
        KillTimer(st.main_hwnd, kTimerPeriodicCheck);
        if (st.settings.notify_app_updates || st.settings.notify_oca_updates) {
            const UINT hrs = static_cast<UINT>(std::clamp(st.settings.check_interval_hours, 1, 24));
            SetTimer(st.main_hwnd, kTimerPeriodicCheck, hrs * 3600000u, nullptr);
        }
    }

    void check_and_notify_updates(AppState& st) {
        bool show_oca = false;
        std::string oca_tag;
        if (st.settings.notify_oca_updates && st.sys.oca_installed && !st.sys.oca_version.empty()) {
            const auto& rels =
                (st.settings.oca_channel == oca_releases::Channel::Canary) ? st.oca_canary : st.oca_stable;
            if (!rels.empty() && version::compare(rels.front().tag, st.sys.oca_version) > 0) {
                oca_tag = rels.front().tag;
                if (oca_tag != st.settings.last_notified_oca) {
                    show_oca = true;
                }
            }
        }

        size_t app_updates = 0;
        std::string apps_sig;
        if (st.settings.notify_app_updates) {
            for (const auto& r : st.installed_rows) {
                if (r.has_update) {
                    ++app_updates;
                    if (!apps_sig.empty()) apps_sig += ",";
                    apps_sig += r.app.id + "=" + r.available_version;
                }
            }
        }
        const bool show_apps = (app_updates > 0 && apps_sig != st.settings.last_notified_apps);
        if (!show_oca && !show_apps) {
            return;
        }

        std::wstring body;
        if (show_oca) {
            const std::wstring ch_w = i18n::tr(
                st.settings.oca_channel == oca_releases::Channel::Canary ? IDS_OCA_CH_CANARY : IDS_OCA_CH_STABLE);
            body += i18n::tr_fmt(IDS_BALLOON_OCA_LINE, {i18n::utf8_to_wide(oca_tag), ch_w}) + L"\n";
            st.settings.last_notified_oca = oca_tag;
        }
        if (show_apps) {
            body += i18n::tr_fmt(IDS_BALLOON_APPS_LINE, {std::to_wstring(app_updates)}) + L"\n";
            st.settings.last_notified_apps = apps_sig;
        }
        body += i18n::tr(IDS_BALLOON_CLICK_HINT);

        save_settings(st.settings);
        tray_show_balloon(st, i18n::tr(IDS_BALLOON_TITLE), body, show_oca ? kTabOca : kTabInstalled);
    }

    void refresh_all_tabs(AppState& st, bool invalidate_icons) {
        st.state_db.load();
        st.media_cache.set_insecure(st.settings.insecure);
        if (invalidate_icons) {
            catalog_clear_icon_refs(st);
            details_view_clear_icon_refs(st);
            st.media_cache.invalidate_pkg_icons();
        }
        catalog_refresh(st);
        installed_refresh(st);
        oca_refresh(st);
        repos_refresh(st);
        if (st.active_tab == kTabSettings) {
            settings_refresh(st);
        }
        update_status_bar(st);
    }

    void sync_menu_checks(AppState& st) {
        HMENU menu = GetMenu(st.main_hwnd);
        if (!menu) return;
        CheckMenuItem(menu, IDM_OPT_SILENT, MF_BYCOMMAND | (st.settings.silent ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_OPT_NORESTART, MF_BYCOMMAND | (st.settings.norestart ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_OPT_FORCE, MF_BYCOMMAND | (st.settings.force ? MF_CHECKED : MF_UNCHECKED));

        UINT arch_id = IDM_OPT_ARCH_AUTO;
        if (st.settings.preferred_arch == model::Arch::X86) arch_id = IDM_OPT_ARCH_X86;
        else if (st.settings.preferred_arch == model::Arch::X64) arch_id = IDM_OPT_ARCH_X64;
        CheckMenuRadioItem(menu, IDM_OPT_ARCH_AUTO, IDM_OPT_ARCH_X64, arch_id, MF_BYCOMMAND);
    }

    void retranslate_all(AppState& st) {
        SetWindowTextW(st.main_hwnd, i18n::tr(IDS_APP_TITLE).c_str());

        HMENU old_menu = GetMenu(st.main_hwnd);
        HMENU new_menu = build_main_menu();
        SetMenu(st.main_hwnd, new_menu);
        if (old_menu) DestroyMenu(old_menu);
        sync_menu_checks(st);

        const UINT tab_ids[kTabCount] = {IDS_TAB_CATALOG, IDS_TAB_INSTALLED, IDS_TAB_OCA, IDS_TAB_REPOSITORIES,
                                         IDS_TAB_SETTINGS};
        for (int i = 0; i < kTabCount; ++i) {
            std::wstring lbl = i18n::tr(tab_ids[i]);
            TCITEMW ti{};
            ti.mask = TCIF_TEXT;
            ti.pszText = lbl.data();
            TabCtrl_SetItem(st.tab_hwnd, i, &ti);
        }

        catalog_retranslate(st);
        installed_retranslate(st);
        oca_retranslate(st);
        repos_retranslate(st);
        settings_retranslate(st);
        tray_update_tip(st);
        update_status_bar(st);
        DrawMenuBar(st.main_hwnd);
    }

    int run(HINSTANCE instance, const model::AppConfig& ctx, const cli::ParsedArgs& args, int show_cmd) {
        HANDLE mutex = CreateMutexW(nullptr, FALSE, kSingleInstanceMutex);
        if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            if (!args.tray) {
                if (HWND existing = FindWindowW(kMainClass, nullptr)) {
                    PostMessageW(existing, WM_APP_RESTORE, 0, 0);
                }
            }
            CloseHandle(mutex);
            return 0;
        }

        g_taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
        const HRESULT ole_hr = OleInitialize(nullptr);

        INITCOMMONCONTROLSEX icc{};
        icc.dwSize = sizeof(icc);
        icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES | ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_PROGRESS_CLASS;
        InitCommonControlsEx(&icc);

        AppState st(ctx);
        st.single_instance_mutex = mutex;
        st.hinst = instance ? instance : GetModuleHandleW(nullptr);
        st.settings = load_settings();
        if (args.arch != model::Arch::Any) st.settings.preferred_arch = args.arch;
        if (args.force) st.settings.force = true;
        if (args.insecure) st.settings.insecure = true;
        if (args.norestart) st.settings.norestart = true;
        if (!args.silent) st.settings.silent = false;

        i18n::init(st.hinst, st.settings.language);
        st.sys = system::probe_system();
        st.elevated = is_process_elevated();
        st.oca_view_channel = st.settings.oca_channel;

        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
            st.ui_font = CreateFontIndirectW(&ncm.lfMessageFont);
            LOGFONTW bold_lf = ncm.lfMessageFont;
            bold_lf.lfWeight = FW_BOLD;
            st.bold_font = CreateFontIndirectW(&bold_lf);
        } else {
            st.ui_font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            st.bold_font = st.ui_font;
        }
        st.mono_font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, L"Courier New");
        st.tree_icons = create_folder_icons();

        HICON app_icon = LoadIconW(st.hinst, MAKEINTRESOURCEW(IDI_APP));
        HICON app_icon_sm =
            static_cast<HICON>(LoadImageW(st.hinst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
        st.app_icon_sm = app_icon_sm;

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = main_wnd_proc;
        wc.hInstance = st.hinst;
        wc.hIcon = app_icon;
        wc.hIconSm = app_icon_sm;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kMainClass;
        RegisterClassExW(&wc);

        WNDCLASSEXW pc{};
        pc.cbSize = sizeof(pc);
        pc.lpfnWndProc = page_wnd_proc;
        pc.hInstance = st.hinst;
        pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        pc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        pc.lpszClassName = kPageClass;
        RegisterClassExW(&pc);

        int init_x = st.settings.win_x;
        int init_y = st.settings.win_y;
        int init_w = std::max(720, st.settings.win_w);
        int init_h = std::max(540, st.settings.win_h);
        if (init_x != CW_USEDEFAULT && init_y != CW_USEDEFAULT) {
            RECT wr{init_x, init_y, init_x + init_w, init_y + init_h};
            if (!MonitorFromRect(&wr, MONITOR_DEFAULTTONULL)) {
                init_x = CW_USEDEFAULT;
                init_y = CW_USEDEFAULT;
            }
        }

        st.main_hwnd = CreateWindowExW(
            0, kMainClass, i18n::tr(IDS_APP_TITLE).c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            init_x, init_y, init_w, init_h, nullptr, build_main_menu(),
            st.hinst, nullptr);
        if (!st.main_hwnd) {
            if (st.single_instance_mutex) CloseHandle(st.single_instance_mutex);
            if (SUCCEEDED(ole_hr)) OleUninitialize();
            return 1;
        }
        SetWindowLongPtrW(st.main_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
        sync_menu_checks(st);

        st.tab_hwnd = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_TABSTOP, 0,
                                      0, 100, 100, st.main_hwnd,
                                      reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_MAIN_TAB)), st.hinst, nullptr);
        apply_font(st.tab_hwnd, st.ui_font);

        const UINT tab_ids[kTabCount] = {IDS_TAB_CATALOG, IDS_TAB_INSTALLED, IDS_TAB_OCA, IDS_TAB_REPOSITORIES,
                                         IDS_TAB_SETTINGS};
        for (int i = 0; i < kTabCount; ++i) {
            std::wstring lbl = i18n::tr(tab_ids[i]);
            TCITEMW ti{};
            ti.mask = TCIF_TEXT;
            ti.pszText = lbl.data();
            TabCtrl_InsertItem(st.tab_hwnd, i, &ti);

            st.pages[i] = CreateWindowExW(WS_EX_CONTROLPARENT, kPageClass, L"",
                                          WS_CHILD | WS_CLIPSIBLINGS | (i == 0 ? WS_VISIBLE : 0), 0, 0, 100, 100,
                                          st.main_hwnd, nullptr, st.hinst, nullptr);
            SetWindowLongPtrW(st.pages[i], GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
            enable_tab_theme(st.pages[i]);
        }

        st.status_hwnd = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                                         st.main_hwnd,
                                         reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_MAIN_STATUS)), st.hinst,
                                         nullptr);
        apply_font(st.status_hwnd, st.ui_font);

        st.sources = repo::load_sources_config(st.ctx.config_path);
        repo::SyncOptions local_opts;
        local_opts.force_update = false;
        local_opts.insecure = st.settings.insecure;
        local_opts.ca_override = st.ctx.app_dir / "curl-ca-bundle.crt";
        local_opts.base_dir = st.ctx.app_dir;
        st.repos = repo::load_cache(st.ctx.cache_dir, st.sources, local_opts);

        oca_releases::FetchOptions oca_local_opts;
        oca_local_opts.cache_only = true;
        st.oca_stable =
            oca_releases::fetch_releases(oca_releases::Channel::Stable, st.ctx.cache_dir, oca_local_opts).releases;
        st.oca_canary =
            oca_releases::fetch_releases(oca_releases::Channel::Canary, st.ctx.cache_dir, oca_local_opts).releases;

        st.media_cache.init(st.main_hwnd, WM_APP_MEDIA_READY, st.ctx.cache_dir, local_opts.ca_override,
                            st.settings.insecure);

        catalog_create(st, st.pages[kTabCatalog]);
        installed_create(st, st.pages[kTabInstalled]);
        oca_create(st, st.pages[kTabOca]);
        repos_create(st, st.pages[kTabRepos]);
        settings_create(st, st.pages[kTabSettings]);

        layout_main_window(st);
        update_status_bar(st);
        update_periodic_timer(st);

        if (args.tray) {
            tray_ensure(st);
            ShowWindow(st.main_hwnd, SW_HIDE);
            SetTimer(st.main_hwnd, kTimerStartupCheck, 15000, nullptr);
        } else {
            ShowWindow(st.main_hwnd, st.settings.maximized ? SW_SHOWMAXIMIZED : show_cmd);
            UpdateWindow(st.main_hwnd);
            if (st.settings.auto_sync_on_start) {
                if (!st.sources.empty()) start_repo_sync(st, true, false);
                start_oca_fetch(st, true, false);
            }
        }

        ACCEL accels[1] = {{FVIRTKEY, VK_F5, IDM_FILE_SYNC}};
        HACCEL hAccel = CreateAcceleratorTableW(accels, 1);

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && st.active_tab == kTabCatalog &&
                details_view_handle_escape(st)) {
                continue;
            }
            if (hAccel && TranslateAcceleratorW(st.main_hwnd, hAccel, &msg)) {
                continue;
            }
            if (IsDialogMessageW(st.details_open && st.active_tab == kTabCatalog ? st.details_hwnd
                                                                                 : st.pages[st.active_tab],
                                 &msg)) {
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        st.sync_cancel.store(true);
        if (st.sync_thread.joinable()) st.sync_thread.join();
        if (st.oca_thread.joinable()) st.oca_thread.join();
        if (st.uninstall_thread.joinable()) st.uninstall_thread.join();
        if (st.main_hwnd && IsWindow(st.main_hwnd)) {
            catalog_clear_icon_refs(st);
            details_view_clear_icon_refs(st);
            tray_remove(st);
            DestroyWindow(st.main_hwnd);
        }
        st.media_cache.shutdown();
        if (hAccel) DestroyAcceleratorTable(hAccel);
        if (st.pkg_icons_sm) ImageList_Destroy(st.pkg_icons_sm);
        if (st.tree_icons) ImageList_Destroy(st.tree_icons);
        if (st.mono_font) DeleteObject(st.mono_font);
        if (st.bold_font && st.bold_font != st.ui_font) DeleteObject(st.bold_font);
        if (st.ui_font && st.ui_font != GetStockObject(DEFAULT_GUI_FONT)) DeleteObject(st.ui_font);
        if (app_icon_sm) DestroyIcon(app_icon_sm);
        if (st.single_instance_mutex) CloseHandle(st.single_instance_mutex);
        if (SUCCEEDED(ole_hr)) OleUninitialize();
        return static_cast<int>(msg.wParam);
    }

} // namespace ocapps::gui
#endif
