#pragma once

#include <string>
#include <string_view>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::search {

    struct SearchItem {
        const model::Package* pkg = nullptr;
        std::string id_lower;
        std::string name_lower;
        std::vector<std::string> id_name_tokens;
        std::vector<std::string> desc_tokens;
    };

    int get_edit_distance(std::string_view s1, std::string_view s2);
    std::vector<std::string> tokenize(std::string_view str);
    std::vector<SearchItem> build_idx(const std::vector<model::Repository>& repos);
    std::vector<const model::Package*> search(const std::vector<SearchItem>& index, std::string_view query);

} // namespace ocapps::search
