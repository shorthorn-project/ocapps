#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "ocapps/core/model.hpp"

namespace ocapps::repo {

    struct Source
    {
        std::string id;
        std::string path_or_url;
    };

    std::vector<Source> load_sources_config(const std::filesystem::path& config_path);

    std::vector<model::Repository> load_cache(const std::filesystem::path& cache_dir,
                                              const std::vector<Source>& active_sources, bool force_update = false);

} // namespace ocapps::repo
