#pragma once

#include <filesystem>
#include <string>

namespace ocapps::icon_extract {

    struct ExtractOptions {
        std::string hint_name;
        int target_size = 64;
    };

    bool extract_to_png(const std::filesystem::path& input, const std::filesystem::path& out_png,
                        const ExtractOptions& opts = {});

} // namespace ocapps::icon_extract
