#ifdef _WIN32
#include "internal.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <unordered_set>
#include "ocapps/core/net.hpp"
#include "ocapps/core/oca.hpp"
#include "ocapps/core/utils.hpp"

namespace ocapps::gui {

    namespace {

        constexpr const wchar_t* kConfirmClass = L"OCAppsConfirmDlg";
        constexpr const wchar_t* kProgressClass = L"OCAppsProgressDlg";

        std::wstring fmt_pkg_title(const model::Package& p) {
            std::wstring s = i18n::utf8_to_wide(p.name);
            if (!p.version.empty()) s += L" (" + i18n::utf8_to_wide(p.version) + L")";
            if (p.requires_sys.arch != model::Arch::Any) {
                s += L" [" + i18n::utf8_to_wide(model::arch_to_string(p.requires_sys.arch)) + L"]";
            }
            return s;
        }

        bool enable_shutdown_privilege() {
            HANDLE tok = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
                return false;
            }
            TOKEN_PRIVILEGES tp{};
            const bool ok = LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid) != FALSE;
            if (ok) {
                tp.PrivilegeCount = 1;
                tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr);
            }
            const DWORD err = GetLastError();
            CloseHandle(tok);
            return ok && err == ERROR_SUCCESS;
        }

        struct ConfirmState {
            AppState* app = nullptr;
            const installer::InstallPlan* plan = nullptr;
            bool accepted = false;
            bool silent = true;
            std::unordered_set<std::string> selected_opt_ids;
            bool done = false;
            HWND hwnd = nullptr;
        };

        void update_confirm_count(ConfirmState& cs) {
            size_t n = cs.plan->requested.size() + cs.plan->required_deps.size();
            HWND opt_lv = GetDlgItem(cs.hwnd, IDC_DLG_OPT_LIST);
            if (opt_lv) {
                const int cnt = ListView_GetItemCount(opt_lv);
                for (int i = 0; i < cnt; ++i) {
                    if (ListView_GetCheckState(opt_lv, i)) ++n;
                }
            }
            SetWindowTextW(GetDlgItem(cs.hwnd, IDC_DLG_OK),
                           i18n::tr_fmt(IDS_BTN_INSTALL_N, {std::to_wstring(n)}).c_str());
        }

        LRESULT CALLBACK confirm_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* cs = reinterpret_cast<ConfirmState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_COMMAND:
                if (cs) {
                    const WORD id = LOWORD(wParam);
                    if (id == IDC_DLG_OK || id == IDOK) {
                        cs->silent = (SendMessageW(GetDlgItem(hwnd, IDC_DLG_SILENT), BM_GETCHECK, 0, 0) == BST_CHECKED);
                        HWND opt_lv = GetDlgItem(hwnd, IDC_DLG_OPT_LIST);
                        cs->selected_opt_ids.clear();
                        if (opt_lv && cs->plan) {
                            const int cnt = ListView_GetItemCount(opt_lv);
                            for (int i = 0; i < cnt && static_cast<size_t>(i) < cs->plan->optional_deps.size(); ++i) {
                                if (ListView_GetCheckState(opt_lv, i)) {
                                    cs->selected_opt_ids.insert(cs->plan->optional_deps[static_cast<size_t>(i)].id);
                                }
                            }
                        }
                        cs->accepted = true;
                        cs->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    if (id == IDC_DLG_CANCEL || id == IDCANCEL) {
                        cs->accepted = false;
                        cs->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                }
                break;
            case WM_NOTIFY:
                if (cs) {
                    auto* hdr = reinterpret_cast<NMHDR*>(lParam);
                    if (hdr->idFrom == IDC_DLG_OPT_LIST && hdr->code == LVN_ITEMCHANGED) {
                        update_confirm_count(*cs);
                    }
                }
                break;
            case WM_CTLCOLORSTATIC: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetBkMode(hdc, TRANSPARENT);
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
            }
            case WM_CLOSE:
                if (cs) {
                    cs->accepted = false;
                    cs->done = true;
                }
                DestroyWindow(hwnd);
                return 0;
            case WM_NCDESTROY:
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                return 0;
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        bool show_confirm_dialog(AppState& st, const installer::InstallPlan& plan, bool& silent_out,
                                 std::unordered_set<std::string>& selected_opt_out) {
            static bool registered = false;
            if (!registered) {
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = confirm_wnd_proc;
                wc.hInstance = st.hinst;
                wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
                wc.lpszClassName = kConfirmClass;
                RegisterClassExW(&wc);
                registered = true;
            }

            ConfirmState cs;
            cs.app = &st;
            cs.plan = &plan;
            cs.silent = st.settings.silent;

            const bool has_opt = !plan.optional_deps.empty();
            const int dlg_w = 470;
            const int dlg_h = has_opt ? 436 : 352;

            HWND dlg = CreateWindowExW(
                WS_EX_DLGMODALFRAME, kConfirmClass, i18n::tr(IDS_DLG_CONFIRM_TITLE).c_str(),
                WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, dlg_w, dlg_h, st.main_hwnd, nullptr, st.hinst,
                nullptr);
            if (!dlg) return false;
            cs.hwnd = dlg;
            SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&cs));
            win32::center_dialog(dlg, st.main_hwnd, dlg_w, dlg_h);

            RECT crc{};
            GetClientRect(dlg, &crc);
            const int cw = crc.right;
            const int ch = crc.bottom;
            const int pad = 12;

            auto mk = [&](const wchar_t* cls, const std::wstring& text, DWORD style, DWORD ex, int x, int y, int w,
                          int h, UINT id) {
                HWND ctl = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, x, y, w, h, dlg,
                                           reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), st.hinst, nullptr);
                apply_font(ctl, st.ui_font);
                return ctl;
            };

            int y = pad;
            HWND ico = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ICON, pad, y, 32, 32, dlg, nullptr,
                                       st.hinst, nullptr);
            SendMessageW(ico, STM_SETICON, reinterpret_cast<WPARAM>(LoadIconW(st.hinst, MAKEINTRESOURCEW(IDI_APP))), 0);
            mk(L"STATIC", i18n::tr(IDS_DLG_CONFIRM_HDR), SS_CENTERIMAGE, 0, pad + 40, y + 6, cw - 2 * pad - 40, 20,
               IDC_DLG_HEADER);
            y += 38;

            HWND lv = mk(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL, WS_EX_CLIENTEDGE, pad, y,
                         cw - 2 * pad, 145, IDC_DLG_LIST);
            ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
            set_lv_column(lv, 0, i18n::tr(IDS_COL_TYPE), 55);
            set_lv_column(lv, 1, i18n::tr(IDS_COL_PACKAGE), 210);
            set_lv_column(lv, 2, i18n::tr(IDS_COL_VERSION), 90);
            set_lv_column(lv, 3, i18n::tr(IDS_COL_ARCH), 55);

            int row_i = 0;
            auto add_row = [&](const wchar_t* tag, const model::Package& p) {
                std::wstring t = tag;
                std::wstring name = i18n::utf8_to_wide(p.name);
                std::wstring ver = i18n::utf8_to_wide(p.version);
                std::wstring arch = (p.requires_sys.arch == model::Arch::Any)
                    ? L"any"
                    : i18n::utf8_to_wide(model::arch_to_string(p.requires_sys.arch));
                LVITEMW it{};
                it.mask = LVIF_TEXT;
                it.iItem = row_i;
                it.pszText = t.data();
                ListView_InsertItem(lv, &it);
                ListView_SetItemText(lv, row_i, 1, name.data());
                ListView_SetItemText(lv, row_i, 2, ver.data());
                ListView_SetItemText(lv, row_i, 3, arch.data());
                ++row_i;
            };
            for (const auto& p : plan.requested) add_row(L"[pkg]", p);
            for (const auto& p : plan.required_deps) add_row(L"[dep]", p);
            y += 153;

            if (has_opt) {
                mk(L"BUTTON", i18n::tr(IDS_GRP_OPT_DEPS), BS_GROUPBOX, 0, pad, y, cw - 2 * pad, 82, IDC_DLG_OPT_GRP);
                HWND olv = mk(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER, WS_EX_CLIENTEDGE,
                              pad + 8, y + 18, cw - 2 * pad - 16, 56, IDC_DLG_OPT_LIST);
                ListView_SetExtendedListViewStyle(olv, LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES);
                set_lv_column(olv, 0, L"", cw - 2 * pad - 36);
                for (size_t i = 0; i < plan.optional_deps.size(); ++i) {
                    std::wstring txt = fmt_pkg_title(plan.optional_deps[i]);
                    LVITEMW it{};
                    it.mask = LVIF_TEXT;
                    it.iItem = static_cast<int>(i);
                    it.pszText = txt.data();
                    ListView_InsertItem(olv, &it);
                }
                y += 88;
            }

            std::wstring notice;
            for (const auto& p : plan.requested) {
                if (!p.oca.spoof.empty() || p.oca.wined3d) {
                    if (!notice.empty()) notice += L"\r\n";
                    notice += L"OCA: " + i18n::utf8_to_wide(p.name) + L" -> " +
                        i18n::utf8_to_wide(oca::resolve_spoof_version(p.oca.spoof));
                    if (p.oca.wined3d) notice += L" + WineD3D";
                }
            }
            for (const auto& w : plan.warnings) {
                if (!notice.empty()) notice += L"\r\n";
                notice += L"! " + i18n::utf8_to_wide(w);
            }
            if (!notice.empty()) {
                mk(L"EDIT", notice, ES_MULTILINE | ES_READONLY | WS_VSCROLL, WS_EX_CLIENTEDGE, pad, y, cw - 2 * pad,
                   48, IDC_DLG_NOTICE);
            }

            const int bot_y = ch - pad - 26;
            HWND chk = mk(L"BUTTON", i18n::tr(IDS_CHK_SILENT), WS_TABSTOP | BS_AUTOCHECKBOX, 0, pad, bot_y + 3, 150,
                          20, IDC_DLG_SILENT);
            SendMessageW(chk, BM_SETCHECK, cs.silent ? BST_CHECKED : BST_UNCHECKED, 0);

            HWND btn_cancel =
                mk(L"BUTTON", i18n::tr(IDS_BTN_CANCEL), WS_TABSTOP | BS_PUSHBUTTON, 0, cw - pad - 88, bot_y, 88, 26,
                   IDC_DLG_CANCEL);
            (void)btn_cancel;
            mk(L"BUTTON", L"", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, cw - pad - 88 - 8 - 108, bot_y, 108, 26, IDC_DLG_OK);
            update_confirm_count(cs);

            EnableWindow(st.main_hwnd, FALSE);
            MSG msg{};
            while (!cs.done) {
                const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
                if (r <= 0) {
                    if (r == 0) PostQuitMessage(static_cast<int>(msg.wParam));
                    cs.accepted = false;
                    break;
                }
                if (IsDialogMessageW(dlg, &msg)) continue;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (IsWindow(dlg)) {
                DestroyWindow(dlg);
            }
            EnableWindow(st.main_hwnd, TRUE);
            SetForegroundWindow(st.main_hwnd);

            silent_out = cs.silent;
            selected_opt_out = std::move(cs.selected_opt_ids);
            return cs.accepted;
        }

        struct StagePayload {
            size_t index = 0;
            size_t total_pkgs = 0;
            std::wstring pkg_title;
            installer::Stage stage = installer::Stage::Downloading;
            uint64_t done = 0;
            uint64_t total = 0;
            double speed_bps = 0.0;
        };

        struct DonePayload {
            bool reboot_required = false;
            bool cancelled = false;
            bool had_error = false;
        };

        struct CpuWarnReq {
            std::wstring text;
            std::mutex mu;
            std::condition_variable cv;
            bool answered = false;
            bool allow = false;
        };

        struct ProgressState {
            AppState* app = nullptr;
            bool download_only = false;
            bool finished = false;
            bool done_loop = false;
            bool reboot_required = false;
            std::atomic<bool> cancel{false};
            std::mutex warn_mu;
            std::condition_variable warn_cv;
            std::thread worker;
            HWND hwnd = nullptr;
        };

        std::wstring stage_label(installer::Stage st) {
            switch (st) {
            case installer::Stage::Downloading:
                return i18n::tr(IDS_STAGE_DOWNLOADING);
            case installer::Stage::Verifying:
                return i18n::tr(IDS_STAGE_VERIFYING);
            case installer::Stage::Inspecting:
                return i18n::tr(IDS_STAGE_INSPECTING);
            case installer::Stage::Extracting:
                return i18n::tr(IDS_STAGE_EXTRACTING);
            case installer::Stage::Installing:
                return i18n::tr(IDS_STAGE_INSTALLING);
            case installer::Stage::ApplyingOca:
                return i18n::tr(IDS_STAGE_OCA);
            case installer::Stage::SavingState:
                return i18n::tr(IDS_STAGE_SAVING);
            case installer::Stage::Done:
            default:
                return i18n::tr(IDS_STAGE_DONE);
            }
        }

        LRESULT CALLBACK progress_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* ps = reinterpret_cast<ProgressState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_APP_INST_STAGE: {
                auto* sp = reinterpret_cast<StagePayload*>(lParam);
                if (ps && sp) {
                    const UINT hdr_id = ps->download_only ? IDS_DLG_DOWNLOADING_FMT : IDS_DLG_INSTALLING_FMT;
                    SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_CUR_PKG),
                                   i18n::tr_fmt(hdr_id, {std::to_wstring(sp->index + 1),
                                                         std::to_wstring(sp->total_pkgs), sp->pkg_title})
                                       .c_str());
                    SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), stage_label(sp->stage).c_str());

                    HWND pb_item = GetDlgItem(hwnd, IDC_DLG_PB_ITEM);
                    if (sp->stage == installer::Stage::Downloading && sp->total > 0) {
                        const int pos = static_cast<int>((sp->done * 1000ull) / sp->total);
                        SendMessageW(pb_item, PBM_SETPOS, std::clamp(pos, 0, 1000), 0);
                        const int pct = static_cast<int>((sp->done * 100ull) / sp->total);
                        const std::wstring stats = std::to_wstring(pct) + L"% - " + format_bytes(sp->done) +
                            L" / " + format_bytes(sp->total) + L" - " + win32::format_speed_bps(sp->speed_bps);
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STATS), stats.c_str());
                    } else if (sp->stage == installer::Stage::Downloading && sp->done > 0) {
                        const std::wstring stats =
                            format_bytes(sp->done) + L" - " + win32::format_speed_bps(sp->speed_bps);
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STATS), stats.c_str());
                    } else if (sp->stage == installer::Stage::Done) {
                        SendMessageW(pb_item, PBM_SETPOS, 1000, 0);
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STATS), L"100%");
                    } else {
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STATS), L"");
                    }

                    const int total_pos = static_cast<int>(sp->index * 100u +
                                                           ((sp->stage == installer::Stage::Done) ? 100u :
                                                            (sp->total > 0 ? (sp->done * 100ull) / sp->total : 0u)));
                    SendMessageW(GetDlgItem(hwnd, IDC_DLG_PB_TOTAL), PBM_SETPOS, total_pos, 0);
                    SetWindowTextW(
                        GetDlgItem(hwnd, IDC_DLG_OVERALL_LBL),
                        i18n::tr_fmt(IDS_DLG_OVERALL_FMT, {std::to_wstring(sp->index + 1), std::to_wstring(sp->total_pkgs)})
                            .c_str());
                }
                delete sp;
                return 0;
            }
            case WM_APP_INST_LOG: {
                auto* text = reinterpret_cast<std::wstring*>(lParam);
                if (ps && text) {
                    win32::append_edit_log(GetDlgItem(hwnd, IDC_DLG_LOG), *text);
                }
                delete text;
                return 0;
            }
            case WM_APP_INST_CPU_WARN: {
                auto* req = reinterpret_cast<CpuWarnReq*>(lParam);
                if (req) {
                    const std::wstring body = i18n::tr_fmt(IDS_MSG_CPU_WARN_BODY, {req->text});
                    const int ans = MessageBoxW(hwnd, body.c_str(), i18n::tr(IDS_MSG_CPU_WARN_TITLE).c_str(),
                                                MB_YESNO | MB_ICONWARNING);
                    {
                        std::lock_guard<std::mutex> lk(req->mu);
                        req->allow = (ans == IDYES);
                        req->answered = true;
                    }
                    req->cv.notify_one();
                }
                return 0;
            }
            case WM_APP_INST_DONE: {
                auto* dp = reinterpret_cast<DonePayload*>(lParam);
                if (ps && dp) {
                    ps->finished = true;
                    ps->reboot_required = dp->reboot_required;
                    if (ps->worker.joinable()) ps->worker.join();
                    UINT st_id = IDS_STAGE_DONE;
                    if (dp->cancelled) st_id = IDS_STAGE_CANCELLED;
                    else if (dp->had_error) st_id = IDS_STAGE_FAILED;
                    SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(st_id).c_str());
                    if (!dp->cancelled && !dp->had_error) {
                        SendMessageW(GetDlgItem(hwnd, IDC_DLG_PB_ITEM), PBM_SETPOS, 1000, 0);
                    }
                    SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_CANCEL), i18n::tr(IDS_BTN_CLOSE).c_str());
                    EnableWindow(GetDlgItem(hwnd, IDC_DLG_CANCEL), TRUE);
                    if (dp->reboot_required) {
                        win32::append_edit_log(GetDlgItem(hwnd, IDC_DLG_LOG), i18n::tr(IDS_MSG_REBOOT_RECOMMENDED));
                        ShowWindow(GetDlgItem(hwnd, IDC_DLG_REBOOT), SW_SHOW);
                    }
                }
                delete dp;
                return 0;
            }
            case WM_COMMAND:
                if (ps) {
                    const WORD id = LOWORD(wParam);
                    if (id == IDC_DLG_CANCEL || id == IDCANCEL) {
                        if (ps->finished) {
                            ps->done_loop = true;
                            DestroyWindow(hwnd);
                        } else {
                            ps->cancel.store(true);
                            EnableWindow(GetDlgItem(hwnd, IDC_DLG_CANCEL), FALSE);
                        }
                        return 0;
                    }
                    if (id == IDC_DLG_REBOOT && ps->finished) {
                        enable_shutdown_privilege();
                        if (!ExitWindowsEx(EWX_REBOOT, 0)) {
                            MessageBoxW(hwnd, L"Failed to initiate system reboot (insufficient privileges).",
                                        i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONERROR | MB_OK);
                        }
                        return 0;
                    }
                }
                break;
            case WM_CTLCOLORSTATIC: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetBkMode(hdc, TRANSPARENT);
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
            }
            case WM_CLOSE:
                if (ps) {
                    if (!ps->finished) {
                        ps->cancel.store(true);
                        ps->warn_cv.notify_all();
                        EnableWindow(GetDlgItem(hwnd, IDC_DLG_CANCEL), FALSE);
                        return 0;
                    }
                    ps->done_loop = true;
                }
                DestroyWindow(hwnd);
                return 0;
            case WM_NCDESTROY:
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                return 0;
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        void run_progress_dialog(AppState& st, const std::vector<model::Package>& queue, bool download_only,
                                 bool silent_mode) {
            static bool registered = false;
            if (!registered) {
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = progress_wnd_proc;
                wc.hInstance = st.hinst;
                wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
                wc.lpszClassName = kProgressClass;
                RegisterClassExW(&wc);
                registered = true;
            }

            ProgressState ps;
            ps.app = &st;
            ps.download_only = download_only;

            const int dlg_w = 500;
            const int dlg_h = 370;
            HWND dlg = CreateWindowExW(
                WS_EX_DLGMODALFRAME, kProgressClass,
                i18n::tr(download_only ? IDS_DLG_DL_TITLE : IDS_DLG_PROGRESS_TITLE).c_str(),
                WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, dlg_w, dlg_h, st.main_hwnd, nullptr, st.hinst,
                nullptr);
            if (!dlg) return;
            ps.hwnd = dlg;
            SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&ps));
            win32::center_dialog(dlg, st.main_hwnd, dlg_w, dlg_h);

            RECT crc{};
            GetClientRect(dlg, &crc);
            const int cw = crc.right;
            const int ch = crc.bottom;
            const int pad = 12;

            auto mk = [&](const wchar_t* cls, const std::wstring& text, DWORD style, DWORD ex, int x, int y, int w,
                          int h, UINT id, HFONT font = nullptr) {
                HWND ctl = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, x, y, w, h, dlg,
                                           reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), st.hinst, nullptr);
                apply_font(ctl, font ? font : st.ui_font);
                return ctl;
            };

            int y = pad;
            mk(L"STATIC", L"", 0, 0, pad, y, cw - 2 * pad, 18, IDC_DLG_CUR_PKG, st.bold_font);
            y += 22;
            mk(L"STATIC", i18n::tr(IDS_STAGE_DOWNLOADING), 0, 0, pad, y, cw - 2 * pad, 16, IDC_DLG_STAGE);
            y += 20;
            HWND pb_item = mk(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, pad, y, cw - 2 * pad, 18, IDC_DLG_PB_ITEM);
            SendMessageW(pb_item, PBM_SETRANGE32, 0, 1000);
            y += 22;
            mk(L"STATIC", L"", 0, 0, pad, y, cw - 2 * pad, 16, IDC_DLG_STATS);
            y += 22;
            mk(L"STATIC", i18n::tr_fmt(IDS_DLG_OVERALL_FMT, {L"1", std::to_wstring(queue.size())}), 0, 0, pad, y,
               cw - 2 * pad, 16, IDC_DLG_OVERALL_LBL);
            y += 20;
            HWND pb_tot = mk(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, pad, y, cw - 2 * pad, 14, IDC_DLG_PB_TOTAL);
            SendMessageW(pb_tot, PBM_SETRANGE32, 0, static_cast<LPARAM>(std::max<size_t>(1, queue.size()) * 100u));
            y += 22;

            const int bot_y = ch - pad - 26;
            const int hint_y = bot_y - 22;
            const int log_h = std::max(70, hint_y - y - 6);
            mk(L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, WS_EX_CLIENTEDGE, pad, y,
               cw - 2 * pad, log_h, IDC_DLG_LOG, st.mono_font);
            mk(L"STATIC", i18n::tr(IDS_DLG_CANCEL_HINT), 0, 0, pad, hint_y, cw - 2 * pad, 18, IDC_DLG_HINT);

            HWND btn_reboot = CreateWindowExW(
                0, L"BUTTON", i18n::tr(IDS_BTN_RESTART_NOW).c_str(), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, pad, bot_y,
                120, 26, dlg, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_DLG_REBOOT)), st.hinst, nullptr);
            apply_font(btn_reboot, st.ui_font);

            mk(L"BUTTON", i18n::tr(IDS_BTN_CANCEL), WS_TABSTOP | BS_DEFPUSHBUTTON, 0, cw - pad - 96, bot_y, 96, 26,
               IDC_DLG_CANCEL);

            const auto ctx = st.ctx;
            const auto settings = st.settings;
            const auto sys = st.sys;
            const auto pkgs = queue;
            HWND target = dlg;

            ps.worker = std::thread([target, ctx, settings, sys, pkgs, download_only, silent_mode, &ps]() {
                db::StateDB worker_db(ctx.db_path);
                auto* done_pl = new DonePayload();

                auto post_log = [target](std::wstring line) {
                    PostMessageW(target, WM_APP_INST_LOG, 0, reinterpret_cast<LPARAM>(new std::wstring(std::move(line))));
                };

                for (size_t i = 0; i < pkgs.size(); ++i) {
                    if (ps.cancel.load()) {
                        done_pl->cancelled = true;
                        break;
                    }
                    const auto& pkg = pkgs[i];
                    const std::wstring title = fmt_pkg_title(pkg);
                    post_log(L"[" + std::to_wstring(i + 1) + L"/" + std::to_wstring(pkgs.size()) + L"] " + title);

                    auto dl_start = std::chrono::steady_clock::now();
                    auto last_post = dl_start - std::chrono::milliseconds(200);
                    uint64_t resume_base = 0;
                    bool base_set = false;

                    auto emit_stage = [&](installer::Stage stage, uint64_t done, uint64_t total) {
                        const auto now = std::chrono::steady_clock::now();
                        if (stage == installer::Stage::Downloading) {
                            if (!base_set) {
                                dl_start = now;
                                resume_base = done;
                                base_set = true;
                            }
                            const auto ms =
                                std::chrono::duration_cast<std::chrono::milliseconds>(now - last_post).count();
                            if (ms < 80 && (total == 0 || done < total)) {
                                return;
                            }
                            last_post = now;
                        } else {
                            base_set = false;
                        }
                        const double elapsed =
                            std::chrono::duration_cast<std::chrono::duration<double>>(now - dl_start).count();
                        const double speed = (elapsed > 0.05 && done > resume_base)
                            ? static_cast<double>(done - resume_base) / elapsed
                            : 0.0;

                        auto* sp = new StagePayload();
                        sp->index = i;
                        sp->total_pkgs = pkgs.size();
                        sp->pkg_title = title;
                        sp->stage = stage;
                        sp->done = done;
                        sp->total = total;
                        sp->speed_bps = speed;
                        PostMessageW(target, WM_APP_INST_STAGE, 0, reinterpret_cast<LPARAM>(sp));
                    };

                    if (download_only) {
                        const auto resolved = system::resolve_package(pkg, sys, settings.preferred_arch);
                        if (!resolved.available) {
                            post_log(L"  Error: " + i18n::utf8_to_wide(resolved.reason));
                            done_pl->had_error = true;
                            continue;
                        }
                        const model::Package& eff = resolved.effective;
                        if (!utils::is_safe_id(eff.id)) {
                            post_log(L"  Error: Unsafe package ID.");
                            done_pl->had_error = true;
                            continue;
                        }
                        const std::filesystem::path dl_dir = ctx.cache_dir / "downloads";
                        std::error_code ec;
                        std::filesystem::create_directories(dl_dir, ec);
                        const std::filesystem::path dest = dl_dir / installer::package_download_filename(eff);

                        net::DownloadOptions dl_opts;
                        dl_opts.insecure = settings.insecure;
                        dl_opts.resume = true;
                        dl_opts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
                        dl_opts.cancel = &ps.cancel;
                        dl_opts.on_progress = [&](uint64_t d, uint64_t t) {
                            emit_stage(installer::Stage::Downloading, d, t);
                        };
                        const auto res = net::download_file(eff.url, dest, dl_opts);
                        if (res.cancelled) {
                            done_pl->cancelled = true;
                            post_log(L"  Cancelled (.part kept for resume).");
                            break;
                        }
                        if (!res.ok) {
                            post_log(L"  Error: " + i18n::utf8_to_wide(res.error));
                            done_pl->had_error = true;
                            continue;
                        }
                        if (!settings.skip_checksum && !eff.sha256.empty()) {
                            emit_stage(installer::Stage::Verifying, 0, 0);
                            if (!utils::equals_ci(net::sha256_file(dest), eff.sha256)) {
                                std::filesystem::remove(dest, ec);
                                post_log(L"  Error: SHA-256 mismatch (file removed).");
                                done_pl->had_error = true;
                                continue;
                            }
                        }
                        emit_stage(installer::Stage::Done, 1, 1);
                        post_log(L"  Saved: " + dest.wstring());
                    } else {
                        installer::InstallOptions iopts;
                        iopts.skip_checksum = settings.skip_checksum;
                        iopts.silent = silent_mode;
                        iopts.norestart = settings.norestart;
                        iopts.force = settings.force;
                        iopts.insecure = settings.insecure;
                        iopts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
                        iopts.download_dir = ctx.cache_dir / "downloads";
                        iopts.cancel = &ps.cancel;
                        iopts.on_progress = [&](installer::Stage s, uint64_t d, uint64_t t) { emit_stage(s, d, t); };
                        iopts.on_cpu_warning = [target, &ps](std::string_view warn) -> bool {
                            if (ps.cancel.load()) return false;
                            CpuWarnReq req;
                            req.text = i18n::utf8_to_wide(warn);
                            if (!PostMessageW(target, WM_APP_INST_CPU_WARN, 0, reinterpret_cast<LPARAM>(&req))) {
                                return false;
                            }
                            std::unique_lock<std::mutex> lk(req.mu);
                            while (!req.answered && !ps.cancel.load()) {
                                req.cv.wait_for(lk, std::chrono::milliseconds(100));
                            }
                            return req.answered && req.allow;
                        };

                        installer::ActionResult res;
                        try {
                            res = installer::install_package(pkg, worker_db, sys, iopts);
                        } catch (const std::exception& e) {
                            res.ok = false;
                            res.error = e.what();
                        }
                        for (const auto& w : res.warnings) {
                            post_log(L"  Warning: " + i18n::utf8_to_wide(w));
                        }
                        if (res.cancelled) {
                            done_pl->cancelled = true;
                            post_log(L"  Cancelled (.part kept for resume).");
                            break;
                        }
                        if (!res.ok) {
                            post_log(L"  Error: " + i18n::utf8_to_wide(res.error));
                            done_pl->had_error = true;
                            continue;
                        }
                        done_pl->reboot_required = done_pl->reboot_required || res.reboot_required;
                        post_log(L"  Done.");
                    }
                }

                PostMessageW(target, WM_APP_INST_DONE, 0, reinterpret_cast<LPARAM>(done_pl));
            });

            EnableWindow(st.main_hwnd, FALSE);
            MSG msg{};
            while (!ps.done_loop) {
                const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
                if (r <= 0) {
                    if (r == 0) PostQuitMessage(static_cast<int>(msg.wParam));
                    break;
                }
                if (IsDialogMessageW(dlg, &msg)) continue;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            ps.cancel.store(true);
            if (ps.worker.joinable()) {
                ps.worker.join();
            }
            if (IsWindow(dlg)) {
                DestroyWindow(dlg);
            }
            EnableWindow(st.main_hwnd, TRUE);
            SetForegroundWindow(st.main_hwnd);
        }

    } // namespace

    void run_install_flow(AppState& st, const std::vector<model::Package>& selected_pkgs, bool force_override) {
        if (selected_pkgs.empty()) return;
        if (needs_vista_uac(st)) {
            prompt_relaunch_elevated(st);
            return;
        }

        const bool force = st.settings.force || force_override;
        installer::InstallPlan plan;
        try {
            plan = installer::build_install_plan(selected_pkgs, st.repos, st.state_db, st.sys, false, force, {},
                                                 st.settings.preferred_arch);
        } catch (const std::exception& e) {
            MessageBoxW(st.main_hwnd, i18n::utf8_to_wide(e.what()).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                        MB_ICONERROR | MB_OK);
            return;
        }
        if (!plan.errors.empty()) {
            std::wstring errs;
            for (const auto& e : plan.errors) {
                if (!errs.empty()) errs += L"\n";
                errs += L"- " + i18n::utf8_to_wide(e);
            }
            MessageBoxW(st.main_hwnd, i18n::tr_fmt(IDS_MSG_PLAN_ERRORS, {errs}).c_str(),
                        i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONERROR | MB_OK);
            return;
        }
        if (plan.requested.empty() && plan.required_deps.empty()) {
            MessageBoxW(st.main_hwnd, i18n::tr(IDS_MSG_ALREADY_UP_TO_DATE).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                        MB_ICONINFORMATION | MB_OK);
            return;
        }

        bool silent_mode = st.settings.silent;
        std::unordered_set<std::string> selected_opt_ids;
        if (!show_confirm_dialog(st, plan, silent_mode, selected_opt_ids)) {
            return;
        }

        const auto queue = plan.ordered_queue_selected(true, selected_opt_ids);
        if (queue.empty()) return;
        run_progress_dialog(st, queue, false, silent_mode);
        st.selected_keys.clear();
        refresh_all_tabs(st, true);
    }

    void run_download_flow(AppState& st, const std::vector<model::Package>& selected_pkgs) {
        if (selected_pkgs.empty()) return;
        run_progress_dialog(st, selected_pkgs, true, st.settings.silent);
        settings_refresh(st);
    }

} // namespace ocapps::gui
#endif
