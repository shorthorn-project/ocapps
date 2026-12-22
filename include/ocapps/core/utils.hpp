#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include "ocapps/core/model.hpp"

namespace ocapps::utils {

    std::filesystem::path get_executable_directory();
    model::AppConfig initialize_config();
    std::string calculate_sha256(const std::filesystem::path& file_path);
    std::string utc_now_iso8601();
    std::string expand_env_vars(std::string_view input);

} // namespace ocapps::utils
