#pragma once

#include <filesystem>
#include "model.hpp"
// #include "ocapps/core/model.hpp"

namespace ocapps::utils {

    std::filesystem::path get_executable_directory();

    void init_ssl_cert_path(const std::filesystem::path& base_path);

    model::AppConfig initialize_config();

} // namespace ocapps::utils
