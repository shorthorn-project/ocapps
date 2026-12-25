#include "ocapps/core/oca.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <unordered_set>
#include "ocapps/core/system.hpp"
#include "ocapps/core/utils.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace ocapps::oca {

    namespace {

        struct Preset {
            std::string_view alias;
            std::string_view value;
        };

        constexpr std::array<Preset, 16> kPresets{{
            {"win2000", "Windows 2000"},
            {"winxp", "Windows XP"},
            {"winxp_sp2", "Windows XP SP2"},
            {"winxp_sp3", "Windows XP SP3"},
            {"win2003", "Windows Server 2003"},
            {"vista", "Windows Vista"},
            {"vista_sp1", "Windows Vista SP1"},
            {"vista_sp2", "Windows Vista SP2"},
            {"win7", "Windows 7"},
            {"win7_sp1", "Windows 7 SP1"},
            {"win8", "Windows 8"},
            {"win81", "Windows 8.1"},
            {"win10", "Windows 10"},
            {"win10_1809", "Windows 10 1809"},
            {"win10_22h2", "Windows 10 22H2"},
            {"win11", "Windows 11"},
        }};

#ifdef _WIN32
        std::string format_win_err(LONG code) { return "Win32 registry error " + std::to_string(code); }

        bool write_reg_sz(HKEY root, const std::string& subkey, const std::string& value_name,
                          const std::string& value, REGSAM extra, std::string* err_out) {
            HKEY hKey = nullptr;
            const LONG rc =
                RegCreateKeyExA(root, subkey.c_str(), 0, nullptr, 0, KEY_SET_VALUE | extra, nullptr, &hKey, nullptr);
            if (rc != ERROR_SUCCESS) {
                if (err_out) *err_out = format_win_err(rc);
                return false;
            }
            const LONG wr = RegSetValueExA(hKey, value_name.c_str(), 0, REG_SZ,
                                           reinterpret_cast<const BYTE*>(value.c_str()),
                                           static_cast<DWORD>(value.size() + 1));
            RegCloseKey(hKey);
            if (wr != ERROR_SUCCESS) {
                if (err_out) *err_out = format_win_err(wr);
                return false;
            }
            return true;
        }

        bool delete_reg_val(HKEY root, const std::string& subkey, const std::string& value_name, REGSAM extra) {
            HKEY hKey = nullptr;
            if (RegOpenKeyExA(root, subkey.c_str(), 0, KEY_SET_VALUE | extra, &hKey) != ERROR_SUCCESS) {
                return false;
            }
            const LONG rc = RegDeleteValueA(hKey, value_name.c_str());
            RegCloseKey(hKey);
            return rc == ERROR_SUCCESS;
        }

        void delete_reg_key_view(HKEY root, const std::string& subkey, REGSAM extra) {
            if (extra == 0) {
                RegDeleteKeyA(root, subkey.c_str());
                return;
            }
            if (HMODULE adv = GetModuleHandleA("advapi32.dll")) {
                using RegDeleteKeyExA_t = LSTATUS(WINAPI*)(HKEY, LPCSTR, REGSAM, DWORD);
                auto fn = reinterpret_cast<RegDeleteKeyExA_t>(
                    reinterpret_cast<void*>(GetProcAddress(adv, "RegDeleteKeyExA")));
                if (fn) fn(root, subkey.c_str(), extra, 0);
            }
        }

        std::string read_reg_str(HKEY hKey, const char* name) {
            DWORD type = 0;
            DWORD size = 0;
            if (RegQueryValueExA(hKey, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS ||
                (type != REG_SZ && type != REG_EXPAND_SZ) || size == 0) {
                return {};
            }
            std::string buf(size, '\0');
            if (RegQueryValueExA(hKey, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) !=
                ERROR_SUCCESS) {
                return {};
            }
            while (!buf.empty() && buf.back() == '\0') {
                buf.pop_back();
            }
            if (type == REG_EXPAND_SZ) {
                return utils::expand_env_vars(buf);
            }
            return buf;
        }

        void enum_uninstall_root(HKEY hive, std::vector<UninstallEntry>& out, REGSAM extra) {
            HKEY hRoot = nullptr;
            const char* kPath = "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
            if (RegOpenKeyExA(hive, kPath, 0, KEY_READ | extra, &hRoot) != ERROR_SUCCESS) {
                return;
            }
            const std::string prefix = (hive == HKEY_CURRENT_USER) ? "HKCU\\" : (extra ? "HKLM64\\" : "HKLM32\\");
            char name[256]{};
            DWORD idx = 0;
            for (;;) {
                DWORD name_len = sizeof(name);
                if (RegEnumKeyExA(hRoot, idx++, name, &name_len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
                    break;
                }
                HKEY hSub = nullptr;
                if (RegOpenKeyExA(hRoot, name, 0, KEY_READ | extra, &hSub) == ERROR_SUCCESS) {
                    UninstallEntry entry;
                    entry.key_name = prefix + name;
                    entry.install_location = read_reg_str(hSub, "InstallLocation");
                    entry.uninstall_string = read_reg_str(hSub, "QuietUninstallString");
                    if (entry.uninstall_string.empty()) {
                        entry.uninstall_string = read_reg_str(hSub, "UninstallString");
                    }
                    RegCloseKey(hSub);
                    out.push_back(std::move(entry));
                }
            }
            RegCloseKey(hRoot);
        }
#endif

    } // namespace

    std::string resolve_spoof_version(std::string_view alias_or_raw) {
        if (alias_or_raw.empty()) {
            return {};
        }
        const std::string low = utils::lower_copy(alias_or_raw);
        for (const auto& p : kPresets) {
            if (p.alias == low) {
                return std::string(p.value);
            }
        }
        return std::string(alias_or_raw);
    }

    std::string sanitize_oca_path(std::string_view exe_path) {
        std::string out(exe_path);
        std::replace(out.begin(), out.end(), '\\', '/');
        return out;
    }

    bool set_compat_version(std::string_view exe_path, std::string_view spoof, std::string* err_out) {
        const std::string resolved = resolve_spoof_version(spoof);
        if (exe_path.empty() || resolved.empty()) {
            return false;
        }
#ifdef _WIN32
        const std::string subkey = "SOFTWARE\\OCA\\Settings\\" + sanitize_oca_path(exe_path);
        bool ok = write_reg_sz(HKEY_LOCAL_MACHINE, subkey, "CompatWindowsVersion", resolved, 0, err_out);
        if (system::detect_os_arch() == model::Arch::X64) {
            write_reg_sz(HKEY_LOCAL_MACHINE, subkey, "CompatWindowsVersion", resolved, KEY_WOW64_64KEY, nullptr);
        }
        return ok;
#else
        if (err_out) *err_out = "OCA registry settings are Windows-only";
        return false;
#endif
    }

    bool clear_compat_version(std::string_view exe_path) {
        if (exe_path.empty()) {
            return false;
        }
#ifdef _WIN32
        const std::string subkey = "SOFTWARE\\OCA\\Settings\\" + sanitize_oca_path(exe_path);
        bool ok = delete_reg_val(HKEY_LOCAL_MACHINE, subkey, "CompatWindowsVersion", 0);
        delete_reg_key_view(HKEY_LOCAL_MACHINE, subkey, 0);
        if (system::detect_os_arch() == model::Arch::X64) {
            ok = delete_reg_val(HKEY_LOCAL_MACHINE, subkey, "CompatWindowsVersion", KEY_WOW64_64KEY) || ok;
            delete_reg_key_view(HKEY_LOCAL_MACHINE, subkey, KEY_WOW64_64KEY);
        }
        return ok;
#else
        return false;
#endif
    }

    bool set_compat_layers(std::string_view exe_path, const std::vector<std::string>& layers, std::string* err_out) {
        if (exe_path.empty() || layers.empty()) {
            return false;
        }
        std::string joined;
        for (size_t i = 0; i < layers.size(); ++i) {
            if (i > 0) joined.push_back(' ');
            joined += layers[i];
        }
#ifdef _WIN32
        const std::string subkey = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers";
        const bool ok = write_reg_sz(HKEY_LOCAL_MACHINE, subkey, std::string(exe_path), joined, 0, err_out);
        if (system::detect_os_arch() == model::Arch::X64) {
            write_reg_sz(HKEY_LOCAL_MACHINE, subkey, std::string(exe_path), joined, KEY_WOW64_64KEY, nullptr);
        }
        return ok;
#else
        if (err_out) *err_out = "AppCompatFlags\\Layers is Windows-only";
        return false;
#endif
    }

    bool clear_compat_layers(std::string_view exe_path) {
        if (exe_path.empty()) {
            return false;
        }
#ifdef _WIN32
        const std::string subkey = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers";
        bool ok = delete_reg_val(HKEY_LOCAL_MACHINE, subkey, std::string(exe_path), 0);
        if (system::detect_os_arch() == model::Arch::X64) {
            ok = delete_reg_val(HKEY_LOCAL_MACHINE, subkey, std::string(exe_path), KEY_WOW64_64KEY) || ok;
        }
        return ok;
#else
        return false;
#endif
    }

    std::filesystem::path default_wined3d_dir() {
        return std::filesystem::path(utils::expand_env_vars("%SystemRoot%\\System32\\wined3d"));
    }

    std::vector<std::string> install_wined3d(const std::filesystem::path& target_dir,
                                             const std::filesystem::path& wined3d_src, std::string* err_out) {
        std::vector<std::string> copied;
        const std::filesystem::path src_dir = wined3d_src.empty() ? default_wined3d_dir() : wined3d_src;
        std::error_code ec;

        if (!std::filesystem::exists(src_dir, ec) || !std::filesystem::is_directory(src_dir, ec)) {
            if (err_out) *err_out = "WineD3D source directory not found: " + src_dir.string();
            return copied;
        }
        std::filesystem::create_directories(target_dir, ec);

        for (auto it = std::filesystem::recursive_directory_iterator(
                 src_dir, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code item_ec;
            if (!it->is_regular_file(item_ec) || item_ec) continue;

            const auto rel = std::filesystem::relative(it->path(), src_dir, item_ec);
            if (item_ec) continue;

            const std::filesystem::path dst = target_dir / rel;
            if (std::filesystem::exists(dst, item_ec)) {
                continue;
            }
            if (dst.has_parent_path()) {
                std::filesystem::create_directories(dst.parent_path(), item_ec);
            }
            std::filesystem::copy_file(it->path(), dst, std::filesystem::copy_options::none, item_ec);
            if (!item_ec) {
                copied.push_back(dst.string());
            }
        }
        return copied;
    }

    void remove_wined3d(const std::vector<std::string>& copied_files) {
        std::error_code ec;
        for (const auto& file : copied_files) {
            std::filesystem::remove(file, ec);
        }
    }

    std::vector<UninstallEntry> snapshot_uninstall_keys() {
        std::vector<UninstallEntry> out;
#ifdef _WIN32
        enum_uninstall_root(HKEY_LOCAL_MACHINE, out, 0);
        enum_uninstall_root(HKEY_CURRENT_USER, out, 0);
        if (system::detect_os_arch() == model::Arch::X64) {
            enum_uninstall_root(HKEY_LOCAL_MACHINE, out, KEY_WOW64_64KEY);
        }
#endif
        return out;
    }

    std::optional<UninstallEntry> diff_uninstall_keys(const std::vector<UninstallEntry>& before,
                                                      const std::vector<UninstallEntry>& after) {
        std::unordered_set<std::string> old_keys;
        old_keys.reserve(before.size());
        for (const auto& e : before) {
            old_keys.insert(e.key_name);
        }
        for (const auto& e : after) {
            if (!old_keys.count(e.key_name)) {
                return e;
            }
        }
        return std::nullopt;
    }

    ScopedInstallerSpoof::ScopedInstallerSpoof(std::string exe_path, std::string_view spoof, std::string* err_out)
        : exe_path_(std::move(exe_path)) {
        if (!exe_path_.empty() && !spoof.empty()) {
            active_ = set_compat_version(exe_path_, spoof, err_out);
        }
    }

    ScopedInstallerSpoof::~ScopedInstallerSpoof() {
        if (active_) {
            clear_compat_version(exe_path_);
        }
    }

} // namespace ocapps::oca
