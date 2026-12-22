#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocapps::oca {

    struct UninstallEntry {
        std::string key_name;
        std::string display_name;
        std::string install_location;
        std::string uninstall_string;
    };

    std::string resolve_spoof_version(std::string_view alias_or_raw);

    std::string sanitize_oca_path(std::string_view exe_path);

    bool set_compat_version(std::string_view exe_path, std::string_view spoof, std::string* err_out = nullptr);
    bool clear_compat_version(std::string_view exe_path);

    bool set_compat_layers(std::string_view exe_path, const std::vector<std::string>& layers,
                           std::string* err_out = nullptr);
    bool clear_compat_layers(std::string_view exe_path);

    std::filesystem::path default_wined3d_dir();

    std::vector<std::string> install_wined3d(const std::filesystem::path& target_dir,
                                             const std::filesystem::path& wined3d_src = {},
                                             std::string* err_out = nullptr);
    void remove_wined3d(const std::vector<std::string>& copied_files);

    std::vector<UninstallEntry> snapshot_uninstall_keys();
    std::optional<UninstallEntry> diff_uninstall_keys(const std::vector<UninstallEntry>& before,
                                                      const std::vector<UninstallEntry>& after);

    class ScopedInstallerSpoof {
    public:
        ScopedInstallerSpoof(std::string exe_path, std::string_view spoof, std::string* err_out = nullptr);
        ~ScopedInstallerSpoof();

        ScopedInstallerSpoof(const ScopedInstallerSpoof&) = delete;
        ScopedInstallerSpoof& operator=(const ScopedInstallerSpoof&) = delete;

        [[nodiscard]] bool active() const { return active_; }

    private:
        std::string exe_path_;
        bool active_ = false;
    };

} // namespace ocapps::oca
