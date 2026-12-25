#ifdef _WIN32
#include "internal.hpp"

#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "ocapps/core/image.hpp"
#include "ocapps/core/oca_releases.hpp"
#include "ocapps/core/parser.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/core/version.hpp"
#include "ocapps/gui/i18n.hpp"
#include "../../resources/repo_resource.h"

namespace fs = std::filesystem;

namespace ocapps::repo_gui {

    using namespace ocapps::gui::i18n;

    namespace {

        constexpr LPARAM kTvRoot = 0;
        constexpr uint32_t kTvCatTag = 0xFFFFu;

        LPARAM make_tv_cat(size_t ci) {
            return static_cast<LPARAM>(((ci + 1u) << 16) | kTvCatTag);
        }

        LPARAM encode_tv_pkg_exact(size_t ci, size_t pi) {
            return static_cast<LPARAM>(((ci + 1u) << 16) | static_cast<uint32_t>(pi));
        }

        bool decode_tv_exact(LPARAM lp, int& cat_idx, int& pkg_idx) {
            if (lp == kTvRoot) {
                cat_idx = -1;
                pkg_idx = -1;
                return true;
            }
            const uint32_t raw = static_cast<uint32_t>(lp);
            cat_idx = static_cast<int>((raw >> 16) - 1u);
            const uint32_t lo = raw & 0xFFFFu;
            pkg_idx = (lo == kTvCatTag) ? -1 : static_cast<int>(lo);
            return true;
        }

        constexpr model::CpuLevel kCpuLevels[] = {
            model::CpuLevel::Auto,   model::CpuLevel::I586,   model::CpuLevel::Pentium2, model::CpuLevel::Mmx,
            model::CpuLevel::Sse,    model::CpuLevel::Sse2,   model::CpuLevel::Sse3,     model::CpuLevel::Ssse3,
            model::CpuLevel::Sse4_1, model::CpuLevel::Sse4_2, model::CpuLevel::Avx,      model::CpuLevel::Avx2,
        };

        constexpr model::PackageType kPkgTypes[] = {
            model::PackageType::Auto, model::PackageType::Exe, model::PackageType::Msi, model::PackageType::Zip,
        };

        constexpr const wchar_t* kSpoofPresets[] = {
            L"",          L"win2000",   L"winxp",      L"winxp_sp2",  L"winxp_sp3", L"win2003",
            L"vista",     L"vista_sp1", L"vista_sp2",  L"win7",       L"win7_sp1",  L"win8",
            L"win81",     L"win10",     L"win10_1809", L"win10_22h2", L"win11",
        };

        constexpr const wchar_t* kLayerPresets[] = {
            L"RUNASADMIN", L"HIGHDPIAWARE", L"DISABLETHEMES", L"DWM8And16BitMitigation",
            L"256COLOR",   L"640X480",      L"WIN7RTM",       L"WINXPSP3",
            L"WIN2000",    L"VISTARTM",     L"DISABLEDWM",
        };

        std::string normalize_oca_tag(std::string tag) {
            tag = trim_copy(tag);
            if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
            return tag;
        }

        std::string strip_oca_channel_suffix(std::string raw) {
            raw = trim_copy(raw);
            const size_t sp = raw.rfind(" [");
            if (sp != std::string::npos && !raw.empty() && raw.back() == ']') {
                raw = trim_copy(raw.substr(0, sp));
            }
            return raw;
        }

        std::filesystem::path oca_cache_dir() {
            wchar_t tmp_dir[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tmp_dir);
            return fs::path(tmp_dir) / "ocapps_repo_oca_cache";
        }

        void collect_oca_release_versions(const std::vector<oca_releases::Release>& stable,
                                          const std::vector<oca_releases::Release>& canary,
                                          std::vector<OcaVersionEntry>& out, std::string& latest_stable) {
            out.clear();
            latest_stable.clear();
            auto push_unique = [&](const std::string& v, bool is_canary) {
                if (v.empty()) return;
                const bool exists = std::any_of(out.begin(), out.end(), [&](const OcaVersionEntry& e) {
                    return e.version == v && e.is_canary == is_canary;
                });
                if (!exists) out.push_back(OcaVersionEntry{v, is_canary});
            };
            for (const auto& r : stable) {
                const std::string v = normalize_oca_tag(r.tag);
                if (latest_stable.empty() && !v.empty()) latest_stable = v;
                push_unique(v, false);
            }
            for (const auto& r : canary) {
                push_unique(normalize_oca_tag(r.tag), true);
            }
        }

