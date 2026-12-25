#pragma once

#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/oca_releases.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/search.hpp"
#include "ocapps/core/system.hpp"
#include "ocapps/gui/i18n.hpp"
#include "ocapps/gui/media.hpp"
#include "ocapps/gui/settings.hpp"
#include "ocapps/gui/win32_util.hpp"
#include "../../resources/resource.h"

namespace ocapps::gui {

    constexpr int kTabCatalog = 0;
    constexpr int kTabInstalled = 1;
    constexpr int kTabOca = 2;
    constexpr int kTabRepos = 3;
    constexpr int kTabSettings = 4;
    constexpr int kTabCount = 5;

    constexpr UINT WM_APP_SYNC_PROGRESS = WM_APP + 1;
    constexpr UINT WM_APP_SYNC_DONE = WM_APP + 2;
    constexpr UINT WM_APP_OCA_DONE = WM_APP + 3;
    constexpr UINT WM_APP_TRAY = WM_APP + 4;
    constexpr UINT WM_APP_RESTORE = WM_APP + 5;
    constexpr UINT WM_APP_MEDIA_READY = WM_APP + 6;
    constexpr UINT WM_APP_UNINST_DONE = WM_APP + 7;
    constexpr UINT WM_APP_INST_STAGE = WM_APP + 10;
    constexpr UINT WM_APP_INST_LOG = WM_APP + 11;
    constexpr UINT WM_APP_INST_DONE = WM_APP + 12;
    constexpr UINT WM_APP_INST_CPU_WARN = WM_APP + 13;
    constexpr UINT WM_APP_OCA_DL_PROG = WM_APP + 14;
    constexpr UINT WM_APP_OCA_DL_DONE = WM_APP + 15;

    constexpr UINT_PTR kTimerStartupCheck = 1;
    constexpr UINT_PTR kTimerPeriodicCheck = 2;
    constexpr UINT_PTR kTimerSearchDebounce = 3;

    struct SyncDonePayload {
        std::vector<model::Repository> repos;
        repo::SyncStats stats;
        bool cancelled = false;
        bool silent_check = false;
    };

    struct OcaDonePayload {
        oca_releases::FetchResult stable;
        oca_releases::FetchResult canary;
        bool cancelled = false;
        bool silent_check = false;
    };

    struct UninstallDonePayload {
        std::string display_name;
        installer::ActionResult result;
        bool show_ok_box = false;
    };

    struct CatalogRow {
        std::string key;
        std::string repo_id;
        std::string pkg_id;
        model::Package raw;
        system::ResolvedPackage resolved;
        system::CompatCheck compat;
        bool installed = false;
        bool has_update = false;
    };

    struct InstalledRow {
        model::InstalledApp app;
        std::string available_version;
        std::string pkg_key;
        bool has_update = false;
        bool has_oca = false;
    };

    struct TreeFilter {
        std::string repo_id;
        std::string cat_id;
    };

    struct AppState {
        HINSTANCE hinst = nullptr;
        HANDLE single_instance_mutex = nullptr;
        HWND main_hwnd = nullptr;
        HWND tab_hwnd = nullptr;
        HWND status_hwnd = nullptr;
        HWND pages[kTabCount]{};
        int active_tab = 0;

        HFONT ui_font = nullptr;
        HFONT bold_font = nullptr;
        HFONT mono_font = nullptr;
        HIMAGELIST tree_icons = nullptr;
        HIMAGELIST pkg_icons_sm = nullptr;
        HICON app_icon_sm = nullptr;
        media::MediaCache media_cache;

        model::AppConfig ctx;
        GuiSettings settings;
        system::SystemInfo sys;
        std::vector<model::Source> sources;
        std::vector<model::Repository> repos;
        std::vector<search::SearchItem> search_idx;
        bool search_idx_dirty = true;
        db::StateDB state_db;
        bool elevated = true;
        bool force_exit = false;
        bool tray_added = false;
        int balloon_target_tab = kTabInstalled;

        std::atomic<bool> syncing{false};
        std::atomic<bool> sync_cancel{false};
        std::thread sync_thread;
        std::wstring sync_log_text;

        std::atomic<bool> oca_fetching{false};
        std::thread oca_thread;
        oca_releases::Channel oca_view_channel = oca_releases::Channel::Stable;
        std::vector<oca_releases::Release> oca_stable;
        std::vector<oca_releases::Release> oca_canary;
        std::string oca_last_error;

        std::atomic<bool> uninstalling{false};
        std::thread uninstall_thread;

        bool populating_catalog = false;
        bool dragging_splitter = false;
        int splitter_x = 0;
        int splitter_top = 0;
        int splitter_bot = 0;
        std::vector<TreeFilter> tree_filters;
        std::string filter_repo_id;
        std::string filter_cat_id;
        std::vector<CatalogRow> catalog_rows;
        std::set<std::string> selected_keys;
        int catalog_focused_row = -1;
        HWND tile_hwnd = nullptr;
        HWND details_hwnd = nullptr;
        bool details_open = false;
        std::string details_pkg_key;

        std::vector<InstalledRow> installed_rows;
        std::vector<i18n::LangEntry> langs;

