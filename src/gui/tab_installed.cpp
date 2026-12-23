#ifdef _WIN32
#include "internal.hpp"

#include <algorithm>
#include <cctype>
#include <shellapi.h>
#include "ocapps/core/version.hpp"

namespace ocapps::gui {

    namespace {

        bool icontains(std::string_view hay, std::string_view needle) {
            if (needle.empty()) return true;
            auto to_low = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
            for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
                bool match = true;
                for (size_t j = 0; j < needle.size(); ++j) {
                    if (to_low(hay[i + j]) != to_low(needle[j])) {
                        match = false;
                        break;
                    }
                }
                if (match) return true;
            }
            return false;
        }

        void update_record_pane(AppState& st, int idx) {
            HWND p = st.pages[1];
            HWND l1 = GetDlgItem(p, IDC_INS_REC_LINE1);
            HWND l2 = GetDlgItem(p, IDC_INS_REC_LINE2);
            HWND l3 = GetDlgItem(p, IDC_INS_REC_LINE3);
            const bool valid = (idx >= 0 && static_cast<size_t>(idx) < st.installed_rows.size());
            EnableWindow(GetDlgItem(p, IDC_INS_OPEN_DIR),
                         valid && !st.installed_rows[static_cast<size_t>(idx)].app.install_dir.empty());
            EnableWindow(GetDlgItem(p, IDC_INS_REINSTALL),
                         valid && !st.installed_rows[static_cast<size_t>(idx)].pkg_key.empty());
            EnableWindow(GetDlgItem(p, IDC_INS_UNINSTALL), valid);

            if (!valid) {
                SetWindowTextW(l1, L"");
                SetWindowTextW(l2, i18n::tr(IDS_DETAILS_SELECT_HINT).c_str());
                SetWindowTextW(l3, L"");
                return;
            }

            const auto& row = st.installed_rows[static_cast<size_t>(idx)];
            const auto& a = row.app;
            std::wstring s1 = L"Package ID: " + i18n::utf8_to_wide(a.id) + L"  |  " + i18n::tr(IDS_COL_INSTALLED) +
                L": " + i18n::utf8_to_wide(a.version);
            if (!a.arch.empty()) s1 += L" [" + i18n::utf8_to_wide(a.arch) + L"]";
            if (!row.available_version.empty()) {
                s1 += L"  |  " + i18n::tr(IDS_COL_AVAILABLE) + L": " + i18n::utf8_to_wide(row.available_version);
            }
            std::wstring s2 = L"Uninstall Command: " +
                (a.uninstall_cmd.empty() ? i18n::tr(IDS_DETAILS_NONE) : i18n::utf8_to_wide(a.uninstall_cmd));
            std::wstring s3 = L"OCA Registry Targets: " + std::to_wstring(a.oca_targets.size()) +
                L"  |  WineD3D Files: " + std::to_wstring(a.wined3d_files.size()) + L"  |  Compat Layers: " +
                std::to_wstring(a.layer_targets.size());
            SetWindowTextW(l1, s1.c_str());
            SetWindowTextW(l2, s2.c_str());
            SetWindowTextW(l3, s3.c_str());
        }

        const model::Package* find_best_repo_package(const std::vector<model::Repository>& repos,
                                                     const model::InstalledApp& a) {
            if (!a.repo_id.empty()) {
                if (const auto* exact = repo::find_package(repos, a.repo_id + "/" + a.id)) {
                    return exact;
                }
            }
            const model::Package* best = nullptr;
            for (const auto& r : repos) {
                for (const auto& c : r.categories) {
                    for (const auto& pkg : c.packages) {
                        if (pkg.id != a.id) continue;
                        if (!best) {
                            best = &pkg;
                            continue;
                        }
                        const int cmp = version::compare(pkg.version, best->version);
                        if (cmp > 0) {
                            best = &pkg;
                        } else if (cmp == 0 && !a.arch.empty()) {
                            const bool pkg_has_arch = (a.arch == "x64" && pkg.arch_x64) ||
                                (a.arch == "x86" && pkg.arch_x86);
                            const bool best_has_arch = (a.arch == "x64" && best->arch_x64) ||
                                (a.arch == "x86" && best->arch_x86);
                            if (pkg_has_arch && !best_has_arch) {
                                best = &pkg;
                            }
                        }
                    }
                }
            }
            return best;
        }

