#ifdef _WIN32
#include "internal.hpp"

#include <algorithm>
#include <cctype>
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

        std::wstring classify_dll(const std::string& dll_name) {
            std::string low = dll_name;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.find("vcruntime") != std::string::npos || low.find("msvcp") != std::string::npos ||
                low.find("msvcr") != std::string::npos || low.find("ucrtbase") != std::string::npos ||
                low.find("api-ms-win-crt") != std::string::npos) {
                return L"VC++ Runtime";
            }
            if (low.find("d3d") != std::string::npos || low.find("dxgi") != std::string::npos ||
                low.find("dinput") != std::string::npos || low.find("xinput") != std::string::npos ||
                low.find("opengl") != std::string::npos) {
                return L"Graphics / DirectX";
            }
            if (low.find("mscoree") != std::string::npos) return L".NET";
            return L"System";
        }

    } // namespace

    void create_inspector_tab(RepoApp& app) {
        HWND p = app.page_inspector;
        HINSTANCE hi = app.instance;
        HFONT f = app.font;

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_TARGET_PATH), SS_CENTERIMAGE, 0, IDC_INSP_LBL_PATH);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_INSP_EDIT_PATH);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_BROWSE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_INSP_BTN_BROWSE);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_INSPECT), WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_INSP_BTN_RUN);
        mk(p, hi, f, L"STATIC", tr(IDS_INSP_TIP), SS_NOPREFIX, 0, IDC_INSP_LBL_TIP);

        mk(p, hi, f, L"BUTTON", tr(IDS_GRP_BIN_SUMMARY), BS_GROUPBOX, 0, IDC_INSP_GRP_SUM);
        mk(p, hi, f, L"STATIC", L"", SS_BITMAP | SS_CENTERIMAGE | WS_BORDER, 0, IDC_INSP_ICON_BOX);
        HWND bsave = mk(p, hi, f, L"BUTTON", tr(IDS_BTN_SAVE_PNG), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_INSP_BTN_SAVE_PNG);
        EnableWindow(bsave, FALSE);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_PNG_DIM), 0, 0, IDC_INSP_LBL_DIM);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_VALID_PE), 0, 0, IDC_INSP_LBL_K_PE);
        mk(p, hi, app.font_bold, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_PE);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_ARCH), 0, 0, IDC_INSP_LBL_K_ARCH);
        mk(p, hi, app.font_bold, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_ARCH);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_INST_TYPE), 0, 0, IDC_INSP_LBL_K_INST);
        mk(p, hi, f, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_INST);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_SILENT_ARGS), 0, 0, IDC_INSP_LBL_K_ARGS);
        mk(p, hi, app.font_mono, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_ARGS);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_MAND_CPU), 0, 0, IDC_INSP_LBL_K_MCPU);
        mk(p, hi, app.font_bold, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_MCPU);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_MAX_CPU), 0, 0, IDC_INSP_LBL_K_XCPU);
        mk(p, hi, f, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_XCPU);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_CPUID), 0, 0, IDC_INSP_LBL_K_CPUID);
        mk(p, hi, f, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_CPUID);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_SHA256), 0, 0, IDC_INSP_LBL_K_SHA);
        mk(p, hi, app.font_mono, L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_INSP_EDIT_V_SHA);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_COPY), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_INSP_BTN_COPY_SHA);

        mk(p, hi, f, L"BUTTON", tr(IDS_GRP_IMPORTS), BS_GROUPBOX, 0, IDC_INSP_GRP_IMP);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_SUGG_DEPS), 0, 0, IDC_INSP_LBL_K_DEPS);
        mk(p, hi, app.font_bold, L"STATIC", L"-", 0, 0, IDC_INSP_LBL_V_DEPS);

        HWND lv = mk(p, hi, f, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                     WS_EX_CLIENTEDGE, IDC_INSP_LIST_DLL);
        ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        std::wstring c0 = tr(IDS_COL_DLL);
        std::wstring c1 = tr(IDS_COL_CATEGORY);
        col.pszText = c0.data();
        col.cx = 220;
        ListView_InsertColumn(lv, 0, &col);
        col.pszText = c1.data();
        col.cx = 140;
        ListView_InsertColumn(lv, 1, &col);

        HWND bcreate = mk(p, hi, f, L"BUTTON", tr(IDS_BTN_CREATE_FROM_FILE), WS_TABSTOP | BS_PUSHBUTTON, 0,
                          IDC_INSP_BTN_CREATE);
        EnableWindow(bcreate, FALSE);
        SetWindowPos(GetDlgItem(p, IDC_INSP_GRP_SUM), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(GetDlgItem(p, IDC_INSP_GRP_IMP), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void layout_inspector_tab(RepoApp& app, int w, int h) {
        HWND p = app.page_inspector;
        const int pad = 10;
        const int top_y = 10;

        MoveWindow(GetDlgItem(p, IDC_INSP_LBL_PATH), pad, top_y, 125, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_EDIT_PATH), pad + 128, top_y, std::max(140, w - pad * 2 - 310), 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_BTN_BROWSE), w - pad - 174, top_y - 1, 82, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_BTN_RUN), w - pad - 84, top_y - 1, 84, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_LBL_TIP), pad + 128, top_y + 26, w - pad * 2 - 128, 18, TRUE);

        const int grp_y = top_y + 46;
        const int grp_h = std::max(210, h - grp_y - 42);
        const int left_w = std::max(250, (w - pad * 3) * 44 / 100);
        const int right_x = pad * 2 + left_w;
        const int right_w = std::max(200, w - right_x - pad);

        MoveWindow(GetDlgItem(p, IDC_INSP_GRP_SUM), pad, grp_y, left_w, grp_h, TRUE);
        const int ix = pad + 12;
        int iy = grp_y + 20;
        MoveWindow(GetDlgItem(p, IDC_INSP_ICON_BOX), ix, iy, 68, 68, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_BTN_SAVE_PNG), ix + 78, iy + 6, 104, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_LBL_DIM), ix + 78, iy + 36, std::max(80, left_w - 96), 18, TRUE);
        iy += 76;

        const int row_h = (grp_h < 310) ? 20 : 23;
        const int kw = 114;
        const int vw = std::max(80, left_w - kw - 26);
        auto row = [&](int kid, int vid) {
            MoveWindow(GetDlgItem(p, kid), ix, iy, kw, 19, TRUE);
            MoveWindow(GetDlgItem(p, vid), ix + kw, iy, vw, 19, TRUE);
            iy += row_h;
        };
        row(IDC_INSP_LBL_K_PE, IDC_INSP_LBL_V_PE);
        row(IDC_INSP_LBL_K_ARCH, IDC_INSP_LBL_V_ARCH);
        row(IDC_INSP_LBL_K_INST, IDC_INSP_LBL_V_INST);
        row(IDC_INSP_LBL_K_ARGS, IDC_INSP_LBL_V_ARGS);
        row(IDC_INSP_LBL_K_MCPU, IDC_INSP_LBL_V_MCPU);
        row(IDC_INSP_LBL_K_XCPU, IDC_INSP_LBL_V_XCPU);
        row(IDC_INSP_LBL_K_CPUID, IDC_INSP_LBL_V_CPUID);

        iy += 2;
        MoveWindow(GetDlgItem(p, IDC_INSP_LBL_K_SHA), ix, iy, kw, 18, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_EDIT_V_SHA), ix, iy + 20, std::max(90, left_w - 90), 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_BTN_COPY_SHA), pad + left_w - 72, iy + 19, 60, 24, TRUE);

        MoveWindow(GetDlgItem(p, IDC_INSP_GRP_IMP), right_x, grp_y, right_w, grp_h, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_LBL_K_DEPS), right_x + 10, grp_y + 20, 155, 18, TRUE);
        MoveWindow(GetDlgItem(p, IDC_INSP_LBL_V_DEPS), right_x + 168, grp_y + 20, std::max(60, right_w - 180), 18, TRUE);
        HWND lv = GetDlgItem(p, IDC_INSP_LIST_DLL);
        MoveWindow(lv, right_x + 10, grp_y + 42, std::max(120, right_w - 20), std::max(80, grp_h - 54), TRUE);
        ListView_SetColumnWidth(lv, 0, std::max(100, right_w - 165));
        ListView_SetColumnWidth(lv, 1, 120);

        MoveWindow(GetDlgItem(p, IDC_INSP_BTN_CREATE), w - pad - 246, h - 34, 246, 26, TRUE);
        SetWindowPos(GetDlgItem(p, IDC_INSP_GRP_SUM), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(GetDlgItem(p, IDC_INSP_GRP_IMP), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void refresh_inspector_texts(RepoApp& app) {
        HWND p = app.page_inspector;
        SetDlgItemTextW(p, IDC_INSP_LBL_PATH, tr(IDS_LBL_TARGET_PATH).c_str());
        SetDlgItemTextW(p, IDC_INSP_BTN_BROWSE, tr(IDS_BTN_BROWSE).c_str());
        SetDlgItemTextW(p, IDC_INSP_BTN_RUN, tr(IDS_BTN_INSPECT).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_TIP, tr(IDS_INSP_TIP).c_str());
        SetDlgItemTextW(p, IDC_INSP_GRP_SUM, tr(IDS_GRP_BIN_SUMMARY).c_str());
        SetDlgItemTextW(p, IDC_INSP_BTN_SAVE_PNG, tr(IDS_BTN_SAVE_PNG).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_DIM, tr(IDS_LBL_PNG_DIM).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_PE, tr(IDS_LBL_VALID_PE).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_ARCH, tr(IDS_LBL_ARCH).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_INST, tr(IDS_LBL_INST_TYPE).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_ARGS, tr(IDS_LBL_SILENT_ARGS).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_MCPU, tr(IDS_LBL_MAND_CPU).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_XCPU, tr(IDS_LBL_MAX_CPU).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_CPUID, tr(IDS_LBL_CPUID).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_SHA, tr(IDS_LBL_SHA256).c_str());
        SetDlgItemTextW(p, IDC_INSP_BTN_COPY_SHA, tr(IDS_BTN_COPY).c_str());
        SetDlgItemTextW(p, IDC_INSP_GRP_IMP, tr(IDS_GRP_IMPORTS).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_K_DEPS, tr(IDS_LBL_SUGG_DEPS).c_str());
        SetDlgItemTextW(p, IDC_INSP_BTN_CREATE, tr(IDS_BTN_CREATE_FROM_FILE).c_str());

        HWND lv = GetDlgItem(p, IDC_INSP_LIST_DLL);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        std::wstring c0 = tr(IDS_COL_DLL);
        std::wstring c1 = tr(IDS_COL_CATEGORY);
        col.pszText = c0.data();
        ListView_SetColumn(lv, 0, &col);
        col.pszText = c1.data();
        ListView_SetColumn(lv, 1, &col);
    }

    void start_inspect_path(RepoApp& app, const fs::path& path) {
        std::error_code ec;
        if (path.empty() || !fs::exists(path, ec)) return;
        if (app.insp_running.load()) return;
        if (app.insp_thread.joinable()) app.insp_thread.join();

        app.insp_path = path;
        SetDlgItemTextW(app.page_inspector, IDC_INSP_EDIT_PATH, path.wstring().c_str());
        EnableWindow(GetDlgItem(app.page_inspector, IDC_INSP_BTN_RUN), FALSE);
        app.insp_running.store(true);
        const uint64_t gen = ++app.insp_gen;

        HWND main_hwnd = app.hwnd;
        app.insp_thread = std::thread([main_hwnd, path, gen]() {
            auto* res = new InspectResultMsg();
            res->gen = gen;
            res->path = path;
            res->report = inspect::inspect_path(path);
            std::error_code item_ec;
            if (fs::is_regular_file(path, item_ec)) {
                res->sha256 = net::sha256_file(path);
            }
            icon_extract::ExtractOptions iopts;
            iopts.hint_name = path.stem().string();
            iopts.target_size = 64;
            res->has_icon = icon_extract::extract_to_rgba(path, res->icon, iopts);
            PostMessageW(main_hwnd, WM_APP_INSPECT_DONE, 0, reinterpret_cast<LPARAM>(res));
        });
    }

    void handle_inspector_async(RepoApp& app, UINT msg, WPARAM, LPARAM lp) {
        if (msg != WM_APP_INSPECT_DONE) return;
        std::unique_ptr<InspectResultMsg> res(reinterpret_cast<InspectResultMsg*>(lp));
        if (res->gen != app.insp_gen) return;
        if (app.insp_thread.joinable()) app.insp_thread.join();
        app.insp_running.store(false);

        HWND p = app.page_inspector;
        EnableWindow(GetDlgItem(p, IDC_INSP_BTN_RUN), TRUE);
        app.insp_last = *res;
        app.insp_has_result = true;

        HBITMAP new_bmp = res->has_icon ? create_checker_dib(res->icon, 64, 64, true, RGB(255, 255, 255)) : nullptr;
        SendDlgItemMessageW(p, IDC_INSP_ICON_BOX, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(new_bmp));
        if (app.insp_icon_bmp) DeleteObject(app.insp_icon_bmp);
        app.insp_icon_bmp = new_bmp;
        EnableWindow(GetDlgItem(p, IDC_INSP_BTN_SAVE_PNG), res->has_icon ? TRUE : FALSE);
        EnableWindow(GetDlgItem(p, IDC_INSP_BTN_CREATE), TRUE);

        const auto& rep = res->report;
        SetDlgItemTextW(p, IDC_INSP_LBL_V_PE, (rep.valid_pe ? tr(IDS_YES) : tr(IDS_NO)).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_V_ARCH, utf8_to_wide(model::arch_to_string(rep.arch)).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_V_INST, utf8_to_wide(pe::installer_type_to_string(rep.installer_type)).c_str());
        const std::string sargs = pe::get_silent_args(rep.installer_type);
        SetDlgItemTextW(p, IDC_INSP_LBL_V_ARGS, sargs.empty() ? L"-" : utf8_to_wide(sargs).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_V_MCPU, utf8_to_wide(model::cpu_to_display_string(rep.mandatory_cpu)).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_V_XCPU, utf8_to_wide(model::cpu_to_display_string(rep.max_seen_cpu)).c_str());
        SetDlgItemTextW(p, IDC_INSP_LBL_V_CPUID, (rep.has_cpuid_dispatch ? tr(IDS_YES) : tr(IDS_NO)).c_str());
        SetDlgItemTextW(p, IDC_INSP_EDIT_V_SHA, utf8_to_wide(res->sha256).c_str());

        const std::wstring deps_txt = rep.suggested_deps.empty() ? tr(IDS_NONE) : utf8_to_wide(join_csv(rep.suggested_deps));
        SetDlgItemTextW(p, IDC_INSP_LBL_V_DEPS, deps_txt.c_str());

        HWND lv = GetDlgItem(p, IDC_INSP_LIST_DLL);
        ListView_DeleteAllItems(lv);
        for (size_t i = 0; i < rep.imported_dlls.size(); ++i) {
            std::wstring dll = utf8_to_wide(rep.imported_dlls[i]);
            std::wstring cat = classify_dll(rep.imported_dlls[i]);
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = dll.data();
            ListView_InsertItem(lv, &item);
            ListView_SetItemText(lv, static_cast<int>(i), 1, cat.data());
        }

        app.update_status_bar(tr_fmt(IDS_SB_INSPECTED, {res->path.filename().wstring()}));
    }

    void handle_inspector_command(RepoApp& app, WORD id, WORD code) {
        if (code != BN_CLICKED) return;
        HWND p = app.page_inspector;
        if (id == IDC_INSP_BTN_BROWSE) {
            fs::path picked;
            if (open_file_dialog(app.hwnd,
                                 L"Installers & Archives (*.exe;*.msi;*.zip;*.dll)\0*.exe;*.msi;*.zip;*.dll\0All Files (*.*)\0*.*\0",
                                 picked)) {
                start_inspect_path(app, picked);
            }
            return;
        }
        if (id == IDC_INSP_BTN_RUN) {
            wchar_t buf[MAX_PATH * 2]{};
            GetDlgItemTextW(p, IDC_INSP_EDIT_PATH, buf, static_cast<int>(std::size(buf)));
            start_inspect_path(app, fs::path(buf));
            return;
        }
        if (id == IDC_INSP_BTN_COPY_SHA) {
            if (app.insp_has_result && !app.insp_last.sha256.empty()) {
                gui::win32::copy_to_clipboard(app.hwnd, utf8_to_wide(app.insp_last.sha256));
                app.update_status_bar(tr(IDS_SB_COPIED));
            }
            return;
        }
        if (id == IDC_INSP_BTN_SAVE_PNG) {
            if (!app.insp_has_result || !app.insp_last.has_icon) return;
            fs::path out_png;
            const std::wstring def_name = app.insp_last.path.stem().wstring() + L".png";
            if (save_file_dialog(app.hwnd, L"PNG Image (*.png)\0*.png\0", L"png", def_name, out_png)) {
                if (icon_extract::save_rgba_png(app.insp_last.icon, out_png)) {
                    app.update_status_bar(tr_fmt(IDS_SB_ICON_SAVED, {out_png.filename().wstring()}));
                }
            }
            return;
        }
        if (id == IDC_INSP_BTN_CREATE) {
            if (!app.insp_has_result) return;
            if (!app.repo_loaded) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_NO_REPO_OPEN).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONINFORMATION);
                return;
            }
            apply_inspector_to_package(app, app.insp_last);
            app.switch_tab(0);
        }
    }

} // namespace ocapps::repo_gui
#endif
