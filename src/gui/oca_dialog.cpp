#ifdef _WIN32
#include "internal.hpp"

#include <shellapi.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include "ocapps/core/net.hpp"
#include "ocapps/core/utils.hpp"

namespace ocapps::gui {

    namespace {

        constexpr const wchar_t* kCanaryDlgClass = L"OCAppsOcaCanaryDlg";
        constexpr const wchar_t* kOcaDlClass = L"OCAppsOcaDlDlg";

        struct CanaryDlgState {
            const oca_releases::Release* rel = nullptr;
            std::vector<int> visible_assets;
            int selected_asset = 0;
            bool accepted = false;
            bool done = false;
        };

        LRESULT CALLBACK canary_dlg_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* cs = reinterpret_cast<CanaryDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_COMMAND:
                if (cs) {
                    const WORD id = LOWORD(wParam);
                    if (id == IDC_OCADLG_CONFIRM) {
                        const bool checked = (SendMessageW(GetDlgItem(hwnd, IDC_OCADLG_CONFIRM), BM_GETCHECK, 0, 0) == BST_CHECKED);
                        EnableWindow(GetDlgItem(hwnd, IDC_OCADLG_OK), checked ? TRUE : FALSE);
                        return 0;
                    }
                    if (id >= IDC_OCADLG_VAR_BASE && id < IDC_OCADLG_VAR_BASE + 8) {
                        const size_t pos = static_cast<size_t>(id - IDC_OCADLG_VAR_BASE);
                        if (pos < cs->visible_assets.size()) {
                            cs->selected_asset = cs->visible_assets[pos];
                        }
                        return 0;
                    }
                    if (id == IDC_OCADLG_OK || id == IDOK) {
                        if (IsWindowEnabled(GetDlgItem(hwnd, IDC_OCADLG_OK))) {
                            cs->accepted = true;
                            cs->done = true;
                            DestroyWindow(hwnd);
                        }
                        return 0;
                    }
                    if (id == IDC_OCADLG_CANCEL || id == IDCANCEL) {
                        cs->accepted = false;
                        cs->done = true;
                        DestroyWindow(hwnd);
                        return 0;
                    }
                }
                break;
            case WM_CTLCOLORSTATIC: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                HWND ctl = reinterpret_cast<HWND>(lParam);
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, GetSysColor(COLOR_BTNFACE));
                if (ctl && GetDlgCtrlID(ctl) == IDC_OCADLG_TITLE) {
                    SetTextColor(hdc, RGB(170, 24, 24));
                }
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