        void populate_installed(AppState& st) {
            HWND p = st.pages[1];
            HWND lv = GetDlgItem(p, IDC_INS_LIST);
            const auto all_apps = st.state_db.list();

            size_t cnt_all = all_apps.size();
            size_t cnt_upd = 0;
            size_t cnt_oca = 0;

            std::vector<InstalledRow> all_rows;
            all_rows.reserve(all_apps.size());
            for (const auto& a : all_apps) {
                InstalledRow r;
                r.app = a;
                r.has_oca = !a.oca_targets.empty() || !a.wined3d_files.empty() || !a.layer_targets.empty();
                if (const auto* pkg = find_best_repo_package(st.repos, a)) {
                    r.available_version = pkg->version;
                    r.pkg_key = pkg->repo_id + "/" + pkg->id;
                    if (!pkg->version.empty() && !a.version.empty() && version::compare(pkg->version, a.version) > 0) {
                        r.has_update = true;
                    }
                }
                if (r.has_update) ++cnt_upd;
                if (r.has_oca) ++cnt_oca;
                all_rows.push_back(std::move(r));
            }

            HWND cb = GetDlgItem(p, IDC_INS_FILTER);
            int cur_flt = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
            if (cur_flt < 0) cur_flt = 0;
            SendMessageW(cb, CB_RESETCONTENT, 0, 0);
            SendMessageW(cb, CB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(i18n::tr_fmt(IDS_FLT_ALL_INSTALLED, {std::to_wstring(cnt_all)}).c_str()));
            SendMessageW(cb, CB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(i18n::tr_fmt(IDS_FLT_UPDATES_AVAIL, {std::to_wstring(cnt_upd)}).c_str()));
            SendMessageW(cb, CB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(i18n::tr_fmt(IDS_FLT_WITH_OCA, {std::to_wstring(cnt_oca)}).c_str()));
            SendMessageW(cb, CB_SETCURSEL, cur_flt, 0);

            const std::string query = i18n::wide_to_utf8(get_window_text(GetDlgItem(p, IDC_INS_SEARCH)));

            SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
            ListView_DeleteAllItems(lv);
            st.installed_rows.clear();

            for (auto& r : all_rows) {
                if (cur_flt == 1 && !r.has_update) continue;
                if (cur_flt == 2 && !r.has_oca) continue;
                if (!icontains(r.app.id, query) && !icontains(r.app.install_dir, query)) continue;

                const int idx = static_cast<int>(st.installed_rows.size());
                std::wstring app_name = i18n::utf8_to_wide(r.app.id);
                if (!r.pkg_key.empty()) {
                    if (const auto* pkg = repo::find_package(st.repos, r.pkg_key)) {
                        app_name = i18n::utf8_to_wide(pkg->name);
                    }
                }
                std::wstring inst_v = i18n::utf8_to_wide(r.app.version);
                std::wstring avail_v = i18n::utf8_to_wide(r.available_version);
                if (r.has_update) {
                    avail_v += L" (" + i18n::tr(IDS_STATUS_UPDATE) + L")";
                }
                std::wstring arch_w = r.app.arch.empty() ? L"-" : i18n::utf8_to_wide(r.app.arch);
                std::wstring oca_w;
                if (!r.app.oca_targets.empty()) oca_w += L"Spoof";
                if (!r.app.wined3d_files.empty()) {
                    if (!oca_w.empty()) oca_w += L" + ";
                    oca_w += L"WineD3D";
                }
                if (!r.app.layer_targets.empty()) {
                    if (!oca_w.empty()) oca_w += L" + ";
                    oca_w += L"Layers";
                }
                if (oca_w.empty()) oca_w = i18n::tr(IDS_DETAILS_NONE);
                std::wstring dir_w = i18n::utf8_to_wide(r.app.install_dir);

                LVITEMW item{};
                item.mask = LVIF_TEXT | LVIF_PARAM;
                item.iItem = idx;
                item.pszText = app_name.data();
                item.lParam = idx;
                ListView_InsertItem(lv, &item);
                ListView_SetItemText(lv, idx, 1, inst_v.data());
                ListView_SetItemText(lv, idx, 2, avail_v.data());
                ListView_SetItemText(lv, idx, 3, arch_w.data());
                ListView_SetItemText(lv, idx, 4, oca_w.data());
                ListView_SetItemText(lv, idx, 5, dir_w.data());

                st.installed_rows.push_back(std::move(r));
            }

            SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(lv, nullptr, TRUE);

            HWND btn_upd = GetDlgItem(p, IDC_INS_UPDATE);
            SetWindowTextW(btn_upd, i18n::tr_fmt(IDS_BTN_UPDATE_SEL, {std::to_wstring(cnt_upd)}).c_str());
            EnableWindow(btn_upd, cnt_upd > 0);
            set_button_shield(btn_upd, needs_vista_uac(st));
            set_button_shield(GetDlgItem(p, IDC_INS_UNINSTALL), needs_vista_uac(st));

            if (!st.installed_rows.empty()) {
                ListView_SetItemState(lv, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                update_record_pane(st, 0);
            } else {
                update_record_pane(st, -1);
            }
        }

    } // namespace

