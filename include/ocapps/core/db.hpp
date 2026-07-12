#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>

namespace ocapps::db {

    struct InstalledApp
    {
        std::string id;
        std::string version;
        std::string uninstall_key;
    };

    class StateDB
    {
    private:
        std::filesystem::path db_path_;
        std::unordered_map<std::string, InstalledApp> cache_;

        static std::string trim(std::string s);

    public:
        explicit StateDB(std::filesystem::path db_path);

        void load();
        void save() const;

        [[nodiscard]] bool is_installed(const std::string& app_id) const;
        [[nodiscard]] std::string get_version(const std::string& app_id) const;

        void register_install(const std::string& app_id, const std::string& version, const std::string& uninstall_key);
        void unregister_install(const std::string& app_id);
    };

} // namespace ocapps::db
