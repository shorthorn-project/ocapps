#include "ocapps/core/db.hpp"

#include <stdexcept>
#include "ocapps/core/parser.hpp"

namespace ocapps::db {

    StateDB::StateDB(std::filesystem::path db_path) : db_path_(std::move(db_path)) { load(); }

    void StateDB::load() {
        cache_.clear();
        last_error_.clear();
        load_failed_ = false;
        std::error_code ec;
        if (!std::filesystem::exists(db_path_, ec)) {
            return;
        }
        try {
            for (auto& app : parser::parse_state_db_file(db_path_)) {
                cache_[app.id] = std::move(app);
            }
        } catch (const std::exception& e) {
            cache_.clear();
            last_error_ = e.what();
            load_failed_ = true;
            const std::filesystem::path bak = db_path_.string() + ".corrupt.bak";
            std::filesystem::copy_file(db_path_, bak, std::filesystem::copy_options::overwrite_existing, ec);
        }
    }

    void StateDB::save() const {
        if (load_failed_) {
            throw std::runtime_error("Refusing to overwrite unreadable state DB: " + last_error_);
        }
        std::vector<model::InstalledApp> apps;
        apps.reserve(cache_.size());
        for (const auto& [id, app] : cache_) {
            (void)id;
            apps.push_back(app);
        }
        parser::write_file_atomic(db_path_, parser::serialize_state_db(apps));
    }

    bool StateDB::is_installed(const std::string& app_id) const { return cache_.find(app_id) != cache_.end(); }

    std::string StateDB::get_version(const std::string& app_id) const {
        auto it = cache_.find(app_id);
        return (it != cache_.end()) ? it->second.version : std::string{};
    }

    std::optional<model::InstalledApp> StateDB::get(const std::string& app_id) const {
        auto it = cache_.find(app_id);
        if (it == cache_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::vector<model::InstalledApp> StateDB::list() const {
        std::vector<model::InstalledApp> out;
        out.reserve(cache_.size());
        for (const auto& [id, app] : cache_) {
            (void)id;
            out.push_back(app);
        }
        return out;
    }

    void StateDB::register_install(model::InstalledApp app) {
        cache_[app.id] = std::move(app);
        save();
    }

    void StateDB::unregister_install(const std::string& app_id) {
        cache_.erase(app_id);
        save();
    }

} // namespace ocapps::db
