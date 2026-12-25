#ifdef _WIN32
#include "internal.hpp"

#include <shlobj.h>
#include <filesystem>
#include "ocapps/core/utils.hpp"

namespace ocapps::gui {

    namespace {

        namespace fs = std::filesystem;

        std::wstring trim_w(std::wstring s) {
            while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'\r' || s.front() == L'\n'))
                s.erase(s.begin());
            while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r' || s.back() == L'\n'))
                s.pop_back();
            return s;
        }

        const model::Repository* find_loaded_repo(const AppState& st, const std::string& id) {
            for (const auto& r : st.repos) {
                if (r.id == id) return &r;
            }
            return nullptr;
        }

    } // namespace

    void repos_create(AppState& st, HWND parent) {
        HINSTANCE hi = st.hinst;
        auto mk = [&](const wchar_t* cls, DWORD style, DWORD ex, UINT id, HFONT font = nullptr) {
            HWND h = CreateWindowExW(ex, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                                     reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hi, nullptr);
            apply_font(h, font ? font : st.ui_font);
            return h;
        };

        HWND g1 = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_REP_LIST_GRP);
        HWND lv = mk(WC_LISTVIEWW, WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL, WS_EX_CLIENTEDGE,
                     IDC_REP_LIST);
        ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        set_lv_column(lv, 0, L"", 85);
        set_lv_column(lv, 1, L"", 125);
        set_lv_column(lv, 2, L"", 230);
        set_lv_column(lv, 3, L"", 45);
        set_lv_column(lv, 4, L"", 65);
        set_lv_column(lv, 5, L"", 90);
        set_lv_column(lv, 6, L"", 85);

        HWND g2 = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_REP_ADD_GRP);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_REP_LBL_ID);
        mk(L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_REP_ID);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_REP_LBL_URL);
        mk(L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_REP_URL);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REP_BROWSE);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REP_ADD);

        HWND g3 = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_REP_LOG_GRP);
        mk(L"EDIT", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, WS_EX_CLIENTEDGE, IDC_REP_LOG,
           st.mono_font);

        SetWindowPos(g1, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g2, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g3, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REP_REMOVE);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REP_CLEAR_CACHE);
        mk(L"BUTTON", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_REP_SYNC_ALL);

        repos_retranslate(st);
    }

    void repos_layout(AppState& st, int w, int h) {
        HWND p = st.pages[kTabRepos];
        const int pad = 8;
        const int inner_w = w - 2 * pad;

        const int bot_h = 26;
        const int bot_y = h - pad - bot_h;
        const int add_h = 58;
        const int avail_h = std::max(180, bot_y - pad - add_h - 16);
        const int list_grp_h = std::max(100, (avail_h * 55) / 100);
        const int log_grp_h = std::max(75, avail_h - list_grp_h);

        int y = pad;
        const int y_add = y + list_grp_h + 6;
        const int row_y = y_add + 22;
        const int y_log = y_add + add_h + 6;

        int x = pad + 10;
        const int id_x = x + 80;
        const int lbl_url_x = id_x + 113;
        const int url_x = lbl_url_x + 80;
        const int btn_add_w = 96;
        const int btn_brw_w = 78;
        const int url_w = std::max(110, (pad + inner_w - 10) - url_x - btn_brw_w - btn_add_w - 14);
        const int brw_x = url_x + url_w + 6;
        const int add_x = brw_x + btn_brw_w + 6;

        HDWP hdwp = BeginDeferWindowPos(14);
        if (hdwp) {
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_REMOVE), nullptr, pad, bot_y, 128, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_CLEAR_CACHE), nullptr, pad + 136, bot_y, 132, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_SYNC_ALL), nullptr, w - pad - 165, bot_y, 165, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_LIST_GRP), nullptr, pad, y, inner_w, list_grp_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_LIST), nullptr, pad + 10, y + 18, inner_w - 20, list_grp_h - 26, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_ADD_GRP), nullptr, pad, y_add, inner_w, add_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_LBL_ID), nullptr, x, row_y, 78, 22, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_ID), nullptr, id_x, row_y, 105, 22, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_LBL_URL), nullptr, lbl_url_x, row_y, 78, 22, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_URL), nullptr, url_x, row_y, url_w, 22, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_BROWSE), nullptr, brw_x, row_y - 1, btn_brw_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_ADD), nullptr, add_x, row_y - 1, btn_add_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_LOG_GRP), nullptr, pad, y_log, inner_w, log_grp_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_REP_LOG), nullptr, pad + 10, y_log + 18, inner_w - 20, log_grp_h - 26, flags);
            EndDeferWindowPos(hdwp);
        }
        InvalidateRect(GetDlgItem(p, IDC_REP_LIST_GRP), nullptr, TRUE);
        InvalidateRect(GetDlgItem(p, IDC_REP_ADD_GRP), nullptr, TRUE);
        InvalidateRect(GetDlgItem(p, IDC_REP_LOG_GRP), nullptr, TRUE);
    }

    void repos_retranslate(AppState& st) {
        HWND p = st.pages[kTabRepos];
        SetWindowTextW(GetDlgItem(p, IDC_REP_LIST_GRP), i18n::tr(IDS_GRP_CONFIG_SOURCES).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_ADD_GRP), i18n::tr(IDS_GRP_ADD_SOURCE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_LBL_ID), i18n::tr(IDS_LBL_SOURCE_ID).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_LBL_URL), i18n::tr(IDS_LBL_URL_PATH).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_BROWSE), i18n::tr(IDS_BTN_BROWSE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_ADD), i18n::tr(IDS_BTN_ADD_SOURCE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_LOG_GRP), i18n::tr(IDS_GRP_SYNC_OUTPUT).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_REMOVE), i18n::tr(IDS_BTN_REMOVE_SEL).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_CLEAR_CACHE), i18n::tr(IDS_BTN_CLEAR_CACHE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_REP_SYNC_ALL), i18n::tr(IDS_BTN_SYNC_ALL).c_str());

        HWND lv = GetDlgItem(p, IDC_REP_LIST);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        const UINT cols[7] = {IDS_COL_ID,       IDS_COL_NAME,    IDS_COL_URL_PATH, IDS_COL_REV,
                              IDS_COL_PACKAGES, IDS_COL_UPDATED, IDS_COL_STATUS};
        for (int i = 0; i < 7; ++i) {
            std::wstring s = i18n::tr(cols[i]);
            col.pszText = s.data();
            ListView_SetColumn(lv, i, &col);
        }

        repos_refresh(st);
    }

    void repos_refresh(AppState& st) {
        HWND p = st.pages[kTabRepos];
        HWND lv = GetDlgItem(p, IDC_REP_LIST);
        SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(lv);

        for (size_t i = 0; i < st.sources.size(); ++i) {
            const auto& src = st.sources[i];
            const auto* loaded = find_loaded_repo(st, src.id);
            size_t pkg_count = 0;
            if (loaded) {
                for (const auto& c : loaded->categories) pkg_count += c.packages.size();
            }

            std::wstring id_w = i18n::utf8_to_wide(src.id);
            std::wstring name_w = loaded ? i18n::utf8_to_wide(loaded->name) : L"-";
            std::wstring url_w = i18n::utf8_to_wide(src.path_or_url);
            std::wstring rev_w = loaded ? (L"r" + std::to_wstring(loaded->revision)) : L"-";
            std::wstring cnt_w = loaded ? std::to_wstring(pkg_count) : L"0";
            std::wstring upd_w = loaded ? i18n::utf8_to_wide(loaded->updated_at) : L"-";
            std::wstring st_w = loaded ? (utils::is_http_url(src.path_or_url) ? L"OK (ETag)" : L"OK (Local)") : L"Not synced";

            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = id_w.data();
            ListView_InsertItem(lv, &item);
            ListView_SetItemText(lv, static_cast<int>(i), 1, name_w.data());
            ListView_SetItemText(lv, static_cast<int>(i), 2, url_w.data());
            ListView_SetItemText(lv, static_cast<int>(i), 3, rev_w.data());
            ListView_SetItemText(lv, static_cast<int>(i), 4, cnt_w.data());
            ListView_SetItemText(lv, static_cast<int>(i), 5, upd_w.data());
            ListView_SetItemText(lv, static_cast<int>(i), 6, st_w.data());
        }

        SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(lv, nullptr, TRUE);
        SetWindowTextW(GetDlgItem(p, IDC_REP_LOG), st.sync_log_text.c_str());
    }

    void repos_append_log(AppState& st, const std::wstring& line) {
        if (!st.sync_log_text.empty()) {
            st.sync_log_text += L"\r\n";
        }
        st.sync_log_text += line;
        win32::append_edit_log(GetDlgItem(st.pages[kTabRepos], IDC_REP_LOG), line);
    }

    bool repos_on_command(AppState& st, WORD id, WORD, HWND) {
        HWND p = st.pages[kTabRepos];
        switch (id) {
        case IDC_REP_BROWSE: {
            BROWSEINFOW bi{};
            bi.hwndOwner = st.main_hwnd;
            bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
            if (pidl) {
                wchar_t path[MAX_PATH]{};
                if (SHGetPathFromIDListW(pidl, path)) {
                    SetWindowTextW(GetDlgItem(p, IDC_REP_URL), path);
                }
                CoTaskMemFree(pidl);
            }
            return true;
        }
        case IDC_REP_ADD: {
            if (st.syncing.load()) return true;
            const std::wstring sid = trim_w(get_window_text(GetDlgItem(p, IDC_REP_ID)));
            const std::wstring surl = trim_w(get_window_text(GetDlgItem(p, IDC_REP_URL)));
            const std::string sid_u8 = i18n::wide_to_utf8(sid);
            if (sid.empty() || surl.empty() || !utils::is_safe_id(sid_u8)) {
                MessageBoxW(st.main_hwnd, i18n::tr(IDS_ERR_SOURCE_FIELDS).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_ICONWARNING | MB_OK);
                return true;
            }
            try {
                repo::add_source(st.ctx.config_path, sid_u8, i18n::wide_to_utf8(surl));
                st.sources = repo::load_sources_config(st.ctx.config_path);
            } catch (const std::exception& e) {
                MessageBoxW(st.main_hwnd, i18n::utf8_to_wide(e.what()).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_ICONERROR | MB_OK);
                return true;
            }
            SetWindowTextW(GetDlgItem(p, IDC_REP_ID), L"");
            SetWindowTextW(GetDlgItem(p, IDC_REP_URL), L"");
            repos_refresh(st);
            start_repo_sync(st, true);
            return true;
        }
        case IDC_REP_REMOVE: {
            if (st.syncing.load()) return true;
            HWND lv = GetDlgItem(p, IDC_REP_LIST);
            const int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
            if (sel < 0 || static_cast<size_t>(sel) >= st.sources.size()) return true;
            const std::string sid = st.sources[static_cast<size_t>(sel)].id;
            const auto msg = i18n::tr_fmt(IDS_CONFIRM_REMOVE_SRC, {i18n::utf8_to_wide(sid)});
            if (MessageBoxW(st.main_hwnd, msg.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_YESNO | MB_ICONQUESTION) == IDYES) {
                try {
                    repo::remove_source(st.ctx.config_path, sid);
                    st.sources = repo::load_sources_config(st.ctx.config_path);
                } catch (const std::exception& e) {
                    MessageBoxW(st.main_hwnd, i18n::utf8_to_wide(e.what()).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                                MB_ICONERROR | MB_OK);
                    return true;
                }
                start_repo_sync(st, false);
            }
            return true;
        }
        case IDC_REP_CLEAR_CACHE: {
            if (st.syncing.load()) return true;
            std::error_code ec;
            const fs::path repos_dir = st.ctx.cache_dir / "repos";
            if (fs::exists(repos_dir, ec)) {
                fs::remove_all(repos_dir, ec);
                if (ec) {
                    MessageBoxW(st.main_hwnd, i18n::utf8_to_wide(ec.message()).c_str(),
                                i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING | MB_OK);
                }
            }
            start_repo_sync(st, true);
            return true;
        }
        case IDC_REP_SYNC_ALL:
            start_repo_sync(st, true);
            return true;
        default:
            return false;
        }
    }

    bool repos_on_notify(AppState& st, NMHDR* hdr, LRESULT& out) {
        if (hdr->idFrom == IDC_REP_LIST && hdr->code == NM_CUSTOMDRAW) {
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
                if (cd->iSubItem == 6 && idx < st.sources.size()) {
                    const bool ok = (find_loaded_repo(st, st.sources[idx].id) != nullptr);
                    cd->clrText = ok ? RGB(0, 128, 0) : GetSysColor(COLOR_GRAYTEXT);
                } else {
                    cd->clrText = GetSysColor(COLOR_WINDOWTEXT);
                }
                out = CDRF_DODEFAULT;
                return true;
            }
        }
        return false;
    }

} // namespace ocapps::gui
#endif
