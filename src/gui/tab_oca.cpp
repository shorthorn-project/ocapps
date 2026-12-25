#ifdef _WIN32
#include "internal.hpp"

#include <shellapi.h>
#include <algorithm>
#include "ocapps/core/version.hpp"
#include "ocapps/gui/markdown.hpp"

namespace ocapps::gui {

    namespace {

        const std::vector<oca_releases::Release>& active_releases(const AppState& st) {
            return (st.oca_view_channel == oca_releases::Channel::Canary) ? st.oca_canary : st.oca_stable;
        }

        void populate_assets_combo(AppState& st, const oca_releases::Release* rel) {
            HWND cb = GetDlgItem(st.pages[kTabOca], IDC_OCA_ASSET);
            SendMessageW(cb, CB_RESETCONTENT, 0, 0);
            if (!rel || rel->assets.empty()) {
                EnableWindow(cb, FALSE);
                return;
            }
            EnableWindow(cb, TRUE);
            const auto eligible = oca_releases::eligible_asset_indices(*rel, st.sys);
            const int rec = oca_releases::recommend_asset_index(*rel, st.sys);
            int sel_pos = 0;
            for (size_t i = 0; i < eligible.size(); ++i) {
                const int aidx = eligible[i];
                const std::wstring label = oca_format_asset_label(rel->assets[static_cast<size_t>(aidx)], aidx == rec,
                                                                  st.sys);
                const LRESULT pos = SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
                if (pos >= 0) {
                    SendMessageW(cb, CB_SETITEMDATA, static_cast<WPARAM>(pos), static_cast<LPARAM>(aidx));
                    if (aidx == rec) sel_pos = static_cast<int>(pos);
                }
            }
            SendMessageW(cb, CB_SETCURSEL, sel_pos, 0);
        }

        void show_selected_release(AppState& st, int idx) {
            HWND p = st.pages[kTabOca];
            const auto& rels = active_releases(st);
            HWND notes_grp = GetDlgItem(p, IDC_OCA_NOTES_GRP);
            HWND notes_re = GetDlgItem(p, IDC_OCA_NOTES);
            HWND btn_gh = GetDlgItem(p, IDC_OCA_GITHUB);
            HWND btn_inst = GetDlgItem(p, IDC_OCA_INSTALL);

            if (idx < 0 || static_cast<size_t>(idx) >= rels.size()) {
                SetWindowTextW(notes_grp, i18n::tr(IDS_OCA_GRP_NOTES).c_str());
                std::wstring msg = st.oca_last_error.empty()
                    ? i18n::tr(IDS_OCA_NO_RELEASES)
                    : i18n::tr_fmt(IDS_OCA_FETCH_ERR, {i18n::utf8_to_wide(st.oca_last_error)});
                markdown::set_document(notes_re, L"", msg);
                populate_assets_combo(st, nullptr);
                SetWindowTextW(btn_inst, i18n::tr(IDS_OCA_BTN_INSTALL_DEF).c_str());
                EnableWindow(btn_inst, FALSE);
                EnableWindow(btn_gh, TRUE);
                return;
            }

            const auto& rel = rels[static_cast<size_t>(idx)];
            const std::wstring title = i18n::utf8_to_wide(rel.name);
            const std::wstring tag_w = i18n::utf8_to_wide(rel.tag);
            SetWindowTextW(notes_grp, i18n::tr_fmt(IDS_OCA_GRP_NOTES_FMT, {title}).c_str());
            markdown::set_document(notes_re, title, i18n::utf8_to_wide(rel.body_markdown),
                                   i18n::utf8_to_wide(rel.html_url));
            populate_assets_combo(st, &rel);
            SetWindowTextW(btn_inst, i18n::tr_fmt(IDS_OCA_BTN_INSTALL_FMT, {tag_w}).c_str());
            EnableWindow(btn_inst, !rel.assets.empty());
            EnableWindow(btn_gh, TRUE);
            set_button_shield(btn_inst, needs_vista_uac(st));
        }

