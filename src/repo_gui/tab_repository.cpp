#ifdef _WIN32
#include "internal.hpp"

#include <shellapi.h>
#include <algorithm>
#include "ocapps/core/parser.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/gui/i18n.hpp"
#include "../../resources/repo_resource.h"

namespace fs = std::filesystem;

namespace ocapps::repo_gui {

    using namespace ocapps::gui::i18n;

    namespace {

        HWND mk(HWND parent, HINSTANCE inst, HFONT font, const wchar_t* cls, const std::wstring& text,
                DWORD style, DWORD ex, int id) {
            HWND h = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style,
                                     0, 0, 10, 10, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     inst, nullptr);
            if (font) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            return h;
        }

        std::string get_edit_u8(HWND parent, int id) {
            HWND h = GetDlgItem(parent, id);
            const int len = GetWindowTextLengthW(h);
            if (len <= 0) return {};
            std::wstring w(static_cast<size_t>(len), L'\0');
            GetWindowTextW(h, w.data(), len + 1);
            return trim_copy(wide_to_utf8(w));
        }

        struct VerifyRowUpdate {
            uint64_t gen = 0;
            size_t row_idx = 0;
            bool ok = false;
            long http_code = 0;
            int64_t size_bytes = -1;
            std::string status_text;
        };

    } // namespace

    void create_repository_tab(RepoApp& app) {
        HWND p = app.page_repository;
        HINSTANCE hi = app.instance;
        HFONT f = app.font;

        mk(p, hi, f, L"BUTTON", tr(IDS_GRP_REPO_META), BS_GROUPBOX, 0, IDC_REPO_GRP_META);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_NAME), SS_CENTERIMAGE, 0, IDC_REPO_LBL_NAME);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_REPO_EDIT_NAME);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_AUTHOR), SS_CENTERIMAGE, 0, IDC_REPO_LBL_AUTHOR);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_REPO_EDIT_AUTHOR);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_REVISION), SS_CENTERIMAGE, 0, IDC_REPO_LBL_REV);
        mk(p, hi, f, L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_REPO_EDIT_REV);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_DIRECTORY), SS_CENTERIMAGE, 0, IDC_REPO_LBL_DIR);
        mk(p, hi, f, L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_REPO_EDIT_DIR);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_OPEN_FOLDER), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_OPEN_DIR);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_SAVE_META), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_SAVE_META);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REINDEX), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_REINDEX);

        mk(p, hi, f, L"BUTTON", tr(IDS_GRP_CATEGORIES), BS_GROUPBOX, 0, IDC_REPO_GRP_CATS);
        HWND lv_cat = mk(p, hi, f, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                         WS_EX_CLIENTEDGE, IDC_REPO_LIST_CATS);
        ListView_SetExtendedListViewStyle(lv_cat, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        const UINT cat_cols[] = {IDS_COL_ID, IDS_COL_TITLE, IDS_COL_FILE, IDS_COL_PACKAGES, IDS_COL_SHA256, IDS_COL_STATUS};
        const int cat_w[] = {90, 160, 110, 72, 190, 80};
        for (int i = 0; i < 6; ++i) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            std::wstring t = tr(cat_cols[i]);
            col.pszText = t.data();
            col.cx = cat_w[i];
            ListView_InsertColumn(lv_cat, i, &col);
        }
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD_CAT), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_ADD_CAT);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_RENAME), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_REN_CAT);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_DELETE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_DEL_CAT);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_VIEW_TOML), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_VIEW_TOML);

        mk(p, hi, f, L"BUTTON", tr(IDS_GRP_URL_VERIFY), BS_GROUPBOX, 0, IDC_REPO_GRP_URL);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_VERIFY_URLS), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_REPO_BTN_VERIFY);
        mk(p, hi, f, PROGRESS_CLASSW, L"", 0, 0, IDC_REPO_PROG_VERIFY);
        mk(p, hi, f, L"STATIC", L"", SS_CENTERIMAGE, 0, IDC_REPO_LBL_VERIFY);

        HWND lv_url = mk(p, hi, f, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                         WS_EX_CLIENTEDGE, IDC_REPO_LIST_URLS);
        ListView_SetExtendedListViewStyle(lv_url, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        const UINT url_cols[] = {IDS_COL_PACKAGE, IDS_COL_ARCH, IDS_COL_URL, IDS_COL_HTTP, IDS_COL_SIZE};
        const int url_w[] = {130, 56, 360, 110, 86};
        for (int i = 0; i < 5; ++i) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            std::wstring t = tr(url_cols[i]);
            col.pszText = t.data();
            col.cx = url_w[i];
            ListView_InsertColumn(lv_url, i, &col);
        }
        SetWindowPos(GetDlgItem(p, IDC_REPO_GRP_META), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(GetDlgItem(p, IDC_REPO_GRP_CATS), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(GetDlgItem(p, IDC_REPO_GRP_URL), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void layout_repository_tab(RepoApp& app, int w, int h) {
        HWND p = app.page_repository;
        const int pad = 10;
        const int gw = std::max(400, w - pad * 2);

        const int meta_h = 88;
        MoveWindow(GetDlgItem(p, IDC_REPO_GRP_META), pad, pad, gw, meta_h, TRUE);
        const int r1y = pad + 22;
        const int name_w = std::max(140, (gw - 290) * 55 / 100);
        const int auth_x = pad + 72 + name_w + 14;
        const int auth_w = std::max(100, gw - (72 + name_w + 14 + 58 + 130));
        MoveWindow(GetDlgItem(p, IDC_REPO_LBL_NAME), pad + 12, r1y, 56, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_EDIT_NAME), pad + 72, r1y, name_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_LBL_AUTHOR), auth_x, r1y, 54, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_EDIT_AUTHOR), auth_x + 58, r1y, auth_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_LBL_REV), pad + gw - 122, r1y, 58, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_EDIT_REV), pad + gw - 62, r1y, 50, 22, TRUE);

        const int r2y = r1y + 30;
        const int btns_w = 104 + 114 + 108 + 16;
        MoveWindow(GetDlgItem(p, IDC_REPO_LBL_DIR), pad + 12, r2y, 56, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_EDIT_DIR), pad + 72, r2y, std::max(120, gw - 84 - btns_w), 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_OPEN_DIR), pad + gw - btns_w + 2, r2y - 1, 104, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_SAVE_META), pad + gw - 226, r2y - 1, 110, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_REINDEX), pad + gw - 112, r2y - 1, 100, 24, TRUE);

        const int cats_y = pad + meta_h + 8;
        const int cats_h = std::max(128, (h - cats_y - pad - 8) * 38 / 100);
        MoveWindow(GetDlgItem(p, IDC_REPO_GRP_CATS), pad, cats_y, gw, cats_h, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_LIST_CATS), pad + 12, cats_y + 20, gw - 24, cats_h - 56, TRUE);
        const int cby = cats_y + cats_h - 30;
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_ADD_CAT), pad + 12, cby, 104, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_REN_CAT), pad + 122, cby, 84, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_DEL_CAT), pad + 212, cby, 80, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_VIEW_TOML), pad + 298, cby, 112, 24, TRUE);

        const int url_y = cats_y + cats_h + 8;
        const int url_h = std::max(150, h - url_y - pad);
        MoveWindow(GetDlgItem(p, IDC_REPO_GRP_URL), pad, url_y, gw, url_h, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_BTN_VERIFY), pad + 12, url_y + 20, 120, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_PROG_VERIFY), pad + 140, url_y + 22, 220, 20, TRUE);
        MoveWindow(GetDlgItem(p, IDC_REPO_LBL_VERIFY), pad + 368, url_y + 20, std::max(100, gw - 380), 22, TRUE);

        HWND lv_url = GetDlgItem(p, IDC_REPO_LIST_URLS);
        MoveWindow(lv_url, pad + 12, url_y + 50, gw - 24, std::max(60, url_h - 62), TRUE);
        const int uw = std::max(120, gw - 24 - 130 - 56 - 110 - 86 - 24);
        ListView_SetColumnWidth(lv_url, 2, uw);
        SetWindowPos(GetDlgItem(p, IDC_REPO_GRP_META), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(GetDlgItem(p, IDC_REPO_GRP_CATS), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(GetDlgItem(p, IDC_REPO_GRP_URL), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void refresh_repository_texts(RepoApp& app) {
        HWND p = app.page_repository;
        SetDlgItemTextW(p, IDC_REPO_GRP_META, tr(IDS_GRP_REPO_META).c_str());
        SetDlgItemTextW(p, IDC_REPO_LBL_NAME, tr(IDS_LBL_NAME).c_str());
        SetDlgItemTextW(p, IDC_REPO_LBL_AUTHOR, tr(IDS_LBL_AUTHOR).c_str());
        SetDlgItemTextW(p, IDC_REPO_LBL_REV, tr(IDS_LBL_REVISION).c_str());
        SetDlgItemTextW(p, IDC_REPO_LBL_DIR, tr(IDS_LBL_DIRECTORY).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_OPEN_DIR, tr(IDS_BTN_OPEN_FOLDER).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_SAVE_META, tr(IDS_BTN_SAVE_META).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_REINDEX, tr(IDS_BTN_REINDEX).c_str());
        SetDlgItemTextW(p, IDC_REPO_GRP_CATS, tr(IDS_GRP_CATEGORIES).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_ADD_CAT, tr(IDS_BTN_ADD_CAT).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_REN_CAT, tr(IDS_BTN_RENAME).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_DEL_CAT, tr(IDS_BTN_DELETE).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_VIEW_TOML, tr(IDS_BTN_VIEW_TOML).c_str());
        SetDlgItemTextW(p, IDC_REPO_GRP_URL, tr(IDS_GRP_URL_VERIFY).c_str());
        SetDlgItemTextW(p, IDC_REPO_BTN_VERIFY,
                        (app.verify_running.load() ? tr(IDS_BTN_CANCEL) : tr(IDS_BTN_VERIFY_URLS)).c_str());

        HWND lv_cat = GetDlgItem(p, IDC_REPO_LIST_CATS);
        const UINT cat_cols[] = {IDS_COL_ID, IDS_COL_TITLE, IDS_COL_FILE, IDS_COL_PACKAGES, IDS_COL_SHA256, IDS_COL_STATUS};
        for (int i = 0; i < 6; ++i) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT;
            std::wstring t = tr(cat_cols[i]);
            col.pszText = t.data();
            ListView_SetColumn(lv_cat, i, &col);
        }

        HWND lv_url = GetDlgItem(p, IDC_REPO_LIST_URLS);
        const UINT url_cols[] = {IDS_COL_PACKAGE, IDS_COL_ARCH, IDS_COL_URL, IDS_COL_HTTP, IDS_COL_SIZE};
        for (int i = 0; i < 5; ++i) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT;
            std::wstring t = tr(url_cols[i]);
            col.pszText = t.data();
            ListView_SetColumn(lv_url, i, &col);
        }
    }

    void refresh_repository_view(RepoApp& app) {
        HWND p = app.page_repository;
        HWND lv_cat = GetDlgItem(p, IDC_REPO_LIST_CATS);
        ListView_DeleteAllItems(lv_cat);

        if (!app.repo_loaded) {
            SetDlgItemTextW(p, IDC_REPO_EDIT_NAME, L"");
            SetDlgItemTextW(p, IDC_REPO_EDIT_AUTHOR, L"");
            SetDlgItemTextW(p, IDC_REPO_EDIT_REV, L"");
            SetDlgItemTextW(p, IDC_REPO_EDIT_DIR, L"");
            ListView_DeleteAllItems(GetDlgItem(p, IDC_REPO_LIST_URLS));
            return;
        }

        SetDlgItemTextW(p, IDC_REPO_EDIT_NAME, utf8_to_wide(app.index.name).c_str());
        SetDlgItemTextW(p, IDC_REPO_EDIT_AUTHOR, utf8_to_wide(app.index.author).c_str());
        SetDlgItemTextW(p, IDC_REPO_EDIT_REV, std::to_wstring(app.index.revision).c_str());
        SetDlgItemTextW(p, IDC_REPO_EDIT_DIR, app.repo_dir.wstring().c_str());

        for (size_t i = 0; i < app.index.categories.size(); ++i) {
            const auto& ref = app.index.categories[i];
            std::wstring cid = utf8_to_wide(ref.id);
            std::wstring title = (i < app.categories.size()) ? utf8_to_wide(app.categories[i].name) : cid;
            std::wstring file = utf8_to_wide(ref.file);
            std::wstring count = (i < app.categories.size()) ? std::to_wstring(app.categories[i].packages.size()) : L"0";
            std::wstring sha = utf8_to_wide(ref.sha256.size() > 16 ? ref.sha256.substr(0, 16) + "..." : ref.sha256);

            const auto cp_opt = utils::safe_join_under(app.repo_dir, ref.file);
            std::error_code ec;
            std::wstring status = L"OK";
            if (!cp_opt || !fs::exists(*cp_opt, ec)) {
                status = L"Missing";
            } else if (!utils::equals_ci(net::sha256_file(*cp_opt), ref.sha256)) {
                status = L"Dirty";
            }

            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = cid.data();
            ListView_InsertItem(lv_cat, &item);
            ListView_SetItemText(lv_cat, static_cast<int>(i), 1, title.data());
            ListView_SetItemText(lv_cat, static_cast<int>(i), 2, file.data());
            ListView_SetItemText(lv_cat, static_cast<int>(i), 3, count.data());
            ListView_SetItemText(lv_cat, static_cast<int>(i), 4, sha.data());
            ListView_SetItemText(lv_cat, static_cast<int>(i), 5, status.data());
        }

        if (!app.verify_running.load() && app.verify_rows.empty()) {
            HWND lv_url = GetDlgItem(p, IDC_REPO_LIST_URLS);
            ListView_DeleteAllItems(lv_url);
            int row_i = 0;
            for (const auto& cat : app.categories) {
                for (const auto& pkg : cat.packages) {
                    auto add_preview = [&](const std::string& arch_s, const std::string& url) {
                        if (url.empty()) return;
                        std::wstring pn = utf8_to_wide(pkg.name.empty() ? pkg.id : pkg.name);
                        std::wstring ar = utf8_to_wide(arch_s);
                        std::wstring uu = utf8_to_wide(url);
                        std::wstring st = L"-";
                        LVITEMW item{};
                        item.mask = LVIF_TEXT;
                        item.iItem = row_i;
                        item.pszText = pn.data();
                        ListView_InsertItem(lv_url, &item);
                        ListView_SetItemText(lv_url, row_i, 1, ar.data());
                        ListView_SetItemText(lv_url, row_i, 2, uu.data());
                        ListView_SetItemText(lv_url, row_i, 3, st.data());
                        ListView_SetItemText(lv_url, row_i, 4, st.data());
                        ++row_i;
                    };
                    if (pkg.has_arch_variants()) {
                        if (pkg.arch_x64) add_preview("x64", pkg.arch_x64->url);
                        if (pkg.arch_x86) add_preview("x86", pkg.arch_x86->url);
                    } else {
                        add_preview("any", pkg.url);
                    }
                }
            }
        }
    }

    void start_verify_urls(RepoApp& app) {
        if (!app.repo_loaded) {
            MessageBoxW(app.hwnd, tr(IDS_MSG_NO_REPO_OPEN).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONINFORMATION);
            return;
        }
        if (app.verify_running.load()) {
            app.verify_cancel.store(true);
            return;
        }
        if (app.verify_thread.joinable()) app.verify_thread.join();

        app.verify_rows.clear();
        for (const auto& cat : app.categories) {
            for (const auto& pkg : cat.packages) {
                const std::string pname = pkg.name.empty() ? pkg.id : pkg.name;
                if (pkg.has_arch_variants()) {
                    if (pkg.arch_x64 && !pkg.arch_x64->url.empty()) {
                        UrlVerifyRow r;
                        r.pkg_id = pkg.id;
                        r.pkg_name = pname;
                        r.arch = "x64";
                        r.url = pkg.arch_x64->url;
                        app.verify_rows.push_back(std::move(r));
                    }
                    if (pkg.arch_x86 && !pkg.arch_x86->url.empty()) {
                        UrlVerifyRow r;
                        r.pkg_id = pkg.id;
                        r.pkg_name = pname;
                        r.arch = "x86";
                        r.url = pkg.arch_x86->url;
                        app.verify_rows.push_back(std::move(r));
                    }
                } else if (!pkg.url.empty()) {
                    UrlVerifyRow r;
                    r.pkg_id = pkg.id;
                    r.pkg_name = pname;
                    r.arch = "any";
                    r.url = pkg.url;
                    app.verify_rows.push_back(std::move(r));
                }
            }
        }

        HWND p = app.page_repository;
        HWND lv = GetDlgItem(p, IDC_REPO_LIST_URLS);
        ListView_DeleteAllItems(lv);
        for (size_t i = 0; i < app.verify_rows.size(); ++i) {
            const auto& r = app.verify_rows[i];
            std::wstring pn = utf8_to_wide(r.pkg_name);
            std::wstring ar = utf8_to_wide(r.arch);
            std::wstring uu = utf8_to_wide(r.url);
            std::wstring pend = L"...";
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = pn.data();
            ListView_InsertItem(lv, &item);
            ListView_SetItemText(lv, static_cast<int>(i), 1, ar.data());
            ListView_SetItemText(lv, static_cast<int>(i), 2, uu.data());
            ListView_SetItemText(lv, static_cast<int>(i), 3, pend.data());
            ListView_SetItemText(lv, static_cast<int>(i), 4, pend.data());
        }

        if (app.verify_rows.empty()) return;

        app.verify_done_count = 0;
        app.verify_broken_count = 0;
        app.verify_cancel.store(false);
        app.verify_running.store(true);
        const uint64_t gen = ++app.verify_gen;
        SetDlgItemTextW(p, IDC_REPO_BTN_VERIFY, tr(IDS_BTN_CANCEL).c_str());
        SendDlgItemMessageW(p, IDC_REPO_PROG_VERIFY, PBM_SETRANGE32, 0, static_cast<LPARAM>(app.verify_rows.size()));
        SendDlgItemMessageW(p, IDC_REPO_PROG_VERIFY, PBM_SETPOS, 0, 0);

        auto rows_copy = app.verify_rows;
        HWND main_hwnd = app.hwnd;
        app.verify_thread = std::thread([main_hwnd, rows_copy, gen, &app]() {
            for (size_t i = 0; i < rows_copy.size(); ++i) {
                if (app.verify_cancel.load()) break;
                net::DownloadOptions opts;
                opts.cancel = &app.verify_cancel;
                opts.timeout_sec = 15;
                const auto pr = net::probe_url(rows_copy[i].url, opts);

                auto* upd = new VerifyRowUpdate();
                upd->gen = gen;
                upd->row_idx = i;
                upd->ok = pr.ok;
                upd->http_code = pr.http_code;
                upd->size_bytes = pr.content_length;
                if (pr.ok) {
                    upd->status_text = std::to_string(pr.http_code) + " OK";
                } else if (pr.http_code > 0) {
                    upd->status_text = "HTTP " + std::to_string(pr.http_code);
                } else {
                    upd->status_text = pr.error.empty() ? "Error" : pr.error;
                }
                PostMessageW(main_hwnd, WM_APP_VERIFY_ROW, 0, reinterpret_cast<LPARAM>(upd));
            }
            PostMessageW(main_hwnd, WM_APP_VERIFY_DONE, static_cast<WPARAM>(gen), 0);
        });
    }

    void handle_repository_async(RepoApp& app, UINT msg, WPARAM wp, LPARAM lp) {
        HWND p = app.page_repository;
        if (msg == WM_APP_VERIFY_ROW) {
            std::unique_ptr<VerifyRowUpdate> upd(reinterpret_cast<VerifyRowUpdate*>(lp));
            if (upd->gen != app.verify_gen) return;
            if (upd->row_idx < app.verify_rows.size()) {
                auto& row = app.verify_rows[upd->row_idx];
                row.checked = true;
                row.ok = upd->ok;
                row.http_code = upd->http_code;
                row.size_bytes = upd->size_bytes;
                row.status_text = upd->status_text;

                HWND lv = GetDlgItem(p, IDC_REPO_LIST_URLS);
                std::wstring st = utf8_to_wide(row.status_text);
                std::wstring sz = format_bytes_human(row.size_bytes);
                ListView_SetItemText(lv, static_cast<int>(upd->row_idx), 3, st.data());
                ListView_SetItemText(lv, static_cast<int>(upd->row_idx), 4, sz.data());
                ListView_RedrawItems(lv, static_cast<int>(upd->row_idx), static_cast<int>(upd->row_idx));

                app.verify_done_count++;
                if (!row.ok) app.verify_broken_count++;
                SendDlgItemMessageW(p, IDC_REPO_PROG_VERIFY, PBM_SETPOS, app.verify_done_count, 0);
                const std::wstring prog = tr_fmt(IDS_SB_VERIFY_PROG, {
                    std::to_wstring(app.verify_done_count),
                    std::to_wstring(app.verify_rows.size())
                });
                SetDlgItemTextW(p, IDC_REPO_LBL_VERIFY, prog.c_str());
                app.update_status_bar(prog);
            }
            return;
        }
        if (msg == WM_APP_VERIFY_DONE) {
            if (static_cast<uint64_t>(wp) != app.verify_gen) return;
            if (app.verify_thread.joinable()) app.verify_thread.join();
            app.verify_running.store(false);
            SetDlgItemTextW(p, IDC_REPO_BTN_VERIFY, tr(IDS_BTN_VERIFY_URLS).c_str());
            const std::wstring done = tr_fmt(IDS_SB_VERIFY_DONE, {
                std::to_wstring(app.verify_done_count),
                std::to_wstring(app.verify_rows.size()),
                std::to_wstring(app.verify_broken_count)
            });
            SetDlgItemTextW(p, IDC_REPO_LBL_VERIFY, done.c_str());
            app.update_status_bar(done);
        }
    }

    void handle_repository_command(RepoApp& app, WORD id, WORD code) {
        if (code != BN_CLICKED) return;
        HWND p = app.page_repository;

        if (id == IDC_REPO_BTN_OPEN_DIR && app.repo_loaded) {
            ShellExecuteW(app.hwnd, L"open", app.repo_dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        if (id == IDC_REPO_BTN_SAVE_META && app.repo_loaded) {
            app.index.name = get_edit_u8(p, IDC_REPO_EDIT_NAME);
            app.index.author = get_edit_u8(p, IDC_REPO_EDIT_AUTHOR);
            if (app.index.name.empty()) app.index.name = "Repository";
            app.reindex_repo(true);
            refresh_repository_view(app);
            refresh_packages_tree(app);
            app.update_title();
            app.update_status_bar(tr_fmt(IDS_SB_REINDEXED, {std::to_wstring(app.index.revision)}));
            return;
        }
        if (id == IDC_REPO_BTN_REINDEX && app.repo_loaded) {
            app.reindex_repo(true);
            refresh_repository_view(app);
            refresh_packages_tree(app);
            app.update_title();
            app.update_status_bar(tr_fmt(IDS_SB_REINDEXED, {std::to_wstring(app.index.revision)}));
            return;
        }
        if (id == IDC_REPO_BTN_ADD_CAT) {
            handle_packages_command(app, IDC_PKG_BTN_ADD_CAT, BN_CLICKED, nullptr);
            return;
        }
        if (id == IDC_REPO_BTN_REN_CAT && app.repo_loaded) {
            HWND lv = GetDlgItem(p, IDC_REPO_LIST_CATS);
            const int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
            if (sel < 0 || static_cast<size_t>(sel) >= app.categories.size()) return;
            std::wstring title = utf8_to_wide(app.categories[static_cast<size_t>(sel)].name);
            if (prompt_one_field_dialog(app.hwnd, tr(IDS_DLG_RENAME_CAT_TITLE), tr(IDS_COL_TITLE), title)) {
                app.categories[static_cast<size_t>(sel)].name = trim_copy(wide_to_utf8(title));
                app.save_category_and_reindex(static_cast<size_t>(sel));
                refresh_repository_view(app);
                refresh_packages_tree(app);
            }
            return;
        }
        if (id == IDC_REPO_BTN_DEL_CAT && app.repo_loaded) {
            HWND lv = GetDlgItem(p, IDC_REPO_LIST_CATS);
            const int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
            if (sel < 0 || static_cast<size_t>(sel) >= app.categories.size()) return;
            if (!maybe_confirm_unsaved_pkg(app)) return;
            const std::string cid = app.categories[static_cast<size_t>(sel)].id;
            const std::wstring q = tr_fmt(IDS_MSG_CONFIRM_DEL_CAT, {utf8_to_wide(cid)});
            if (MessageBoxW(app.hwnd, q.c_str(), tr(IDS_APP_TITLE).c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) {
                return;
            }
            if (const auto cp_opt = utils::safe_join_under(app.repo_dir, app.index.categories[static_cast<size_t>(sel)].file)) {
                std::error_code ec;
                fs::remove(*cp_opt, ec);
            }
            if (app.sel_cat_id == cid) {
                app.sel_cat_id.clear();
                app.sel_pkg_id.clear();
                app.has_edit_pkg = false;
                app.pkg_dirty = false;
            }
            app.categories.erase(app.categories.begin() + sel);
            app.index.categories.erase(app.index.categories.begin() + sel);
            app.reindex_repo(true);
            refresh_repository_view(app);
            refresh_packages_tree(app);
            app.update_title();
            app.update_status_bar();
            return;
        }
        if (id == IDC_REPO_BTN_VIEW_TOML && app.repo_loaded) {
            HWND lv = GetDlgItem(p, IDC_REPO_LIST_CATS);
            const int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
            if (sel >= 0 && static_cast<size_t>(sel) < app.categories.size()) {
                const std::wstring title = utf8_to_wide(app.index.categories[static_cast<size_t>(sel)].file);
                show_toml_preview_dialog(app.hwnd, title, parser::serialize_category(app.categories[static_cast<size_t>(sel)]));
            } else {
                show_toml_preview_dialog(app.hwnd, L"index.toml", parser::serialize_index(app.index));
            }
            return;
        }
        if (id == IDC_REPO_BTN_VERIFY) {
            start_verify_urls(app);
        }
    }

    LRESULT handle_repository_notify(RepoApp& app, NMHDR* nm) {
        if (nm->code == NM_CUSTOMDRAW && (nm->idFrom == IDC_REPO_LIST_URLS || nm->idFrom == IDC_REPO_LIST_CATS)) {
            auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(nm);
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
            if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                cd->clrText = GetSysColor(COLOR_WINDOWTEXT);
                if (nm->idFrom == IDC_REPO_LIST_URLS && cd->iSubItem == 3) {
                    const size_t row = static_cast<size_t>(cd->nmcd.dwItemSpec);
                    if (row < app.verify_rows.size() && app.verify_rows[row].checked) {
                        cd->clrText = app.verify_rows[row].ok ? RGB(0, 128, 0) : RGB(196, 0, 0);
                    }
                } else if (nm->idFrom == IDC_REPO_LIST_CATS && cd->iSubItem == 5) {
                    wchar_t buf[32]{};
                    ListView_GetItemText(nm->hwndFrom, static_cast<int>(cd->nmcd.dwItemSpec), 5, buf, 32);
                    if (wcscmp(buf, L"OK") == 0) cd->clrText = RGB(0, 128, 0);
                    else if (buf[0]) cd->clrText = RGB(196, 0, 0);
                }
                return CDRF_NEWFONT;
            }
        }
        return 0;
    }

} // namespace ocapps::repo_gui
#endif