        explicit AppState(model::AppConfig cfg) : ctx(std::move(cfg)), state_db(ctx.db_path) {}
    };

    using win32::apply_font;
    using win32::enable_tab_theme;
    using win32::format_bytes;
    using win32::get_window_text;

    bool is_process_elevated();
    bool needs_vista_uac(const AppState& st);
    void set_button_shield(HWND btn, bool show);
    bool prompt_relaunch_elevated(AppState& st);
    void set_lv_column(HWND lv, int idx, const std::wstring& text, int width);
    void update_status_bar(AppState& st);
    void switch_to_tab(AppState& st, int idx);
    void start_repo_sync(AppState& st, bool force_update, bool silent_check = false);
    void start_oca_fetch(AppState& st, bool force_refresh, bool silent_check = false);
    void run_uninstall_flow(AppState& st, const std::string& pkg_id, const std::string& display_name,
                            const std::string& version, bool show_ok_box = false);
    void refresh_all_tabs(AppState& st, bool invalidate_icons = true);
    void retranslate_all(AppState& st);
    void sync_menu_checks(AppState& st);
    void update_periodic_timer(AppState& st);
    void check_and_notify_updates(AppState& st);

    void catalog_create(AppState& st, HWND parent);
    void catalog_layout(AppState& st, int w, int h);
    void catalog_layout_split(AppState& st, int w, int h);
    void catalog_retranslate(AppState& st);
    void catalog_refresh(AppState& st);
    void catalog_on_search_timer(AppState& st);
    void catalog_clear_icon_refs(AppState& st);
    bool catalog_on_command(AppState& st, WORD id, WORD code, HWND ctrl);
    bool catalog_on_notify(AppState& st, NMHDR* hdr, LRESULT& out);
    void catalog_on_context_menu(AppState& st, HWND target, int x, int y);
    void catalog_on_media_ready(AppState& st, const std::string& source);
    void catalog_open_details(AppState& st, int row_idx);
    void catalog_close_details(AppState& st);
    void catalog_on_tile_event(AppState& st, int row_idx, bool toggle_check, bool open_details);
    std::vector<model::Package> catalog_selected_packages(const AppState& st);

    HWND tile_view_create(AppState& st, HWND parent, UINT id);
    void tile_view_refresh(AppState& st);
    void tile_view_retranslate(AppState& st);

    HWND details_view_create(AppState& st, HWND parent);
    void details_view_layout(AppState& st, int w, int h);
    void details_view_retranslate(AppState& st);
    void details_view_show(AppState& st, const CatalogRow& row);
    void details_view_on_media_ready(AppState& st, const std::string& source);
    void details_view_clear_icon_refs(AppState& st);
    bool details_view_handle_escape(AppState& st);

    void installed_create(AppState& st, HWND parent);
    void installed_layout(AppState& st, int w, int h);
    void installed_retranslate(AppState& st);
    void installed_refresh(AppState& st);
    bool installed_on_command(AppState& st, WORD id, WORD code, HWND ctrl);
    bool installed_on_notify(AppState& st, NMHDR* hdr, LRESULT& out);
    size_t installed_count_updates(const AppState& st);

    void oca_create(AppState& st, HWND parent);
    void oca_layout(AppState& st, int w, int h);
    void oca_retranslate(AppState& st);
    void oca_refresh(AppState& st);
    bool oca_on_command(AppState& st, WORD id, WORD code, HWND ctrl);
    bool oca_on_notify(AppState& st, NMHDR* hdr, LRESULT& out);

    void repos_create(AppState& st, HWND parent);
    void repos_layout(AppState& st, int w, int h);
    void repos_retranslate(AppState& st);
    void repos_refresh(AppState& st);
    void repos_append_log(AppState& st, const std::wstring& line);
    bool repos_on_command(AppState& st, WORD id, WORD code, HWND ctrl);
    bool repos_on_notify(AppState& st, NMHDR* hdr, LRESULT& out);

    void settings_create(AppState& st, HWND parent);
    void settings_layout(AppState& st, int w, int h);
    void settings_retranslate(AppState& st);
    void settings_refresh(AppState& st);
    bool settings_on_command(AppState& st, WORD id, WORD code, HWND ctrl);

    void run_install_flow(AppState& st, const std::vector<model::Package>& selected_pkgs, bool force_override = false);
    void run_download_flow(AppState& st, const std::vector<model::Package>& selected_pkgs);
    void run_oca_install_flow(AppState& st, const oca_releases::Release& rel, int initial_asset_idx);
    std::wstring oca_format_asset_label(const oca_releases::Asset& asset, bool is_recommended,
                                        const system::SystemInfo& sys);
    std::wstring oca_advice_badge(const oca_releases::AssetAdvice& advice);

    void tray_ensure(AppState& st);
    void tray_remove(AppState& st);
    void tray_update_tip(AppState& st);
    void tray_show_balloon(AppState& st, const std::wstring& title, const std::wstring& body, int target_tab);
    void tray_on_message(AppState& st, LPARAM lParam);
    void restore_from_tray(AppState& st, int target_tab = -1);

} // namespace ocapps::gui
#endif