        void populate_releases_list(AppState& st) {
            HWND p = st.pages[kTabOca];
            HWND lv = GetDlgItem(p, IDC_OCA_LIST);
            const auto& rels = active_releases(st);

            SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
            ListView_DeleteAllItems(lv);

            for (size_t i = 0; i < rels.size(); ++i) {
                const auto& r = rels[i];
                std::wstring ver_w = i18n::utf8_to_wide(r.tag);
                std::wstring dt_w = i18n::utf8_to_wide(r.published_at);
                std::wstring st_w;
                const bool is_inst = st.sys.oca_installed && !st.sys.oca_version.empty() &&
                    (r.tag == st.sys.oca_version || r.name == st.sys.oca_version);
                if (is_inst) st_w = i18n::tr(IDS_STATUS_INSTALLED);
                else if (i == 0) st_w = i18n::tr(IDS_OCA_TAG_LATEST);

                LVITEMW item{};
                item.mask = LVIF_TEXT | LVIF_PARAM;
                item.iItem = static_cast<int>(i);
                item.pszText = ver_w.data();
                item.lParam = static_cast<LPARAM>(i);
                ListView_InsertItem(lv, &item);
                ListView_SetItemText(lv, static_cast<int>(i), 1, dt_w.data());
                ListView_SetItemText(lv, static_cast<int>(i), 2, st_w.data());
            }

            SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(lv, nullptr, TRUE);

            if (!rels.empty()) {
                ListView_SetItemState(lv, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                show_selected_release(st, 0);
            } else {
                show_selected_release(st, -1);
            }
        }

        void update_status_header(AppState& st) {
            HWND p = st.pages[kTabOca];
            const auto inst_ch =
                oca_releases::detect_installed_channel(st.sys, st.oca_stable, st.oca_canary, st.settings.oca_channel);
            std::wstring inst_w = st.sys.oca_installed
                ? (L"v" + i18n::utf8_to_wide(st.sys.oca_version.empty() ? "detected" : st.sys.oca_version) + L" (" +
                   i18n::tr(inst_ch == oca_releases::Channel::Canary ? IDS_OCA_CH_CANARY : IDS_OCA_CH_STABLE) + L")")
                : i18n::tr(IDS_OCA_NOT_DETECTED);
            SetWindowTextW(GetDlgItem(p, IDC_OCA_VAL_INST), inst_w.c_str());

            std::wstring st_ver = st.oca_stable.empty() ? L"-" : i18n::utf8_to_wide(st.oca_stable.front().tag);
            if (!st.oca_stable.empty() && st.sys.oca_installed && !st.sys.oca_version.empty() &&
                version::compare(st.oca_stable.front().tag, st.sys.oca_version) > 0) {
                st_ver += L" (" + i18n::tr(IDS_STATUS_UPDATE) + L")";
            }
            SetWindowTextW(GetDlgItem(p, IDC_OCA_VAL_STABLE), st_ver.c_str());

            std::wstring cn_ver = st.oca_canary.empty() ? L"-" : i18n::utf8_to_wide(st.oca_canary.front().tag);
            SetWindowTextW(GetDlgItem(p, IDC_OCA_VAL_CANARY), cn_ver.c_str());

            const std::wstring url_w = i18n::utf8_to_wide(oca_releases::channel_web_url(st.oca_view_channel));
            SetWindowTextW(GetDlgItem(p, IDC_OCA_LBL_SRC), i18n::tr_fmt(IDS_OCA_SOURCE_FMT, {url_w}).c_str());

            SendMessageW(GetDlgItem(p, IDC_OCA_RAD_STABLE), BM_SETCHECK,
                         (st.oca_view_channel == oca_releases::Channel::Stable) ? BST_CHECKED : BST_UNCHECKED, 0);
            SendMessageW(GetDlgItem(p, IDC_OCA_RAD_CANARY), BM_SETCHECK,
                         (st.oca_view_channel == oca_releases::Channel::Canary) ? BST_CHECKED : BST_UNCHECKED, 0);

            InvalidateRect(GetDlgItem(p, IDC_OCA_VAL_INST), nullptr, TRUE);
            InvalidateRect(GetDlgItem(p, IDC_OCA_VAL_STABLE), nullptr, TRUE);
            InvalidateRect(GetDlgItem(p, IDC_OCA_VAL_CANARY), nullptr, TRUE);
        }

    } // namespace

