#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::db {

    class StateDB {
    public:
        explicit StateDB(std::filesystem::path db_path);

        void load();
        void save() const;

        [[nodiscard]] bool is_installed(const std::string& app_id) const;
        [[nodiscard]] std::string get_version(const std::string& app_id) const;
        [[nodiscard]] std::optional<model::InstalledApp> get(const std::string& app_id) const;
        [[nodiscard]] std::vector<model::InstalledApp> list() const;

        void register_install(model::InstalledApp app);
        void unregister_install(const std::string& app_id);

        [[nodiscard]] const std::string& last_error() const { return last_error_; }

    private:
        std::filesystem::path db_path_;
        std::map<std::string, model::InstalledApp> cache_;
        std::string last_error_;
        bool load_failed_ = false;
    };

} // namespace ocapps::db
