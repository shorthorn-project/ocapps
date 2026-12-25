#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ocapps::image {

    struct RgbaImage {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> rgba;
    };

    bool is_png_sig(const uint8_t* p, size_t n);
    bool is_ico_sig(const uint8_t* p, size_t n);

    bool probe_image_info(const uint8_t* data, size_t size, int* w = nullptr, int* h = nullptr);
    bool decode_stbi_bytes(const uint8_t* p, size_t n, RgbaImage& out, size_t max_bytes = 16u * 1024u * 1024u);
    bool decode_dib_icon_frame(const uint8_t* p, size_t n, int hint_w, int hint_h, RgbaImage& out);
    bool decode_ico_bytes(const uint8_t* data, size_t data_sz, int target_size, RgbaImage& out,
                          int* best_score_out = nullptr);

    void resize_rgba(const RgbaImage& src, int dst_w, int dst_h, std::vector<uint8_t>& out_rgba);
    void resize_fit_square(const RgbaImage& src, int target_size, std::vector<uint8_t>& out_rgba);

} // namespace ocapps::image
