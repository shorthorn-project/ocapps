#ifdef _WIN32
#include "internal.hpp"

#include <algorithm>
#include <unordered_set>
#include <shellapi.h>
#include "ocapps/core/oca.hpp"
#include "ocapps/core/search.hpp"
#include "ocapps/core/version.hpp"

namespace ocapps::gui {

    namespace {

        void populate_repo_combo(AppState& st) {
            HWND cb = GetDlgItem(st.pages[0], IDC_CAT_REPO);
            const int prev = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
            SendMessageW(cb, CB_RESETCONTENT, 0, 0);
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i18n::tr(IDS_ALL_REPOS).c_str()));
            for (const auto& r : st.repos) {
                std::wstring label = i18n::utf8_to_wide(r.name.empty() ? r.id : r.name);
                SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            }
            const int count = static_cast<int>(SendMessageW(cb, CB_GETCOUNT, 0, 0));
            SendMessageW(cb, CB_SETCURSEL, (prev >= 0 && prev < count) ? prev : 0, 0);
        }

        void populate_arch_combo(AppState& st) {
            HWND cb = GetDlgItem(st.pages[0], IDC_CAT_ARCH);
            SendMessageW(cb, CB_RESETCONTENT, 0, 0);
            const std::wstring host_arch = i18n::utf8_to_wide(model::arch_to_string(st.sys.os_arch));
            std::wstring auto_lbl = i18n::tr(IDS_MENU_OPT_ARCH_AUTO);
            auto_lbl.erase(std::remove(auto_lbl.begin(), auto_lbl.end(), L'&'), auto_lbl.end());
            auto_lbl += L" (" + host_arch + L")";
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(auto_lbl.c_str()));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"x86"));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"x64"));
            int sel = 0;
            if (st.settings.preferred_arch == model::Arch::X86) sel = 1;
            else if (st.settings.preferred_arch == model::Arch::X64) sel = 2;
            SendMessageW(cb, CB_SETCURSEL, sel, 0);
        }

        void populate_tree(AppState& st) {
            HWND tree = GetDlgItem(st.pages[0], IDC_CAT_TREE);
            TreeView_DeleteAllItems(tree);
            st.tree_filters.clear();

            size_t total_pkgs = 0;
            for (const auto& r : st.repos) {
                for (const auto& c : r.categories) {
                    total_pkgs += c.packages.size();
                }
            }

            st.tree_filters.push_back(TreeFilter{"", ""});
            std::wstring root_text = i18n::tr(IDS_ALL_PACKAGES) + L" (" + std::to_wstring(total_pkgs) + L")";
            TVINSERTSTRUCTW tvi{};
            tvi.hParent = TVI_ROOT;
            tvi.hInsertAfter = TVI_LAST;
            tvi.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
            tvi.item.pszText = root_text.data();
            tvi.item.lParam = 0;
            tvi.item.iImage = 0;
            tvi.item.iSelectedImage = 1;
            HTREEITEM hRoot = TreeView_InsertItem(tree, &tvi);
            HTREEITEM to_select = hRoot;

            for (const auto& r : st.repos) {
                const LPARAM r_idx = static_cast<LPARAM>(st.tree_filters.size());
                st.tree_filters.push_back(TreeFilter{r.id, ""});
                std::wstring r_text = i18n::utf8_to_wide(r.name.empty() ? r.id : r.name);
                tvi.hParent = hRoot;
                tvi.item.pszText = r_text.data();
                tvi.item.lParam = r_idx;
                HTREEITEM hRepo = TreeView_InsertItem(tree, &tvi);
                if (st.filter_repo_id == r.id && st.filter_cat_id.empty()) {
                    to_select = hRepo;
                }

                for (const auto& cat : r.categories) {
                    const LPARAM c_idx = static_cast<LPARAM>(st.tree_filters.size());
                    st.tree_filters.push_back(TreeFilter{r.id, cat.id});
                    std::wstring c_text =
                        i18n::utf8_to_wide(cat.name) + L" (" + std::to_wstring(cat.packages.size()) + L")";
                    tvi.hParent = hRepo;
                    tvi.item.pszText = c_text.data();
                    tvi.item.lParam = c_idx;
                    HTREEITEM hCat = TreeView_InsertItem(tree, &tvi);
                    if (st.filter_repo_id == r.id && st.filter_cat_id == cat.id) {
                        to_select = hCat;
                    }
                }
                TreeView_Expand(tree, hRepo, TVE_EXPAND);
            }

            TreeView_Expand(tree, hRoot, TVE_EXPAND);
            TreeView_SelectItem(tree, to_select);
        }

        void update_details_pane(AppState& st, int row_idx) {
            HWND p = st.pages[0];
            HWND h_icon = GetDlgItem(p, IDC_CAT_DET_ICON);
            HWND h_title = GetDlgItem(p, IDC_CAT_DET_TITLE);
            HWND h_desc = GetDlgItem(p, IDC_CAT_DET_DESC);
            HWND h_meta = GetDlgItem(p, IDC_CAT_DET_META);
            HWND h_warn = GetDlgItem(p, IDC_CAT_DET_WARN);
            HWND h_more = GetDlgItem(p, IDC_CAT_DET_MORE);

            st.catalog_focused_row = row_idx;
            if (row_idx < 0 || static_cast<size_t>(row_idx) >= st.catalog_rows.size()) {
                SendMessageW(h_icon, STM_SETICON, 0, 0);
                SetWindowTextW(h_title, L"");
                SetWindowTextW(h_desc, i18n::tr(IDS_DETAILS_SELECT_HINT).c_str());
                SetWindowTextW(h_meta, L"");
                SetWindowTextW(h_warn, L"");
                SetWindowTextW(h_more, i18n::tr(IDS_BTN_DETAILS).c_str());
                EnableWindow(h_more, FALSE);
                return;
            }
            const auto& row = st.catalog_rows[static_cast<size_t>(row_idx)];
            const model::Package& eff = row.resolved.effective;
            const auto inst_opt = st.state_db.get(row.pkg_id);
            const auto icons = st.media_cache.get_or_build_pkg_icons(row.key, row.raw.icon, eff,
                                                                     inst_opt ? &(*inst_opt) : nullptr);
            SendMessageW(h_icon, STM_SETICON, reinterpret_cast<WPARAM>(icons.large_icon), 0);

            if (!row.raw.screenshots.empty()) {
                SetWindowTextW(
                    h_more, i18n::tr_fmt(IDS_BTN_DETAILS_SS, {std::to_wstring(row.raw.screenshots.size())}).c_str());
            } else {
                SetWindowTextW(h_more, i18n::tr(IDS_BTN_DETAILS).c_str());
            }
            EnableWindow(h_more, TRUE);

            std::wstring title = i18n::utf8_to_wide(eff.name);
            if (!eff.version.empty()) {
                title += L" v" + i18n::utf8_to_wide(eff.version);
            }
            if (row.raw.has_arch_variants()) {
                title += L"  [";
                if (row.raw.arch_x64) title += L"x64";
                if (row.raw.arch_x64 && row.raw.arch_x86) title += L" / ";
                if (row.raw.arch_x86) title += L"x86";
                title += L"]";
            } else if (eff.requires_sys.arch != model::Arch::Any) {
                title += L"  [" + i18n::utf8_to_wide(model::arch_to_string(eff.requires_sys.arch)) + L"]";
            }
            title += L" - " + i18n::utf8_to_wide(row.repo_id);

            std::wstring desc = eff.description.empty() ? L"" : i18n::utf8_to_wide(eff.description);

            std::wstring reqs;
            if (!eff.requires_sys.min_oca.empty()) {
                if (eff.requires_sys.min_oca == "installed" || eff.requires_sys.min_oca == "any") {
                    reqs += L"OCA required";
                } else {
                    reqs += L"OCA >= " + i18n::utf8_to_wide(eff.requires_sys.min_oca);
                }
            }
            if (eff.requires_sys.min_cpu != model::CpuLevel::Auto) {
                if (!reqs.empty()) reqs += L", ";
                reqs += L"CPU " + i18n::utf8_to_wide(model::cpu_to_display_string(eff.requires_sys.min_cpu));
            }
            if (row.resolved.fallback_used && !row.resolved.reason.empty()) {
                if (!reqs.empty()) reqs += L", ";
                reqs += L"fallback " + i18n::utf8_to_wide(model::arch_to_string(row.resolved.selected_arch));
            }
            if (reqs.empty()) reqs = i18n::tr(IDS_DETAILS_NONE);

            std::wstring deps;
            for (size_t i = 0; i < eff.deps.size(); ++i) {
                if (i > 0) deps += L", ";
                deps += i18n::utf8_to_wide(version::format_dep_spec(eff.deps[i]));
            }
            if (deps.empty()) deps = i18n::tr(IDS_DETAILS_NONE);

            std::wstring oca_str;
            if (!eff.oca.spoof.empty()) {
                oca_str += i18n::utf8_to_wide(oca::resolve_spoof_version(eff.oca.spoof));
            }
            if (eff.oca.wined3d) {
                if (!oca_str.empty()) oca_str += L" + ";
                oca_str += L"WineD3D";
            }
            if (oca_str.empty()) oca_str = i18n::tr(IDS_DETAILS_NONE);

            std::wstring meta = i18n::tr(IDS_DETAILS_REQ) + L" " + reqs + L"  |  " + i18n::tr(IDS_DETAILS_DEPS) +
                L" " + deps + L"  |  " + i18n::tr(IDS_DETAILS_OCA) + L" " + oca_str;

            std::wstring warn;
            if (!row.compat.compatible && !row.compat.reasons.empty()) {
                warn = i18n::tr(IDS_DETAILS_INCOMPAT) + L" ";
                for (size_t i = 0; i < row.compat.reasons.size(); ++i) {
                    if (i > 0) warn += L"; ";
                    warn += i18n::utf8_to_wide(row.compat.reasons[i]);
                }
            } else if (!eff.sha256.empty()) {
                warn = L"SHA-256: " + i18n::utf8_to_wide(eff.sha256.substr(0, std::min<size_t>(16, eff.sha256.size()))) +
                    L"...  |  Type: " + i18n::utf8_to_wide(model::package_type_to_string(eff.type));
            } else {
                warn = L"Type: " + i18n::utf8_to_wide(model::package_type_to_string(eff.type));
            }

            SetWindowTextW(h_title, title.c_str());
            SetWindowTextW(h_desc, desc.c_str());
            SetWindowTextW(h_meta, meta.c_str());
            SetWindowTextW(h_warn, warn.c_str());
            InvalidateRect(h_warn, nullptr, TRUE);
        }

        void update_install_button(AppState& st) {
            HWND btn = GetDlgItem(st.pages[0], IDC_CAT_INSTALL);
            const std::wstring count_str = std::to_wstring(st.selected_keys.size());
            SetWindowTextW(btn, i18n::tr_fmt(IDS_BTN_INSTALL_SEL, {count_str}).c_str());
            EnableWindow(btn, !st.selected_keys.empty());
            EnableWindow(GetDlgItem(st.pages[0], IDC_CAT_DOWNLOAD), !st.selected_keys.empty());
            set_button_shield(btn, needs_vista_uac(st));
            update_status_bar(st);
        }

        void apply_catalog_view_mode(AppState& st) {
            HWND p = st.pages[0];
            const bool tiles = st.settings.catalog_tiles;
            SendMessageW(GetDlgItem(p, IDC_CAT_VIEW_LIST), BM_SETCHECK, tiles ? BST_UNCHECKED : BST_CHECKED, 0);
            SendMessageW(GetDlgItem(p, IDC_CAT_VIEW_TILES), BM_SETCHECK, tiles ? BST_CHECKED : BST_UNCHECKED, 0);
            if (!st.details_open) {
                ShowWindow(GetDlgItem(p, IDC_CAT_LIST), tiles ? SW_HIDE : SW_SHOW);
                if (st.tile_hwnd) ShowWindow(st.tile_hwnd, tiles ? SW_SHOW : SW_HIDE);
            }
            if (tiles) tile_view_refresh(st);
        }

        void set_catalog_chrome_visible(AppState& st, bool visible) {
            HWND p = st.pages[0];
            const int sw = visible ? SW_SHOW : SW_HIDE;
            const UINT ids[] = {
                IDC_CAT_LBL_SEARCH, IDC_CAT_SEARCH, IDC_CAT_LBL_REPO, IDC_CAT_REPO, IDC_CAT_LBL_ARCH, IDC_CAT_ARCH,
                IDC_CAT_HIDE_INCOMP, IDC_CAT_VIEW_LIST, IDC_CAT_VIEW_TILES, IDC_CAT_SYNC, IDC_CAT_TREE,
                IDC_CAT_DETAILS_GRP, IDC_CAT_DET_ICON, IDC_CAT_DET_TITLE, IDC_CAT_DET_DESC, IDC_CAT_DET_META,
                IDC_CAT_DET_WARN, IDC_CAT_DET_MORE, IDC_CAT_SILENT, IDC_CAT_NORESTART, IDC_CAT_DOWNLOAD,
                IDC_CAT_INSTALL};
            for (UINT cid : ids) {
                ShowWindow(GetDlgItem(p, cid), sw);
            }
            if (visible) {
                apply_catalog_view_mode(st);
            } else {
                ShowWindow(GetDlgItem(p, IDC_CAT_LIST), SW_HIDE);
                if (st.tile_hwnd) ShowWindow(st.tile_hwnd, SW_HIDE);
            }
        }

        void populate_list(AppState& st) {
            HWND lv = GetDlgItem(st.pages[0], IDC_CAT_LIST);
            st.populating_catalog = true;
            SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
            ListView_DeleteAllItems(lv);
            if (st.pkg_icons_sm) {
                ImageList_RemoveAll(st.pkg_icons_sm);
            }
            st.catalog_rows.clear();

            const std::string query = i18n::wide_to_utf8(get_window_text(GetDlgItem(st.pages[0], IDC_CAT_SEARCH)));
            std::unordered_set<std::string> search_hits;
            bool use_search = !query.empty();
            if (use_search) {
                const auto idx = search::build_idx(st.repos);
                for (const auto* pkg : search::search(idx, query)) {
                    search_hits.insert(pkg->repo_id + "/" + pkg->id);
                }
            }

            std::string combo_repo;
            const int repo_sel = static_cast<int>(SendMessageW(GetDlgItem(st.pages[0], IDC_CAT_REPO), CB_GETCURSEL, 0, 0));
            if (repo_sel > 0 && static_cast<size_t>(repo_sel - 1) < st.repos.size()) {
                combo_repo = st.repos[static_cast<size_t>(repo_sel - 1)].id;
            }

            const bool hide_incompat = st.settings.hide_incompatible;

            for (const auto& r : st.repos) {
                if (!combo_repo.empty() && r.id != combo_repo) continue;
                if (!st.filter_repo_id.empty() && r.id != st.filter_repo_id) continue;

                for (const auto& cat : r.categories) {
                    if (!st.filter_cat_id.empty() && cat.id != st.filter_cat_id) continue;

                    for (const auto& pkg : cat.packages) {
                        const std::string key = r.id + "/" + pkg.id;
                        if (use_search && !search_hits.count(key)) continue;

                        CatalogRow row;
                        row.key = key;
                        row.repo_id = r.id;
                        row.pkg_id = pkg.id;
                        row.raw = pkg;
                        row.resolved = system::resolve_package(pkg, st.sys, st.settings.preferred_arch);
                        row.compat = system::check_compatibility(pkg, st.sys, st.settings.preferred_arch);
                        if (hide_incompat && !row.compat.compatible) continue;

                        if (auto inst = st.state_db.get(pkg.id)) {
                            if (inst->repo_id.empty() || inst->repo_id == r.id) {
                                row.installed = true;
                                if (!pkg.version.empty() && !inst->version.empty() &&
                                    version::compare(pkg.version, inst->version) > 0) {
                                    row.has_update = true;
                                }
                            }
                        }

                        const int idx = static_cast<int>(st.catalog_rows.size());
                        std::wstring name_w = i18n::utf8_to_wide(row.resolved.effective.name);
                        std::wstring ver_w = i18n::utf8_to_wide(row.resolved.effective.version);
                        const model::Arch shown_arch = (row.resolved.selected_arch != model::Arch::Any)
                            ? row.resolved.selected_arch
                            : row.resolved.effective.requires_sys.arch;
                        std::wstring arch_w = (shown_arch == model::Arch::Any)
                            ? L"any"
                            : i18n::utf8_to_wide(model::arch_to_string(shown_arch));
                        std::wstring status_w;
                        if (!row.compat.compatible) status_w = i18n::tr(IDS_STATUS_INCOMPAT);
                        else if (row.has_update) status_w = i18n::tr(IDS_STATUS_UPDATE);
                        else if (row.installed) status_w = i18n::tr(IDS_STATUS_INSTALLED);
                        else status_w = i18n::tr(IDS_STATUS_READY_PKG);
                        std::wstring repo_w = i18n::utf8_to_wide(r.id);

                        const auto inst_rec = st.state_db.get(pkg.id);
                        const auto icons = st.media_cache.get_or_build_pkg_icons(
                            key, pkg.icon, row.resolved.effective, inst_rec ? &(*inst_rec) : nullptr);
                        const int img_idx =
                            (st.pkg_icons_sm && icons.small_icon) ? ImageList_AddIcon(st.pkg_icons_sm, icons.small_icon)
                                                                  : -1;

                        LVITEMW item{};
                        item.mask = LVIF_TEXT | LVIF_PARAM | (img_idx >= 0 ? LVIF_IMAGE : 0);
                        item.iItem = idx;
                        item.iImage = img_idx;
                        item.pszText = name_w.data();
                        item.lParam = idx;
                        ListView_InsertItem(lv, &item);
                        ListView_SetItemText(lv, idx, 1, ver_w.data());
                        ListView_SetItemText(lv, idx, 2, arch_w.data());
                        ListView_SetItemText(lv, idx, 3, status_w.data());
                        ListView_SetItemText(lv, idx, 4, repo_w.data());

                        if (st.selected_keys.count(key)) {
                            ListView_SetCheckState(lv, idx, TRUE);
                        }
                        st.catalog_rows.push_back(std::move(row));
                    }
                }
            }

            SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(lv, nullptr, TRUE);
            st.populating_catalog = false;

            if (!st.catalog_rows.empty()) {
                ListView_SetItemState(lv, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                update_details_pane(st, 0);
            } else {
                update_details_pane(st, -1);
            }
            tile_view_refresh(st);
            if (st.details_open) {
                bool found = false;
                for (const auto& r : st.catalog_rows) {
                    if (r.key == st.details_pkg_key) {
                        details_view_show(st, r);
                        found = true;
                        break;
                    }
                }
                if (!found) catalog_close_details(st);
            }
            update_install_button(st);
        }

        void copy_to_clipboard(HWND owner, const std::wstring& text) {
            if (!OpenClipboard(owner)) return;
            EmptyClipboard();
            const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (hmem) {
                void* ptr = GlobalLock(hmem);
                if (ptr) {
                    memcpy(ptr, text.c_str(), bytes);
                    GlobalUnlock(hmem);
                    SetClipboardData(CF_UNICODETEXT, hmem);
                }
            }
            CloseClipboard();
        }

    } // namespace

    void catalog_create(AppState& st, HWND parent) {
        HINSTANCE hi = st.hinst;
        auto mk = [&](const wchar_t* cls, DWORD style, DWORD ex, UINT id) {
            HWND h = CreateWindowExW(ex, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                                     reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hi, nullptr);
            apply_font(h, st.ui_font);
            return h;
        };

        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_CAT_LBL_SEARCH);
        mk(L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_CAT_SEARCH);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_CAT_LBL_REPO);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CAT_REPO);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_CAT_LBL_ARCH);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_CAT_ARCH);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_CAT_HIDE_INCOMP);
        mk(L"BUTTON", WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, 0, IDC_CAT_VIEW_LIST);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, 0, IDC_CAT_VIEW_TILES);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_CAT_SYNC);

        HWND tree = mk(WC_TREEVIEWW,
                       WS_TABSTOP | TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS | TVS_SHOWSELALWAYS | TVS_INFOTIP,
                       WS_EX_CLIENTEDGE, IDC_CAT_TREE);
        if (st.tree_icons) {
            TreeView_SetImageList(tree, st.tree_icons, TVSIL_NORMAL);
        }

        st.pkg_icons_sm = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 16, 16);
        HWND lv = mk(WC_LISTVIEWW, WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL, WS_EX_CLIENTEDGE,
                     IDC_CAT_LIST);
        ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_CHECKBOXES);
        if (st.pkg_icons_sm) {
            ListView_SetImageList(lv, st.pkg_icons_sm, LVSIL_SMALL);
        }
        set_lv_column(lv, 0, L"", 210);
        set_lv_column(lv, 1, L"", 85);
        set_lv_column(lv, 2, L"", 55);
        set_lv_column(lv, 3, L"", 85);
        set_lv_column(lv, 4, L"", 85);

        st.tile_hwnd = tile_view_create(st, parent, IDC_CAT_TILES);

        HWND grp = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_CAT_DETAILS_GRP);
        CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ICON | SS_REALSIZEIMAGE, 0, 0, 48, 48, parent,
                        reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CAT_DET_ICON)), hi, nullptr);
        HWND det_t = mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_CAT_DET_TITLE);
        apply_font(det_t, st.bold_font);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_CAT_DET_DESC);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_CAT_DET_META);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_CAT_DET_WARN);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_CAT_DET_MORE);
        SetWindowPos(grp, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_CAT_SILENT);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_CAT_NORESTART);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_CAT_DOWNLOAD);
        mk(L"BUTTON", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_CAT_INSTALL);

        details_view_create(st, parent);
        apply_catalog_view_mode(st);
        catalog_retranslate(st);
    }

    void catalog_layout_split(AppState& st, int w, int h) {
        HWND p = st.pages[0];
        const int pad = 8;
        const int top_y = 8;
        const int row_h = 22;
        const int bot_h = 26;
        const int bot_y = h - pad - bot_h;

        const int body_y = top_y + row_h + 8;
        const int body_h = std::max(120, bot_y - body_y - 8);
        const int max_tree_w = std::max(150, w - 280);
        const int tree_w = std::clamp(st.settings.tree_w, 130, max_tree_w);

        st.splitter_x = pad + tree_w;
        st.splitter_top = body_y;
        st.splitter_bot = body_y + body_h;

        const int right_x = pad + tree_w + 8;
        const int right_w = std::max(200, w - right_x - pad);
        const int details_h = 114;
        const int list_h = std::max(80, body_h - details_h - 6);
        const int grp_y = body_y + list_h + 6;
        const int icon_x = right_x + 12;
        const int det_x = right_x + 68;
        const int more_w = 104;
        const int more_x = right_x + right_w - 10 - more_w;
        const int det_top_w = std::max(80, more_x - det_x - 8);
        const int det_full_w = std::max(100, right_w - 68 - 12);

        HWND h_tree = GetDlgItem(p, IDC_CAT_TREE);
        HWND h_list = GetDlgItem(p, IDC_CAT_LIST);
        HWND h_grp = GetDlgItem(p, IDC_CAT_DETAILS_GRP);

        HDWP hdwp = BeginDeferWindowPos(10);
        if (hdwp) {
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            hdwp = DeferWindowPos(hdwp, h_tree, nullptr, pad, body_y, tree_w, body_h, flags);
            hdwp = DeferWindowPos(hdwp, h_list, nullptr, right_x, body_y, right_w, list_h, flags);
            if (st.tile_hwnd) {
                hdwp = DeferWindowPos(hdwp, st.tile_hwnd, nullptr, right_x, body_y, right_w, list_h, flags);
            }
            hdwp = DeferWindowPos(hdwp, h_grp, nullptr, right_x, grp_y, right_w, details_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_DET_ICON), nullptr, icon_x, grp_y + 24, 48, 48, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_DET_TITLE), nullptr, det_x, grp_y + 18, det_top_w, 18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_DET_DESC), nullptr, det_x, grp_y + 38, det_top_w, 30, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_DET_MORE), nullptr, more_x, grp_y + 20, more_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_DET_META), nullptr, det_x, grp_y + 70, det_full_w, 16, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_DET_WARN), nullptr, det_x, grp_y + 90, det_full_w, 16, flags);
            EndDeferWindowPos(hdwp);
        }

        const int col0_w = std::max(140, right_w - (82 + 52 + 80 + 82 + 22));
        ListView_SetColumnWidth(h_list, 0, col0_w);

        RECT dirty{pad, body_y, w - pad, body_y + body_h};
        InvalidateRect(p, &dirty, TRUE);
        InvalidateRect(h_grp, nullptr, TRUE);
        UpdateWindow(p);
    }

    void catalog_layout(AppState& st, int w, int h) {
        HWND p = st.pages[0];
        const int pad = 8;
        const int top_y = 8;
        const int row_h = 22;

        const int sync_w = 92;
        const int tiles_w = 48;
        const int list_w = 44;
        const int hide_w = 120;
        const int arch_lbl_w = 32;
        const int arch_w = 82;
        const int repo_lbl_w = 34;
        const int repo_w = 102;
        const int srch_lbl_w = 42;

        const int sync_x = w - pad - sync_w;
        const int tiles_x = sync_x - 6 - tiles_w;
        const int list_x = tiles_x - list_w;
        const int hide_x = list_x - 8 - hide_w;
        const int arch_x = hide_x - 6 - arch_w;
        const int arch_lbl_x = arch_x - 2 - arch_lbl_w;
        const int repo_x = arch_lbl_x - 6 - repo_w;
        const int repo_lbl_x = repo_x - 2 - repo_lbl_w;
        const int srch_x = pad + srch_lbl_w + 2;
        const int srch_w = std::max(64, repo_lbl_x - 6 - srch_x);

        const int bot_h = 26;
        const int bot_y = h - pad - bot_h;

        HDWP hdwp = BeginDeferWindowPos(14);
        if (hdwp) {
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_LBL_SEARCH), nullptr, pad, top_y, srch_lbl_w, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_SEARCH), nullptr, srch_x, top_y, srch_w, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_LBL_REPO), nullptr, repo_lbl_x, top_y, repo_lbl_w, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_REPO), nullptr, repo_x, top_y, repo_w, 160, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_LBL_ARCH), nullptr, arch_lbl_x, top_y, arch_lbl_w, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_ARCH), nullptr, arch_x, top_y, arch_w, 120, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_HIDE_INCOMP), nullptr, hide_x, top_y, hide_w, row_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_VIEW_LIST), nullptr, list_x, top_y - 1, list_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_VIEW_TILES), nullptr, tiles_x, top_y - 1, tiles_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_SYNC), nullptr, sync_x, top_y - 1, sync_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_SILENT), nullptr, pad, bot_y + 3, 132, 20, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_NORESTART), nullptr, pad + 138, bot_y + 3, 132, 20, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_INSTALL), nullptr, w - pad - 152, bot_y, 152, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_CAT_DOWNLOAD), nullptr, w - pad - 152 - 8 - 116, bot_y, 116, bot_h, flags);
            EndDeferWindowPos(hdwp);
        }

        catalog_layout_split(st, w, h);
        if (st.details_hwnd) {
            SetWindowPos(st.details_hwnd, HWND_TOP, 0, 0, w, h, SWP_NOACTIVATE);
            details_view_layout(st, w, h);
        }
    }

    void catalog_retranslate(AppState& st) {
        HWND p = st.pages[0];
        SetWindowTextW(GetDlgItem(p, IDC_CAT_LBL_SEARCH), i18n::tr(IDS_LBL_SEARCH).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_LBL_REPO), i18n::tr(IDS_LBL_REPO).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_LBL_ARCH), i18n::tr(IDS_LBL_ARCH).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_HIDE_INCOMP), i18n::tr(IDS_HIDE_INCOMPAT).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_VIEW_LIST), i18n::tr(IDS_VIEW_LIST).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_VIEW_TILES), i18n::tr(IDS_VIEW_TILES).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_SYNC), i18n::tr(IDS_BTN_SYNC_REPOS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_DETAILS_GRP), i18n::tr(IDS_GRP_PKG_DETAILS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_DET_MORE), i18n::tr(IDS_BTN_DETAILS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_SILENT), i18n::tr(IDS_CHK_SILENT).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_NORESTART), i18n::tr(IDS_CHK_NORESTART).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_CAT_DOWNLOAD), i18n::tr(IDS_BTN_DOWNLOAD_ONLY).c_str());

        HWND lv = GetDlgItem(p, IDC_CAT_LIST);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        const UINT cols[5] = {IDS_COL_PACKAGE, IDS_COL_VERSION, IDS_COL_ARCH, IDS_COL_STATUS, IDS_COL_REPO};
        for (int i = 0; i < 5; ++i) {
            std::wstring s = i18n::tr(cols[i]);
            col.pszText = s.data();
            ListView_SetColumn(lv, i, &col);
        }

        details_view_retranslate(st);
        catalog_refresh(st);
    }

    void catalog_refresh(AppState& st) {
        HWND p = st.pages[0];
        SendMessageW(GetDlgItem(p, IDC_CAT_HIDE_INCOMP), BM_SETCHECK,
                     st.settings.hide_incompatible ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_CAT_SILENT), BM_SETCHECK, st.settings.silent ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_CAT_NORESTART), BM_SETCHECK,
                     st.settings.norestart ? BST_CHECKED : BST_UNCHECKED, 0);
        populate_repo_combo(st);
        populate_arch_combo(st);
        populate_tree(st);
        populate_list(st);
    }

    bool catalog_on_command(AppState& st, WORD id, WORD code, HWND) {
        HWND p = st.pages[0];
        switch (id) {
        case IDC_CAT_SEARCH:
            if (code == EN_CHANGE) {
                populate_list(st);
                return true;
            }
            return false;
        case IDC_CAT_REPO:
            if (code == CBN_SELCHANGE) {
                populate_list(st);
                return true;
            }
            return false;
        case IDC_CAT_ARCH:
            if (code == CBN_SELCHANGE) {
                const int sel = static_cast<int>(SendMessageW(GetDlgItem(p, IDC_CAT_ARCH), CB_GETCURSEL, 0, 0));
                if (sel == 1) st.settings.preferred_arch = model::Arch::X86;
                else if (sel == 2) st.settings.preferred_arch = model::Arch::X64;
                else st.settings.preferred_arch = model::Arch::Any;
                save_settings(st.settings);
                sync_menu_checks(st);
                populate_list(st);
                return true;
            }
            return false;
        case IDC_CAT_HIDE_INCOMP:
            st.settings.hide_incompatible =
                (SendMessageW(GetDlgItem(p, IDC_CAT_HIDE_INCOMP), BM_GETCHECK, 0, 0) == BST_CHECKED);
            save_settings(st.settings);
            populate_list(st);
            return true;
        case IDC_CAT_VIEW_LIST:
            st.settings.catalog_tiles = false;
            save_settings(st.settings);
            apply_catalog_view_mode(st);
            return true;
        case IDC_CAT_VIEW_TILES:
            st.settings.catalog_tiles = true;
            save_settings(st.settings);
            apply_catalog_view_mode(st);
            return true;
        case IDC_CAT_DET_MORE:
            if (st.catalog_focused_row >= 0) {
                catalog_open_details(st, st.catalog_focused_row);
            }
            return true;
        case IDC_CAT_SILENT:
            st.settings.silent = (SendMessageW(GetDlgItem(p, IDC_CAT_SILENT), BM_GETCHECK, 0, 0) == BST_CHECKED);
            save_settings(st.settings);
            sync_menu_checks(st);
            return true;
        case IDC_CAT_NORESTART:
            st.settings.norestart = (SendMessageW(GetDlgItem(p, IDC_CAT_NORESTART), BM_GETCHECK, 0, 0) == BST_CHECKED);
            save_settings(st.settings);
            sync_menu_checks(st);
            return true;
        case IDC_CAT_SYNC:
            start_repo_sync(st, true);
            return true;
        case IDC_CAT_INSTALL: {
            auto pkgs = catalog_selected_packages(st);
            if (pkgs.empty()) {
                MessageBoxW(st.main_hwnd, i18n::tr(IDS_MSG_NO_SELECTION).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_ICONINFORMATION | MB_OK);
                return true;
            }
            run_install_flow(st, pkgs);
            return true;
        }
        case IDC_CAT_DOWNLOAD: {
            auto pkgs = catalog_selected_packages(st);
            if (pkgs.empty()) {
                MessageBoxW(st.main_hwnd, i18n::tr(IDS_MSG_NO_SELECTION).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_ICONINFORMATION | MB_OK);
                return true;
            }
            run_download_flow(st, pkgs);
            return true;
        }
        case IDM_CTX_DETAILS:
        case IDM_CTX_INSTALL:
        case IDM_CTX_DOWNLOAD:
        case IDM_CTX_UNINSTALL:
        case IDM_CTX_COPY_URL: {
            const int sel = st.settings.catalog_tiles
                ? st.catalog_focused_row
                : ListView_GetNextItem(GetDlgItem(p, IDC_CAT_LIST), -1, LVNI_SELECTED);
            if (sel < 0 || static_cast<size_t>(sel) >= st.catalog_rows.size()) return true;
            const auto& row = st.catalog_rows[static_cast<size_t>(sel)];
            if (id == IDM_CTX_DETAILS) {
                catalog_open_details(st, sel);
            } else if (id == IDM_CTX_INSTALL) {
                run_install_flow(st, {row.raw});
            } else if (id == IDM_CTX_DOWNLOAD) {
                run_download_flow(st, {row.raw});
            } else if (id == IDM_CTX_COPY_URL) {
                copy_to_clipboard(st.main_hwnd, i18n::utf8_to_wide(row.resolved.effective.url));
            } else if (id == IDM_CTX_UNINSTALL && row.installed) {
                if (needs_vista_uac(st)) {
                    prompt_relaunch_elevated(st);
                    return true;
                }
                const auto msg = i18n::tr_fmt(
                    IDS_CONFIRM_UNINSTALL,
                    {i18n::utf8_to_wide(row.raw.name), i18n::utf8_to_wide(st.state_db.get_version(row.pkg_id))});
                if (MessageBoxW(st.main_hwnd, msg.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                                MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    const auto res = installer::uninstall_package(row.pkg_id, st.state_db);
                    if (!res.ok) {
                        const auto err = i18n::tr_fmt(
                            IDS_UNINSTALL_FAIL,
                            {i18n::utf8_to_wide(row.raw.name), i18n::utf8_to_wide(res.error)});
                        MessageBoxW(st.main_hwnd, err.c_str(), i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONERROR | MB_OK);
                    }
                    refresh_all_tabs(st);
                }
            }
            return true;
        }
        default:
            return false;
        }
    }

    bool catalog_on_notify(AppState& st, NMHDR* hdr, LRESULT& out) {
        if (hdr->idFrom == IDC_CAT_TREE && hdr->code == TVN_SELCHANGEDW) {
            const auto* nmtv = reinterpret_cast<const NMTREEVIEWW*>(hdr);
            const size_t idx = static_cast<size_t>(nmtv->itemNew.lParam);
            if (idx < st.tree_filters.size()) {
                st.filter_repo_id = st.tree_filters[idx].repo_id;
                st.filter_cat_id = st.tree_filters[idx].cat_id;
                populate_list(st);
            }
            return true;
        }

        if (hdr->idFrom == IDC_CAT_LIST) {
            if (hdr->code == LVN_ITEMCHANGED && !st.populating_catalog) {
                const auto* nm = reinterpret_cast<const NMLISTVIEW*>(hdr);
                if (nm->iItem >= 0 && static_cast<size_t>(nm->iItem) < st.catalog_rows.size()) {
                    const auto& row = st.catalog_rows[static_cast<size_t>(nm->iItem)];
                    if ((nm->uChanged & LVIF_STATE) && ((nm->uNewState ^ nm->uOldState) & LVIS_STATEIMAGEMASK)) {
                        const bool checked = ListView_GetCheckState(hdr->hwndFrom, nm->iItem) != 0;
                        if (checked) st.selected_keys.insert(row.key);
                        else st.selected_keys.erase(row.key);
                        update_install_button(st);
                    }
                    if ((nm->uChanged & LVIF_STATE) && (nm->uNewState & LVIS_SELECTED)) {
                        update_details_pane(st, nm->iItem);
                    }
                }
                return true;
            }
            if (hdr->code == NM_DBLCLK) {
                const auto* nm = reinterpret_cast<const NMITEMACTIVATE*>(hdr);
                if (nm->iItem >= 0 && static_cast<size_t>(nm->iItem) < st.catalog_rows.size()) {
                    catalog_open_details(st, nm->iItem);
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
                    SelectObject(cd->nmcd.hdc, st.ui_font);
                    if (idx < st.catalog_rows.size()) {
                        const auto& row = st.catalog_rows[idx];
                        if (!row.compat.compatible) {
                            cd->clrText = (cd->iSubItem == 3) ? RGB(180, 24, 24) : GetSysColor(COLOR_GRAYTEXT);
                        } else if (row.has_update && cd->iSubItem == 3) {
                            cd->clrText = RGB(0, 70, 180);
                            SelectObject(cd->nmcd.hdc, st.bold_font);
                        } else if (row.installed && cd->iSubItem == 3) {
                            cd->clrText = RGB(0, 128, 0);
                        } else {
                            cd->clrText = GetSysColor(COLOR_WINDOWTEXT);
                        }
                    }
                    out = CDRF_NEWFONT;
                    return true;
                }
            }
        }
        return false;
    }

    void catalog_on_context_menu(AppState& st, HWND target, int x, int y) {
        HWND lv = GetDlgItem(st.pages[0], IDC_CAT_LIST);
        if (target != lv && target != st.tile_hwnd) return;
        const int sel = (target == st.tile_hwnd) ? st.catalog_focused_row
                                                 : ListView_GetNextItem(lv, -1, LVNI_SELECTED);
        if (sel < 0 || static_cast<size_t>(sel) >= st.catalog_rows.size()) return;
        const auto& row = st.catalog_rows[static_cast<size_t>(sel)];

        if (x == -1 && y == -1) {
            RECT rc{};
            if (target == lv) {
                ListView_GetItemRect(lv, sel, &rc, LVIR_BOUNDS);
                POINT pt{rc.left + 16, rc.bottom};
                ClientToScreen(lv, &pt);
                x = pt.x;
                y = pt.y;
            } else {
                GetWindowRect(target, &rc);
                x = rc.left + 40;
                y = rc.top + 40;
            }
        }

        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, IDM_CTX_DETAILS, i18n::tr(IDS_CTX_DETAILS).c_str());
        SetMenuDefaultItem(menu, IDM_CTX_DETAILS, FALSE);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, IDM_CTX_INSTALL, i18n::tr(IDS_MENU_ACT_INSTALL).c_str());
        AppendMenuW(menu, MF_STRING, IDM_CTX_DOWNLOAD, i18n::tr(IDS_BTN_DOWNLOAD_ONLY).c_str());
        if (row.installed) {
            AppendMenuW(menu, MF_STRING, IDM_CTX_UNINSTALL, i18n::tr(IDS_BTN_UNINSTALL).c_str());
        }
        if (!row.resolved.effective.url.empty()) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, IDM_CTX_COPY_URL, i18n::tr(IDS_CTX_COPY_URL).c_str());
        }
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, x, y, 0, st.pages[0], nullptr);
        DestroyMenu(menu);
    }

    void catalog_on_tile_event(AppState& st, int row_idx, bool toggle_check, bool open_details) {
        if (row_idx < 0 || static_cast<size_t>(row_idx) >= st.catalog_rows.size()) return;
        const auto& row = st.catalog_rows[static_cast<size_t>(row_idx)];
        HWND lv = GetDlgItem(st.pages[0], IDC_CAT_LIST);
        st.populating_catalog = true;
        ListView_SetItemState(lv, row_idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        if (toggle_check) {
            const bool now_chk = (st.selected_keys.count(row.key) == 0);
            if (now_chk) st.selected_keys.insert(row.key);
            else st.selected_keys.erase(row.key);
            ListView_SetCheckState(lv, row_idx, now_chk ? TRUE : FALSE);
            update_install_button(st);
        }
        st.populating_catalog = false;
        update_details_pane(st, row_idx);
        if (open_details) {
            catalog_open_details(st, row_idx);
        }
    }

    void catalog_open_details(AppState& st, int row_idx) {
        if (!st.details_hwnd || row_idx < 0 || static_cast<size_t>(row_idx) >= st.catalog_rows.size()) return;
        const auto& row = st.catalog_rows[static_cast<size_t>(row_idx)];
        st.details_open = true;
        st.details_pkg_key = row.key;
        set_catalog_chrome_visible(st, false);
        details_view_show(st, row);
        ShowWindow(st.details_hwnd, SW_SHOW);
        SetWindowPos(st.details_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }

    void catalog_close_details(AppState& st) {
        if (!st.details_open) return;
        st.details_open = false;
        if (st.details_hwnd) {
            ShowWindow(st.details_hwnd, SW_HIDE);
        }
        set_catalog_chrome_visible(st, true);
        RECT rc{};
        GetClientRect(st.pages[0], &rc);
        catalog_layout(st, rc.right, rc.bottom);
    }

    void catalog_on_media_ready(AppState& st, const std::string& source) {
        HWND lv = GetDlgItem(st.pages[0], IDC_CAT_LIST);
        bool tile_dirty = false;
        for (size_t i = 0; i < st.catalog_rows.size(); ++i) {
            const auto& row = st.catalog_rows[i];
            if (row.raw.icon.empty() || row.raw.icon != source) continue;
            const auto inst_opt = st.state_db.get(row.pkg_id);
            const auto icons = st.media_cache.get_or_build_pkg_icons(
                row.key, row.raw.icon, row.resolved.effective, inst_opt ? &(*inst_opt) : nullptr);
            if (st.pkg_icons_sm && icons.small_icon) {
                LVITEMW item{};
                item.mask = LVIF_IMAGE;
                item.iItem = static_cast<int>(i);
                if (ListView_GetItem(lv, &item) && item.iImage >= 0) {
                    ImageList_ReplaceIcon(st.pkg_icons_sm, item.iImage, icons.small_icon);
                    ListView_RedrawItems(lv, static_cast<int>(i), static_cast<int>(i));
                }
            }
            if (static_cast<int>(i) == st.catalog_focused_row) {
                SendMessageW(GetDlgItem(st.pages[0], IDC_CAT_DET_ICON), STM_SETICON,
                             reinterpret_cast<WPARAM>(icons.large_icon), 0);
            }
            tile_dirty = true;
        }
        if (tile_dirty && st.tile_hwnd && IsWindowVisible(st.tile_hwnd)) {
            InvalidateRect(st.tile_hwnd, nullptr, FALSE);
        }
    }

    std::vector<model::Package> catalog_selected_packages(const AppState& st) {
        std::vector<model::Package> pkgs;
        for (const auto& key : st.selected_keys) {
            if (const auto* pkg = repo::find_package(st.repos, key)) {
                pkgs.push_back(*pkg);
            }
        }
        return pkgs;
    }

} // namespace ocapps::gui
#endif
