#pragma once

#include <string>
#include <string_view>
#include "ocapps/core/model.hpp"

namespace ocapps::version {

    int compare(std::string_view a, std::string_view b);
    bool satisfies(std::string_view installed_ver, std::string_view constraint);

    model::DepSpec parse_dep_spec(std::string_view raw);
    std::string format_dep_spec(const model::DepSpec& dep);

} // namespace ocapps::version
