#ifdef _WIN32
#include "ocapps/gui/settings.hpp"

#include <string>

namespace ocapps::gui {

    namespace {

        constexpr const wchar_t* kRegPath = L"SOFTWARE\\OCA\\ocapps";
        constexpr const wchar_t* kRunPath = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
        constexpr const wchar_t* kRunValue = L"ocapps";

        bool read_dword(HKEY key, const wchar_t* name, DWORD& out) {
            DWORD type = 0;
            DWORD size = sizeof(DWORD);
            return RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&out), &size) == ERROR_SUCCESS &&
                type == REG_DWORD;
        }

        bool read_bool(HKEY key, const wchar_t* name, bool def) {
            DWORD v = 0;
            return read_dword(key, name, v) ? (v != 0) : def;
        }

        std::string read_str(HKEY key, const wchar_t* name) {
            DWORD type = 0;
            DWORD bytes = 0;
            if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || type != REG_SZ ||
                bytes < sizeof(wchar_t)) {
                return {};
            }
            std::wstring w(bytes / sizeof(wchar_t), L'\0');
            if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(w.data()), &bytes) !=
                ERROR_SUCCESS) {
                return {};
            }
            while (!w.empty() && w.back() == L'\0') {
                w.pop_back();
            }
            std::string out;
            out.reserve(w.size());
            for (wchar_t ch : w) {
                if (ch < 128) out.push_back(static_cast<char>(ch));
            }
            return out;
        }

        bool write_dword(HKEY key, const wchar_t* name, DWORD val) {
            return RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD)) ==
                ERROR_SUCCESS;
        }

        bool write_str(HKEY key, const wchar_t* name, const wchar_t* val) {
            const DWORD bytes = static_cast<DWORD>((wcslen(val) + 1) * sizeof(wchar_t));
            return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val), bytes) == ERROR_SUCCESS;
        }

    } // namespace

    GuiSettings default_settings() { return GuiSettings{}; }

    GuiSettings load_settings() {
        GuiSettings s = default_settings();
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegPath, 0, KEY_READ, &key) != ERROR_SUCCESS) {
            return s;
        }

        DWORD dw = 0;
        if (read_dword(key, L"Language", dw)) s.language = static_cast<LANGID>(dw & 0xFFFFu);
        const std::string arch_s = read_str(key, L"Arch");
        if (!arch_s.empty()) s.preferred_arch = model::parse_arch(arch_s);

        s.auto_sync_on_start = read_bool(key, L"AutoSyncOnStart", s.auto_sync_on_start);
        s.silent = read_bool(key, L"Silent", s.silent);
        s.norestart = read_bool(key, L"NoRestart", s.norestart);
        s.force = read_bool(key, L"Force", s.force);
        s.skip_checksum = read_bool(key, L"SkipChecksum", s.skip_checksum);
        s.insecure = read_bool(key, L"Insecure", s.insecure);
        s.hide_incompatible = read_bool(key, L"HideIncompatible", s.hide_incompatible);
        s.start_with_windows = is_autostart_enabled();
        s.minimize_to_tray = read_bool(key, L"MinimizeToTray", s.minimize_to_tray);
        s.notify_app_updates = read_bool(key, L"NotifyAppUpdates", s.notify_app_updates);
        s.notify_oca_updates = read_bool(key, L"NotifyOcaUpdates", s.notify_oca_updates);
        const std::string ch_s = read_str(key, L"OcaChannel");
        if (ch_s == "canary") s.oca_channel = oca_releases::Channel::Canary;
        if (read_dword(key, L"CheckIntervalHours", dw) && (dw == 1 || dw == 6 || dw == 12 || dw == 24)) {
            s.check_interval_hours = static_cast<int>(dw);
        }
        s.last_notified_oca = read_str(key, L"LastNotifiedOca");
        s.last_notified_apps = read_str(key, L"LastNotifiedApps");

        if (read_dword(key, L"WindowX", dw)) s.win_x = static_cast<int>(dw);
        if (read_dword(key, L"WindowY", dw)) s.win_y = static_cast<int>(dw);
        if (read_dword(key, L"WindowW", dw) && dw >= 640 && dw <= 4096) s.win_w = static_cast<int>(dw);
        if (read_dword(key, L"WindowH", dw) && dw >= 480 && dw <= 2160) s.win_h = static_cast<int>(dw);
        if (read_dword(key, L"TreeW", dw) && dw >= 130 && dw <= 500) s.tree_w = static_cast<int>(dw);
        s.catalog_tiles = read_bool(key, L"CatalogTiles", s.catalog_tiles);
        s.maximized = read_bool(key, L"Maximized", s.maximized);

        RegCloseKey(key);
        return s;
    }

    bool save_settings(const GuiSettings& s) {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
            ERROR_SUCCESS) {
            return false;
        }

        bool ok = true;
        ok = write_dword(key, L"Language", static_cast<DWORD>(s.language)) && ok;
        const wchar_t* arch_w = L"auto";
        if (s.preferred_arch == model::Arch::X86) arch_w = L"x86";
        else if (s.preferred_arch == model::Arch::X64) arch_w = L"x64";
        ok = write_str(key, L"Arch", arch_w) && ok;

        ok = write_dword(key, L"AutoSyncOnStart", s.auto_sync_on_start ? 1u : 0u) && ok;
        ok = write_dword(key, L"Silent", s.silent ? 1u : 0u) && ok;
        ok = write_dword(key, L"NoRestart", s.norestart ? 1u : 0u) && ok;
        ok = write_dword(key, L"Force", s.force ? 1u : 0u) && ok;
        ok = write_dword(key, L"SkipChecksum", s.skip_checksum ? 1u : 0u) && ok;
        ok = write_dword(key, L"Insecure", s.insecure ? 1u : 0u) && ok;
        ok = write_dword(key, L"HideIncompatible", s.hide_incompatible ? 1u : 0u) && ok;
        ok = write_dword(key, L"MinimizeToTray", s.minimize_to_tray ? 1u : 0u) && ok;
        ok = write_dword(key, L"NotifyAppUpdates", s.notify_app_updates ? 1u : 0u) && ok;
        ok = write_dword(key, L"NotifyOcaUpdates", s.notify_oca_updates ? 1u : 0u) && ok;
        ok = write_str(key, L"OcaChannel", (s.oca_channel == oca_releases::Channel::Canary) ? L"canary" : L"stable") &&
            ok;
        ok = write_dword(key, L"CheckIntervalHours", static_cast<DWORD>(s.check_interval_hours)) && ok;
        std::wstring lo(s.last_notified_oca.begin(), s.last_notified_oca.end());
        std::wstring la(s.last_notified_apps.begin(), s.last_notified_apps.end());
        ok = write_str(key, L"LastNotifiedOca", lo.c_str()) && ok;
        ok = write_str(key, L"LastNotifiedApps", la.c_str()) && ok;

        if (s.win_x != CW_USEDEFAULT) ok = write_dword(key, L"WindowX", static_cast<DWORD>(s.win_x)) && ok;
        if (s.win_y != CW_USEDEFAULT) ok = write_dword(key, L"WindowY", static_cast<DWORD>(s.win_y)) && ok;
        ok = write_dword(key, L"WindowW", static_cast<DWORD>(s.win_w)) && ok;
        ok = write_dword(key, L"WindowH", static_cast<DWORD>(s.win_h)) && ok;
        ok = write_dword(key, L"TreeW", static_cast<DWORD>(s.tree_w)) && ok;
        ok = write_dword(key, L"CatalogTiles", s.catalog_tiles ? 1u : 0u) && ok;
        ok = write_dword(key, L"Maximized", s.maximized ? 1u : 0u) && ok;

        RegCloseKey(key);
        return ok;
    }

    bool is_autostart_enabled() {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunPath, 0, KEY_READ, &key) != ERROR_SUCCESS) {
            return false;
        }
        DWORD type = 0;
        DWORD bytes = 0;
        const bool exists =
            (RegQueryValueExW(key, kRunValue, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS && type == REG_SZ &&
             bytes > sizeof(wchar_t));
        RegCloseKey(key);
        return exists;
    }

    bool set_autostart_enabled(bool enable) {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
            ERROR_SUCCESS) {
            return false;
        }
        bool ok = false;
        if (enable) {
            wchar_t exe[MAX_PATH]{};
            if (GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
                const std::wstring cmd = std::wstring(L"\"") + exe + L"\" --tray";
                const DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
                ok = (RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), bytes) ==
                      ERROR_SUCCESS);
            }
        } else {
            const LONG rc = RegDeleteValueW(key, kRunValue);
            ok = (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND);
        }
        RegCloseKey(key);
        return ok;
    }

} // namespace ocapps::gui
#endif
