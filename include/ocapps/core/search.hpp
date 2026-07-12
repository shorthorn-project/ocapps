#pragma once

#include <string>
#include <string_view>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::search {
    struct SearchItem
    {
        const model::Application* app;
        std::vector<std::string> tokens;
    };

    int get_edit_distance(std::string_view s1, std::string_view s2);

    std::vector<std::string> tokenize(std::string_view str);

    std::vector<SearchItem> build_idx(const std::vector<model::Repository>& repos);

    std::vector<const model::Application*> search(const std::vector<SearchItem>& index, std::string_view query);

} // namespace ocapps::search
