#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include "ocapps/core/model.hpp"

namespace ocapps::utils {

    std::filesystem::path get_executable_directory();
    model::AppConfig initialize_config();
    std::string utc_now_iso8601();
    std::string expand_env_vars(std::string_view input);

    std::string lower_copy(std::string_view s);
    bool equals_ci(std::string_view a, std::string_view b);
    bool is_http_url(std::string_view s);

    bool is_safe_id(std::string_view id);
    std::optional<std::filesystem::path> safe_join_under(const std::filesystem::path& root, std::string_view rel);
    bool atomic_replace_file(const std::filesystem::path& src, const std::filesystem::path& dst,
                             std::string* err_out = nullptr);

} // namespace ocapps::utils
