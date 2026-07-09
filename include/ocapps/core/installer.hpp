#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ocapps/core/model.hpp"

namespace ocapps::installer {

    std::vector<model::Application>
    get_install_queue(const std::vector<model::Application>& selected_apps, const std::vector<model::Repository>& repos,
                      const std::function<bool(const std::string&)>& is_installed,
                      const std::function<std::string(const std::string&)>& get_installed_version);

} // namespace ocapps::installer
