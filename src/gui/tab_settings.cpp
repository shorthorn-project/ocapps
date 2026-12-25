#ifdef _WIN32
#include "internal.hpp"

#include <shellapi.h>
#include <algorithm>
#include <filesystem>

namespace ocapps::gui {

    namespace {

        namespace fs = std::filesystem;

        struct CacheStats {
            uint64_t total_bytes = 0;
            uint64_t part_bytes = 0;
            size_t part_count = 0;
        };

        CacheStats scan_downloads(const fs::path& dir) {
            CacheStats out;
            std::error_code ec;
            if (!fs::exists(dir, ec)) return out;
            for (auto it = fs::recursive_directory_iterator(
                     dir, fs::directory_options::skip_permission_denied, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::error_code item_ec;
                if (!it->is_regular_file(item_ec) || item_ec) continue;
                const uint64_t sz = it->file_size(item_ec);
                if (item_ec) continue;
                out.total_bytes += sz;
                if (it->path().extension() == ".part") {
                    out.part_bytes += sz;
                    ++out.part_count;
                }
            }
            return out;
        }

        void populate_lang_combo(AppState& st) {
            HWND cb = GetDlgItem(st.pages[kTabSettings], IDC_SET_LANG);
            SendMessageW(cb, CB_RESETCONTENT, 0, 0);
            st.langs = i18n::available_languages();
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i18n::tr(IDS_LANG_AUTO).c_str()));
            int sel = 0;
            for (size_t i = 0; i < st.langs.size(); ++i) {
                SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(st.langs[i].name.c_str()));
                if (st.settings.language != 0 && st.langs[i].id == st.settings.language) {
                    sel = static_cast<int>(i) + 1;
                }
            }
            SendMessageW(cb, CB_SETCURSEL, sel, 0);
        }

        void populate_arch_combo(AppState& st) {
            HWND cb = GetDlgItem(st.pages[kTabSettings], IDC_SET_ARCH);
            SendMessageW(cb, CB_RESETCONTENT, 0, 0);
            const std::wstring host = i18n::utf8_to_wide(model::arch_to_string(st.sys.os_arch));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i18n::tr_fmt(IDS_ARCH_AUTO_DESC, {host}).c_str()));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"x86"));
            SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"x64"));
            int sel = 0;
            if (st.settings.preferred_arch == model::Arch::X86) sel = 1;
            else if (st.settings.preferred_arch == model::Arch::X64) sel = 2;
            SendMessageW(cb, CB_SETCURSEL, sel, 0);
        }

        void populate_tray_combos(AppState& st) {
            HWND ch = GetDlgItem(st.pages[kTabSettings], IDC_SET_NTF_CH);
            SendMessageW(ch, CB_RESETCONTENT, 0, 0);
            SendMessageW(ch, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i18n::tr(IDS_OCA_CH_STABLE).c_str()));
            SendMessageW(ch, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i18n::tr(IDS_OCA_CH_CANARY).c_str()));
            SendMessageW(ch, CB_SETCURSEL, (st.settings.oca_channel == oca_releases::Channel::Canary) ? 1 : 0, 0);

            HWND iv = GetDlgItem(st.pages[kTabSettings], IDC_SET_INTERVAL);
            SendMessageW(iv, CB_RESETCONTENT, 0, 0);
            const UINT ids[4] = {IDS_TRAY_INT_1H, IDS_TRAY_INT_6H, IDS_TRAY_INT_12H, IDS_TRAY_INT_24H};
            const int hrs[4] = {1, 6, 12, 24};
            int sel = 1;
            for (int i = 0; i < 4; ++i) {
                SendMessageW(iv, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(i18n::tr(ids[i]).c_str()));
                if (st.settings.check_interval_hours == hrs[i]) sel = i;
            }
            SendMessageW(iv, CB_SETCURSEL, sel, 0);
        }

    } // namespace

    void settings_create(AppState& st, HWND parent) {
        HINSTANCE hi = st.hinst;
        auto mk = [&](const wchar_t* cls, DWORD style, DWORD ex, UINT id) {
            HWND h = CreateWindowExW(ex, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                                     reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hi, nullptr);
            apply_font(h, st.ui_font);
            return h;
        };

        HWND g1 = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_SET_ENV_GRP);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_SET_LBL_OS);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_SET_VAL_OS);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_SET_LBL_OSARCH);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_SET_VAL_OSARCH);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_SET_LBL_CPU);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_SET_VAL_CPU);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_SET_LBL_OCA);
        HWND v_oca = mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_SET_VAL_OCA);
        apply_font(v_oca, st.bold_font);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SET_REFRESH);

        HWND g_tray = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_SET_TRAY_GRP);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_AUTOSTART);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_MIN_TRAY);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_NTF_APPS);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_NTF_OCA);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_SET_LBL_NCH);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_SET_NTF_CH);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_SET_LBL_INT);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_SET_INTERVAL);

        HWND g2 = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_SET_DEF_GRP);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_SET_LBL_LANG);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_SET_LANG);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_SET_LBL_ARCH);
        mk(L"COMBOBOX", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_SET_ARCH);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_AUTOSYNC);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_SILENT);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_NORESTART);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_FORCE);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_SKIP_SHA);
        mk(L"BUTTON", WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_SET_INSECURE);

        HWND g3 = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_SET_CACHE_GRP);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_SET_CACHE_LBL);
        mk(L"EDIT", ES_READONLY | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_SET_CACHE_PATH);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SET_CACHE_OPEN);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SET_CACHE_CLR);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_SET_PART_TXT);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SET_PART_CLR);
        mk(L"STATIC", SS_CENTERIMAGE, 0, IDC_SET_DB_TXT);

        SetWindowPos(g1, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g_tray, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g2, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g3, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SET_DEFAULTS);
        mk(L"BUTTON", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_SET_APPLY);

        settings_retranslate(st);
    }

    void settings_layout(AppState& st, int w, int h) {
        HWND p = st.pages[kTabSettings];
        const int pad = 8;
        const int inner_w = w - 2 * pad;
        const int half_w = (inner_w - 8) / 2;

        const int y_env = pad;
        const int env_h = 88;
        const int y_mid = y_env + env_h + 6;
        const int bot_h = 26;
        const int bot_y = h - pad - bot_h;
        const int cache_h = 92;
        const int y_cache = bot_y - 6 - cache_h;
        const int mid_h = std::max(198, y_cache - y_mid - 6);

        const int left_x = pad;
        const int right_x = pad + half_w + 8;
        const int right_w = inner_w - half_w - 8;

        const int env_lbl_w = 148;
        const int env_val_w = std::max(120, inner_w - env_lbl_w - 135);
        const int btn_open_w = 70;
        const int btn_clr_w = 118;
        const int path_w = std::max(120, inner_w - 24 - 118 - btn_open_w - btn_clr_w - 14);

        HDWP hdwp = BeginDeferWindowPos(40);
        if (hdwp) {
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_ENV_GRP), nullptr, pad, y_env, inner_w, env_h, flags);
            int ey = y_env + 17;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_OS), nullptr, pad + 12, ey, env_lbl_w, 16, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_VAL_OS), nullptr, pad + 12 + env_lbl_w, ey, env_val_w, 16, flags);
            ey += 17;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_OSARCH), nullptr, pad + 12, ey, env_lbl_w, 16, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_VAL_OSARCH), nullptr, pad + 12 + env_lbl_w, ey, env_val_w, 16, flags);
            ey += 17;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_CPU), nullptr, pad + 12, ey, env_lbl_w, 16, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_VAL_CPU), nullptr, pad + 12 + env_lbl_w, ey, env_val_w, 16, flags);
            ey += 17;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_OCA), nullptr, pad + 12, ey, env_lbl_w, 16, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_VAL_OCA), nullptr, pad + 12 + env_lbl_w, ey, env_val_w, 16, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_REFRESH), nullptr, pad + inner_w - 112, y_env + 18, 100, 24, flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_DEF_GRP), nullptr, left_x, y_mid, half_w, mid_h, flags);
            const int l_lbl = 128;
            const int l_cb = std::max(100, half_w - 24 - l_lbl);
            const int l_chk = half_w - 22;
            int dy = y_mid + 20;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_LANG), nullptr, left_x + 10, dy, l_lbl, 21, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LANG), nullptr, left_x + 12 + l_lbl, dy, l_cb, 150, flags);
            dy += 26;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_ARCH), nullptr, left_x + 10, dy, l_lbl, 21, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_ARCH), nullptr, left_x + 12 + l_lbl, dy, l_cb, 120, flags);
            dy += 26;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_AUTOSYNC), nullptr, left_x + 10, dy, l_chk, 19, flags);
            dy += 20;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_SILENT), nullptr, left_x + 10, dy, l_chk, 19, flags);
            dy += 20;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_NORESTART), nullptr, left_x + 10, dy, l_chk, 19, flags);
            dy += 20;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_FORCE), nullptr, left_x + 10, dy, l_chk, 19, flags);
            dy += 20;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_SKIP_SHA), nullptr, left_x + 10, dy, l_chk, 19, flags);
            dy += 20;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_INSECURE), nullptr, left_x + 10, dy, l_chk, 19, flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_TRAY_GRP), nullptr, right_x, y_mid, right_w, mid_h, flags);
            const int r_chk = right_w - 22;
            int ty = y_mid + 20;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_AUTOSTART), nullptr, right_x + 10, ty, r_chk, 20, flags);
            ty += 24;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_MIN_TRAY), nullptr, right_x + 10, ty, r_chk, 20, flags);
            ty += 24;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_NTF_APPS), nullptr, right_x + 10, ty, r_chk, 20, flags);
            ty += 24;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_NTF_OCA), nullptr, right_x + 10, ty, r_chk, 20, flags);
            ty += 28;
            const int r_lbl = 122;
            const int r_cb = std::max(90, right_w - 24 - r_lbl);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_NCH), nullptr, right_x + 10, ty, r_lbl, 21, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_NTF_CH), nullptr, right_x + 12 + r_lbl, ty, r_cb, 120, flags);
            ty += 28;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_LBL_INT), nullptr, right_x + 10, ty, r_lbl, 21, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_INTERVAL), nullptr, right_x + 12 + r_lbl, ty, r_cb, 120, flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_CACHE_GRP), nullptr, pad, y_cache, inner_w, cache_h, flags);
            int cy = y_cache + 19;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_CACHE_LBL), nullptr, pad + 12, cy, 114, 21, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_CACHE_PATH), nullptr, pad + 128, cy, path_w, 21, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_CACHE_OPEN), nullptr, pad + 128 + path_w + 6, cy - 1, btn_open_w, 23, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_CACHE_CLR), nullptr, pad + 128 + path_w + 6 + btn_open_w + 6, cy - 1, btn_clr_w, 23, flags);
            cy += 26;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_PART_TXT), nullptr, pad + 12, cy, inner_w - 24 - btn_clr_w - 8, 20, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_PART_CLR), nullptr, pad + inner_w - 12 - btn_clr_w, cy - 1, btn_clr_w, 23, flags);
            cy += 23;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_DB_TXT), nullptr, pad + 12, cy, inner_w - 24, 18, flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_APPLY), nullptr, w - pad - 96, bot_y, 96, bot_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_SET_DEFAULTS), nullptr, w - pad - 96 - 8 - 122, bot_y, 122, bot_h, flags);
            EndDeferWindowPos(hdwp);
        }
        InvalidateRect(GetDlgItem(p, IDC_SET_ENV_GRP), nullptr, TRUE);
        InvalidateRect(GetDlgItem(p, IDC_SET_DEF_GRP), nullptr, TRUE);
        InvalidateRect(GetDlgItem(p, IDC_SET_TRAY_GRP), nullptr, TRUE);
        InvalidateRect(GetDlgItem(p, IDC_SET_CACHE_GRP), nullptr, TRUE);
    }

    void settings_retranslate(AppState& st) {
        HWND p = st.pages[kTabSettings];
        SetWindowTextW(GetDlgItem(p, IDC_SET_ENV_GRP), i18n::tr(IDS_GRP_DETECTED_ENV).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_OS), i18n::tr(IDS_ENV_OS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_OSARCH), i18n::tr(IDS_ENV_ARCH).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_CPU), i18n::tr(IDS_ENV_CPU).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_OCA), i18n::tr(IDS_ENV_OCA).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_REFRESH), i18n::tr(IDS_BTN_REFRESH_PROBE).c_str());

        SetWindowTextW(GetDlgItem(p, IDC_SET_TRAY_GRP), i18n::tr(IDS_TRAY_GRP_TITLE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_AUTOSTART), i18n::tr(IDS_TRAY_CHK_AUTOSTART).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_MIN_TRAY), i18n::tr(IDS_TRAY_CHK_MIN_CLOSE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_NTF_APPS), i18n::tr(IDS_TRAY_CHK_NTF_APPS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_NTF_OCA), i18n::tr(IDS_TRAY_CHK_NTF_OCA).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_NCH), i18n::tr(IDS_TRAY_LBL_CHANNEL).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_INT), i18n::tr(IDS_TRAY_LBL_INTERVAL).c_str());

        SetWindowTextW(GetDlgItem(p, IDC_SET_DEF_GRP), i18n::tr(IDS_GRP_DEFAULTS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_LANG), i18n::tr(IDS_LBL_LANGUAGE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_LBL_ARCH), i18n::tr(IDS_LBL_PREF_ARCH).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_AUTOSYNC), i18n::tr(IDS_CHK_AUTOSYNC).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_SILENT), i18n::tr(IDS_CHK_SILENT_DEFAULT).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_NORESTART), i18n::tr(IDS_CHK_NORESTART_DEF).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_FORCE), i18n::tr(IDS_CHK_FORCE_DEF).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_SKIP_SHA), i18n::tr(IDS_CHK_SKIP_SHA).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_INSECURE), i18n::tr(IDS_CHK_INSECURE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_CACHE_GRP), i18n::tr(IDS_GRP_CACHE_STORAGE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_CACHE_LBL), i18n::tr(IDS_LBL_DL_CACHE).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_CACHE_OPEN), i18n::tr(IDS_BTN_OPEN).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_PART_CLR), i18n::tr(IDS_BTN_CLEAR_PART).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_DEFAULTS), i18n::tr(IDS_BTN_RESTORE_DEF).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_APPLY), i18n::tr(IDS_BTN_APPLY).c_str());

        settings_refresh(st);
    }

    void settings_refresh(AppState& st) {
        HWND p = st.pages[kTabSettings];
        const std::wstring os_line = i18n::utf8_to_wide(st.sys.os_name) + L" (NT " +
            std::to_wstring(st.sys.os_major) + L"." + std::to_wstring(st.sys.os_minor) + L")";
        std::wstring arch_w = i18n::utf8_to_wide(model::arch_to_string(st.sys.os_arch));
        if (st.sys.total_ram_mb > 0) {
            arch_w += L"  |  RAM: " + std::to_wstring(st.sys.total_ram_mb) + L" MB";
            if (st.sys.pae_enabled) arch_w += L" (PAE)";
        }
        std::wstring cpu_w = i18n::utf8_to_wide(model::cpu_to_display_string(st.sys.cpu_level));
        if (st.sys.hw_avx && static_cast<int>(st.sys.cpu_level) < static_cast<int>(model::CpuLevel::Avx)) {
            cpu_w += st.sys.hw_avx2 ? L"  (HW: AVX2)" : L"  (HW: AVX)";
        }
        const std::wstring oca_w = st.sys.oca_installed
            ? i18n::tr_fmt(IDS_OCA_INSTALLED,
                           {st.sys.oca_version.empty() ? L"detected" : i18n::utf8_to_wide(st.sys.oca_version)})
            : i18n::tr(IDS_OCA_NOT_DETECTED);
        SetWindowTextW(GetDlgItem(p, IDC_SET_VAL_OS), os_line.c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_VAL_OSARCH), arch_w.c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_VAL_CPU), cpu_w.c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_VAL_OCA), oca_w.c_str());
        InvalidateRect(GetDlgItem(p, IDC_SET_VAL_OCA), nullptr, TRUE);

        populate_lang_combo(st);
        populate_arch_combo(st);
        populate_tray_combos(st);

        SendMessageW(GetDlgItem(p, IDC_SET_AUTOSTART), BM_SETCHECK,
                     st.settings.start_with_windows ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_MIN_TRAY), BM_SETCHECK,
                     st.settings.minimize_to_tray ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_NTF_APPS), BM_SETCHECK,
                     st.settings.notify_app_updates ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_NTF_OCA), BM_SETCHECK,
                     st.settings.notify_oca_updates ? BST_CHECKED : BST_UNCHECKED, 0);

        SendMessageW(GetDlgItem(p, IDC_SET_AUTOSYNC), BM_SETCHECK,
                     st.settings.auto_sync_on_start ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_SILENT), BM_SETCHECK, st.settings.silent ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_NORESTART), BM_SETCHECK,
                     st.settings.norestart ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_FORCE), BM_SETCHECK, st.settings.force ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_SKIP_SHA), BM_SETCHECK,
                     st.settings.skip_checksum ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(GetDlgItem(p, IDC_SET_INSECURE), BM_SETCHECK, st.settings.insecure ? BST_CHECKED : BST_UNCHECKED,
                     0);

        const fs::path dl_dir = st.ctx.cache_dir / "downloads";
        const CacheStats cs = scan_downloads(dl_dir);
        std::wstring dl_path_w = dl_dir.wstring();
        if (st.ctx.portable) {
            dl_path_w += i18n::tr(IDS_PORTABLE_TAG);
        }
        SetWindowTextW(GetDlgItem(p, IDC_SET_CACHE_PATH), dl_path_w.c_str());
        SetWindowTextW(GetDlgItem(p, IDC_SET_CACHE_CLR),
                       i18n::tr_fmt(IDS_BTN_CLEAR_SIZE, {format_bytes(cs.total_bytes)}).c_str());
        EnableWindow(GetDlgItem(p, IDC_SET_CACHE_CLR), cs.total_bytes > 0);

        SetWindowTextW(GetDlgItem(p, IDC_SET_PART_TXT),
                       i18n::tr_fmt(IDS_LBL_RESUMABLE, {std::to_wstring(cs.part_count), format_bytes(cs.part_bytes)})
                           .c_str());
        EnableWindow(GetDlgItem(p, IDC_SET_PART_CLR), cs.part_count > 0);

        std::wstring db_status = st.state_db.last_error().empty()
            ? (L"OK - " + std::to_wstring(st.state_db.list().size()))
            : i18n::utf8_to_wide(st.state_db.last_error());
        SetWindowTextW(GetDlgItem(p, IDC_SET_DB_TXT),
                       i18n::tr_fmt(IDS_LBL_STATE_DB, {st.ctx.db_path.wstring(), db_status}).c_str());
    }

    bool settings_on_command(AppState& st, WORD id, WORD, HWND) {
        HWND p = st.pages[kTabSettings];
        const fs::path dl_dir = st.ctx.cache_dir / "downloads";
        switch (id) {
        case IDC_SET_REFRESH:
            st.sys = system::probe_system();
            refresh_all_tabs(st);
            return true;
        case IDC_SET_CACHE_OPEN: {
            std::error_code ec;
            fs::create_directories(dl_dir, ec);
            ShellExecuteW(st.main_hwnd, L"explore", dl_dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return true;
        }
        case IDC_SET_CACHE_CLR: {
            std::error_code ec;
            if (fs::exists(dl_dir, ec)) {
                fs::remove_all(dl_dir, ec);
                if (ec) {
                    MessageBoxW(st.main_hwnd, i18n::utf8_to_wide(ec.message()).c_str(),
                                i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING | MB_OK);
                }
            }
            settings_refresh(st);
            return true;
        }
        case IDC_SET_PART_CLR: {
            std::error_code ec;
            std::string first_err;
            if (fs::exists(dl_dir, ec)) {
                for (auto it = fs::recursive_directory_iterator(
                         dl_dir, fs::directory_options::skip_permission_denied, ec);
                     !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                    std::error_code item_ec;
                    if (it->is_regular_file(item_ec) && !item_ec && it->path().extension() == ".part") {
                        fs::remove(it->path(), item_ec);
                        if (item_ec && first_err.empty()) first_err = item_ec.message();
                    }
                }
            }
            if (!first_err.empty()) {
                MessageBoxW(st.main_hwnd, i18n::utf8_to_wide(first_err).c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                            MB_ICONWARNING | MB_OK);
            }
            settings_refresh(st);
            return true;
        }
        case IDC_SET_DEFAULTS: {
            const int wx = st.settings.win_x;
            const int wy = st.settings.win_y;
            const int ww = st.settings.win_w;
            const int wh = st.settings.win_h;
            const int tw = st.settings.tree_w;
            const bool maxd = st.settings.maximized;
            st.settings = default_settings();
            st.settings.win_x = wx;
            st.settings.win_y = wy;
            st.settings.win_w = ww;
            st.settings.win_h = wh;
            st.settings.tree_w = tw;
            st.settings.maximized = maxd;
            const bool auto_ok = set_autostart_enabled(false);
            tray_remove(st);
            i18n::set_language(0);
            const bool saved_ok = save_settings(st.settings);
            update_periodic_timer(st);
            retranslate_all(st);
            if (!auto_ok || !saved_ok) {
                MessageBoxW(st.main_hwnd, L"Failed to save some settings to Windows registry.",
                            i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING | MB_OK);
            } else {
                SendMessageW(st.status_hwnd, SB_SETTEXTW, 0,
                             reinterpret_cast<LPARAM>(i18n::tr(IDS_SETTINGS_SAVED).c_str()));
            }
            return true;
        }
        case IDC_SET_APPLY: {
            const int lang_idx = static_cast<int>(SendMessageW(GetDlgItem(p, IDC_SET_LANG), CB_GETCURSEL, 0, 0));
            const LANGID new_lang =
                (lang_idx > 0 && static_cast<size_t>(lang_idx - 1) < st.langs.size())
                ? st.langs[static_cast<size_t>(lang_idx - 1)].id
                : 0;
            const bool lang_changed = (new_lang != st.settings.language);
            st.settings.language = new_lang;

            const int arch_idx = static_cast<int>(SendMessageW(GetDlgItem(p, IDC_SET_ARCH), CB_GETCURSEL, 0, 0));
            if (arch_idx == 1) st.settings.preferred_arch = model::Arch::X86;
            else if (arch_idx == 2) st.settings.preferred_arch = model::Arch::X64;
            else st.settings.preferred_arch = model::Arch::Any;

            st.settings.start_with_windows =
                (SendMessageW(GetDlgItem(p, IDC_SET_AUTOSTART), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.minimize_to_tray =
                (SendMessageW(GetDlgItem(p, IDC_SET_MIN_TRAY), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.notify_app_updates =
                (SendMessageW(GetDlgItem(p, IDC_SET_NTF_APPS), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.notify_oca_updates =
                (SendMessageW(GetDlgItem(p, IDC_SET_NTF_OCA), BM_GETCHECK, 0, 0) == BST_CHECKED);

            const int ch_idx = static_cast<int>(SendMessageW(GetDlgItem(p, IDC_SET_NTF_CH), CB_GETCURSEL, 0, 0));
            st.settings.oca_channel = (ch_idx == 1) ? oca_releases::Channel::Canary : oca_releases::Channel::Stable;
            st.oca_view_channel = st.settings.oca_channel;

            const int iv_idx = static_cast<int>(SendMessageW(GetDlgItem(p, IDC_SET_INTERVAL), CB_GETCURSEL, 0, 0));
            const int hrs[4] = {1, 6, 12, 24};
            st.settings.check_interval_hours = (iv_idx >= 0 && iv_idx < 4) ? hrs[iv_idx] : 6;

            st.settings.auto_sync_on_start =
                (SendMessageW(GetDlgItem(p, IDC_SET_AUTOSYNC), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.silent = (SendMessageW(GetDlgItem(p, IDC_SET_SILENT), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.norestart =
                (SendMessageW(GetDlgItem(p, IDC_SET_NORESTART), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.force = (SendMessageW(GetDlgItem(p, IDC_SET_FORCE), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.skip_checksum =
                (SendMessageW(GetDlgItem(p, IDC_SET_SKIP_SHA), BM_GETCHECK, 0, 0) == BST_CHECKED);
            st.settings.insecure = (SendMessageW(GetDlgItem(p, IDC_SET_INSECURE), BM_GETCHECK, 0, 0) == BST_CHECKED);

            const bool auto_ok = set_autostart_enabled(st.settings.start_with_windows);
            if (st.settings.minimize_to_tray || st.settings.start_with_windows) {
                tray_ensure(st);
            } else {
                tray_remove(st);
            }

            const bool saved_ok = save_settings(st.settings);
            update_periodic_timer(st);
            if (lang_changed) {
                i18n::set_language(st.settings.language);
                retranslate_all(st);
            } else {
                sync_menu_checks(st);
                refresh_all_tabs(st, false);
            }
            if (!auto_ok || !saved_ok) {
                MessageBoxW(st.main_hwnd, L"Failed to save some settings to Windows registry.",
                            i18n::tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING | MB_OK);
            } else {
                SendMessageW(st.status_hwnd, SB_SETTEXTW, 0,
                             reinterpret_cast<LPARAM>(i18n::tr(IDS_SETTINGS_SAVED).c_str()));
            }
            return true;
        }
        default:
            return false;
        }
    }

} // namespace ocapps::gui
#endif