        void populate_min_oca_combo(RepoApp& app) {
            HWND cmb = GetDlgItem(app.page_packages, IDC_DEP_CMB_MIN_OCA);
            if (!cmb) return;
            wchar_t cur_buf[256]{};
            GetWindowTextW(cmb, cur_buf, 256);
            const std::wstring cur = cur_buf;
            const bool prev_sync = app.syncing_ui;
            app.syncing_ui = true;
            SendMessageW(cmb, CB_RESETCONTENT, 0, 0);
            int i0 = static_cast<int>(SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"")));
            SendMessageW(cmb, CB_SETITEMDATA, i0, 0);
            int i1 = static_cast<int>(SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"installed")));
            SendMessageW(cmb, CB_SETITEMDATA, i1, 1);
            for (const auto& e : app.oca_versions) {
                const std::wstring label = utf8_to_wide(e.version + (e.is_canary ? " [canary]" : " [stable]"));
                const int idx = static_cast<int>(SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())));
                SendMessageW(cmb, CB_SETITEMDATA, idx, e.is_canary ? 3 : 2);
            }
            SetWindowTextW(cmb, cur.c_str());
            app.syncing_ui = prev_sync;
        }

        void start_fetch_oca_versions(RepoApp& app, bool select_latest, bool force_refresh) {
            if (app.oca_latest_running.load()) {
                if (select_latest && app.has_edit_pkg) {
                    app.oca_select_latest_pending = true;
                    app.oca_pending_cat = app.sel_cat_id;
                    app.oca_pending_pkg = app.sel_pkg_id;
                    EnableWindow(GetDlgItem(app.page_packages, IDC_DEP_BTN_LATEST), FALSE);
                }
                return;
            }
            if (app.oca_latest_thread.joinable()) app.oca_latest_thread.join();
            app.oca_latest_cancel.store(false);
            app.oca_latest_running.store(true);
            app.oca_select_latest_pending = select_latest;
            app.oca_pending_cat = select_latest ? app.sel_cat_id : std::string{};
            app.oca_pending_pkg = select_latest ? app.sel_pkg_id : std::string{};
            const uint64_t gen = ++app.oca_latest_gen;
            if (select_latest) {
                EnableWindow(GetDlgItem(app.page_packages, IDC_DEP_BTN_LATEST), FALSE);
            }
            HWND main_hwnd = app.hwnd;
            const std::string t_cat = app.oca_pending_cat;
            const std::string t_pkg = app.oca_pending_pkg;
            app.oca_latest_thread = std::thread([main_hwnd, select_latest, force_refresh, gen, t_cat, t_pkg, &app]() {
                const fs::path cache_dir = oca_cache_dir();
                oca_releases::FetchOptions opts;
                opts.force_refresh = force_refresh;
                opts.timeout_sec = 15;
                opts.cancel = &app.oca_latest_cancel;
                const auto st = oca_releases::fetch_releases(oca_releases::Channel::Stable, cache_dir, opts);
                const auto cn = oca_releases::fetch_releases(oca_releases::Channel::Canary, cache_dir, opts);
                auto* out = new OcaLatestMsg();
                out->gen = gen;
                out->target_cat = t_cat;
                out->target_pkg = t_pkg;
                out->select_latest = select_latest;
                collect_oca_release_versions(st.releases, cn.releases, out->versions, out->latest_stable);
                out->ok = !out->versions.empty();
                PostMessageW(main_hwnd, WM_APP_OCA_LATEST_DONE, 0, reinterpret_cast<LPARAM>(out));
            });
        }

        std::vector<model::DepSpec>& active_req_deps(RepoApp& app) {
            if (app.edit_pkg.has_arch_variants()) {
                auto& slot = (app.active_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
                if (!slot) slot.emplace();
                return slot->deps;
            }
            return app.edit_pkg.deps;
        }

        std::vector<model::DepSpec>& active_opt_deps(RepoApp& app) {
            if (app.edit_pkg.has_arch_variants()) {
                auto& slot = (app.active_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
                if (!slot) slot.emplace();
                return slot->optional_deps;
            }
            return app.edit_pkg.optional_deps;
        }

        std::vector<std::string>& active_oca_targets(RepoApp& app) {
            if (app.edit_pkg.has_arch_variants()) {
                auto& slot = (app.active_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
                if (!slot) slot.emplace();
                return slot->oca_targets;
            }
            return app.edit_pkg.oca.targets;
        }

        std::vector<std::string> collect_known_pkg_ids(const RepoApp& app) {
            std::vector<std::string> out;
            auto add_unique = [&](const std::string& id) {
                if (id.empty() || id == app.edit_pkg.id) return;
                if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
            };
            for (const auto& cat : app.categories) {
                for (const auto& pkg : cat.packages) add_unique(pkg.id);
            }
            for (const char* rt : {"vcredist", "dxweb", "dotnet40", "dotnet48"}) add_unique(rt);
            return out;
        }

        void populate_dep_listbox(HWND lb, const std::vector<model::DepSpec>& list) {
            SendMessageW(lb, LB_RESETCONTENT, 0, 0);
            for (const auto& d : list) {
                const std::wstring s = utf8_to_wide(version::format_dep_spec(d));
                SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
            }
        }

        void populate_str_listbox(HWND lb, const std::vector<std::string>& list) {
            SendMessageW(lb, LB_RESETCONTENT, 0, 0);
            for (const auto& item : list) {
                const std::wstring s = utf8_to_wide(item);
                SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
            }
        }

        void refresh_deps_and_oca_lists(RepoApp& app) {
            HWND p = app.page_packages;
            if (!app.has_edit_pkg) {
                SendDlgItemMessageW(p, IDC_DEP_LIST_REQ, LB_RESETCONTENT, 0, 0);
                SendDlgItemMessageW(p, IDC_DEP_LIST_OPT, LB_RESETCONTENT, 0, 0);
                SendDlgItemMessageW(p, IDC_OCA_LIST_LAYERS, LB_RESETCONTENT, 0, 0);
                SendDlgItemMessageW(p, IDC_OCA_LIST_TARGETS, LB_RESETCONTENT, 0, 0);
                return;
            }
            populate_dep_listbox(GetDlgItem(p, IDC_DEP_LIST_REQ), active_req_deps(app));
            populate_dep_listbox(GetDlgItem(p, IDC_DEP_LIST_OPT), active_opt_deps(app));
            populate_str_listbox(GetDlgItem(p, IDC_OCA_LIST_LAYERS), app.edit_pkg.oca.layers);
            populate_str_listbox(GetDlgItem(p, IDC_OCA_LIST_TARGETS), active_oca_targets(app));
        }

        void update_drop_bar_text(RepoApp& app) {
            HWND lbl = GetDlgItem(app.page_packages, IDC_BLD_DROP_LBL);
            if (!lbl) return;
            const bool has_src = !app.loaded_source_text.empty();
            const std::wstring txt = has_src ? app.loaded_source_text : tr(IDS_DROP_HINT);
            SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(has_src ? app.font_bold : app.font), FALSE);
            SetWindowTextW(lbl, txt.c_str());
            InvalidateRect(lbl, nullptr, TRUE);
        }

        HWND mk(HWND parent, HINSTANCE inst, HFONT font, const wchar_t* cls, const std::wstring& text,
                DWORD style, DWORD ex, int id) {
            HWND h = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style,
                                     0, 0, 10, 10, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     inst, nullptr);
            if (font) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            return h;
        }

        std::string get_edit_utf8(HWND parent, int id) {
            HWND h = GetDlgItem(parent, id);
            if (!h) return {};
            const int len = GetWindowTextLengthW(h);
            if (len <= 0) return {};
            std::wstring w(static_cast<size_t>(len), L'\0');
            GetWindowTextW(h, w.data(), len + 1);
            return wide_to_utf8(w);
        }

        void set_edit_utf8(HWND parent, int id, const std::string& s) {
            SetDlgItemTextW(parent, id, utf8_to_wide(s).c_str());
        }

        int cpu_to_idx(model::CpuLevel c) {
            for (size_t i = 0; i < std::size(kCpuLevels); ++i) {
                if (kCpuLevels[i] == c) return static_cast<int>(i);
            }
            return 0;
        }

        int type_to_idx(model::PackageType t) {
            for (size_t i = 0; i < std::size(kPkgTypes); ++i) {
                if (kPkgTypes[i] == t) return static_cast<int>(i);
            }
            return 0;
        }

        void update_icon_preview(RepoApp& app) {
            HWND p = app.page_packages;
            HBITMAP new_bmp = nullptr;
            if (app.has_edit_pkg && !app.edit_pkg.icon.empty() && app.repo_loaded) {
                const auto icon_path = utils::safe_join_under(app.repo_dir, app.edit_pkg.icon);
                std::error_code ec;
                icon_extract::RgbaBitmap bmp;
                if (icon_path && fs::exists(*icon_path, ec) && icon_extract::decode_image_file_rgba(*icon_path, bmp)) {
                    new_bmp = create_checker_dib(bmp, 64, 64, true, RGB(255, 255, 255));
                }
            }
            SendDlgItemMessageW(p, IDC_PKG_ICON_BOX, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(new_bmp));
            if (app.pkg_icon_bmp) DeleteObject(app.pkg_icon_bmp);
            app.pkg_icon_bmp = new_bmp;
        }

        void update_screenshot_preview(RepoApp& app) {
            HWND p = app.page_packages;
            HBITMAP new_bmp = nullptr;
            HWND lb = GetDlgItem(p, IDC_SS_LIST);
            const int sel = static_cast<int>(SendMessageW(lb, LB_GETCURSEL, 0, 0));
            if (app.has_edit_pkg && sel >= 0 && static_cast<size_t>(sel) < app.edit_pkg.screenshots.size() &&
                app.repo_loaded) {
                const auto sp = utils::safe_join_under(app.repo_dir, app.edit_pkg.screenshots[static_cast<size_t>(sel)]);
                std::error_code ec;
                icon_extract::RgbaBitmap bmp;
                if (sp && fs::exists(*sp, ec) && icon_extract::decode_image_file_rgba(*sp, bmp)) {
                    RECT rc{};
                    GetClientRect(GetDlgItem(p, IDC_SS_PREVIEW), &rc);
                    const int pw = std::max(80, static_cast<int>(rc.right - rc.left) - 4);
                    const int ph = std::max(60, static_cast<int>(rc.bottom - rc.top) - 4);
                    new_bmp = create_checker_dib(bmp, pw, ph, false, GetSysColor(COLOR_WINDOW));
                }
            }
            SendDlgItemMessageW(p, IDC_SS_PREVIEW, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(new_bmp));
            if (app.ss_preview_bmp) DeleteObject(app.ss_preview_bmp);
            app.ss_preview_bmp = new_bmp;
        }

        void show_subtab_controls(RepoApp& app) {
            HWND p = app.page_packages;
            const int st = app.edit_subtab;
            const bool multi = app.has_edit_pkg && app.edit_pkg.has_arch_variants();

            auto sw = [&](int id, bool vis) { ShowWindow(GetDlgItem(p, id), vis ? SW_SHOW : SW_HIDE); };

            const int bld_ids[] = {
                IDC_BLD_RAD_ANY, IDC_BLD_RAD_MULTI, IDC_BLD_DROP_LBL, IDC_BLD_BTN_BROWSE,
                IDC_BLD_LBL_URL, IDC_BLD_EDIT_URL, IDC_BLD_BTN_FETCH,
                IDC_BLD_LBL_SHA, IDC_BLD_EDIT_SHA, IDC_BLD_BTN_HASH,
                IDC_BLD_LBL_TYPE, IDC_BLD_CMB_TYPE, IDC_BLD_LBL_DETECTED,
                IDC_BLD_LBL_OPTS, IDC_BLD_EDIT_OPTS, IDC_BLD_LBL_CPU, IDC_BLD_CMB_CPU,
                IDC_BLD_LBL_INSTDIR, IDC_BLD_EDIT_INSTDIR,
                IDC_BLD_LBL_DREG, IDC_BLD_EDIT_DREG, IDC_BLD_LBL_DFILE, IDC_BLD_EDIT_DFILE,
                IDC_BLD_CHK_REBOOT
            };
            for (int id : bld_ids) sw(id, st == 0);
            sw(IDC_BLD_BTN_X64, st == 0 && multi);
            sw(IDC_BLD_BTN_X86, st == 0 && multi);
            sw(IDC_BLD_BTN_ADD_ARCH, st == 0 && multi);
            sw(IDC_BLD_BTN_REM_ARCH, st == 0 && multi);

            const int dep_ids[] = {
                IDC_DEP_LBL_MIN_OCA, IDC_DEP_CMB_MIN_OCA, IDC_DEP_BTN_LATEST,
                IDC_DEP_LBL_REQ, IDC_DEP_LIST_REQ, IDC_DEP_BTN_REQ_ADD, IDC_DEP_BTN_REQ_REM,
                IDC_DEP_LBL_OPT, IDC_DEP_LIST_OPT, IDC_DEP_BTN_OPT_ADD, IDC_DEP_BTN_OPT_REM
            };
            for (int id : dep_ids) sw(id, st == 1);

            const int oca_ids[] = {
                IDC_OCA_LBL_ISPOOF, IDC_OCA_CMB_ISPOOF, IDC_OCA_LBL_RSPOOF, IDC_OCA_CMB_RSPOOF,
                IDC_OCA_CHK_WINED3D,
                IDC_OCA_LBL_LAYERS, IDC_OCA_LIST_LAYERS, IDC_OCA_CMB_LAYER, IDC_OCA_BTN_LAYER_ADD, IDC_OCA_BTN_LAYER_REM,
                IDC_OCA_LBL_TARGETS, IDC_OCA_LIST_TARGETS, IDC_OCA_BTN_TGT_ADD, IDC_OCA_BTN_TGT_BROWSE,
                IDC_OCA_BTN_TGT_REM, IDC_OCA_LBL_TGT_HINT
            };
            for (int id : oca_ids) sw(id, st == 2);

            const int ss_ids[] = {
                IDC_SS_LIST, IDC_SS_PREVIEW, IDC_SS_BTN_ADD_FILE, IDC_SS_BTN_ADD_URL,
                IDC_SS_BTN_UP, IDC_SS_BTN_DOWN, IDC_SS_BTN_REMOVE, IDC_SS_BTN_TOML
            };
            for (int id : ss_ids) sw(id, st == 3);
            SetWindowPos(GetDlgItem(p, IDC_PKG_SUBTAB), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetWindowPos(GetDlgItem(p, IDC_PKG_GRP_IDENT), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            RedrawWindow(p, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        }

        void set_editor_enabled(RepoApp& app, bool enabled) {
            HWND p = app.page_packages;
            const int ids[] = {
                IDC_PKG_BTN_EXTRACT_ICON, IDC_PKG_BTN_CLEAR_ICON, IDC_PKG_EDIT_ID, IDC_PKG_EDIT_VER,
                IDC_PKG_EDIT_NAME, IDC_PKG_CMB_CAT, IDC_PKG_EDIT_DESC, IDC_PKG_SUBTAB,
                IDC_BLD_RAD_ANY, IDC_BLD_RAD_MULTI, IDC_BLD_BTN_X64, IDC_BLD_BTN_X86,
                IDC_BLD_BTN_ADD_ARCH, IDC_BLD_BTN_REM_ARCH, IDC_BLD_BTN_BROWSE,
                IDC_BLD_EDIT_URL, IDC_BLD_BTN_FETCH, IDC_BLD_EDIT_SHA, IDC_BLD_BTN_HASH,
                IDC_BLD_CMB_TYPE, IDC_BLD_EDIT_OPTS, IDC_BLD_CMB_CPU, IDC_BLD_EDIT_INSTDIR,
                IDC_BLD_EDIT_DREG, IDC_BLD_EDIT_DFILE, IDC_BLD_CHK_REBOOT,
                IDC_DEP_CMB_MIN_OCA, IDC_DEP_BTN_LATEST,
                IDC_DEP_LIST_REQ, IDC_DEP_BTN_REQ_ADD, IDC_DEP_BTN_REQ_REM,
                IDC_DEP_LIST_OPT, IDC_DEP_BTN_OPT_ADD, IDC_DEP_BTN_OPT_REM,
                IDC_OCA_CMB_ISPOOF, IDC_OCA_CMB_RSPOOF, IDC_OCA_CHK_WINED3D,
                IDC_OCA_LIST_LAYERS, IDC_OCA_CMB_LAYER, IDC_OCA_BTN_LAYER_ADD, IDC_OCA_BTN_LAYER_REM,
                IDC_OCA_LIST_TARGETS, IDC_OCA_BTN_TGT_ADD, IDC_OCA_BTN_TGT_BROWSE, IDC_OCA_BTN_TGT_REM,
                IDC_SS_LIST, IDC_SS_BTN_ADD_FILE, IDC_SS_BTN_ADD_URL, IDC_SS_BTN_UP,
                IDC_SS_BTN_DOWN, IDC_SS_BTN_REMOVE, IDC_SS_BTN_TOML,
                IDC_PKG_BTN_REVERT, IDC_PKG_BTN_SAVE
            };
            for (int id : ids) EnableWindow(GetDlgItem(p, id), enabled ? TRUE : FALSE);
        }

        void update_arch_buttons(RepoApp& app) {
            HWND p = app.page_packages;
            const bool multi = app.has_edit_pkg && app.edit_pkg.has_arch_variants();
            CheckRadioButton(p, IDC_BLD_RAD_ANY, IDC_BLD_RAD_MULTI, multi ? IDC_BLD_RAD_MULTI : IDC_BLD_RAD_ANY);
            if (!multi) {
                show_subtab_controls(app);
                return;
            }
            const bool has64 = app.edit_pkg.arch_x64.has_value();
            const bool has86 = app.edit_pkg.arch_x86.has_value();
            if (app.active_arch == model::Arch::X64 && !has64 && has86) app.active_arch = model::Arch::X86;
            if (app.active_arch == model::Arch::X86 && !has86 && has64) app.active_arch = model::Arch::X64;

            const std::wstring t64 = (app.active_arch == model::Arch::X64) ? L"[x64]" : (has64 ? L"x64" : L"x64 (-)");
            const std::wstring t86 = (app.active_arch == model::Arch::X86) ? L"[x86]" : (has86 ? L"x86" : L"x86 (-)");
            SetDlgItemTextW(p, IDC_BLD_BTN_X64, t64.c_str());
            SetDlgItemTextW(p, IDC_BLD_BTN_X86, t86.c_str());
            SendDlgItemMessageW(p, IDC_BLD_BTN_X64, WM_SETFONT,
                                reinterpret_cast<WPARAM>(app.active_arch == model::Arch::X64 ? app.font_bold : app.font), TRUE);
            SendDlgItemMessageW(p, IDC_BLD_BTN_X86, WM_SETFONT,
                                reinterpret_cast<WPARAM>(app.active_arch == model::Arch::X86 ? app.font_bold : app.font), TRUE);
            EnableWindow(GetDlgItem(p, IDC_BLD_BTN_X64), has64 ? TRUE : FALSE);
            EnableWindow(GetDlgItem(p, IDC_BLD_BTN_X86), has86 ? TRUE : FALSE);
            EnableWindow(GetDlgItem(p, IDC_BLD_BTN_ADD_ARCH), (!has64 || !has86) ? TRUE : FALSE);
            EnableWindow(GetDlgItem(p, IDC_BLD_BTN_REM_ARCH), (has64 && has86) ? TRUE : FALSE);
            show_subtab_controls(app);
        }

        void push_active_build_to_ui(RepoApp& app) {
            HWND p = app.page_packages;
            app.syncing_ui = true;
            if (!app.has_edit_pkg) {
                app.syncing_ui = false;
                return;
            }
            const bool multi = app.edit_pkg.has_arch_variants();
            if (multi) {
                auto& slot = (app.active_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
                if (slot) {
                    set_edit_utf8(p, IDC_BLD_EDIT_URL, slot->url);
                    set_edit_utf8(p, IDC_BLD_EDIT_SHA, slot->sha256);
                    SendDlgItemMessageW(p, IDC_BLD_CMB_TYPE, CB_SETCURSEL, type_to_idx(slot->type), 0);
                    set_edit_utf8(p, IDC_BLD_EDIT_OPTS, slot->options);
                    SendDlgItemMessageW(p, IDC_BLD_CMB_CPU, CB_SETCURSEL, cpu_to_idx(slot->min_cpu), 0);
                    set_edit_utf8(p, IDC_BLD_EDIT_INSTDIR, slot->install_dir);
                    set_edit_utf8(p, IDC_BLD_EDIT_DREG, slot->detect_reg);
                    set_edit_utf8(p, IDC_BLD_EDIT_DFILE, slot->detect_file);
                }
            } else {
                set_edit_utf8(p, IDC_BLD_EDIT_URL, app.edit_pkg.url);
                set_edit_utf8(p, IDC_BLD_EDIT_SHA, app.edit_pkg.sha256);
                SendDlgItemMessageW(p, IDC_BLD_CMB_TYPE, CB_SETCURSEL, type_to_idx(app.edit_pkg.type), 0);
                set_edit_utf8(p, IDC_BLD_EDIT_OPTS, app.edit_pkg.options);
                SendDlgItemMessageW(p, IDC_BLD_CMB_CPU, CB_SETCURSEL, cpu_to_idx(app.edit_pkg.requires_sys.min_cpu), 0);
                set_edit_utf8(p, IDC_BLD_EDIT_INSTDIR, app.edit_pkg.install_dir);
                set_edit_utf8(p, IDC_BLD_EDIT_DREG, app.edit_pkg.detect_reg);
                set_edit_utf8(p, IDC_BLD_EDIT_DFILE, app.edit_pkg.detect_file);
            }
            refresh_deps_and_oca_lists(app);
            update_drop_bar_text(app);
            SetDlgItemTextW(p, IDC_BLD_LBL_DETECTED, app.detected_inst_text.c_str());
            app.syncing_ui = false;
        }

        void populate_screenshots_list(RepoApp& app) {
            HWND lb = GetDlgItem(app.page_packages, IDC_SS_LIST);
            SendMessageW(lb, LB_RESETCONTENT, 0, 0);
            if (!app.has_edit_pkg) return;
            for (const auto& s : app.edit_pkg.screenshots) {
                SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(s).c_str()));
            }
            if (!app.edit_pkg.screenshots.empty()) {
                SendMessageW(lb, LB_SETCURSEL, 0, 0);
            }
            update_screenshot_preview(app);
        }

        void push_edit_pkg_to_ui(RepoApp& app) {
            HWND p = app.page_packages;
            app.syncing_ui = true;
            if (!app.has_edit_pkg) {
                set_editor_enabled(app, false);
                set_edit_utf8(p, IDC_PKG_EDIT_ID, "");
                set_edit_utf8(p, IDC_PKG_EDIT_VER, "");
                set_edit_utf8(p, IDC_PKG_EDIT_NAME, "");
                set_edit_utf8(p, IDC_PKG_EDIT_DESC, "");
                set_edit_utf8(p, IDC_BLD_EDIT_URL, "");
                set_edit_utf8(p, IDC_BLD_EDIT_SHA, "");
                set_edit_utf8(p, IDC_BLD_EDIT_OPTS, "");
                set_edit_utf8(p, IDC_BLD_EDIT_INSTDIR, "");
                set_edit_utf8(p, IDC_BLD_EDIT_DREG, "");
                set_edit_utf8(p, IDC_BLD_EDIT_DFILE, "");
                set_edit_utf8(p, IDC_DEP_CMB_MIN_OCA, "");
                set_edit_utf8(p, IDC_OCA_CMB_ISPOOF, "");
                set_edit_utf8(p, IDC_OCA_CMB_RSPOOF, "");
                CheckDlgButton(p, IDC_BLD_CHK_REBOOT, BST_UNCHECKED);
                CheckDlgButton(p, IDC_OCA_CHK_WINED3D, BST_UNCHECKED);
                SetDlgItemTextW(p, IDC_BLD_LBL_DETECTED, L"");
                app.loaded_source_text.clear();
                update_drop_bar_text(app);
                refresh_deps_and_oca_lists(app);
                update_icon_preview(app);
                populate_screenshots_list(app);
                app.syncing_ui = false;
                return;
            }

            set_editor_enabled(app, true);
            set_edit_utf8(p, IDC_PKG_EDIT_ID, app.edit_pkg.id);
            set_edit_utf8(p, IDC_PKG_EDIT_VER, app.edit_pkg.version);
            set_edit_utf8(p, IDC_PKG_EDIT_NAME, app.edit_pkg.name);
            set_edit_utf8(p, IDC_PKG_EDIT_DESC, app.edit_pkg.description);

            HWND cmb_cat = GetDlgItem(p, IDC_PKG_CMB_CAT);
            SendMessageW(cmb_cat, CB_RESETCONTENT, 0, 0);
            int cur_cat_idx = 0;
            for (size_t i = 0; i < app.categories.size(); ++i) {
                SendMessageW(cmb_cat, CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(utf8_to_wide(app.categories[i].id).c_str()));
                if (app.categories[i].id == app.sel_cat_id) cur_cat_idx = static_cast<int>(i);
            }
            SendMessageW(cmb_cat, CB_SETCURSEL, cur_cat_idx, 0);

            CheckDlgButton(p, IDC_BLD_CHK_REBOOT, app.edit_pkg.reboot ? BST_CHECKED : BST_UNCHECKED);
            set_edit_utf8(p, IDC_DEP_CMB_MIN_OCA, app.edit_pkg.requires_sys.min_oca);
            set_edit_utf8(p, IDC_OCA_CMB_ISPOOF, app.edit_pkg.oca.installer_spoof);
            set_edit_utf8(p, IDC_OCA_CMB_RSPOOF, app.edit_pkg.oca.spoof);
            CheckDlgButton(p, IDC_OCA_CHK_WINED3D, app.edit_pkg.oca.wined3d ? BST_CHECKED : BST_UNCHECKED);

            if (app.edit_pkg.has_arch_variants()) {
                app.active_arch = app.edit_pkg.arch_x64 ? model::Arch::X64 : model::Arch::X86;
            }
            update_arch_buttons(app);
            update_icon_preview(app);
            populate_screenshots_list(app);
            app.syncing_ui = false;
            push_active_build_to_ui(app);
        }

        void mark_dirty(RepoApp& app) {
            if (app.syncing_ui || !app.has_edit_pkg) return;
            if (!app.pkg_dirty) {
                app.pkg_dirty = true;
                app.update_title();
            }
        }

        void switch_to_multiarch(RepoApp& app) {
            if (!app.has_edit_pkg || app.edit_pkg.has_arch_variants()) return;
            pull_ui_into_edit_pkg(app);
            const model::Arch target_slot =
                (app.edit_pkg.requires_sys.arch == model::Arch::X86) ? model::Arch::X86 : model::Arch::X64;
            model::PackageVariant v;
            v.url = std::move(app.edit_pkg.url);
            v.sha256 = std::move(app.edit_pkg.sha256);
            v.options = std::move(app.edit_pkg.options);
            v.install_dir = std::move(app.edit_pkg.install_dir);
            v.detect_reg = std::move(app.edit_pkg.detect_reg);
            v.detect_file = std::move(app.edit_pkg.detect_file);
            v.type = app.edit_pkg.type;
            v.min_cpu = app.edit_pkg.requires_sys.min_cpu;
            v.deps = std::move(app.edit_pkg.deps);
            v.optional_deps = std::move(app.edit_pkg.optional_deps);
            v.oca_targets = std::move(app.edit_pkg.oca.targets);
            app.edit_pkg.url.clear();
            app.edit_pkg.sha256.clear();
            app.edit_pkg.options.clear();
            app.edit_pkg.install_dir.clear();
            app.edit_pkg.detect_reg.clear();
            app.edit_pkg.detect_file.clear();
            app.edit_pkg.deps.clear();
            app.edit_pkg.optional_deps.clear();
            app.edit_pkg.oca.targets.clear();
            app.edit_pkg.type = model::PackageType::Auto;
            app.edit_pkg.requires_sys.min_cpu = model::CpuLevel::Auto;
            app.edit_pkg.requires_sys.arch = model::Arch::Any;
            if (target_slot == model::Arch::X86) app.edit_pkg.arch_x86 = std::move(v);
            else app.edit_pkg.arch_x64 = std::move(v);
            app.active_arch = target_slot;
            update_arch_buttons(app);
            push_active_build_to_ui(app);
            mark_dirty(app);
        }

        void switch_to_universal(RepoApp& app) {
            if (!app.has_edit_pkg || !app.edit_pkg.has_arch_variants()) return;
            if (app.edit_pkg.arch_x64 && app.edit_pkg.arch_x86) {
                const wchar_t* drop_arch = (app.active_arch == model::Arch::X64) ? L"x86" : L"x64";
                const std::wstring q = std::wstring(L"Switching to Universal will discard the ") + drop_arch +
                    L" build variant. Continue?";
                if (MessageBoxW(app.hwnd, q.c_str(), tr(IDS_APP_TITLE).c_str(), MB_YESNO | MB_ICONWARNING) != IDYES) {
                    update_arch_buttons(app);
                    return;
                }
            }
            pull_ui_into_edit_pkg(app);
            auto& src = (app.active_arch == model::Arch::X64 && app.edit_pkg.arch_x64)
                ? app.edit_pkg.arch_x64
                : (app.edit_pkg.arch_x86 ? app.edit_pkg.arch_x86 : app.edit_pkg.arch_x64);
            if (src) {
                app.edit_pkg.url = std::move(src->url);
                app.edit_pkg.sha256 = std::move(src->sha256);
                app.edit_pkg.options = std::move(src->options);
                app.edit_pkg.install_dir = std::move(src->install_dir);
                app.edit_pkg.detect_reg = std::move(src->detect_reg);
                app.edit_pkg.detect_file = std::move(src->detect_file);
                app.edit_pkg.type = src->type;
                app.edit_pkg.requires_sys.min_cpu = src->min_cpu;
                app.edit_pkg.deps = std::move(src->deps);
                app.edit_pkg.optional_deps = std::move(src->optional_deps);
                app.edit_pkg.oca.targets = std::move(src->oca_targets);
            }
            app.edit_pkg.arch_x64.reset();
            app.edit_pkg.arch_x86.reset();
            update_arch_buttons(app);
            push_active_build_to_ui(app);
            mark_dirty(app);
        }

        void append_suggested_deps(std::vector<model::DepSpec>& dst, const std::vector<std::string>& sugg) {
            for (const auto& s : sugg) {
                const bool exists = std::any_of(dst.begin(), dst.end(),
                                                [&](const model::DepSpec& d) { return d.id == s; });
                if (!exists) dst.push_back(model::DepSpec{s, ""});
            }
        }

        void add_screenshot_local_file(RepoApp& app, const fs::path& src) {
            std::error_code ec;
            if (!app.has_edit_pkg || !app.repo_loaded || !fs::is_regular_file(src, ec)) return;
            const auto fsz = fs::file_size(src, ec);
            if (ec || fsz == 0 || fsz > 16u * 1024u * 1024u) return;
            std::vector<uint8_t> buf(static_cast<size_t>(fsz));
            {
                std::ifstream ifs(src, std::ios::binary);
                if (!ifs || !ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
                    return;
                }
            }
            if (!image::probe_image_info(buf.data(), buf.size())) {
                MessageBoxW(app.hwnd, L"Dropped file is not a valid PNG/JPEG/BMP/GIF image.",
                            tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING | MB_OK);
                return;
            }
            pull_ui_into_edit_pkg(app);
            const std::string pid = is_valid_id(app.edit_pkg.id) ? app.edit_pkg.id : std::string("pkg");
            const fs::path ss_dir = app.repo_dir / "screenshots";
            fs::create_directories(ss_dir, ec);
            std::string ext = utils::lower_copy(src.extension().string());
            if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp" && ext != ".gif") ext = ".png";

            int idx = 1;
            fs::path dst;
            std::string rel;
            while (idx < 999) {
                rel = "screenshots/" + pid + "-" + std::to_string(idx) + ext;
                dst = app.repo_dir / rel;
                if (!fs::exists(dst, ec) &&
                    std::find(app.edit_pkg.screenshots.begin(), app.edit_pkg.screenshots.end(), rel) ==
                        app.edit_pkg.screenshots.end()) {
                    break;
                }
                ++idx;
            }
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            if (!ec) {
                app.edit_pkg.screenshots.push_back(rel);
                populate_screenshots_list(app);
                mark_dirty(app);
            }
        }

    } // namespace

    void create_packages_tab(RepoApp& app) {
        HWND p = app.page_packages;
        HINSTANCE hi = app.instance;
        HFONT f = app.font;

        HWND flt = mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_PKG_FILTER);
        SendMessageW(flt, 0x1501, TRUE, reinterpret_cast<LPARAM>(tr(IDS_PH_FILTER).c_str()));

        HWND tv = mk(p, hi, f, WC_TREEVIEWW, L"",
                     WS_TABSTOP | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS,
                     WS_EX_CLIENTEDGE, IDC_PKG_TREE);

        app.tree_icons = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 16, 16);
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(L"C:\\", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon) {
            app.img_folder = ImageList_AddIcon(app.tree_icons, sfi.hIcon);
            DestroyIcon(sfi.hIcon);
        } else {
            app.img_folder = ImageList_AddIcon(app.tree_icons, LoadIconW(nullptr, IDI_APPLICATION));
        }
        HICON app_ico = LoadIconW(app.instance, MAKEINTRESOURCEW(IDI_REPO_APP));
        app.img_pkg_default = ImageList_AddIcon(app.tree_icons, app_ico ? app_ico : LoadIconW(nullptr, IDI_APPLICATION));
        TreeView_SetImageList(tv, app.tree_icons, TVSIL_NORMAL);

        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD_CAT), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_PKG_BTN_ADD_CAT);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD_PKG), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_PKG_BTN_ADD_PKG);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_DELETE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_PKG_BTN_DEL);

        mk(p, hi, f, L"BUTTON", tr(IDS_GRP_IDENTITY), BS_GROUPBOX, 0, IDC_PKG_GRP_IDENT);
        mk(p, hi, f, L"STATIC", L"", SS_BITMAP | SS_CENTERIMAGE | WS_BORDER, 0, IDC_PKG_ICON_BOX);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_EXTRACT_ICON), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_PKG_BTN_EXTRACT_ICON);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_CLEAR), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_PKG_BTN_CLEAR_ICON);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_ID), SS_CENTERIMAGE, 0, IDC_PKG_LBL_ID);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_PKG_EDIT_ID);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_VERSION), SS_CENTERIMAGE, 0, IDC_PKG_LBL_VER);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_PKG_EDIT_VER);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_NAME), SS_CENTERIMAGE, 0, IDC_PKG_LBL_NAME);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_PKG_EDIT_NAME);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_CATEGORY), SS_CENTERIMAGE, 0, IDC_PKG_LBL_CAT);
        mk(p, hi, f, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_PKG_CMB_CAT);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_DESCRIPTION), 0, 0, IDC_PKG_LBL_DESC);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL,
           WS_EX_CLIENTEDGE, IDC_PKG_EDIT_DESC);

        HWND st = mk(p, hi, f, WC_TABCONTROLW, L"", WS_CLIPSIBLINGS | TCS_TABS, 0, IDC_PKG_SUBTAB);
        TCITEMW ti{};
        ti.mask = TCIF_TEXT;
        std::wstring s0 = tr(IDS_SUBTAB_BUILDS);
        std::wstring s1 = tr(IDS_SUBTAB_DEPS);
        std::wstring s2 = tr(IDS_SUBTAB_OCA);
        std::wstring s3 = tr(IDS_SUBTAB_SCREENSHOTS);
        ti.pszText = s0.data(); TabCtrl_InsertItem(st, 0, &ti);
        ti.pszText = s1.data(); TabCtrl_InsertItem(st, 1, &ti);
        ti.pszText = s2.data(); TabCtrl_InsertItem(st, 2, &ti);
        ti.pszText = s3.data(); TabCtrl_InsertItem(st, 3, &ti);

        mk(p, hi, f, L"BUTTON", tr(IDS_RAD_UNIVERSAL), WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON, 0, IDC_BLD_RAD_ANY);
        mk(p, hi, f, L"BUTTON", tr(IDS_RAD_MULTIARCH), WS_TABSTOP | BS_AUTORADIOBUTTON, 0, IDC_BLD_RAD_MULTI);
        mk(p, hi, f, L"BUTTON", L"x64", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_BLD_BTN_X64);
        mk(p, hi, f, L"BUTTON", L"x86", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_BLD_BTN_X86);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD_ARCH), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_BLD_BTN_ADD_ARCH);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REM_ARCH), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_BLD_BTN_REM_ARCH);

        mk(p, hi, f, L"STATIC", tr(IDS_DROP_HINT), SS_CENTERIMAGE | SS_SUNKEN | SS_NOPREFIX, 0, IDC_BLD_DROP_LBL);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_BROWSE_FILE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_BLD_BTN_BROWSE);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_URL), SS_CENTERIMAGE, 0, IDC_BLD_LBL_URL);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_BLD_EDIT_URL);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_FETCH_INSPECT), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_BLD_BTN_FETCH);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_SHA256), SS_CENTERIMAGE, 0, IDC_BLD_LBL_SHA);
        mk(p, hi, app.font_mono, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_BLD_EDIT_SHA);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_HASH_FILE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_BLD_BTN_HASH);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_TYPE), SS_CENTERIMAGE, 0, IDC_BLD_LBL_TYPE);
        HWND ctype = mk(p, hi, f, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_BLD_CMB_TYPE);
        SendMessageW(ctype, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"auto"));
        SendMessageW(ctype, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"exe"));
        SendMessageW(ctype, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"msi"));
        SendMessageW(ctype, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"zip"));
        mk(p, hi, app.font_bold, L"STATIC", L"", SS_CENTERIMAGE, 0, IDC_BLD_LBL_DETECTED);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_OPTIONS), SS_CENTERIMAGE, 0, IDC_BLD_LBL_OPTS);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_BLD_EDIT_OPTS);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_MIN_CPU), SS_CENTERIMAGE, 0, IDC_BLD_LBL_CPU);
        HWND ccpu = mk(p, hi, f, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, IDC_BLD_CMB_CPU);
        for (model::CpuLevel lv : kCpuLevels) {
            const std::wstring n = utf8_to_wide(model::cpu_to_display_string(lv));
            SendMessageW(ccpu, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n.c_str()));
        }

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_INSTALL_DIR), SS_CENTERIMAGE, 0, IDC_BLD_LBL_INSTDIR);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_BLD_EDIT_INSTDIR);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_DETECT_REG), SS_CENTERIMAGE, 0, IDC_BLD_LBL_DREG);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_BLD_EDIT_DREG);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_DETECT_FILE), SS_CENTERIMAGE, 0, IDC_BLD_LBL_DFILE);
        mk(p, hi, f, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_BLD_EDIT_DFILE);
        mk(p, hi, f, L"BUTTON", tr(IDS_CHK_REBOOT), WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_BLD_CHK_REBOOT);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_MIN_OCA), SS_CENTERIMAGE, 0, IDC_DEP_LBL_MIN_OCA);
        HWND cmoca = mk(p, hi, f, L"COMBOBOX", L"",
                        WS_TABSTOP | CBS_DROPDOWN | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL, 0,
                        IDC_DEP_CMB_MIN_OCA);
        SendMessageW(cmoca, CB_SETDROPPEDWIDTH, 280, 0);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_LATEST), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DEP_BTN_LATEST);
        {
            const fs::path cache_dir = oca_cache_dir();
            oca_releases::FetchOptions copts;
            copts.cache_only = true;
            const auto st = oca_releases::fetch_releases(oca_releases::Channel::Stable, cache_dir, copts);
            const auto cn = oca_releases::fetch_releases(oca_releases::Channel::Canary, cache_dir, copts);
            std::string dummy_latest;
            collect_oca_release_versions(st.releases, cn.releases, app.oca_versions, dummy_latest);
            populate_min_oca_combo(app);
            start_fetch_oca_versions(app, false, false);
        }

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_REQ_DEPS), 0, 0, IDC_DEP_LBL_REQ);
        mk(p, hi, f, L"LISTBOX", L"", WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
           WS_EX_CLIENTEDGE, IDC_DEP_LIST_REQ);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DEP_BTN_REQ_ADD);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REMOVE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DEP_BTN_REQ_REM);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_OPT_DEPS), 0, 0, IDC_DEP_LBL_OPT);
        mk(p, hi, f, L"LISTBOX", L"", WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
           WS_EX_CLIENTEDGE, IDC_DEP_LIST_OPT);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DEP_BTN_OPT_ADD);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REMOVE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DEP_BTN_OPT_REM);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_INST_SPOOF), SS_CENTERIMAGE, 0, IDC_OCA_LBL_ISPOOF);
        HWND cis = mk(p, hi, f, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL, 0, IDC_OCA_CMB_ISPOOF);
        mk(p, hi, f, L"STATIC", tr(IDS_LBL_RUN_SPOOF), SS_CENTERIMAGE, 0, IDC_OCA_LBL_RSPOOF);
        HWND crs = mk(p, hi, f, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL, 0, IDC_OCA_CMB_RSPOOF);
        for (const wchar_t* sp : kSpoofPresets) {
            SendMessageW(cis, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(sp));
            SendMessageW(crs, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(sp));
        }
        mk(p, hi, f, L"BUTTON", tr(IDS_CHK_WINED3D), WS_TABSTOP | BS_AUTOCHECKBOX, 0, IDC_OCA_CHK_WINED3D);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_LAYERS), 0, 0, IDC_OCA_LBL_LAYERS);
        mk(p, hi, f, L"LISTBOX", L"", WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
           WS_EX_CLIENTEDGE, IDC_OCA_LIST_LAYERS);
        HWND clayer = mk(p, hi, f, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL, 0, IDC_OCA_CMB_LAYER);
        for (const wchar_t* lp : kLayerPresets) {
            SendMessageW(clayer, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lp));
        }
        SendMessageW(clayer, CB_SETCURSEL, 0, 0);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD_INLINE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_OCA_BTN_LAYER_ADD);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REMOVE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_OCA_BTN_LAYER_REM);

        mk(p, hi, f, L"STATIC", tr(IDS_LBL_TARGETS), 0, 0, IDC_OCA_LBL_TARGETS);
        mk(p, hi, f, L"LISTBOX", L"", WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
           WS_EX_CLIENTEDGE, IDC_OCA_LIST_TARGETS);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_OCA_BTN_TGT_ADD);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_BROWSE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_OCA_BTN_TGT_BROWSE);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REMOVE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_OCA_BTN_TGT_REM);
        mk(p, hi, f, L"STATIC", tr(IDS_HINT_TARGETS), SS_NOPREFIX, 0, IDC_OCA_LBL_TGT_HINT);

        mk(p, hi, f, L"LISTBOX", L"", WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
           WS_EX_CLIENTEDGE, IDC_SS_LIST);
        mk(p, hi, f, L"STATIC", L"", SS_BITMAP | SS_CENTERIMAGE | WS_BORDER, 0, IDC_SS_PREVIEW);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD_FILE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SS_BTN_ADD_FILE);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_ADD_URL), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SS_BTN_ADD_URL);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_UP), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SS_BTN_UP);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_DOWN), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SS_BTN_DOWN);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REMOVE), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SS_BTN_REMOVE);
        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_VIEW_TOML), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_SS_BTN_TOML);

        mk(p, hi, f, L"BUTTON", tr(IDS_BTN_REVERT), WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_PKG_BTN_REVERT);
        mk(p, hi, app.font_bold, L"BUTTON", tr(IDS_BTN_SAVE_PKG), WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_PKG_BTN_SAVE);

        show_subtab_controls(app);
        set_editor_enabled(app, false);
    }

    void layout_packages_tab(RepoApp& app, int w, int h) {
        HWND p = app.page_packages;
        const int pad = 8;
        const int max_left = std::max(150, w - 380);
        const int left_w = std::clamp(app.settings.tree_width, 150, max_left);
        const int btn_y = h - 32;

        app.splitter_x = pad + left_w;
        app.splitter_top = pad;
        app.splitter_bot = std::max(pad + 40, btn_y - 4);

        MoveWindow(GetDlgItem(p, IDC_PKG_FILTER), pad, pad, left_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_TREE), pad, pad + 28, left_w, std::max(80, btn_y - (pad + 34)), TRUE);
        const int bw = std::max(44, (left_w - 8) / 3);
        MoveWindow(GetDlgItem(p, IDC_PKG_BTN_ADD_CAT), pad, btn_y, bw, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_BTN_ADD_PKG), pad + bw + 4, btn_y, bw, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_BTN_DEL), pad + (bw + 4) * 2, btn_y, std::max(40, left_w - (bw + 4) * 2), 24, TRUE);

        const int rx = pad * 2 + left_w;
        const int rw = std::max(260, w - rx - pad);
        const int ident_h = (h < 520) ? 132 : 148;
        MoveWindow(GetDlgItem(p, IDC_PKG_GRP_IDENT), rx, pad, rw, ident_h, TRUE);

        const int ix = rx + 10;
        const int iy = pad + 18;
        const int icon_area_w = (rw < 470) ? 142 : 176;
        const int ext_bw = (rw < 470) ? 88 : 108;
        const int clr_bw = icon_area_w - ext_bw - 4;
        MoveWindow(GetDlgItem(p, IDC_PKG_ICON_BOX), ix + (icon_area_w - 68) / 2, iy, 68, 68, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_BTN_EXTRACT_ICON), ix, iy + 74, ext_bw, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_BTN_CLEAR_ICON), ix + ext_bw + 4, iy + 74, clr_bw, 22, TRUE);

        const int fx = ix + icon_area_w + 10;
        const int fw = std::max(140, rw - icon_area_w - 30);
        const int lbl_w = 62;
        const int lbl2_w = 56;
        const int avail_cols = std::max(80, fw - lbl_w - lbl2_w - 14);
        const int col1_w = std::max(50, avail_cols * 56 / 100);
        const int col2_x = fx + lbl_w + col1_w + 8;
        const int col2_w = std::max(45, fw - (lbl_w + col1_w + 8 + lbl2_w));

        MoveWindow(GetDlgItem(p, IDC_PKG_LBL_ID), fx, iy, lbl_w - 4, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_EDIT_ID), fx + lbl_w, iy, col1_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_LBL_VER), col2_x, iy, lbl2_w - 4, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_EDIT_VER), col2_x + lbl2_w, iy, col2_w, 22, TRUE);

        MoveWindow(GetDlgItem(p, IDC_PKG_LBL_NAME), fx, iy + 26, lbl_w - 4, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_EDIT_NAME), fx + lbl_w, iy + 26, col1_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_LBL_CAT), col2_x, iy + 26, lbl2_w - 4, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_CMB_CAT), col2_x + lbl2_w, iy + 26, col2_w, 160, TRUE);

        const int desc_h = std::max(36, ident_h - 76);
        MoveWindow(GetDlgItem(p, IDC_PKG_LBL_DESC), fx, iy + 54, lbl_w - 4, 20, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_EDIT_DESC), fx + lbl_w, iy + 52, std::max(60, fw - lbl_w), desc_h, TRUE);

        const int st_y = pad + ident_h + 6;
        const int st_h = std::max(160, btn_y - st_y - 6);
        HWND st = GetDlgItem(p, IDC_PKG_SUBTAB);
        MoveWindow(st, rx, st_y, rw, st_h, TRUE);

        RECT srect{rx, st_y, rx + rw, st_y + st_h};
        TabCtrl_AdjustRect(st, FALSE, &srect);
        const int sx = srect.left + 8;
        const int sy = srect.top + 6;
        const int sw = std::max(220, static_cast<int>(srect.right - srect.left) - 16);
        const int sh = std::max(120, static_cast<int>(srect.bottom - srect.top) - 12);

        const int row_step = (sh < 265) ? 24 : 27;
        int y = sy;
        const int r1_w = (sw < 480) ? 104 : 126;
        const int r2_w = (sw < 480) ? 74 : 88;
        const int ab_w = (sw < 480) ? 44 : 52;
        const int add_w = (sw < 480) ? 68 : 82;
        MoveWindow(GetDlgItem(p, IDC_BLD_RAD_ANY), sx, y, r1_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_RAD_MULTI), sx + r1_w + 4, y, r2_w, 22, TRUE);
        int ax = sx + r1_w + r2_w + 10;
        MoveWindow(GetDlgItem(p, IDC_BLD_BTN_X64), ax, y - 1, ab_w, 23, TRUE); ax += ab_w + 4;
        MoveWindow(GetDlgItem(p, IDC_BLD_BTN_X86), ax, y - 1, ab_w, 23, TRUE); ax += ab_w + 6;
        MoveWindow(GetDlgItem(p, IDC_BLD_BTN_ADD_ARCH), ax, y - 1, add_w, 23, TRUE); ax += add_w + 4;
        MoveWindow(GetDlgItem(p, IDC_BLD_BTN_REM_ARCH), ax, y - 1, std::max(54, std::min(add_w, sx + sw - ax)), 23, TRUE);

        y += row_step;
        const int rbw = (sw < 480) ? 98 : 124;
        MoveWindow(GetDlgItem(p, IDC_BLD_DROP_LBL), sx, y, std::max(100, sw - rbw - 6), 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_BTN_BROWSE), sx + sw - rbw, y - 1, rbw, 23, TRUE);

        const int lw = (sw < 480) ? 84 : 102;
        const int ew = std::max(80, sw - lw - rbw - 10);

        y += row_step + 2;
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_URL), sx, y, lw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_EDIT_URL), sx + lw + 4, y, ew, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_BTN_FETCH), sx + sw - rbw, y - 1, rbw, 23, TRUE);

        y += row_step;
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_SHA), sx, y, lw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_EDIT_SHA), sx + lw + 4, y, ew, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_BTN_HASH), sx + sw - rbw, y - 1, rbw, 23, TRUE);

        y += row_step;
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_TYPE), sx, y, lw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_CMB_TYPE), sx + lw + 4, y, 86, 120, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_DETECTED), sx + lw + 96, y, std::max(40, sw - lw - 96), 21, TRUE);

        y += row_step;
        const int cpu_lbl_w = 58;
        const int cpu_cmb_w = (sw < 480) ? 96 : 118;
        const int half_w = std::max(60, sw - lw - cpu_lbl_w - cpu_cmb_w - 18);
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_OPTS), sx, y, lw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_EDIT_OPTS), sx + lw + 4, y, half_w, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_CPU), sx + lw + half_w + 10, y, cpu_lbl_w, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_CMB_CPU), sx + sw - cpu_cmb_w, y, cpu_cmb_w, 180, TRUE);

        y += row_step;
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_INSTDIR), sx, y, lw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_EDIT_INSTDIR), sx + lw + 4, y, std::max(80, sw - lw - 4), 21, TRUE);

        y += row_step;
        const int reb_w = (sw < 480) ? 132 : 162;
        const int dw = std::max(60, sw - lw - reb_w - 10);
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_DREG), sx, y, lw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_EDIT_DREG), sx + lw + 4, y, dw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_CHK_REBOOT), sx + sw - reb_w, y, reb_w, 21, TRUE);

        y += row_step;
        MoveWindow(GetDlgItem(p, IDC_BLD_LBL_DFILE), sx, y, lw, 21, TRUE);
        MoveWindow(GetDlgItem(p, IDC_BLD_EDIT_DFILE), sx + lw + 4, y, std::max(80, sw - lw - 4), 21, TRUE);

        MoveWindow(GetDlgItem(p, IDC_DEP_LBL_MIN_OCA), sx, sy, 126, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_CMB_MIN_OCA), sx + 130, sy, 200, 220, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_BTN_LATEST), sx + 336, sy - 1, 88, 24, TRUE);

        const int col_gap = 12;
        const int dep_col_w = std::max(100, (sw - col_gap) / 2);
        const int dep_list_y = sy + 52;
        const int dep_list_h = std::max(60, sh - 86);
        const int dep_btn_y = dep_list_y + dep_list_h + 6;
        MoveWindow(GetDlgItem(p, IDC_DEP_LBL_REQ), sx, sy + 32, dep_col_w, 18, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_LIST_REQ), sx, dep_list_y, dep_col_w, dep_list_h, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_BTN_REQ_ADD), sx, dep_btn_y, 88, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_BTN_REQ_REM), sx + 94, dep_btn_y, 76, 24, TRUE);

        const int rx_dep = sx + dep_col_w + col_gap;
        const int dep_col2_w = std::max(100, sw - dep_col_w - col_gap);
        MoveWindow(GetDlgItem(p, IDC_DEP_LBL_OPT), rx_dep, sy + 32, dep_col2_w, 18, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_LIST_OPT), rx_dep, dep_list_y, dep_col2_w, dep_list_h, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_BTN_OPT_ADD), rx_dep, dep_btn_y, 88, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_DEP_BTN_OPT_REM), rx_dep + 94, dep_btn_y, 76, 24, TRUE);

        const int sp_lbl_w = (sw < 480) ? 100 : 114;
        const int sp_cmb_w = std::min(148, std::max(84, (sw - sp_lbl_w * 2 - 20) / 2));
        MoveWindow(GetDlgItem(p, IDC_OCA_LBL_ISPOOF), sx, sy, sp_lbl_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_CMB_ISPOOF), sx + sp_lbl_w + 4, sy, sp_cmb_w, 200, TRUE);
        const int rsp_x = sx + sp_lbl_w + sp_cmb_w + 14;
        MoveWindow(GetDlgItem(p, IDC_OCA_LBL_RSPOOF), rsp_x, sy, sp_lbl_w, 22, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_CMB_RSPOOF), rsp_x + sp_lbl_w + 4, sy,
                   std::max(80, std::min(sp_cmb_w, sx + sw - (rsp_x + sp_lbl_w + 4))), 200, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_CHK_WINED3D), sx, sy + 28, 220, 22, TRUE);

        const int oca_top_y = sy + 56;
        const int oca_col1_w = std::max(150, (sw - col_gap) * 46 / 100);
        const int oca_col2_x = sx + oca_col1_w + col_gap;
        const int oca_col2_w = std::max(150, sw - oca_col1_w - col_gap);
        const int oca_list_h = std::max(54, sh - 126);
        const int oca_row_y = oca_top_y + 20 + oca_list_h + 6;

        MoveWindow(GetDlgItem(p, IDC_OCA_LBL_LAYERS), sx, oca_top_y, oca_col1_w, 18, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_LIST_LAYERS), sx, oca_top_y + 20, oca_col1_w, oca_list_h, TRUE);
        const int lbtn_w = 68;
        const int lrem_w = 66;
        const int lcmb_w = std::max(60, oca_col1_w - lbtn_w - lrem_w - 8);
        MoveWindow(GetDlgItem(p, IDC_OCA_CMB_LAYER), sx, oca_row_y, lcmb_w, 180, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_BTN_LAYER_ADD), sx + lcmb_w + 4, oca_row_y - 1, lbtn_w, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_BTN_LAYER_REM), sx + lcmb_w + lbtn_w + 8, oca_row_y - 1, lrem_w, 24, TRUE);

        MoveWindow(GetDlgItem(p, IDC_OCA_LBL_TARGETS), oca_col2_x, oca_top_y, oca_col2_w, 18, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_LIST_TARGETS), oca_col2_x, oca_top_y + 20, oca_col2_w, oca_list_h, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_BTN_TGT_ADD), oca_col2_x, oca_row_y - 1, 82, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_BTN_TGT_BROWSE), oca_col2_x + 86, oca_row_y - 1, 76, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_BTN_TGT_REM), oca_col2_x + 166, oca_row_y - 1, 72, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_OCA_LBL_TGT_HINT), sx, oca_row_y + 28, sw, 18, TRUE);

        const int ss_lw = std::max(120, sw * 50 / 100);
        const int ss_lh = std::max(80, sh - 32);
        MoveWindow(GetDlgItem(p, IDC_SS_LIST), sx, sy, ss_lw, ss_lh, TRUE);
        MoveWindow(GetDlgItem(p, IDC_SS_PREVIEW), sx + ss_lw + 8, sy, std::max(60, sw - ss_lw - 8), ss_lh, TRUE);
        const int sby = sy + ss_lh + 6;
        MoveWindow(GetDlgItem(p, IDC_SS_BTN_ADD_FILE), sx, sby, 76, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_SS_BTN_ADD_URL), sx + 80, sby, 74, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_SS_BTN_UP), sx + 158, sby, 42, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_SS_BTN_DOWN), sx + 204, sby, 48, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_SS_BTN_REMOVE), sx + 256, sby, 62, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_SS_BTN_TOML), sx + sw - 98, sby, 98, 24, TRUE);

        MoveWindow(GetDlgItem(p, IDC_PKG_BTN_REVERT), w - pad - 210, btn_y, 92, 24, TRUE);
        MoveWindow(GetDlgItem(p, IDC_PKG_BTN_SAVE), w - pad - 112, btn_y, 112, 24, TRUE);

        SetWindowPos(GetDlgItem(p, IDC_PKG_SUBTAB), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(GetDlgItem(p, IDC_PKG_GRP_IDENT), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    void refresh_packages_texts(RepoApp& app) {
        HWND p = app.page_packages;
        SendDlgItemMessageW(p, IDC_PKG_FILTER, 0x1501, TRUE, reinterpret_cast<LPARAM>(tr(IDS_PH_FILTER).c_str()));
        SetDlgItemTextW(p, IDC_PKG_BTN_ADD_CAT, tr(IDS_BTN_ADD_CAT).c_str());
        SetDlgItemTextW(p, IDC_PKG_BTN_ADD_PKG, tr(IDS_BTN_ADD_PKG).c_str());
        SetDlgItemTextW(p, IDC_PKG_BTN_DEL, tr(IDS_BTN_DELETE).c_str());
        SetDlgItemTextW(p, IDC_PKG_GRP_IDENT, tr(IDS_GRP_IDENTITY).c_str());
        SetDlgItemTextW(p, IDC_PKG_BTN_EXTRACT_ICON, tr(IDS_BTN_EXTRACT_ICON).c_str());
        SetDlgItemTextW(p, IDC_PKG_BTN_CLEAR_ICON, tr(IDS_BTN_CLEAR).c_str());
        SetDlgItemTextW(p, IDC_PKG_LBL_ID, tr(IDS_LBL_ID).c_str());
        SetDlgItemTextW(p, IDC_PKG_LBL_VER, tr(IDS_LBL_VERSION).c_str());
        SetDlgItemTextW(p, IDC_PKG_LBL_NAME, tr(IDS_LBL_NAME).c_str());
        SetDlgItemTextW(p, IDC_PKG_LBL_CAT, tr(IDS_LBL_CATEGORY).c_str());
        SetDlgItemTextW(p, IDC_PKG_LBL_DESC, tr(IDS_LBL_DESCRIPTION).c_str());

        HWND st = GetDlgItem(p, IDC_PKG_SUBTAB);
        TCITEMW ti{};
        ti.mask = TCIF_TEXT;
        std::wstring s0 = tr(IDS_SUBTAB_BUILDS);
        std::wstring s1 = tr(IDS_SUBTAB_DEPS);
        std::wstring s2 = tr(IDS_SUBTAB_OCA);
        std::wstring s3 = tr(IDS_SUBTAB_SCREENSHOTS);
        ti.pszText = s0.data(); TabCtrl_SetItem(st, 0, &ti);
        ti.pszText = s1.data(); TabCtrl_SetItem(st, 1, &ti);
        ti.pszText = s2.data(); TabCtrl_SetItem(st, 2, &ti);
        ti.pszText = s3.data(); TabCtrl_SetItem(st, 3, &ti);

        SetDlgItemTextW(p, IDC_BLD_RAD_ANY, tr(IDS_RAD_UNIVERSAL).c_str());
        SetDlgItemTextW(p, IDC_BLD_RAD_MULTI, tr(IDS_RAD_MULTIARCH).c_str());
        SetDlgItemTextW(p, IDC_BLD_BTN_ADD_ARCH, tr(IDS_BTN_ADD_ARCH).c_str());
        SetDlgItemTextW(p, IDC_BLD_BTN_REM_ARCH, tr(IDS_BTN_REM_ARCH).c_str());
        update_drop_bar_text(app);
        SetDlgItemTextW(p, IDC_BLD_BTN_BROWSE, tr(IDS_BTN_BROWSE_FILE).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_URL, tr(IDS_LBL_URL).c_str());
        SetDlgItemTextW(p, IDC_BLD_BTN_FETCH, (app.fetch_running.load() ? tr(IDS_BTN_CANCEL) : tr(IDS_BTN_FETCH_INSPECT)).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_SHA, tr(IDS_LBL_SHA256).c_str());
        SetDlgItemTextW(p, IDC_BLD_BTN_HASH, tr(IDS_BTN_HASH_FILE).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_TYPE, tr(IDS_LBL_TYPE).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_OPTS, tr(IDS_LBL_OPTIONS).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_CPU, tr(IDS_LBL_MIN_CPU).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_INSTDIR, tr(IDS_LBL_INSTALL_DIR).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_DREG, tr(IDS_LBL_DETECT_REG).c_str());
        SetDlgItemTextW(p, IDC_BLD_LBL_DFILE, tr(IDS_LBL_DETECT_FILE).c_str());
        SetDlgItemTextW(p, IDC_BLD_CHK_REBOOT, tr(IDS_CHK_REBOOT).c_str());

        SetDlgItemTextW(p, IDC_DEP_LBL_MIN_OCA, tr(IDS_LBL_MIN_OCA).c_str());
        SetDlgItemTextW(p, IDC_DEP_BTN_LATEST, tr(IDS_BTN_LATEST).c_str());
        SetDlgItemTextW(p, IDC_DEP_LBL_REQ, tr(IDS_LBL_REQ_DEPS).c_str());
        SetDlgItemTextW(p, IDC_DEP_BTN_REQ_ADD, tr(IDS_BTN_ADD).c_str());
        SetDlgItemTextW(p, IDC_DEP_BTN_REQ_REM, tr(IDS_BTN_REMOVE).c_str());
        SetDlgItemTextW(p, IDC_DEP_LBL_OPT, tr(IDS_LBL_OPT_DEPS).c_str());
        SetDlgItemTextW(p, IDC_DEP_BTN_OPT_ADD, tr(IDS_BTN_ADD).c_str());
        SetDlgItemTextW(p, IDC_DEP_BTN_OPT_REM, tr(IDS_BTN_REMOVE).c_str());

        SetDlgItemTextW(p, IDC_OCA_LBL_ISPOOF, tr(IDS_LBL_INST_SPOOF).c_str());
        SetDlgItemTextW(p, IDC_OCA_LBL_RSPOOF, tr(IDS_LBL_RUN_SPOOF).c_str());
        SetDlgItemTextW(p, IDC_OCA_CHK_WINED3D, tr(IDS_CHK_WINED3D).c_str());
        SetDlgItemTextW(p, IDC_OCA_LBL_LAYERS, tr(IDS_LBL_LAYERS).c_str());
        SetDlgItemTextW(p, IDC_OCA_BTN_LAYER_ADD, tr(IDS_BTN_ADD_INLINE).c_str());
        SetDlgItemTextW(p, IDC_OCA_BTN_LAYER_REM, tr(IDS_BTN_REMOVE).c_str());
        SetDlgItemTextW(p, IDC_OCA_LBL_TARGETS, tr(IDS_LBL_TARGETS).c_str());
        SetDlgItemTextW(p, IDC_OCA_BTN_TGT_ADD, tr(IDS_BTN_ADD).c_str());
        SetDlgItemTextW(p, IDC_OCA_BTN_TGT_BROWSE, tr(IDS_BTN_BROWSE).c_str());
        SetDlgItemTextW(p, IDC_OCA_BTN_TGT_REM, tr(IDS_BTN_REMOVE).c_str());
        SetDlgItemTextW(p, IDC_OCA_LBL_TGT_HINT, tr(IDS_HINT_TARGETS).c_str());

        SetDlgItemTextW(p, IDC_SS_BTN_ADD_FILE, tr(IDS_BTN_ADD_FILE).c_str());
        SetDlgItemTextW(p, IDC_SS_BTN_ADD_URL, tr(IDS_BTN_ADD_URL).c_str());
        SetDlgItemTextW(p, IDC_SS_BTN_UP, tr(IDS_BTN_UP).c_str());
        SetDlgItemTextW(p, IDC_SS_BTN_DOWN, tr(IDS_BTN_DOWN).c_str());
        SetDlgItemTextW(p, IDC_SS_BTN_REMOVE, tr(IDS_BTN_REMOVE).c_str());
        SetDlgItemTextW(p, IDC_SS_BTN_TOML, tr(IDS_BTN_VIEW_TOML).c_str());
        SetDlgItemTextW(p, IDC_PKG_BTN_REVERT, tr(IDS_BTN_REVERT).c_str());
        SetDlgItemTextW(p, IDC_PKG_BTN_SAVE, tr(IDS_BTN_SAVE_PKG).c_str());
    }

    void pull_ui_into_edit_pkg(RepoApp& app) {
        if (!app.has_edit_pkg) return;
        HWND p = app.page_packages;
        app.edit_pkg.id = trim_copy(get_edit_utf8(p, IDC_PKG_EDIT_ID));
        app.edit_pkg.version = trim_copy(get_edit_utf8(p, IDC_PKG_EDIT_VER));
        app.edit_pkg.name = trim_copy(get_edit_utf8(p, IDC_PKG_EDIT_NAME));
        app.edit_pkg.description = trim_copy(get_edit_utf8(p, IDC_PKG_EDIT_DESC));
        app.edit_pkg.reboot = (IsDlgButtonChecked(p, IDC_BLD_CHK_REBOOT) == BST_CHECKED);
        app.edit_pkg.requires_sys.min_oca = strip_oca_channel_suffix(get_edit_utf8(p, IDC_DEP_CMB_MIN_OCA));
        app.edit_pkg.oca.installer_spoof = trim_copy(get_edit_utf8(p, IDC_OCA_CMB_ISPOOF));
        app.edit_pkg.oca.spoof = trim_copy(get_edit_utf8(p, IDC_OCA_CMB_RSPOOF));
        app.edit_pkg.oca.wined3d = (IsDlgButtonChecked(p, IDC_OCA_CHK_WINED3D) == BST_CHECKED);

        const int ti = static_cast<int>(SendDlgItemMessageW(p, IDC_BLD_CMB_TYPE, CB_GETCURSEL, 0, 0));
        const int ci = static_cast<int>(SendDlgItemMessageW(p, IDC_BLD_CMB_CPU, CB_GETCURSEL, 0, 0));
        const model::PackageType ptype =
            (ti >= 0 && static_cast<size_t>(ti) < std::size(kPkgTypes)) ? kPkgTypes[ti] : model::PackageType::Auto;
        const model::CpuLevel mcpu =
            (ci >= 0 && static_cast<size_t>(ci) < std::size(kCpuLevels)) ? kCpuLevels[ci] : model::CpuLevel::Auto;

        if (app.edit_pkg.has_arch_variants()) {
            auto& slot = (app.active_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
            if (!slot) slot.emplace();
            slot->url = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_URL));
            slot->sha256 = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_SHA));
            slot->type = ptype;
            slot->options = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_OPTS));
            slot->min_cpu = mcpu;
            slot->install_dir = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_INSTDIR));
            slot->detect_reg = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_DREG));
            slot->detect_file = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_DFILE));
        } else {
            app.edit_pkg.url = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_URL));
            app.edit_pkg.sha256 = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_SHA));
            app.edit_pkg.type = ptype;
            app.edit_pkg.options = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_OPTS));
            app.edit_pkg.requires_sys.min_cpu = mcpu;
            app.edit_pkg.install_dir = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_INSTDIR));
            app.edit_pkg.detect_reg = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_DREG));
            app.edit_pkg.detect_file = trim_copy(get_edit_utf8(p, IDC_BLD_EDIT_DFILE));
        }
    }

    void refresh_packages_tree(RepoApp& app) {
        HWND tv = GetDlgItem(app.page_packages, IDC_PKG_TREE);
        app.syncing_ui = true;
        TreeView_DeleteAllItems(tv);

        if (!app.repo_loaded) {
            app.syncing_ui = false;
            push_edit_pkg_to_ui(app);
            return;
        }

        const std::string flt = utils::lower_copy(trim_copy(get_edit_utf8(app.page_packages, IDC_PKG_FILTER)));
        app.last_filter_text = gui::win32::get_window_text(GetDlgItem(app.page_packages, IDC_PKG_FILTER));

        std::wstring root_lbl = utf8_to_wide(app.index.name + " (rev " + std::to_string(app.index.revision) + ")");
        TVINSERTSTRUCTW tvi{};
        tvi.hParent = TVI_ROOT;
        tvi.hInsertAfter = TVI_LAST;
        tvi.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM;
        tvi.item.pszText = root_lbl.data();
        tvi.item.iImage = app.img_folder;
        tvi.item.iSelectedImage = app.img_folder;
        tvi.item.lParam = kTvRoot;
        HTREEITEM hroot = TreeView_InsertItem(tv, &tvi);

        HTREEITEM to_select = nullptr;
        HTREEITEM first_pkg = nullptr;
        std::string first_cat_id, first_pkg_id;

        for (size_t ci = 0; ci < app.categories.size(); ++ci) {
            const auto& cat = app.categories[ci];
            std::wstring clbl = utf8_to_wide(cat.name + " (" + std::to_string(cat.packages.size()) + ")");
            tvi.hParent = hroot;
            tvi.item.pszText = clbl.data();
            tvi.item.iImage = app.img_folder;
            tvi.item.iSelectedImage = app.img_folder;
            tvi.item.lParam = make_tv_cat(ci);
            HTREEITEM hcat = TreeView_InsertItem(tv, &tvi);

            for (size_t pi = 0; pi < cat.packages.size(); ++pi) {
                const auto& pkg = cat.packages[pi];
                if (!flt.empty()) {
                    const std::string hay = utils::lower_copy(pkg.id + " " + pkg.name + " " + pkg.description);
                    if (hay.find(flt) == std::string::npos) continue;
                }

                int icon_idx = app.img_pkg_default;
                if (!pkg.icon.empty()) {
                    const auto ip_opt = utils::safe_join_under(app.repo_dir, pkg.icon);
                    std::error_code ec;
                    if (ip_opt && fs::exists(*ip_opt, ec)) {
                        const auto mt = fs::last_write_time(*ip_opt, ec);
                        const std::string ckey =
                            pkg.icon + "|" + std::to_string(ec ? 0 : mt.time_since_epoch().count());
                        if (const auto cit = app.tree_icon_cache.find(ckey); cit != app.tree_icon_cache.end()) {
                            icon_idx = cit->second;
                        } else {
                            icon_extract::RgbaBitmap bmp;
                            if (icon_extract::decode_image_file_rgba(*ip_opt, bmp)) {
                                HICON hi = create_hicon_from_rgba(bmp, 16);
                                if (hi) {
                                    icon_idx = ImageList_AddIcon(app.tree_icons, hi);
                                    DestroyIcon(hi);
                                    app.tree_icon_cache[ckey] = icon_idx;
                                }
                            }
                        }
                    }
                }

                std::string plbl_u8 = pkg.name.empty() ? pkg.id : pkg.name;
                if (!pkg.version.empty()) plbl_u8 += " (" + pkg.version + ")";
                std::wstring plbl = utf8_to_wide(plbl_u8);
                tvi.hParent = hcat;
                tvi.item.pszText = plbl.data();
                tvi.item.iImage = icon_idx;
                tvi.item.iSelectedImage = icon_idx;
                tvi.item.lParam = encode_tv_pkg_exact(ci, pi);
                HTREEITEM hpkg = TreeView_InsertItem(tv, &tvi);
                if (!first_pkg) {
                    first_pkg = hpkg;
                    first_cat_id = cat.id;
                    first_pkg_id = pkg.id;
                }
                if (cat.id == app.sel_cat_id && pkg.id == app.sel_pkg_id) {
                    to_select = hpkg;
                }
            }
            TreeView_Expand(tv, hcat, TVE_EXPAND);
        }
        TreeView_Expand(tv, hroot, TVE_EXPAND);

        if (to_select) {
            TreeView_SelectItem(tv, to_select);
            app.syncing_ui = false;
        } else if (first_pkg) {
            app.sel_cat_id = first_cat_id;
            app.sel_pkg_id = first_pkg_id;
            TreeView_SelectItem(tv, first_pkg);
            app.syncing_ui = false;
            load_package_into_editor(app, first_cat_id, first_pkg_id);
        } else {
            app.syncing_ui = false;
            app.has_edit_pkg = false;
            push_edit_pkg_to_ui(app);
        }
    }

    void load_package_into_editor(RepoApp& app, const std::string& cat_id, const std::string& pkg_id) {
        const auto* pkg = app.find_package(cat_id, pkg_id);
        if (!pkg) {
            app.has_edit_pkg = false;
            app.pkg_dirty = false;
            push_edit_pkg_to_ui(app);
            app.update_title();
            return;
        }
        app.sel_cat_id = cat_id;
        app.sel_pkg_id = pkg_id;
        app.edit_orig_cat = cat_id;
        app.edit_orig_id = pkg_id;
        app.edit_pkg = *pkg;
        app.has_edit_pkg = true;
        app.pkg_dirty = false;
        app.detected_inst_text.clear();
        app.loaded_source_text.clear();
        push_edit_pkg_to_ui(app);
        app.update_title();
    }

    bool maybe_confirm_unsaved_pkg(RepoApp& app) {
        if (!app.pkg_dirty || !app.has_edit_pkg) return true;
        const std::wstring msg = tr_fmt(IDS_MSG_UNSAVED, {utf8_to_wide(app.edit_pkg.id)});
        const int r = MessageBoxW(app.hwnd, msg.c_str(), tr(IDS_APP_TITLE).c_str(), MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return false;
        if (r == IDYES) return save_current_package(app);
        app.pkg_dirty = false;
        app.update_title();
        return true;
    }

    bool save_current_package(RepoApp& app) {
        if (!app.repo_loaded || !app.has_edit_pkg) return false;
        pull_ui_into_edit_pkg(app);
        if (!is_valid_id(app.edit_pkg.id)) {
            MessageBoxW(app.hwnd, tr(IDS_MSG_INVALID_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
            return false;
        }

        HWND cmb_cat = GetDlgItem(app.page_packages, IDC_PKG_CMB_CAT);
        const int ci = static_cast<int>(SendMessageW(cmb_cat, CB_GETCURSEL, 0, 0));
        if (ci < 0 || static_cast<size_t>(ci) >= app.categories.size()) return false;
        const std::string target_cat_id = app.categories[static_cast<size_t>(ci)].id;

        const bool moved_cat = (!app.edit_orig_cat.empty() && app.edit_orig_cat != target_cat_id);
        const bool renamed_id = (!app.edit_orig_id.empty() && app.edit_orig_id != app.edit_pkg.id);

        if (moved_cat || renamed_id) {
            if (app.find_package(target_cat_id, app.edit_pkg.id)) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_DUP_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
                return false;
            }
        }

        if (moved_cat) {
            const int old_ci = app.find_category_index(app.edit_orig_cat);
            if (old_ci >= 0) {
                auto& old_pkgs = app.categories[static_cast<size_t>(old_ci)].packages;
                old_pkgs.erase(std::remove_if(old_pkgs.begin(), old_pkgs.end(),
                                              [&](const model::Package& p) { return p.id == app.edit_orig_id; }),
                               old_pkgs.end());
                app.save_category_and_reindex(static_cast<size_t>(old_ci));
            }
            app.categories[static_cast<size_t>(ci)].packages.push_back(app.edit_pkg);
        } else {
            auto& pkgs = app.categories[static_cast<size_t>(ci)].packages;
            bool updated = false;
            for (auto& p : pkgs) {
                if (p.id == app.edit_orig_id) {
                    p = app.edit_pkg;
                    updated = true;
                    break;
                }
            }
            if (!updated) pkgs.push_back(app.edit_pkg);
        }

        app.save_category_and_reindex(static_cast<size_t>(ci));
        app.sel_cat_id = target_cat_id;
        app.sel_pkg_id = app.edit_pkg.id;
        app.edit_orig_cat = target_cat_id;
        app.edit_orig_id = app.edit_pkg.id;
        app.pkg_dirty = false;

        refresh_packages_tree(app);
        if (app.active_tab == 2) refresh_repository_view(app);
        app.update_title();
        app.update_status_bar(tr_fmt(IDS_SB_SAVED_PKG, {utf8_to_wide(app.edit_pkg.id), std::to_wstring(app.index.revision)}));
        return true;
    }

    void apply_local_file_to_editor(RepoApp& app, const fs::path& file, bool icon_only) {
        std::error_code exist_ec;
        if (!app.repo_loaded || !app.has_edit_pkg || !fs::exists(file, exist_ec)) return;
        pull_ui_into_edit_pkg(app);

        const std::string raw_pid = app.edit_pkg.id.empty() ? file.stem().string() : app.edit_pkg.id;
        const std::string pid = is_valid_id(raw_pid) ? raw_pid : std::string("pkg");
        auto do_icon = [&]() -> bool {
            const fs::path out_png = app.repo_dir / "icons" / (pid + ".png");
            icon_extract::ExtractOptions opts;
            opts.hint_name = pid;
            opts.target_size = 64;
            if (icon_extract::extract_to_png(file, out_png, opts)) {
                app.edit_pkg.icon = "icons/" + pid + ".png";
                update_icon_preview(app);
                return true;
            }
            return false;
        };

        if (icon_only) {
            if (do_icon()) {
                mark_dirty(app);
                app.update_status_bar(tr_fmt(IDS_SB_ICON_SAVED, {utf8_to_wide(app.edit_pkg.icon)}));
            } else {
                MessageBoxW(app.hwnd, tr(IDS_MSG_ICON_FAIL).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
            }
            return;
        }

        const std::string sha = fs::is_regular_file(file, exist_ec) ? net::sha256_file(file) : std::string{};
        const auto rep = inspect::inspect_path(file);
        const auto inst = rep.installer_type;

        model::PackageType detected_type = model::PackageType::Auto;
        if (inst == pe::InstallerType::ZIP) detected_type = model::PackageType::Zip;
        else if (inst == pe::InstallerType::MSI) detected_type = model::PackageType::Msi;
        else if (inst != pe::InstallerType::UNKNOWN) detected_type = model::PackageType::Exe;

        if (app.edit_pkg.has_arch_variants()) {
            auto& slot = (app.active_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
            if (!slot) slot.emplace();
            if (!sha.empty()) slot->sha256 = sha;
            if (detected_type != model::PackageType::Auto) slot->type = detected_type;
            if (rep.valid_pe && rep.mandatory_cpu != model::CpuLevel::Auto) slot->min_cpu = rep.mandatory_cpu;
            append_suggested_deps(slot->deps, rep.suggested_deps);
        } else {
            if (!sha.empty()) app.edit_pkg.sha256 = sha;
            if (detected_type != model::PackageType::Auto) app.edit_pkg.type = detected_type;
            if (rep.valid_pe && rep.mandatory_cpu != model::CpuLevel::Auto) {
                app.edit_pkg.requires_sys.min_cpu = rep.mandatory_cpu;
            }
            append_suggested_deps(app.edit_pkg.deps, rep.suggested_deps);
        }

        if (inst != pe::InstallerType::UNKNOWN) {
            std::string d(pe::installer_type_to_string(inst));
            const std::string sa = pe::get_silent_args(inst);
            if (!sa.empty()) d += " (auto: " + sa + ")";
            app.detected_inst_text = tr_fmt(IDS_DETECTED_FMT, {utf8_to_wide(d)});
        } else {
            app.detected_inst_text.clear();
        }

        if (app.settings.auto_extract_icon && app.edit_pkg.icon.empty()) {
            do_icon();
        }

        std::error_code sz_ec;
        const int64_t fsz = fs::is_regular_file(file, sz_ec) ? static_cast<int64_t>(fs::file_size(file, sz_ec)) : -1;
        app.loaded_source_text = tr_fmt(IDS_LOADED_FILE_FMT, {file.filename().wstring(), format_bytes_human(fsz)});

        push_active_build_to_ui(app);
        mark_dirty(app);
        app.update_status_bar(tr_fmt(IDS_SB_INSPECTED, {file.filename().wstring()}));
    }

    void apply_inspector_to_package(RepoApp& app, const InspectResultMsg& res) {
        if (!app.repo_loaded) return;
        if (app.categories.empty()) {
            model::Category c;
            c.id = "tools";
            c.name = "Tools";
            c.updated_at = utils::utc_now_iso8601();
            app.categories.push_back(c);
            app.index.categories.push_back(model::CategoryRef{"tools", "tools.toml", "", c.updated_at});
            app.save_category_and_reindex(0);
        }
        if (!app.has_edit_pkg) {
            std::string stem = res.path.stem().string();
            std::string clean_id;
            for (char ch : stem) {
                if (std::isalnum(static_cast<unsigned char>(ch))) {
                    clean_id.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                } else if (ch == '-' || ch == '_') {
                    clean_id.push_back(ch);
                }
            }
            if (clean_id.empty()) clean_id = "app";
            model::Package p;
            p.id = clean_id;
            p.name = stem;
            p.version = "1.0";
            app.sel_cat_id = app.categories[0].id;
            app.sel_pkg_id = p.id;
            app.edit_orig_cat = app.sel_cat_id;
            app.edit_orig_id.clear();
            app.edit_pkg = std::move(p);
            app.has_edit_pkg = true;
            push_edit_pkg_to_ui(app);
        }
        pull_ui_into_edit_pkg(app);

        const auto inst = res.report.installer_type;
        model::PackageType detected_type = model::PackageType::Auto;
        if (inst == pe::InstallerType::ZIP) detected_type = model::PackageType::Zip;
        else if (inst == pe::InstallerType::MSI) detected_type = model::PackageType::Msi;
        else if (inst != pe::InstallerType::UNKNOWN) detected_type = model::PackageType::Exe;

        if (app.edit_pkg.has_arch_variants()) {
            auto& slot = (app.active_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
            if (!slot) slot.emplace();
            if (!res.sha256.empty()) slot->sha256 = res.sha256;
            if (detected_type != model::PackageType::Auto) slot->type = detected_type;
            if (res.report.valid_pe && res.report.mandatory_cpu != model::CpuLevel::Auto) {
                slot->min_cpu = res.report.mandatory_cpu;
            }
            append_suggested_deps(slot->deps, res.report.suggested_deps);
        } else {
            if (!res.sha256.empty()) app.edit_pkg.sha256 = res.sha256;
            if (detected_type != model::PackageType::Auto) app.edit_pkg.type = detected_type;
            if (res.report.valid_pe && res.report.mandatory_cpu != model::CpuLevel::Auto) {
                app.edit_pkg.requires_sys.min_cpu = res.report.mandatory_cpu;
            }
            append_suggested_deps(app.edit_pkg.deps, res.report.suggested_deps);
        }

        if (inst != pe::InstallerType::UNKNOWN) {
            std::string d(pe::installer_type_to_string(inst));
            const std::string sa = pe::get_silent_args(inst);
            if (!sa.empty()) d += " (auto: " + sa + ")";
            app.detected_inst_text = tr_fmt(IDS_DETECTED_FMT, {utf8_to_wide(d)});
        } else {
            app.detected_inst_text.clear();
        }

        if (res.has_icon && app.settings.auto_extract_icon && app.edit_pkg.icon.empty()) {
            const std::string pid = is_valid_id(app.edit_pkg.id) ? app.edit_pkg.id : std::string("pkg");
            const fs::path out_png = app.repo_dir / "icons" / (pid + ".png");
            if (icon_extract::save_rgba_png(res.icon, out_png)) {
                app.edit_pkg.icon = "icons/" + pid + ".png";
                update_icon_preview(app);
            }
        }

        std::error_code sz_ec;
        const int64_t fsz =
            fs::is_regular_file(res.path, sz_ec) ? static_cast<int64_t>(fs::file_size(res.path, sz_ec)) : -1;
        app.loaded_source_text = tr_fmt(IDS_LOADED_FILE_FMT, {res.path.filename().wstring(), format_bytes_human(fsz)});

        push_active_build_to_ui(app);
        mark_dirty(app);
        app.update_status_bar(tr_fmt(IDS_SB_INSPECTED, {res.path.filename().wstring()}));
    }

    void start_fetch_url(RepoApp& app) {
        if (!app.repo_loaded || !app.has_edit_pkg) return;
        if (app.fetch_running.load()) {
            app.fetch_cancel.store(true);
            return;
        }
        pull_ui_into_edit_pkg(app);
        const std::string url = trim_copy(get_edit_utf8(app.page_packages, IDC_BLD_EDIT_URL));
        if (url.empty()) return;

        if (app.fetch_thread.joinable()) app.fetch_thread.join();
        app.fetch_cancel.store(false);
        app.fetch_running.store(true);
        const uint64_t gen = ++app.fetch_gen;
        SetDlgItemTextW(app.page_packages, IDC_BLD_BTN_FETCH, tr(IDS_BTN_CANCEL).c_str());

        HWND main_hwnd = app.hwnd;
        const std::string hint = app.edit_pkg.id;
        const std::string t_cat = app.sel_cat_id;
        const std::string t_pkg = app.sel_pkg_id;
        const model::Arch t_arch = app.active_arch;
        app.fetch_thread = std::thread([main_hwnd, url, hint, gen, t_cat, t_pkg, t_arch, &app]() {
            wchar_t tmp_dir[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tmp_dir);
            std::string fname = "payload.bin";
            const size_t sl = url.find_last_of("/\\");
            if (sl != std::string::npos && sl + 1 < url.size()) {
                std::string cand = url.substr(sl + 1);
                const size_t q = cand.find_first_of("?#");
                if (q != std::string::npos) cand.resize(q);
                if (utils::is_safe_id(cand) && cand.size() < 120) fname = cand;
            }
            const fs::path tmp_file = fs::path(tmp_dir) / ("ocapps_repo_fetch_" + std::to_string(gen) + "_" + fname);

            net::DownloadOptions dopts;
            dopts.cancel = &app.fetch_cancel;
            dopts.on_progress = [main_hwnd, gen](uint64_t done, uint64_t total) {
                const int pct = (total > 0) ? static_cast<int>(std::min<uint64_t>(100, (done * 100u) / total)) : 0;
                PostMessageW(main_hwnd, WM_APP_FETCH_PROGRESS, static_cast<WPARAM>(pct), static_cast<LPARAM>(gen));
            };

            auto* msg = new FetchResultMsg();
            msg->gen = gen;
            msg->target_cat = t_cat;
            msg->target_pkg = t_pkg;
            msg->target_arch = t_arch;
            msg->url = url;
            msg->filename = fname;
            const auto dr = net::download_file(url, tmp_file, dopts);
            if (!dr.ok) {
                msg->ok = false;
                msg->cancelled = dr.cancelled;
                msg->error = dr.error;
            } else {
                msg->ok = true;
                std::error_code fsz_ec;
                const auto fsz = fs::file_size(tmp_file, fsz_ec);
                msg->file_size = fsz_ec ? -1 : static_cast<int64_t>(fsz);
                msg->sha256 = net::sha256_file(tmp_file);
                msg->report = inspect::inspect_path(tmp_file);
                msg->installer_type = msg->report.installer_type;
                icon_extract::ExtractOptions iopts;
                iopts.hint_name = hint;
                iopts.target_size = 64;
                msg->has_icon = icon_extract::extract_to_rgba(tmp_file, msg->icon, iopts);
            }
            std::error_code ec;
            fs::remove(tmp_file, ec);
            PostMessageW(main_hwnd, WM_APP_FETCH_DONE, 0, reinterpret_cast<LPARAM>(msg));
        });
    }

    void handle_packages_async(RepoApp& app, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_APP_FETCH_PROGRESS) {
            if (static_cast<uint64_t>(lp) != app.fetch_gen) return;
            const int pct = static_cast<int>(wp);
            app.update_status_bar(tr_fmt(IDS_SB_FETCHING, {utf8_to_wide(app.edit_pkg.id), std::to_wstring(pct)}));
            return;
        }
        if (msg == WM_APP_FETCH_DONE) {
            std::unique_ptr<FetchResultMsg> res(reinterpret_cast<FetchResultMsg*>(lp));
            if (res->gen != app.fetch_gen) return;
            if (app.fetch_thread.joinable()) app.fetch_thread.join();
            app.fetch_running.store(false);
            SetDlgItemTextW(app.page_packages, IDC_BLD_BTN_FETCH, tr(IDS_BTN_FETCH_INSPECT).c_str());

            if (!res->ok) {
                app.update_status_bar(tr_fmt(IDS_SB_FETCH_FAIL, {utf8_to_wide(res->error)}));
                return;
            }
            if (!app.has_edit_pkg || app.sel_cat_id != res->target_cat || app.sel_pkg_id != res->target_pkg) {
                return;
            }

            pull_ui_into_edit_pkg(app);
            model::PackageType ptype = model::PackageType::Auto;
            if (res->installer_type == pe::InstallerType::ZIP) ptype = model::PackageType::Zip;
            else if (res->installer_type == pe::InstallerType::MSI) ptype = model::PackageType::Msi;
            else if (res->installer_type != pe::InstallerType::UNKNOWN) ptype = model::PackageType::Exe;

            if (app.edit_pkg.has_arch_variants()) {
                auto& slot = (res->target_arch == model::Arch::X64) ? app.edit_pkg.arch_x64 : app.edit_pkg.arch_x86;
                if (!slot) slot.emplace();
                slot->sha256 = res->sha256;
                if (ptype != model::PackageType::Auto) slot->type = ptype;
                if (res->report.valid_pe && res->report.mandatory_cpu != model::CpuLevel::Auto) {
                    slot->min_cpu = res->report.mandatory_cpu;
                }
                append_suggested_deps(slot->deps, res->report.suggested_deps);
            } else {
                app.edit_pkg.sha256 = res->sha256;
                if (ptype != model::PackageType::Auto) app.edit_pkg.type = ptype;
                if (res->report.valid_pe && res->report.mandatory_cpu != model::CpuLevel::Auto) {
                    app.edit_pkg.requires_sys.min_cpu = res->report.mandatory_cpu;
                }
                append_suggested_deps(app.edit_pkg.deps, res->report.suggested_deps);
            }

            if (res->installer_type != pe::InstallerType::UNKNOWN) {
                std::string d(pe::installer_type_to_string(res->installer_type));
                const std::string sa = pe::get_silent_args(res->installer_type);
                if (!sa.empty()) d += " (auto: " + sa + ")";
                app.detected_inst_text = tr_fmt(IDS_DETECTED_FMT, {utf8_to_wide(d)});
            }

            if (res->has_icon && app.settings.auto_extract_icon && app.edit_pkg.icon.empty() && app.repo_loaded) {
                const std::string pid = is_valid_id(app.edit_pkg.id) ? app.edit_pkg.id : std::string("pkg");
                const fs::path out_png = app.repo_dir / "icons" / (pid + ".png");
                if (icon_extract::save_rgba_png(res->icon, out_png)) {
                    app.edit_pkg.icon = "icons/" + pid + ".png";
                    update_icon_preview(app);
                }
            }

            if (!app.edit_pkg.has_arch_variants() || app.active_arch == res->target_arch) {
                app.loaded_source_text =
                    tr_fmt(IDS_FETCHED_FILE_FMT, {utf8_to_wide(res->filename), format_bytes_human(res->file_size)});
                push_active_build_to_ui(app);
            }
            mark_dirty(app);
            app.update_status_bar(tr_fmt(IDS_SB_FETCH_OK, {utf8_to_wide(app.edit_pkg.id)}));
            return;
        }
        if (msg == WM_APP_OCA_LATEST_DONE) {
            std::unique_ptr<OcaLatestMsg> res(reinterpret_cast<OcaLatestMsg*>(lp));
            if (res->gen != app.oca_latest_gen) return;
            if (app.oca_latest_thread.joinable()) app.oca_latest_thread.join();
            app.oca_latest_running.store(false);
            const bool want_select = res->select_latest || app.oca_select_latest_pending;
            const std::string tgt_cat = res->select_latest ? res->target_cat : app.oca_pending_cat;
            const std::string tgt_pkg = res->select_latest ? res->target_pkg : app.oca_pending_pkg;
            app.oca_select_latest_pending = false;
            EnableWindow(GetDlgItem(app.page_packages, IDC_DEP_BTN_LATEST), TRUE);
            if (!res->ok) {
                if (want_select) app.update_status_bar(tr(IDS_SB_OCA_LATEST_FAIL));
                return;
            }
            app.oca_versions = std::move(res->versions);
            populate_min_oca_combo(app);
            if (want_select && !res->latest_stable.empty()) {
                if (app.has_edit_pkg && app.sel_cat_id == tgt_cat && app.sel_pkg_id == tgt_pkg) {
                    set_edit_utf8(app.page_packages, IDC_DEP_CMB_MIN_OCA, res->latest_stable);
                    app.edit_pkg.requires_sys.min_oca = res->latest_stable;
                    mark_dirty(app);
                }
                app.update_status_bar(tr_fmt(IDS_SB_OCA_LATEST_OK, {utf8_to_wide(res->latest_stable)}));
            }
        }
    }

    void handle_packages_drop(RepoApp& app, const fs::path& path, POINT screen_pt) {
        if (!app.repo_loaded || !app.has_edit_pkg) return;
        RECT irc{};
        GetWindowRect(GetDlgItem(app.page_packages, IDC_PKG_ICON_BOX), &irc);
        if (PtInRect(&irc, screen_pt)) {
            apply_local_file_to_editor(app, path, true);
            return;
        }
        if (app.edit_subtab == 3) {
            add_screenshot_local_file(app, path);
            return;
        }
        apply_local_file_to_editor(app, path, false);
    }

    void handle_packages_command(RepoApp& app, WORD id, WORD code, HWND) {
        HWND p = app.page_packages;

        if (id == IDC_PKG_FILTER && code == EN_CHANGE) {
            if (app.syncing_ui) return;
            if (app.pkg_dirty && !maybe_confirm_unsaved_pkg(app)) {
                app.syncing_ui = true;
                SetDlgItemTextW(p, IDC_PKG_FILTER, app.last_filter_text.c_str());
                app.syncing_ui = false;
                return;
            }
            refresh_packages_tree(app);
            return;
        }

        if (code == EN_CHANGE || code == CBN_SELCHANGE || code == CBN_EDITCHANGE) {
            if (!app.syncing_ui && id != IDC_PKG_FILTER && id != IDC_OCA_CMB_LAYER) {
                mark_dirty(app);
            }
            return;
        }

        if ((id == IDC_DEP_LIST_REQ || id == IDC_DEP_LIST_OPT) && code == LBN_DBLCLK && app.has_edit_pkg) {
            auto& vec = (id == IDC_DEP_LIST_REQ) ? active_req_deps(app) : active_opt_deps(app);
            const int sel = static_cast<int>(SendDlgItemMessageW(p, id, LB_GETCURSEL, 0, 0));
            if (sel >= 0 && static_cast<size_t>(sel) < vec.size()) {
                model::DepSpec edited = vec[static_cast<size_t>(sel)];
                if (prompt_dep_dialog(app.hwnd, collect_known_pkg_ids(app), edited)) {
                    vec[static_cast<size_t>(sel)] = std::move(edited);
                    refresh_deps_and_oca_lists(app);
                    mark_dirty(app);
                }
            }
            return;
        }

        if (id == IDC_SS_LIST && code == LBN_SELCHANGE) {
            update_screenshot_preview(app);
            return;
        }

        if (code != BN_CLICKED) return;

        if (id == IDC_PKG_BTN_ADD_CAT) {
            if (!app.repo_loaded) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_NO_REPO_OPEN).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONINFORMATION);
                return;
            }
            std::wstring cid = L"tools";
            std::wstring title = L"Tools & Utilities";
            if (!prompt_two_fields_dialog(app.hwnd, tr(IDS_DLG_ADD_CAT_TITLE), tr(IDS_LBL_ID),
                                          tr(IDS_COL_TITLE), cid, title)) {
                return;
            }
            const std::string cid_u8 = trim_copy(wide_to_utf8(cid));
            if (!is_valid_id(cid_u8)) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_INVALID_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
                return;
            }
            if (app.find_category(cid_u8)) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_DUP_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
                return;
            }
            model::Category nc;
            nc.id = cid_u8;
            nc.name = trim_copy(wide_to_utf8(title));
            nc.updated_at = utils::utc_now_iso8601();
            app.categories.push_back(std::move(nc));
            app.index.categories.push_back(model::CategoryRef{cid_u8, cid_u8 + ".toml", "", utils::utc_now_iso8601()});
            app.save_category_and_reindex(app.categories.size() - 1u);
            refresh_packages_tree(app);
            refresh_repository_view(app);
            app.update_title();
            app.update_status_bar();
            return;
        }

        if (id == IDC_PKG_BTN_ADD_PKG) {
            if (!app.repo_loaded) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_NO_REPO_OPEN).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONINFORMATION);
                return;
            }
            if (!maybe_confirm_unsaved_pkg(app)) return;
            if (app.categories.empty()) {
                handle_packages_command(app, IDC_PKG_BTN_ADD_CAT, BN_CLICKED, nullptr);
                if (app.categories.empty()) return;
            }
            std::wstring pid = L"new-app";
            std::wstring pname = L"New App";
            if (!prompt_two_fields_dialog(app.hwnd, tr(IDS_DLG_ADD_PKG_TITLE), tr(IDS_LBL_ID),
                                          tr(IDS_LBL_NAME), pid, pname)) {
                return;
            }
            const std::string pid_u8 = trim_copy(wide_to_utf8(pid));
            if (!is_valid_id(pid_u8)) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_INVALID_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
                return;
            }
            const std::string target_cat = !app.sel_cat_id.empty() ? app.sel_cat_id : app.categories[0].id;
            if (app.find_package(target_cat, pid_u8)) {
                MessageBoxW(app.hwnd, tr(IDS_MSG_DUP_ID).c_str(), tr(IDS_APP_TITLE).c_str(), MB_ICONWARNING);
                return;
            }
            const int cidx = app.find_category_index(target_cat);
            if (cidx < 0) return;
            model::Package np;
            np.id = pid_u8;
            np.name = trim_copy(wide_to_utf8(pname));
            np.version = "1.0";
            app.categories[static_cast<size_t>(cidx)].packages.push_back(std::move(np));
            app.save_category_and_reindex(static_cast<size_t>(cidx));
            app.sel_cat_id = target_cat;
            app.sel_pkg_id = pid_u8;
            refresh_packages_tree(app);
            refresh_repository_view(app);
            load_package_into_editor(app, target_cat, pid_u8);
            app.update_status_bar();
            return;
        }

        if (id == IDC_PKG_BTN_DEL) {
            if (!app.repo_loaded) return;
            HWND tv = GetDlgItem(p, IDC_PKG_TREE);
            HTREEITEM sel = TreeView_GetSelection(tv);
            if (!sel) return;
            TVITEMW tvi{};
            tvi.mask = TVIF_PARAM;
            tvi.hItem = sel;
            if (!TreeView_GetItem(tv, &tvi)) return;
            int ci = -1, pi = -1;
            decode_tv_exact(tvi.lParam, ci, pi);
            if (ci < 0 || static_cast<size_t>(ci) >= app.categories.size()) return;

            if (pi >= 0 && static_cast<size_t>(pi) < app.categories[static_cast<size_t>(ci)].packages.size()) {
                const std::string pid = app.categories[static_cast<size_t>(ci)].packages[static_cast<size_t>(pi)].id;
                const std::wstring q = tr_fmt(IDS_MSG_CONFIRM_DEL_PKG, {utf8_to_wide(pid)});
                if (MessageBoxW(app.hwnd, q.c_str(), tr(IDS_APP_TITLE).c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) {
                    return;
                }
                auto& pkgs = app.categories[static_cast<size_t>(ci)].packages;
                pkgs.erase(pkgs.begin() + pi);
                app.save_category_and_reindex(static_cast<size_t>(ci));
                app.pkg_dirty = false;
                app.sel_pkg_id.clear();
                app.has_edit_pkg = false;
                refresh_packages_tree(app);
                refresh_repository_view(app);
                app.update_title();
                app.update_status_bar();
            } else {
                const std::string cid = app.categories[static_cast<size_t>(ci)].id;
                const std::wstring q = tr_fmt(IDS_MSG_CONFIRM_DEL_CAT, {utf8_to_wide(cid)});
                if (MessageBoxW(app.hwnd, q.c_str(), tr(IDS_APP_TITLE).c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) {
                    return;
                }
                std::error_code ec;
                fs::remove(app.repo_dir / app.index.categories[static_cast<size_t>(ci)].file, ec);
                app.categories.erase(app.categories.begin() + ci);
                app.index.categories.erase(app.index.categories.begin() + ci);
                app.reindex_repo(true);
                app.pkg_dirty = false;
                app.sel_cat_id.clear();
                app.sel_pkg_id.clear();
                app.has_edit_pkg = false;
                refresh_packages_tree(app);
                refresh_repository_view(app);
                app.update_title();
                app.update_status_bar();
            }
            return;
        }

        if (id == IDC_PKG_BTN_EXTRACT_ICON) {
            fs::path f;
            if (open_file_dialog(app.hwnd,
                                 L"Icon Sources (*.exe;*.dll;*.msi;*.zip;*.ico;*.png;*.jpg;*.bmp)\0*.exe;*.dll;*.msi;*.zip;*.ico;*.png;*.jpg;*.bmp\0All Files (*.*)\0*.*\0",
                                 f)) {
                apply_local_file_to_editor(app, f, true);
            }
            return;
        }
        if (id == IDC_PKG_BTN_CLEAR_ICON && app.has_edit_pkg) {
            app.edit_pkg.icon.clear();
            update_icon_preview(app);
            mark_dirty(app);
            return;
        }

        if (id == IDC_BLD_RAD_ANY) { switch_to_universal(app); return; }
        if (id == IDC_BLD_RAD_MULTI) { switch_to_multiarch(app); return; }
        if (id == IDC_BLD_BTN_X64 && app.has_edit_pkg && app.edit_pkg.arch_x64) {
            pull_ui_into_edit_pkg(app);
            app.active_arch = model::Arch::X64;
            app.loaded_source_text.clear();
            app.detected_inst_text.clear();
            update_arch_buttons(app);
            push_active_build_to_ui(app);
            return;
        }
        if (id == IDC_BLD_BTN_X86 && app.has_edit_pkg && app.edit_pkg.arch_x86) {
            pull_ui_into_edit_pkg(app);
            app.active_arch = model::Arch::X86;
            app.loaded_source_text.clear();
            app.detected_inst_text.clear();
            update_arch_buttons(app);
            push_active_build_to_ui(app);
            return;
        }
        if (id == IDC_BLD_BTN_ADD_ARCH && app.has_edit_pkg && app.edit_pkg.has_arch_variants()) {
            pull_ui_into_edit_pkg(app);
            if (!app.edit_pkg.arch_x86) {
                app.edit_pkg.arch_x86.emplace();
                app.active_arch = model::Arch::X86;
            } else if (!app.edit_pkg.arch_x64) {
                app.edit_pkg.arch_x64.emplace();
                app.active_arch = model::Arch::X64;
            }
            update_arch_buttons(app);
            push_active_build_to_ui(app);
            mark_dirty(app);
            return;
        }
        if (id == IDC_BLD_BTN_REM_ARCH && app.has_edit_pkg && app.edit_pkg.arch_x64 && app.edit_pkg.arch_x86) {
            if (app.active_arch == model::Arch::X64) {
                app.edit_pkg.arch_x64.reset();
                app.active_arch = model::Arch::X86;
            } else {
                app.edit_pkg.arch_x86.reset();
                app.active_arch = model::Arch::X64;
            }
            update_arch_buttons(app);
            push_active_build_to_ui(app);
            mark_dirty(app);
            return;
        }

        if (id == IDC_BLD_BTN_BROWSE) {
            fs::path f;
            if (open_file_dialog(app.hwnd,
                                 L"Installers & Archives (*.exe;*.msi;*.zip)\0*.exe;*.msi;*.zip\0All Files (*.*)\0*.*\0",
                                 f)) {
                apply_local_file_to_editor(app, f, false);
            }
            return;
        }
        if (id == IDC_BLD_BTN_FETCH) {
            start_fetch_url(app);
            return;
        }
        if (id == IDC_BLD_BTN_HASH) {
            fs::path f;
            if (open_file_dialog(app.hwnd, L"All Files (*.*)\0*.*\0", f)) {
                const std::string sha = net::sha256_file(f);
                if (!sha.empty()) {
                    set_edit_utf8(p, IDC_BLD_EDIT_SHA, sha);
                    mark_dirty(app);
                }
            }
            return;
        }

        if (id == IDC_BLD_CHK_REBOOT || id == IDC_OCA_CHK_WINED3D) {
            mark_dirty(app);
            return;
        }

        if (id == IDC_DEP_BTN_LATEST && app.has_edit_pkg) {
            start_fetch_oca_versions(app, true, true);
            return;
        }

        if ((id == IDC_DEP_BTN_REQ_ADD || id == IDC_DEP_BTN_OPT_ADD) && app.has_edit_pkg) {
            model::DepSpec spec;
            if (prompt_dep_dialog(app.hwnd, collect_known_pkg_ids(app), spec)) {
                auto& vec = (id == IDC_DEP_BTN_REQ_ADD) ? active_req_deps(app) : active_opt_deps(app);
                bool replaced = false;
                for (auto& existing : vec) {
                    if (existing.id == spec.id) {
                        existing = spec;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) vec.push_back(std::move(spec));
                refresh_deps_and_oca_lists(app);
                mark_dirty(app);
            }
            return;
        }

        if ((id == IDC_DEP_BTN_REQ_REM || id == IDC_DEP_BTN_OPT_REM) && app.has_edit_pkg) {
            const int lid = (id == IDC_DEP_BTN_REQ_REM) ? IDC_DEP_LIST_REQ : IDC_DEP_LIST_OPT;
            auto& vec = (id == IDC_DEP_BTN_REQ_REM) ? active_req_deps(app) : active_opt_deps(app);
            const int sel = static_cast<int>(SendDlgItemMessageW(p, lid, LB_GETCURSEL, 0, 0));
            if (sel >= 0 && static_cast<size_t>(sel) < vec.size()) {
                vec.erase(vec.begin() + sel);
                refresh_deps_and_oca_lists(app);
                mark_dirty(app);
            }
            return;
        }

        if (id == IDC_OCA_BTN_LAYER_ADD && app.has_edit_pkg) {
            const std::string layer = trim_copy(get_edit_utf8(p, IDC_OCA_CMB_LAYER));
            if (!layer.empty()) {
                auto& layers = app.edit_pkg.oca.layers;
                if (std::find(layers.begin(), layers.end(), layer) == layers.end()) {
                    layers.push_back(layer);
                    refresh_deps_and_oca_lists(app);
                    mark_dirty(app);
                }
            }
            return;
        }

        if (id == IDC_OCA_BTN_LAYER_REM && app.has_edit_pkg) {
            const int sel = static_cast<int>(SendDlgItemMessageW(p, IDC_OCA_LIST_LAYERS, LB_GETCURSEL, 0, 0));
            if (sel >= 0 && static_cast<size_t>(sel) < app.edit_pkg.oca.layers.size()) {
                app.edit_pkg.oca.layers.erase(app.edit_pkg.oca.layers.begin() + sel);
                refresh_deps_and_oca_lists(app);
                mark_dirty(app);
            }
            return;
        }

        if (id == IDC_OCA_BTN_TGT_ADD && app.has_edit_pkg) {
            std::wstring val = L"%ProgramFiles%\\App\\app.exe";
            if (prompt_one_field_dialog(app.hwnd, tr(IDS_DLG_ADD_TARGET_TITLE), tr(IDS_LBL_TARGET_EXE), val)) {
                const std::string t = trim_copy(wide_to_utf8(val));
                auto& tgts = active_oca_targets(app);
                if (!t.empty() && std::find(tgts.begin(), tgts.end(), t) == tgts.end()) {
                    tgts.push_back(t);
                    refresh_deps_and_oca_lists(app);
                    mark_dirty(app);
                }
            }
            return;
        }

        if (id == IDC_OCA_BTN_TGT_BROWSE && app.has_edit_pkg) {
            fs::path f;
            if (open_file_dialog(app.hwnd, L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0", f)) {
                const std::string t = f.string();
                auto& tgts = active_oca_targets(app);
                if (!t.empty() && std::find(tgts.begin(), tgts.end(), t) == tgts.end()) {
                    tgts.push_back(t);
                    refresh_deps_and_oca_lists(app);
                    mark_dirty(app);
                }
            }
            return;
        }

        if (id == IDC_OCA_BTN_TGT_REM && app.has_edit_pkg) {
            auto& tgts = active_oca_targets(app);
            const int sel = static_cast<int>(SendDlgItemMessageW(p, IDC_OCA_LIST_TARGETS, LB_GETCURSEL, 0, 0));
            if (sel >= 0 && static_cast<size_t>(sel) < tgts.size()) {
                tgts.erase(tgts.begin() + sel);
                refresh_deps_and_oca_lists(app);
                mark_dirty(app);
            }
            return;
        }

        if (id == IDC_SS_BTN_ADD_FILE) {
            fs::path f;
            if (open_file_dialog(app.hwnd,
                                 L"Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All Files (*.*)\0*.*\0",
                                 f)) {
                add_screenshot_local_file(app, f);
            }
            return;
        }
        if (id == IDC_SS_BTN_ADD_URL && app.has_edit_pkg) {
            std::wstring url = L"https://";
            if (prompt_one_field_dialog(app.hwnd, tr(IDS_DLG_ADD_URL_TITLE), tr(IDS_COL_URL), url)) {
                const std::string u8 = trim_copy(wide_to_utf8(url));
                if (!u8.empty()) {
                    app.edit_pkg.screenshots.push_back(u8);
                    populate_screenshots_list(app);
                    mark_dirty(app);
                }
            }
            return;
        }
        if (id == IDC_SS_BTN_UP && app.has_edit_pkg) {
            HWND lb = GetDlgItem(p, IDC_SS_LIST);
            const int sel = static_cast<int>(SendMessageW(lb, LB_GETCURSEL, 0, 0));
            if (sel > 0 && static_cast<size_t>(sel) < app.edit_pkg.screenshots.size()) {
                std::swap(app.edit_pkg.screenshots[static_cast<size_t>(sel)],
                          app.edit_pkg.screenshots[static_cast<size_t>(sel - 1)]);
                populate_screenshots_list(app);
                SendMessageW(lb, LB_SETCURSEL, sel - 1, 0);
                update_screenshot_preview(app);
                mark_dirty(app);
            }
            return;
        }
        if (id == IDC_SS_BTN_DOWN && app.has_edit_pkg) {
            HWND lb = GetDlgItem(p, IDC_SS_LIST);
            const int sel = static_cast<int>(SendMessageW(lb, LB_GETCURSEL, 0, 0));
            if (sel >= 0 && static_cast<size_t>(sel + 1) < app.edit_pkg.screenshots.size()) {
                std::swap(app.edit_pkg.screenshots[static_cast<size_t>(sel)],
                          app.edit_pkg.screenshots[static_cast<size_t>(sel + 1)]);
                populate_screenshots_list(app);
                SendMessageW(lb, LB_SETCURSEL, sel + 1, 0);
                update_screenshot_preview(app);
                mark_dirty(app);
            }
            return;
        }
        if (id == IDC_SS_BTN_REMOVE && app.has_edit_pkg) {
            HWND lb = GetDlgItem(p, IDC_SS_LIST);
            const int sel = static_cast<int>(SendMessageW(lb, LB_GETCURSEL, 0, 0));
            if (sel >= 0 && static_cast<size_t>(sel) < app.edit_pkg.screenshots.size()) {
                app.edit_pkg.screenshots.erase(app.edit_pkg.screenshots.begin() + sel);
                populate_screenshots_list(app);
                mark_dirty(app);
            }
            return;
        }
        if (id == IDC_SS_BTN_TOML && app.has_edit_pkg) {
            pull_ui_into_edit_pkg(app);
            model::Category preview;
            preview.id = app.sel_cat_id;
            preview.name = app.sel_cat_id;
            preview.updated_at = utils::utc_now_iso8601();
            preview.packages.push_back(app.edit_pkg);
            show_toml_preview_dialog(app.hwnd, tr(IDS_DLG_TOML_TITLE), parser::serialize_category(preview));
            return;
        }

        if (id == IDC_PKG_BTN_REVERT) {
            if (app.has_edit_pkg) {
                load_package_into_editor(app, app.edit_orig_cat, app.edit_orig_id);
            }
            return;
        }
        if (id == IDC_PKG_BTN_SAVE) {
            save_current_package(app);
        }
    }

    LRESULT handle_packages_notify(RepoApp& app, NMHDR* nm) {
        if (nm->idFrom == IDC_PKG_SUBTAB && nm->code == TCN_SELCHANGE) {
            if (app.has_edit_pkg) pull_ui_into_edit_pkg(app);
            app.edit_subtab = TabCtrl_GetCurSel(GetDlgItem(app.page_packages, IDC_PKG_SUBTAB));
            show_subtab_controls(app);
            if (app.edit_subtab == 3) update_screenshot_preview(app);
            return 0;
        }
        if (nm->idFrom == IDC_PKG_TREE && nm->code == TVN_SELCHANGINGW && !app.syncing_ui) {
            auto* tv = reinterpret_cast<NMTREEVIEWW*>(nm);
            int ci = -1, pi = -1;
            decode_tv_exact(tv->itemNew.lParam, ci, pi);
            if (ci >= 0 && static_cast<size_t>(ci) < app.categories.size() && pi >= 0 &&
                static_cast<size_t>(pi) < app.categories[static_cast<size_t>(ci)].packages.size()) {
                const std::string cid = app.categories[static_cast<size_t>(ci)].id;
                const std::string pid = app.categories[static_cast<size_t>(ci)].packages[static_cast<size_t>(pi)].id;
                if (cid != app.sel_cat_id || pid != app.sel_pkg_id || !app.has_edit_pkg) {
                    if (!maybe_confirm_unsaved_pkg(app)) {
                        return TRUE;
                    }
                }
            }
            return FALSE;
        }
        if (nm->idFrom == IDC_PKG_TREE && nm->code == TVN_SELCHANGEDW && !app.syncing_ui) {
            auto* tv = reinterpret_cast<NMTREEVIEWW*>(nm);
            int ci = -1, pi = -1;
            decode_tv_exact(tv->itemNew.lParam, ci, pi);
            if (ci >= 0 && static_cast<size_t>(ci) < app.categories.size()) {
                if (pi >= 0 && static_cast<size_t>(pi) < app.categories[static_cast<size_t>(ci)].packages.size()) {
                    const std::string cid = app.categories[static_cast<size_t>(ci)].id;
                    const std::string pid = app.categories[static_cast<size_t>(ci)].packages[static_cast<size_t>(pi)].id;
                    if (cid != app.sel_cat_id || pid != app.sel_pkg_id || !app.has_edit_pkg) {
                        load_package_into_editor(app, cid, pid);
                    }
                } else {
                    app.sel_cat_id = app.categories[static_cast<size_t>(ci)].id;
                }
            }
            return 0;
        }
        return 0;
    }

} // namespace ocapps::repo_gui
#endif