    void installed_create(AppState& st, HWND parent) {
        HINSTANCE hi = st.hinst;
        auto mk = [&](const wchar_t* cls, DWORD style, DWORD ex, UINT id) {
            HWND h = CreateWindowExW(ex, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                                     reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hi, nullptr);
            apply_font(h, st.ui_font);
            return h;
        };

        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_INS_LBL_SEARCH);
        mk(L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_INS_SEARCH);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_INS_LBL_FILTER);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_INS_FILTER);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_INS_CHECK_UPD);

        HWND lv = mk(WC_LISTVIEWW, WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL, WS_EX_CLIENTEDGE,
                     IDC_INS_LIST);
        ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        set_lv_column(lv, 0, L"", 165);
        set_lv_column(lv, 1, L"", 85);
        set_lv_column(lv, 2, L"", 115);
        set_lv_column(lv, 3, L"", 50);
        set_lv_column(lv, 4, L"", 125);
        set_lv_column(lv, 5, L"", 210);

        HWND grp = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_INS_REC_GRP);
        HWND l1 = mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_INS_REC_LINE1);
        apply_font(l1, st.bold_font);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_INS_REC_LINE2);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_INS_REC_LINE3);
        SetWindowPos(grp, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_INS_OPEN_DIR);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_INS_REINSTALL);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_INS_UNINSTALL);
        mk(L"BUTTON", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_INS_UPDATE);

        installed_retranslate(st);
    }

    void installed_layout(AppState& st, int w, int h) {
        HWND p = st.pages[1];
        const int pad = 8;
        const int top_y = 8;
        const int row_h = 22;

        const int bot_h = 26;
        const int bot_y = h - pad - bot_h;
        const int body_y = top_y + row_h + 8;
        const int body_h = std::max(120, bot_y - body_y - 8);
        const int rec_h = 92;
        const int list_h = std::max(80, body_h - rec_h - 6);

        HDWP hdwp = BeginDeferWindowPos(14);
        if (hdwp) {
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_LBL_SEARCH), nullptr, pad, top_y, 46, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_SEARCH), nullptr, pad + 48, top_y, 180, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_LBL_FILTER), nullptr, pad + 240, top_y, 44, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_FILTER), nullptr, pad + 286, top_y, 175, 140, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_CHECK_UPD), nullptr, w - pad - 125, top_y - 1, 125, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_OPEN_DIR), nullptr, pad, bot_y, 106, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_REINSTALL), nullptr, pad + 114, bot_y, 100, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_UPDATE), nullptr, w - pad - 140, bot_y, 140, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_UNINSTALL), nullptr, w - pad - 140 - 8 - 102, bot_y, 102, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_LIST), nullptr, pad, body_y, w - 2 * pad, list_h, flags);
            const int gy = body_y + list_h + 6;
            const int rw = std::max(100, w - 2 * pad - 24);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_REC_GRP), nullptr, pad, gy, w - 2 * pad, rec_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_REC_LINE1), nullptr, pad + 12, gy + 20, rw, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_REC_LINE2), nullptr, pad + 12, gy + 42, rw, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_INS_REC_LINE3), nullptr, pad + 12, gy + 64, rw, 18, flags);
            EndDeferWindowPos(hdwp);
        }
        const int path_col_w = std::max(140, (w - 2 * pad) - (165 + 85 + 115 + 50 + 125 + 22));
        ListView_SetColumnWidth(GetDlgItem(p, IDC_INS_LIST), 5, path_col_w);
        InvalidateRect(GetDlgItem(p, IDC_INS_REC_GRP), nullptr, TRUE);
    }

    void installed_retranslate(AppState& st) {
        HWND p = st.pages[1];
        SetWindowTextW(GetDlgItem(p, IDC_INS_LBL_SEARCH), i18n::tr(IDS_LBL_SEARCH).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_INS_LBL_FILTER), i18n::tr(IDS_LBL_FILTER).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_INS_CHECK_UPD), i18n::tr(IDS_BTN_CHECK_UPDATES).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_INS_REC_GRP), i18n::tr(IDS_GRP_INSTALL_REC).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_INS_OPEN_DIR), i18n::tr(IDS_BTN_OPEN_FOLDER).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_INS_REINSTALL), i18n::tr(IDS_BTN_REINSTALL).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_INS_UNINSTALL), i18n::tr(IDS_BTN_UNINSTALL).c_str());

        HWND lv = GetDlgItem(p, IDC_INS_LIST);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        const UINT cols[6] = {IDS_COL_APPLICATION, IDS_COL_INSTALLED,  IDS_COL_AVAILABLE,
                              IDS_COL_ARCH,        IDS_COL_OCA_TWEAKS, IDS_COL_INSTALL_PATH};
        for (int i = 0; i < 6; ++i) {
            std::wstring s = i18n::tr(cols[i]);
            col.pszText = s.data();
            ListView_SetColumn(lv, i, &col);
        }

        installed_refresh(st);
    }

    void installed_refresh(AppState& st) { populate_installed(st); }

    bool installed_on_command(AppState& st, WORD id, WORD code, HWND) {
        HWND p = st.pages[1];
        HWND lv = GetDlgItem(p, IDC_INS_LIST);
        const int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);

        switch (id) {
        case IDC_INS_SEARCH:
            if (code == EN_CHANGE) {
                populate_installed(st);
                return true;
            }
            return false;
        case IDC_INS_FILTER:
            if (code == CBN_SELCHANGE) {
                populate_installed(st);
                return true;
            }
            return false;
        case IDC_INS_CHECK_UPD:
            start_repo_sync(st, true);
            return true;
        case IDC_INS_OPEN_DIR:
            if (sel >= 0 && static_cast<size_t>(sel) < st.installed_rows.size()) {
                const auto& dir = st.installed_rows[static_cast<size_t>(sel)].app.install_dir;
                if (!dir.empty()) {
                    ShellExecuteW(st.main_hwnd, L"explore", i18n::utf8_to_wide(dir).c_str(), nullptr, nullptr,
                                  SW_SHOWNORMAL);
                }
            }
            return true;
        case IDC_INS_REINSTALL:
            if (sel >= 0 && static_cast<size_t>(sel) < st.installed_rows.size()) {
                const auto& key = st.installed_rows[static_cast<size_t>(sel)].pkg_key;
                if (const auto* pkg = repo::find_package(st.repos, key)) {
                    run_install_flow(st, {*pkg}, true);
                }
            }
            return true;
        case IDC_INS_UNINSTALL:
            if (sel >= 0 && static_cast<size_t>(sel) < st.installed_rows.size()) {
                if (needs_vista_uac(st)) {
                    prompt_relaunch_elevated(st);
                    return true;
                }
                const auto& a = st.installed_rows[static_cast<size_t>(sel)].app;
                const auto msg =
                    i18n::tr_fmt(IDS_CONFIRM_UNINSTALL, {i18n::utf8_to_wide(a.id), i18n::utf8_to_wide(a.version)});
                if (MessageBoxW(st.main_hwnd, msg.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                                MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    const auto res = installer::uninstall_package(a.id, st.state_db);
                    if (res.ok) {
                        MessageBoxW(st.main_hwnd, i18n::tr_fmt(IDS_UNINSTALL_OK, {i18n::utf8_to_wide(a.id)}).c_str(),
                                    i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONINFORMATION | MB_OK);
                    } else {
                        MessageBoxW(
                            st.main_hwnd,
                            i18n::tr_fmt(IDS_UNINSTALL_FAIL, {i18n::utf8_to_wide(a.id), i18n::utf8_to_wide(res.error)})
                                .c_str(),
                            i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONERROR | MB_OK);
                    }
                    refresh_all_tabs(st);
                }
            }
            return true;
        case IDC_INS_UPDATE: {
            std::vector<model::Package> updates;
            for (const auto& r : st.installed_rows) {
                if (r.has_update) {
                    if (const auto* pkg = repo::find_package(st.repos, r.pkg_key)) {
                        updates.push_back(*pkg);
                    }
                }
            }
            if (!updates.empty()) {
                run_install_flow(st, updates);
            }
            return true;
        }
        default:
            return false;
        }
    }

    bool installed_on_notify(AppState& st, NMHDR* hdr, LRESULT& out) {
        if (hdr->idFrom == IDC_INS_LIST) {
            if (hdr->code == LVN_ITEMCHANGED) {
                const auto* nm = reinterpret_cast<const NMLISTVIEW*>(hdr);
                if ((nm->uChanged & LVIF_STATE) && (nm->uNewState & LVIS_SELECTED)) {
                    update_record_pane(st, nm->iItem);
                }
                return true;
            }
            if (hdr->code == NM_CUSTOMDRAW) {
                auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(hdr);
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                    out = CDRF_NOTIFYITEMDRAW;
                    return true;
                }
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    out = CDRF_NOTIFYSUBITEMDRAW;
                    return true;
                }
                if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                    const size_t idx = static_cast<size_t>(cd->nmcd.dwItemSpec);
                    if (cd->iSubItem == 2 && idx < st.installed_rows.size() && st.installed_rows[idx].has_update) {
                        cd->clrText = RGB(0, 70, 180);
                        SelectObject(cd->nmcd.hdc, st.bold_font);
                    } else {
                        cd->clrText = GetSysColor(COLOR_WINDOWTEXT);
                        SelectObject(cd->nmcd.hdc, st.ui_font);
                    }
                    out = CDRF_NEWFONT;
                    return true;
                }
            }
        }
        return false;
    }

    size_t installed_count_updates(const AppState& st) {
        size_t cnt = 0;
        for (const auto& a : st.state_db.list()) {
            if (const auto* pkg = find_best_repo_package(st.repos, a)) {
                if (!pkg->version.empty() && !a.version.empty() && version::compare(pkg->version, a.version) > 0) {
                    ++cnt;
                }
            }
        }
        return cnt;
    }

} // namespace ocapps::gui
#endif
