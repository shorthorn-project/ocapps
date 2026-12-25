#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ocapps::icon_extract {

    struct ExtractOptions {
        std::string hint_name;
        int target_size = 64;
    };

    struct RgbaBitmap {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> pixels;
    };

    bool extract_to_rgba(const std::filesystem::path& input, RgbaBitmap& out, const ExtractOptions& opts = {});
    bool save_rgba_png(const RgbaBitmap& bmp, const std::filesystem::path& out_png);
    bool decode_image_file_rgba(const std::filesystem::path& image_path, RgbaBitmap& out);

    bool extract_to_png(const std::filesystem::path& input, const std::filesystem::path& out_png,
                        const ExtractOptions& opts = {});

} // namespace ocapps::icon_extract
