#include "ocapps/core/db.hpp"
#include <fstream>

namespace ocapps::db {

    std::string StateDB::trim(std::string s)
    {
        s.erase(0, s.find_first_not_of(" \t\r\n"));
        s.erase(s.find_last_not_of(" \t\r\n") + 1);
        return s;
    }

    StateDB::StateDB(std::filesystem::path db_path) : db_path_(std::move(db_path)) { load(); }

    void StateDB::load()
    {
        cache_.clear();

        std::ifstream file(db_path_.string());
        if (!file.is_open())
            return;

        std::string line;
        std::string cur_s;
        std::unordered_map<std::string, std::unordered_map<std::string, std::string>> parsed;

        while (std::getline(file, line))
        {
            line.erase(0, line.find_first_not_of(" \t\r\n"));
            line.erase(line.find_last_not_of(" \t\r\n") + 1);

            if (line.empty() || line.starts_with(';') || line.starts_with('#'))
                continue;

            if (line.starts_with('[') && line.ends_with(']'))
            {
                cur_s = line.substr(1, line.size() - 2);
                parsed[cur_s];
            }
            else
            {
                size_t eq_pos = line.find('=');
                if (eq_pos != std::string::npos)
                {
                    auto key = trim(line.substr(0, eq_pos));
                    auto val = trim(line.substr(eq_pos + 1));

                    if (val.size() >= 2 && val.starts_with('"') && val.ends_with('"'))
                        val = val.substr(1, val.size() - 2);

                    if (!cur_s.empty())
                        parsed[cur_s][key] = val;
                }
            }
        }

        for (const auto& [app_id, fields] : parsed)
        {
            InstalledApp app{.id = app_id};

            if (auto it = fields.find("version"); it != fields.end())
                app.version = it->second;

            if (auto it = fields.find("uninstall_key"); it != fields.end())
                app.uninstall_key = it->second;

            cache_[app_id] = app;
        }
    }

    void StateDB::save() const
    {
        if (db_path_.has_parent_path())
            std::filesystem::create_directories(db_path_.parent_path());

        std::ofstream file(db_path_.string());
        if (!file.is_open())
            return;

        for (const auto& [id, app] : cache_)
            file << "[" << id << "]\n"
                 << "version = \"" << app.version << "\"\n"
                 << "uninstall_key = \"" << app.uninstall_key << "\"\n\n";
    }

    bool StateDB::is_installed(const std::string& app_id) const { return cache_.find(app_id) != cache_.end(); }

    std::string StateDB::get_version(const std::string& app_id) const
    {
        auto it = cache_.find(app_id);
        return (it != cache_.end()) ? it->second.version : "";
    }

    void StateDB::register_install(const std::string& app_id, const std::string& version,
                                   const std::string& uninstall_key)
    {
        cache_[app_id] = {app_id, version, uninstall_key};
        save();
    }

    void StateDB::unregister_install(const std::string& app_id)
    {
        cache_.erase(app_id);
        save();
    }

} // namespace ocapps::db