        bool show_canary_picker_dialog(AppState& st, const oca_releases::Release& rel, int& asset_idx) {
            static bool reg = false;
            if (!reg) {
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = canary_dlg_proc;
                wc.hInstance = st.hinst;
                wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
                wc.lpszClassName = kCanaryDlgClass;
                RegisterClassExW(&wc);
                reg = true;
            }

            CanaryDlgState cs;
            cs.rel = &rel;
            cs.visible_assets = oca_releases::eligible_asset_indices(rel, st.sys);
            if (cs.visible_assets.size() > 8) cs.visible_assets.resize(8);
            const int rec = oca_releases::recommend_asset_index(rel, st.sys);
            const bool init_in_vis =
                std::find(cs.visible_assets.begin(), cs.visible_assets.end(), asset_idx) != cs.visible_assets.end();
            cs.selected_asset = init_in_vis ? asset_idx
                                            : (!cs.visible_assets.empty() ? cs.visible_assets.front() : std::max(0, rec));
            if (!init_in_vis &&
                std::find(cs.visible_assets.begin(), cs.visible_assets.end(), rec) != cs.visible_assets.end()) {
                cs.selected_asset = rec;
            }

            const int num_assets = static_cast<int>(cs.visible_assets.size());
            const int var_grp_h = 28 + num_assets * 24 + 8;
            const int dlg_w = 500;
            const int dlg_h = 195 + var_grp_h;

            HWND dlg = CreateWindowExW(
                WS_EX_DLGMODALFRAME, kCanaryDlgClass, i18n::tr(IDS_OCA_CANARY_TITLE).c_str(),
                WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, dlg_w, dlg_h, st.main_hwnd, nullptr, st.hinst,
                nullptr);
            if (!dlg) return false;
            SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&cs));
            win32::center_dialog(dlg, st.main_hwnd, dlg_w, dlg_h);

            RECT crc{};
            GetClientRect(dlg, &crc);
            const int cw = crc.right;
            const int ch = crc.bottom;
            const int pad = 14;

            auto mk = [&](const wchar_t* cls, const std::wstring& txt, DWORD style, int x, int y, int w, int h,
                          UINT id, HFONT font = nullptr) {
                HWND c = CreateWindowExW(0, cls, txt.c_str(), WS_CHILD | WS_VISIBLE | style, x, y, w, h, dlg,
                                         reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), st.hinst, nullptr);
                apply_font(c, font ? font : st.ui_font);
                return c;
            };

            HWND ico = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ICON, pad, pad, 32, 32, dlg,
                                       reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_OCADLG_ICON)), st.hinst,
                                       nullptr);
            SendMessageW(ico, STM_SETICON, reinterpret_cast<WPARAM>(LoadIconW(nullptr, IDI_WARNING)), 0);

            mk(L"STATIC", i18n::tr(IDS_OCA_CANARY_WARN_HDR), SS_NOPREFIX, pad + 42, pad, cw - 2 * pad - 42, 32,
               IDC_OCADLG_TITLE, st.bold_font);
            const std::wstring body = i18n::tr_fmt(
                IDS_OCA_CANARY_WARN_BODY, {i18n::utf8_to_wide(rel.name), i18n::utf8_to_wide(rel.published_at)});
            mk(L"STATIC", body, SS_NOPREFIX, pad + 42, pad + 34, cw - 2 * pad - 42, 34, IDC_OCADLG_BODY);

            const int grp_y = pad + 76;
            HWND grp = mk(L"BUTTON", i18n::tr(IDS_OCA_VAR_GRP), BS_GROUPBOX, pad, grp_y, cw - 2 * pad, var_grp_h,
                          IDC_OCADLG_VAR_GRP);
            for (int i = 0; i < num_assets; ++i) {
                const int aidx = cs.visible_assets[static_cast<size_t>(i)];
                const std::wstring lbl =
                    oca_format_asset_label(rel.assets[static_cast<size_t>(aidx)], aidx == rec, st.sys);
                const DWORD st_flags = WS_TABSTOP | BS_AUTORADIOBUTTON | ((i == 0) ? WS_GROUP : 0);
                HWND r = mk(L"BUTTON", lbl, st_flags, pad + 14, grp_y + 22 + i * 24, cw - 2 * pad - 28, 20,
                            static_cast<UINT>(IDC_OCADLG_VAR_BASE + i));
                if (aidx == cs.selected_asset) {
                    SendMessageW(r, BM_SETCHECK, BST_CHECKED, 0);
                }
            }
            SetWindowPos(grp, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

            const int chk_y = grp_y + var_grp_h + 10;
            mk(L"BUTTON", i18n::tr(IDS_OCA_CANARY_CONFIRM), WS_TABSTOP | BS_AUTOCHECKBOX, pad, chk_y, cw - 2 * pad, 20,
               IDC_OCADLG_CONFIRM);

            const int bot_y = ch - pad - 26;
            HWND btn_ok = mk(L"BUTTON", i18n::tr(IDS_OCA_BTN_DL_LAUNCH), WS_TABSTOP | BS_DEFPUSHBUTTON,
                             cw - pad - 90 - 8 - 172, bot_y, 172, 26, IDC_OCADLG_OK);
            EnableWindow(btn_ok, FALSE);
            mk(L"BUTTON", i18n::tr(IDS_BTN_CANCEL), WS_TABSTOP | BS_PUSHBUTTON, cw - pad - 90, bot_y, 90, 26,
               IDC_OCADLG_CANCEL);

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
            if (IsWindow(dlg)) DestroyWindow(dlg);
            EnableWindow(st.main_hwnd, TRUE);
            SetForegroundWindow(st.main_hwnd);

            if (cs.accepted) asset_idx = cs.selected_asset;
            return cs.accepted;
        }

        enum class OcaStage {
            Downloading,
            Extracting,
            Launching
        };

        struct OcaProgPayload {
            OcaStage stage = OcaStage::Downloading;
            uint64_t done = 0;
            uint64_t total = 0;
            double speed = 0.0;
        };

        struct OcaDlDone {
            bool ok = false;
            bool cancelled = false;
            std::wstring exe_path;
            std::wstring error;
        };

        struct OcaDlState {
            std::atomic<bool> cancel{false};
            std::thread worker;
            bool finished = false;
            bool done_loop = false;
            HWND hwnd = nullptr;
            AppState* app = nullptr;
        };

        LRESULT CALLBACK oca_dl_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* ds = reinterpret_cast<OcaDlState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_APP_OCA_DL_PROG: {
                auto* p = reinterpret_cast<OcaProgPayload*>(lParam);
                if (ds && p) {
                    HWND pb = GetDlgItem(hwnd, IDC_DLG_PB_ITEM);
                    if (p->stage == OcaStage::Downloading) {
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(IDS_STAGE_DOWNLOADING).c_str());
                        if (p->total > 0) {
                            const int pos = static_cast<int>((p->done * 1000ull) / p->total);
                            SendMessageW(pb, PBM_SETPOS, std::clamp(pos, 0, 1000), 0);
                            const int pct = static_cast<int>((p->done * 100ull) / p->total);
                            const std::wstring stats = std::to_wstring(pct) + L"% - " + format_bytes(p->done) +
                                L" / " + format_bytes(p->total) + L" - " + win32::format_speed_bps(p->speed);
                            SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STATS), stats.c_str());
                        }
                    } else if (p->stage == OcaStage::Extracting) {
                        SendMessageW(pb, PBM_SETPOS, 1000, 0);
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(IDS_OCA_STAGE_EXTRACT).c_str());
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STATS), L"100%");
                    } else if (p->stage == OcaStage::Launching) {
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(IDS_OCA_STAGE_LAUNCH).c_str());
                    }
                }
                delete p;
                return 0;
            }
            case WM_APP_INST_LOG: {
                auto* line = reinterpret_cast<std::wstring*>(lParam);
                if (ds && line) win32::append_edit_log(GetDlgItem(hwnd, IDC_DLG_LOG), *line);
                delete line;
                return 0;
            }
            case WM_APP_OCA_DL_DONE: {
                auto* r = reinterpret_cast<OcaDlDone*>(lParam);
                if (ds && r) {
                    HWND log_hwnd = GetDlgItem(hwnd, IDC_DLG_LOG);
                    ds->finished = true;
                    if (ds->worker.joinable()) ds->worker.join();
                    if (r->cancelled) {
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(IDS_STAGE_CANCELLED).c_str());
                        win32::append_edit_log(log_hwnd, L"Cancelled (.part kept for resume).");
                    } else if (!r->ok) {
                        SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(IDS_STAGE_FAILED).c_str());
                        win32::append_edit_log(log_hwnd, L"Error: " + r->error);
                    } else {
                        const wchar_t* verb = (ds->app && needs_vista_uac(*ds->app)) ? L"runas" : L"open";
                        const std::filesystem::path exe_p(r->exe_path);
                        const HINSTANCE sh = ShellExecuteW(hwnd, verb, exe_p.wstring().c_str(), nullptr,
                                                           exe_p.parent_path().wstring().c_str(), SW_SHOWNORMAL);
                        if (reinterpret_cast<INT_PTR>(sh) <= 32) {
                            SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(IDS_STAGE_FAILED).c_str());
                            win32::append_edit_log(log_hwnd, L"Error: failed to launch setup (ShellExecute code " +
                                               std::to_wstring(reinterpret_cast<INT_PTR>(sh)) + L").");
                        } else {
                            SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_STAGE), i18n::tr(IDS_STAGE_DONE).c_str());
                            win32::append_edit_log(log_hwnd, i18n::tr(IDS_OCA_LAUNCHED_OK));
                        }
                    }
                    SetWindowTextW(GetDlgItem(hwnd, IDC_DLG_CANCEL), i18n::tr(IDS_BTN_CLOSE).c_str());
                    EnableWindow(GetDlgItem(hwnd, IDC_DLG_CANCEL), TRUE);
                }
                delete r;
                return 0;
            }
            case WM_COMMAND:
                if (ds && (LOWORD(wParam) == IDC_DLG_CANCEL || LOWORD(wParam) == IDCANCEL)) {
                    if (ds->finished) {
                        ds->done_loop = true;
                        DestroyWindow(hwnd);
                    } else {
                        ds->cancel.store(true);
                        EnableWindow(GetDlgItem(hwnd, IDC_DLG_CANCEL), FALSE);
                    }
                    return 0;
                }
                break;
            case WM_CTLCOLORSTATIC: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, GetSysColor(COLOR_BTNFACE));
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
            }
            case WM_CLOSE:
                if (ds) {
                    if (!ds->finished) {
                        ds->cancel.store(true);
                        EnableWindow(GetDlgItem(hwnd, IDC_DLG_CANCEL), FALSE);
                        return 0;
                    }
                    ds->done_loop = true;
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

        void run_oca_download_dialog(AppState& st, const oca_releases::Release& rel, const oca_releases::Asset& asset) {
            static bool reg = false;
            if (!reg) {
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = oca_dl_proc;
                wc.hInstance = st.hinst;
                wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
                wc.lpszClassName = kOcaDlClass;
                RegisterClassExW(&wc);
                reg = true;
            }

            OcaDlState ds;
            ds.app = &st;
            const int dlg_w = 500;
            const int dlg_h = 335;
            const std::wstring title = i18n::tr_fmt(IDS_OCA_DL_TITLE, {i18n::utf8_to_wide(rel.tag)});
            HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, kOcaDlClass, title.c_str(),
                                       WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, dlg_w, dlg_h,
                                       st.main_hwnd, nullptr, st.hinst, nullptr);
            if (!dlg) return;
            ds.hwnd = dlg;
            SetWindowLongPtrW(dlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&ds));
            win32::center_dialog(dlg, st.main_hwnd, dlg_w, dlg_h);

            RECT crc{};
            GetClientRect(dlg, &crc);
            const int cw = crc.right;
            const int ch = crc.bottom;
            const int pad = 12;

            auto mk = [&](const wchar_t* cls, const std::wstring& txt, DWORD style, DWORD ex, int x, int y, int w,
                          int h, UINT id, HFONT font = nullptr) {
                HWND c = CreateWindowExW(ex, cls, txt.c_str(), WS_CHILD | WS_VISIBLE | style, x, y, w, h, dlg,
                                         reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), st.hinst, nullptr);
                apply_font(c, font ? font : st.ui_font);
                return c;
            };

            const std::wstring pkg_hdr = i18n::utf8_to_wide(asset.name) + L"  (" + format_bytes(asset.size) + L")";
            mk(L"STATIC", pkg_hdr, SS_NOPREFIX | SS_ENDELLIPSIS, 0, pad, pad, cw - 2 * pad, 18, IDC_DLG_CUR_PKG,
               st.bold_font);
            mk(L"STATIC", i18n::tr(IDS_STAGE_DOWNLOADING), 0, 0, pad, pad + 24, cw - 2 * pad, 16, IDC_DLG_STAGE);
            HWND pb = mk(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, pad, pad + 44, cw - 2 * pad, 18, IDC_DLG_PB_ITEM);
            SendMessageW(pb, PBM_SETRANGE32, 0, 1000);
            mk(L"STATIC", L"", 0, 0, pad, pad + 68, cw - 2 * pad, 16, IDC_DLG_STATS);

            const int bot_y = ch - pad - 26;
            const int hint_y = bot_y - 22;
            const int log_y = pad + 92;
            mk(L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, WS_EX_CLIENTEDGE, pad, log_y,
               cw - 2 * pad, std::max(70, hint_y - log_y - 6), IDC_DLG_LOG, st.mono_font);
            mk(L"STATIC", i18n::tr(IDS_DLG_CANCEL_HINT), 0, 0, pad, hint_y, cw - 2 * pad, 18, IDC_DLG_HINT);
            mk(L"BUTTON", i18n::tr(IDS_BTN_CANCEL), WS_TABSTOP | BS_DEFPUSHBUTTON, 0, cw - pad - 92, bot_y, 92, 26,
               IDC_DLG_CANCEL);

            const auto ctx = st.ctx;
            const auto settings = st.settings;
            const std::string tag = rel.tag;
            const std::string ch_str(oca_releases::channel_to_string(rel.channel));
            const auto asset_copy = asset;
            HWND target = dlg;

            ds.worker = std::thread([target, ctx, settings, tag, ch_str, asset_copy, &ds]() {
                auto post_log = [target](std::wstring s) {
                    PostMessageW(target, WM_APP_INST_LOG, 0, reinterpret_cast<LPARAM>(new std::wstring(std::move(s))));
                };
                auto* done = new OcaDlDone();

                if (!utils::is_safe_id(tag) || !utils::is_safe_id(asset_copy.name)) {
                    done->error = L"Unsafe release tag or asset filename";
                    PostMessageW(target, WM_APP_OCA_DL_DONE, 0, reinterpret_cast<LPARAM>(done));
                    return;
                }
                const std::filesystem::path oca_dir = ctx.cache_dir / "oca" / (ch_str + "-" + tag);
                const std::filesystem::path zip_path = oca_dir / asset_copy.name;
                const std::filesystem::path ext_dir = oca_dir / "extracted";

                post_log(L"[1/3] Downloading " + i18n::utf8_to_wide(asset_copy.name) + L"...");
                auto t_start = std::chrono::steady_clock::now();
                auto t_last = t_start - std::chrono::milliseconds(200);
                uint64_t resume_base = 0;
                bool base_set = false;

                std::error_code ec;
                bool already_downloaded = std::filesystem::exists(zip_path, ec) &&
                    asset_copy.size > 0 && std::filesystem::file_size(zip_path, ec) == asset_copy.size;

                if (!already_downloaded) {
                    net::DownloadOptions dl;
                    dl.insecure = settings.insecure;
                    dl.resume = true;
                    dl.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
                    dl.cancel = &ds.cancel;
                    dl.on_progress = [&](uint64_t d, uint64_t t) {
                        const auto now = std::chrono::steady_clock::now();
                        if (!base_set) {
                            t_start = now;
                            resume_base = d;
                            base_set = true;
                        }
                        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - t_last).count() < 80 &&
                            (t == 0 || d < t)) {
                            return;
                        }
                        t_last = now;
                        const double el = std::chrono::duration_cast<std::chrono::duration<double>>(now - t_start).count();
                        const double spd = (el > 0.05 && d > resume_base) ? static_cast<double>(d - resume_base) / el : 0.0;
                        auto* p = new OcaProgPayload{OcaStage::Downloading, d, t, spd};
                        PostMessageW(target, WM_APP_OCA_DL_PROG, 0, reinterpret_cast<LPARAM>(p));
                    };

                    const auto res = net::download_file(asset_copy.download_url, zip_path, dl);
                    if (res.cancelled) {
                        done->cancelled = true;
                        PostMessageW(target, WM_APP_OCA_DL_DONE, 0, reinterpret_cast<LPARAM>(done));
                        return;
                    }
                    if (!res.ok) {
                        done->error = i18n::utf8_to_wide(res.error);
                        PostMessageW(target, WM_APP_OCA_DL_DONE, 0, reinterpret_cast<LPARAM>(done));
                        return;
                    }
                } else {
                    post_log(L"      Using cached archive.");
                }

                if (ds.cancel.load()) {
                    done->cancelled = true;
                    PostMessageW(target, WM_APP_OCA_DL_DONE, 0, reinterpret_cast<LPARAM>(done));
                    return;
                }

                PostMessageW(target, WM_APP_OCA_DL_PROG, 0,
                             reinterpret_cast<LPARAM>(new OcaProgPayload{OcaStage::Extracting, 1, 1, 0.0}));
                post_log(L"[2/3] Extracting to " + ext_dir.wstring() + L"...");
                std::filesystem::path exe_out;
                std::string ext_err;
                if (!oca_releases::extract_oca_pack(zip_path, ext_dir, exe_out, ext_err)) {
                    done->error = i18n::utf8_to_wide(ext_err);
                    PostMessageW(target, WM_APP_OCA_DL_DONE, 0, reinterpret_cast<LPARAM>(done));
                    return;
                }

                PostMessageW(target, WM_APP_OCA_DL_PROG, 0,
                             reinterpret_cast<LPARAM>(new OcaProgPayload{OcaStage::Launching, 1, 1, 0.0}));
                post_log(L"[3/3] Launching " + exe_out.filename().wstring() + L"...");
                done->ok = true;
                done->exe_path = exe_out.wstring();
                PostMessageW(target, WM_APP_OCA_DL_DONE, 0, reinterpret_cast<LPARAM>(done));
            });

            EnableWindow(st.main_hwnd, FALSE);
            MSG msg{};
            while (!ds.done_loop) {
                const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
                if (r <= 0) {
                    if (r == 0) PostQuitMessage(static_cast<int>(msg.wParam));
                    break;
                }
                if (IsDialogMessageW(dlg, &msg)) continue;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            ds.cancel.store(true);
            if (ds.worker.joinable()) {
                ds.worker.join();
            }
            if (IsWindow(dlg)) DestroyWindow(dlg);
            EnableWindow(st.main_hwnd, TRUE);
            SetForegroundWindow(st.main_hwnd);
        }

    } // namespace

    std::wstring oca_advice_badge(const oca_releases::AssetAdvice& advice) {
        if (advice.reason_key == "no_avx") return i18n::tr(IDS_OCA_BADGE_NO_AVX);
        if (advice.reason_key == "win2k_no_avx") return i18n::tr(IDS_OCA_BADGE_WIN2K_AVX);
        if (advice.reason_key == "ram_under_4gb") return i18n::tr(IDS_OCA_BADGE_RAM_4GB);
        if (advice.reason_key == "no_pae") return i18n::tr(IDS_OCA_BADGE_NO_PAE);
        if (advice.reason_key == "x64_only") return i18n::tr(IDS_OCA_BADGE_X64_ONLY);
        if (advice.reason_key == "x86_on_x64") return i18n::tr(IDS_OCA_BADGE_X86_ON_X64);
        return {};
    }

    std::wstring oca_format_asset_label(const oca_releases::Asset& asset, bool is_recommended,
                                        const system::SystemInfo& sys) {
        std::wstring lbl = i18n::utf8_to_wide(asset.name) + L"  (" + format_bytes(asset.size);
        if (is_recommended) {
            lbl += L" - " + i18n::tr(IDS_OCA_RECOMMENDED);
        } else {
            const auto adv = oca_releases::evaluate_asset(asset, sys);
            const std::wstring badge = oca_advice_badge(adv);
            if (!badge.empty()) {
                lbl += L" - " + badge;
            }
        }
        lbl += L")";
        return lbl;
    }

    void run_oca_install_flow(AppState& st, const oca_releases::Release& rel, int initial_asset_idx) {
        if (rel.assets.empty()) return;
        int chosen = (initial_asset_idx >= 0 && static_cast<size_t>(initial_asset_idx) < rel.assets.size())
            ? initial_asset_idx
            : std::max(0, oca_releases::recommend_asset_index(rel, st.sys));

        if (rel.channel == oca_releases::Channel::Canary) {
            if (!show_canary_picker_dialog(st, rel, chosen)) {
                return;
            }
        } else {
            const auto& a = rel.assets[static_cast<size_t>(chosen)];
            const auto msg =
                i18n::tr_fmt(IDS_OCA_STABLE_CONFIRM, {i18n::utf8_to_wide(a.name), format_bytes(a.size)});
            if (MessageBoxW(st.main_hwnd, msg.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_YESNO | MB_ICONQUESTION) != IDYES) {
                return;
            }
        }

        const auto& picked = rel.assets[static_cast<size_t>(chosen)];
        const auto adv = oca_releases::evaluate_asset(picked, st.sys);
        if (adv.suitability == oca_releases::AssetSuitability::Unsupported ||
            adv.suitability == oca_releases::AssetSuitability::Unnecessary) {
            const std::wstring badge = oca_advice_badge(adv);
            const auto warn = i18n::tr_fmt(IDS_OCA_WARN_UNSUITABLE, {i18n::utf8_to_wide(picked.name), badge});
            if (MessageBoxW(st.main_hwnd, warn.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                return;
            }
        }

        st.settings.oca_channel = rel.channel;
        save_settings(st.settings);
        run_oca_download_dialog(st, rel, picked);
    }

} // namespace ocapps::gui
#endif
