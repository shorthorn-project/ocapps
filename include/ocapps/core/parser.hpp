#pragma once

#include <istream>
#include <string>
#include "model.hpp"

namespace ocapps::parser {
    model::MainRepo parse_index(std::istream& is);
    model::Category parse_category(const std::string& category_id, std::istream& is);
} // namespace ocapps::parser
