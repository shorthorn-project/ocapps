#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::repo {

    struct SyncOptions {
        bool force_update = false;
        bool insecure = false;
        std::filesystem::path ca_override;
    };

    struct SyncStats {
        size_t repos_synced = 0;
        size_t categories_downloaded = 0;
        size_t categories_skipped = 0;
    };

    std::vector<model::Source> load_sources_config(const std::filesystem::path& config_path);
    void save_sources_config(const std::filesystem::path& config_path, const std::vector<model::Source>& sources);
    bool add_source(const std::filesystem::path& config_path, const std::string& id, const std::string& path_or_url);
    bool remove_source(const std::filesystem::path& config_path, const std::string& id);

    std::vector<model::Repository> load_cache(const std::filesystem::path& cache_dir,
                                              const std::vector<model::Source>& active_sources,
                                              const SyncOptions& opts = {}, SyncStats* stats = nullptr);

    const model::Package* find_package(const std::vector<model::Repository>& repos, std::string_view pkg_id);

} // namespace ocapps::repo