    void oca_create(AppState& st, HWND parent) {
        HINSTANCE hi = st.hinst;
        auto mk = [&](const wchar_t* cls, DWORD style, DWORD ex, UINT id, HFONT font = nullptr) {
            HWND h = CreateWindowExW(ex, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                                     reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hi, nullptr);
            apply_font(h, font ? font : st.ui_font);
            return h;
        };

        HWND g_stat = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_OCA_STATUS_GRP);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_OCA_LBL_INST);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_OCA_VAL_INST, st.bold_font);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_OCA_LBL_STABLE);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_OCA_VAL_STABLE, st.bold_font);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_OCA_LBL_CANARY);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_OCA_VAL_CANARY, st.bold_font);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_OCA_LBL_SRC);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_OCA_LBL_CH);
        mk(L"BUTTON", WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 0, IDC_OCA_RAD_STABLE);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTORADIOBUTTON, 0, IDC_OCA_RAD_CANARY);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_OCA_CHECK);

        HWND lv = mk(WC_LISTVIEWW, WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL, WS_EX_CLIENTEDGE,
                     IDC_OCA_LIST);
        ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        set_lv_column(lv, 0, L"", 84);
        set_lv_column(lv, 1, L"", 86);
        set_lv_column(lv, 2, L"", 70);

        HWND g_notes = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_OCA_NOTES_GRP);
        markdown::create_view(parent, hi, IDC_OCA_NOTES);

        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_OCA_LBL_PKG);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_OCA_ASSET);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_OCA_GITHUB);
        mk(L"BUTTON", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_OCA_INSTALL);

        SetWindowPos(g_stat, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g_notes, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        oca_retranslate(st);
    }

    void oca_layout(AppState& st, int w, int h) {
        HWND p = st.pages[kTabOca];
        const int pad = 8;
        const int inner_w = w - 2 * pad;
        const int top_h = 74;
        const int bot_h = 26;
        const int bot_y = h - pad - bot_h;
        const int body_y = pad + top_h + 8;
        const int body_h = std::max(120, bot_y - body_y - 8);
        const int list_w = std::clamp(w / 3, 210, 265);
        const int notes_x = pad + list_w + 8;
        const int notes_w = std::max(220, w - notes_x - pad);

        const int check_w = 114;
        const int check_x = pad + inner_w - 10 - check_w;
        const int can_x = check_x - 68;
        const int stb_x = can_x - 66;
        const int ch_lbl_x = stb_x - 54;

        const int btn_inst_w = 185;
        const int btn_gh_w = 122;
        const int combo_x = pad + 62;
        const int combo_w = std::max(140, w - pad - btn_inst_w - 8 - btn_gh_w - 10 - combo_x);

        const int col_w = std::max(160, (inner_w - 24) / 3);
        const int c0 = pad + 12;
        const int c1 = c0 + col_w;
        const int c2 = c1 + col_w;

        HDWP hdwp = BeginDeferWindowPos(19);
        if (hdwp) {
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_STATUS_GRP), nullptr, pad, pad, inner_w, top_h, flags);

            const int r1 = pad + 19;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_LBL_INST), nullptr, c0, r1, 68, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_VAL_INST), nullptr, c0 + 70, r1, col_w - 76, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_LBL_STABLE), nullptr, c1, r1, 90, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_VAL_STABLE), nullptr, c1 + 92, r1, col_w - 98, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_LBL_CANARY), nullptr, c2, r1, 92, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_VAL_CANARY), nullptr, c2 + 94, r1, std::max(60, pad + inner_w - 10 - (c2 + 94)), 18, flags);

            const int r2 = pad + 44;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_LBL_SRC), nullptr, c0, r2 + 2, std::max(100, ch_lbl_x - c0 - 10), 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_LBL_CH), nullptr, ch_lbl_x, r2, 52, 22, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_RAD_STABLE), nullptr, stb_x, r2 + 1, 64, 20, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_RAD_CANARY), nullptr, can_x, r2 + 1, 64, 20, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_CHECK), nullptr, check_x, r2 - 2, check_w, 25, flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_LIST), nullptr, pad, body_y, list_w, body_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_NOTES_GRP), nullptr, notes_x, body_y - 4, notes_w, body_h + 4, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_NOTES), nullptr, notes_x + 10, body_y + 14, notes_w - 20, body_h - 24, flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_LBL_PKG), nullptr, pad, bot_y + 2, 58, 22, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_ASSET), nullptr, combo_x, bot_y + 1, combo_w, 160, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_GITHUB), nullptr, w - pad - btn_inst_w - 8 - btn_gh_w, bot_y, btn_gh_w, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_OCA_INSTALL), nullptr, w - pad - btn_inst_w, bot_y, btn_inst_w, bot_h, flags);
            EndDeferWindowPos(hdwp);
        }

        const int col2_w = std::max(58, list_w - (84 + 86 + 22));
        ListView_SetColumnWidth(GetDlgItem(p, IDC_OCA_LIST), 2, col2_w);
        InvalidateRect(GetDlgItem(p, IDC_OCA_STATUS_GRP), nullptr, TRUE);
        InvalidateRect(GetDlgItem(p, IDC_OCA_NOTES_GRP), nullptr, TRUE);
    }

    void oca_retranslate(AppState& st) {
        HWND p = st.pages[kTabOca];
        SetWindowTextW(GetDlgItem(p, IDC_OCA_STATUS_GRP), i18n::tr(IDS_OCA_GRP_STATUS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_LBL_INST), i18n::tr(IDS_OCA_LBL_INSTALLED).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_LBL_STABLE), i18n::tr(IDS_OCA_LBL_LATEST_STABLE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_LBL_CANARY), i18n::tr(IDS_OCA_LBL_LATEST_CANARY).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_LBL_CH), i18n::tr(IDS_OCA_LBL_CHANNEL).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_RAD_STABLE), i18n::tr(IDS_OCA_CH_STABLE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_RAD_CANARY), i18n::tr(IDS_OCA_CH_CANARY).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_CHECK), i18n::tr(IDS_OCA_BTN_CHECK).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_LBL_PKG), i18n::tr(IDS_OCA_LBL_PACKAGE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_OCA_GITHUB), i18n::tr(IDS_OCA_BTN_GITHUB).c_str());

        HWND lv = GetDlgItem(p, IDC_OCA_LIST);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        const UINT cols[3] = {IDS_COL_VERSION, IDS_OCA_COL_PUBLISHED, IDS_COL_STATUS};
        for (int i = 0; i < 3; ++i) {
            std::wstring s = i18n::tr(cols[i]);
            col.pszText = s.data();
            ListView_SetColumn(lv, i, &col);
        }

        oca_refresh(st);
    }

    void oca_refresh(AppState& st) {
        update_status_header(st);
        populate_releases_list(st);
    }

    bool oca_on_command(AppState& st, WORD id, WORD, HWND) {
        HWND p = st.pages[kTabOca];
        switch (id) {
        case IDC_OCA_RAD_STABLE:
            st.oca_view_channel = oca_releases::Channel::Stable;
            oca_refresh(st);
            return true;
        case IDC_OCA_RAD_CANARY:
            st.oca_view_channel = oca_releases::Channel::Canary;
            oca_refresh(st);
            return true;
        case IDC_OCA_CHECK:
            start_oca_fetch(st, true, false);
            return true;
        case IDC_OCA_GITHUB: {
            HWND lv = GetDlgItem(p, IDC_OCA_LIST);
            const int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
            const auto& rels = active_releases(st);
            std::string url(oca_releases::channel_web_url(st.oca_view_channel));
            if (sel >= 0 && static_cast<size_t>(sel) < rels.size() && !rels[static_cast<size_t>(sel)].html_url.empty()) {
                url = rels[static_cast<size_t>(sel)].html_url;
            }
            const std::wstring wurl = i18n::utf8_to_wide(url);
            if (win32::is_safe_http_url_w(wurl)) {
                ShellExecuteW(st.main_hwnd, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            return true;
        }
        case IDC_OCA_INSTALL: {
            HWND lv = GetDlgItem(p, IDC_OCA_LIST);
            const int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
            const auto& rels = active_releases(st);
            if (sel < 0 || static_cast<size_t>(sel) >= rels.size()) return true;
            HWND cb = GetDlgItem(p, IDC_OCA_ASSET);
            const int cb_sel = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
            const int asset_idx = (cb_sel >= 0) ? static_cast<int>(SendMessageW(cb, CB_GETITEMDATA, cb_sel, 0)) : -1;
            run_oca_install_flow(st, rels[static_cast<size_t>(sel)], asset_idx);
            return true;
        }
        default:
            return false;
        }
    }

    bool oca_on_notify(AppState& st, NMHDR* hdr, LRESULT& out) {
        if (hdr->idFrom == IDC_OCA_NOTES) {
            return markdown::handle_notify(st.main_hwnd, hdr);
        }
        if (hdr->idFrom == IDC_OCA_LIST) {
            if (hdr->code == LVN_ITEMCHANGED) {
                const auto* nm = reinterpret_cast<const NMLISTVIEW*>(hdr);
                if ((nm->uChanged & LVIF_STATE) && (nm->uNewState & LVIS_SELECTED)) {
                    show_selected_release(st, nm->iItem);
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
                    const auto& rels = active_releases(st);
                    SelectObject(cd->nmcd.hdc, st.ui_font);
                    cd->clrText = GetSysColor(COLOR_WINDOWTEXT);
                    if (cd->iSubItem == 2 && idx < rels.size()) {
                        const auto& r = rels[idx];
                        const bool is_inst = st.sys.oca_installed && !st.sys.oca_version.empty() &&
                            (r.tag == st.sys.oca_version || r.name == st.sys.oca_version);
                        if (is_inst) {
                            cd->clrText = RGB(0, 128, 0);
                            SelectObject(cd->nmcd.hdc, st.bold_font);
                        } else if (idx == 0) {
                            cd->clrText = (st.oca_view_channel == oca_releases::Channel::Canary) ? RGB(192, 90, 0)
                                                                                                 : RGB(0, 70, 180);
                            SelectObject(cd->nmcd.hdc, st.bold_font);
                        }
                    }
                    out = CDRF_NEWFONT;
                    return true;
                }
            }
        }
        return false;
    }

} // namespace ocapps::gui
#endif
