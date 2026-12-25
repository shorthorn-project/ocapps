#pragma once

#ifdef _WIN32
#include <windows.h>
#include <string>
#include "ocapps/core/model.hpp"
#include "ocapps/core/oca_releases.hpp"

namespace ocapps::gui {

    struct GuiSettings {
        LANGID language = 0;
        model::Arch preferred_arch = model::Arch::Any;
        bool auto_sync_on_start = true;
        bool silent = true;
        bool norestart = false;
        bool force = false;
        bool skip_checksum = false;
        bool insecure = false;
        bool hide_incompatible = false;
        bool start_with_windows = false;
        bool minimize_to_tray = false;
        bool notify_app_updates = true;
        bool notify_oca_updates = true;
        oca_releases::Channel oca_channel = oca_releases::Channel::Stable;
        int check_interval_hours = 6;
        std::string last_notified_oca;
        std::string last_notified_apps;
        int win_x = CW_USEDEFAULT;
        int win_y = CW_USEDEFAULT;
        int win_w = 820;
        int win_h = 580;
        int tree_w = 230;
        bool catalog_tiles = false;
        bool maximized = false;
    };

    GuiSettings default_settings();
    GuiSettings load_settings();
    bool save_settings(const GuiSettings& settings);
    bool is_autostart_enabled();
    bool set_autostart_enabled(bool enable);

} // namespace ocapps::gui
#endif
