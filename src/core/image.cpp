#include "ocapps/core/image.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#define STBI_NO_SIMD
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace ocapps::image {

    namespace {

        uint16_t rd16(const uint8_t* p) {
            return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
        }

        uint32_t rd32(const uint8_t* p) {
            return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
        }

        int32_t rdi32(const uint8_t* p) { return static_cast<int32_t>(rd32(p)); }

        int score_icon_frame(int w, int h, int bpp, int target_size, bool is_png) {
            const int dim = std::max(w, h);
            int score = (dim >= target_size) ? (4000 - (dim - target_size) * 4) : (1000 + dim * 30);
            if (bpp >= 32) score += 2000;
            else if (bpp >= 24) score += 1400;
            else if (bpp >= 8) score += 800;
            else if (bpp >= 4) score += 300;
            if (is_png) score += 150;
            return score;
        }

        void resample_into(const RgbaImage& src, int dst_w, int dst_h, int out_stride_px, int ox, int oy,
                           std::vector<uint8_t>& out_rgba) {
            if (src.width <= 0 || src.height <= 0 || dst_w <= 0 || dst_h <= 0 || src.rgba.empty()) return;

            const double sx_ratio = static_cast<double>(src.width) / dst_w;
            const double sy_ratio = static_cast<double>(src.height) / dst_h;
            const bool downscale = (sx_ratio > 1.35 || sy_ratio > 1.35);

            for (int y = 0; y < dst_h; ++y) {
                for (int x = 0; x < dst_w; ++x) {
                    double r = 0, g = 0, b = 0, a = 0;
                    if (downscale) {
                        const double x0 = x * sx_ratio;
                        const double y0 = y * sy_ratio;
                        const double x1 = std::min(static_cast<double>(src.width), (x + 1) * sx_ratio);
                        const double y1 = std::min(static_cast<double>(src.height), (y + 1) * sy_ratio);
                        const int ix0 = std::max(0, static_cast<int>(std::floor(x0)));
                        const int iy0 = std::max(0, static_cast<int>(std::floor(y0)));
                        const int ix1 = std::min(src.width - 1, static_cast<int>(std::ceil(x1)) - 1);
                        const int iy1 = std::min(src.height - 1, static_cast<int>(std::ceil(y1)) - 1);
                        double wsum = 0.0;
                        for (int sy = iy0; sy <= iy1; ++sy) {
                            const double wy = std::min(y1, sy + 1.0) - std::max(y0, static_cast<double>(sy));
                            if (wy <= 0.0) continue;
                            for (int sx = ix0; sx <= ix1; ++sx) {
                                const double wx = std::min(x1, sx + 1.0) - std::max(x0, static_cast<double>(sx));
                                const double w = wx * wy;
                                if (w <= 0.0) continue;
                                const size_t idx = (static_cast<size_t>(sy) * static_cast<size_t>(src.width) +
                                                    static_cast<size_t>(sx)) *
                                    4u;
                                const double pa = src.rgba[idx + 3] / 255.0;
                                r += src.rgba[idx + 0] * pa * w;
                                g += src.rgba[idx + 1] * pa * w;
                                b += src.rgba[idx + 2] * pa * w;
                                a += pa * w;
                                wsum += w;
                            }
                        }
                        if (wsum > 0.0) {
                            a /= wsum;
                            if (a > 1e-5) {
                                r /= (wsum * a);
                                g /= (wsum * a);
                                b /= (wsum * a);
                            } else {
                                r = g = b = 0.0;
                            }
                        }
                        a *= 255.0;
                    } else {
                        const double fx = (x + 0.5) * sx_ratio - 0.5;
                        const double fy = (y + 0.5) * sy_ratio - 0.5;
                        const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, src.width - 1);
                        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, src.height - 1);
                        const int x1 = std::min(x0 + 1, src.width - 1);
                        const int y1 = std::min(y0 + 1, src.height - 1);
                        const double tx = std::clamp(fx - x0, 0.0, 1.0);
                        const double ty = std::clamp(fy - y0, 0.0, 1.0);
                        double w_alpha = 0.0;
                        auto sample = [&](int sx, int sy, double wt) {
                            const size_t idx = (static_cast<size_t>(sy) * static_cast<size_t>(src.width) +
                                                static_cast<size_t>(sx)) *
                                4u;
                            const double pa = src.rgba[idx + 3] / 255.0;
                            r += src.rgba[idx + 0] * pa * wt;
                            g += src.rgba[idx + 1] * pa * wt;
                            b += src.rgba[idx + 2] * pa * wt;
                            a += src.rgba[idx + 3] * wt;
                            w_alpha += pa * wt;
                        };
                        sample(x0, y0, (1.0 - tx) * (1.0 - ty));
                        sample(x1, y0, tx * (1.0 - ty));
                        sample(x0, y1, (1.0 - tx) * ty);
                        sample(x1, y1, tx * ty);
                        if (w_alpha > 1e-5) {
                            r /= w_alpha;
                            g /= w_alpha;
                            b /= w_alpha;
                        } else {
                            r = g = b = 0.0;
                        }
                    }

                    const size_t di = (static_cast<size_t>(oy + y) * static_cast<size_t>(out_stride_px) +
                                       static_cast<size_t>(ox + x)) *
                        4u;
                    out_rgba[di + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(r)), 0, 255));
                    out_rgba[di + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(g)), 0, 255));
                    out_rgba[di + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(b)), 0, 255));
                    out_rgba[di + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(a)), 0, 255));
                }
            }
        }

    } // namespace

    bool is_png_sig(const uint8_t* p, size_t n) {
        return p && n >= 8 && p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G' && p[4] == 0x0D &&
            p[5] == 0x0A && p[6] == 0x1A && p[7] == 0x0A;
    }

    bool is_ico_sig(const uint8_t* p, size_t n) {
        return p && n >= 6 && p[0] == 0 && p[1] == 0 && p[2] == 1 && p[3] == 0 && rd16(p + 4) > 0;
    }

    bool probe_image_info(const uint8_t* data, size_t size, int* w, int* h) {
        if (!data || size == 0 || size > 16u * 1024u * 1024u) return false;
        int iw = 0, ih = 0, ic = 0;
        if (stbi_info_from_memory(data, static_cast<int>(size), &iw, &ih, &ic) && iw > 0 && ih > 0) {
            if (w) *w = iw;
            if (h) *h = ih;
            return true;
        }
        return false;
    }

    bool decode_stbi_bytes(const uint8_t* p, size_t n, RgbaImage& out, size_t max_bytes) {
        if (!p || n == 0 || n > max_bytes) return false;
        int w = 0, h = 0, ch = 0;
        unsigned char* px = stbi_load_from_memory(p, static_cast<int>(n), &w, &h, &ch, 4);
        if (!px || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
            if (px) stbi_image_free(px);
            return false;
        }
        out.width = w;
        out.height = h;
        out.rgba.assign(px, px + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
        stbi_image_free(px);
        return true;
    }

    bool decode_dib_icon_frame(const uint8_t* p, size_t n, int hint_w, int hint_h, RgbaImage& out) {
        if (!p || n < 40) return false;
        const uint32_t hdr_sz = rd32(p);
        if (hdr_sz < 40 || hdr_sz > n) return false;

        const int w = rdi32(p + 4);
        const int raw_h = rdi32(p + 8);
        const uint16_t bpp = rd16(p + 14);
        const uint32_t comp = rd32(p + 16);
        const uint32_t clr_used = rd32(p + 32);

        if (w <= 0 || w > 1024 || raw_h == 0 || raw_h == INT32_MIN) return false;
        if (comp != 0 && comp != 3) return false;
        if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) return false;

        const bool top_down = raw_h < 0;
        const int abs_h = std::abs(raw_h);
        int h = abs_h;
        bool has_and_mask = false;
        if (hint_h > 0 && abs_h == hint_h * 2) {
            h = hint_h;
            has_and_mask = true;
        } else if (hint_w > 0 && abs_h == w * 2) {
            h = w;
            has_and_mask = true;
        } else if (abs_h % 2 == 0 && abs_h / 2 == w) {
            h = abs_h / 2;
            has_and_mask = true;
        }
        if (h <= 0 || h > 1024) return false;

        size_t pal_off = hdr_sz;
        if (comp == 3 && hdr_sz == 40) {
            if (12u > n - pal_off) return false;
            pal_off += 12u;
        }
        uint32_t pal_count = 0;
        if (bpp <= 8) {
            pal_count = (clr_used > 0 && clr_used <= (1u << bpp)) ? clr_used : (1u << bpp);
        }
        const size_t pal_bytes = static_cast<size_t>(pal_count) * 4u;
        if (pal_bytes > n - pal_off) return false;
        const uint8_t* pal = p + pal_off;

        const size_t xor_off = pal_off + pal_bytes;
        const size_t xor_stride = ((static_cast<size_t>(w) * bpp + 31u) / 32u) * 4u;
        const size_t xor_bytes = xor_stride * static_cast<size_t>(h);
        if (xor_bytes > n - xor_off) return false;
        const uint8_t* xor_ptr = p + xor_off;

        const size_t and_off = xor_off + xor_bytes;
        const size_t and_stride = ((static_cast<size_t>(w) + 31u) / 32u) * 4u;
        const size_t and_bytes = and_stride * static_cast<size_t>(h);
        const uint8_t* and_ptr = (has_and_mask && and_bytes <= n - and_off) ? (p + and_off) : nullptr;

        out.width = w;
        out.height = h;
        out.rgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0u);

        bool any_nonzero_alpha = false;
        for (int row = 0; row < h; ++row) {
            const int dst_y = top_down ? row : (h - 1 - row);
            const uint8_t* src_row = xor_ptr + static_cast<size_t>(row) * xor_stride;
            const uint8_t* mask_row = and_ptr ? (and_ptr + static_cast<size_t>(row) * and_stride) : nullptr;

            for (int x = 0; x < w; ++x) {
                uint8_t r = 0, g = 0, b = 0, a = 255;
                if (bpp == 32) {
                    b = src_row[x * 4 + 0];
                    g = src_row[x * 4 + 1];
                    r = src_row[x * 4 + 2];
                    a = src_row[x * 4 + 3];
                    if (a != 0) any_nonzero_alpha = true;
                } else if (bpp == 24) {
                    b = src_row[x * 3 + 0];
                    g = src_row[x * 3 + 1];
                    r = src_row[x * 3 + 2];
                } else if (bpp == 8) {
                    const uint8_t idx = src_row[x];
                    if (idx < pal_count) {
                        b = pal[idx * 4 + 0];
                        g = pal[idx * 4 + 1];
                        r = pal[idx * 4 + 2];
                    }
                } else if (bpp == 4) {
                    const uint8_t byte = src_row[x / 2];
                    const uint8_t idx = (x & 1) ? (byte & 0x0Fu) : (byte >> 4);
                    if (idx < pal_count) {
                        b = pal[idx * 4 + 0];
                        g = pal[idx * 4 + 1];
                        r = pal[idx * 4 + 2];
                    }
                } else if (bpp == 1) {
                    const uint8_t idx = (src_row[x / 8] >> (7 - (x & 7))) & 1u;
                    if (idx < pal_count) {
                        b = pal[idx * 4 + 0];
                        g = pal[idx * 4 + 1];
                        r = pal[idx * 4 + 2];
                    }
                }

                if (bpp != 32 && mask_row) {
                    const bool masked = ((mask_row[x / 8] >> (7 - (x & 7))) & 1u) != 0;
                    a = masked ? 0u : 255u;
                }

                const size_t di = (static_cast<size_t>(dst_y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
                out.rgba[di + 0] = r;
                out.rgba[di + 1] = g;
                out.rgba[di + 2] = b;
                out.rgba[di + 3] = a;
            }
        }

        if (bpp == 32 && !any_nonzero_alpha) {
            for (int row = 0; row < h; ++row) {
                const int dst_y = top_down ? row : (h - 1 - row);
                const uint8_t* mask_row = and_ptr ? (and_ptr + static_cast<size_t>(row) * and_stride) : nullptr;
                for (int x = 0; x < w; ++x) {
                    const size_t di =
                        (static_cast<size_t>(dst_y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
                    const bool masked = mask_row && (((mask_row[x / 8] >> (7 - (x & 7))) & 1u) != 0);
                    out.rgba[di + 3] = masked ? 0u : 255u;
                }
            }
        }
        return true;
    }

    bool decode_ico_bytes(const uint8_t* data, size_t data_sz, int target_size, RgbaImage& out, int* best_score_out) {
        if (!is_ico_sig(data, data_sz)) return false;
        const uint16_t count = rd16(data + 4);
        if (static_cast<size_t>(count) * 16u > data_sz - 6u) return false;

        struct Cand {
            int score = 0;
            int w = 0;
            int h = 0;
            uint32_t off = 0;
            uint32_t sz = 0;
        };
        std::vector<Cand> cands;
        cands.reserve(count);

        for (uint16_t i = 0; i < count; ++i) {
            const size_t e = 6u + static_cast<size_t>(i) * 16u;
            const int w = data[e + 0] == 0 ? 256 : static_cast<int>(data[e + 0]);
            const int h = data[e + 1] == 0 ? 256 : static_cast<int>(data[e + 1]);
            const int bpp = static_cast<int>(rd16(data + e + 6));
            const uint32_t sz = rd32(data + e + 8);
            const uint32_t off = rd32(data + e + 12);
            if (sz == 0 || off > data_sz || sz > data_sz - off) continue;
            const bool png = is_png_sig(data + off, sz);
            const int eff_bpp = (bpp == 0 && png) ? 32 : bpp;
            cands.push_back(Cand{score_icon_frame(w, h, eff_bpp, target_size, png), w, h, off, sz});
        }

        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });

        for (const auto& c : cands) {
            const uint8_t* ptr = data + c.off;
            const bool ok =
                is_png_sig(ptr, c.sz) ? decode_stbi_bytes(ptr, c.sz, out) : decode_dib_icon_frame(ptr, c.sz, c.w, c.h, out);
            if (ok) {
                if (best_score_out) *best_score_out = c.score;
                return true;
            }
        }
        return false;
    }

    void resize_rgba(const RgbaImage& src, int dst_w, int dst_h, std::vector<uint8_t>& out_rgba) {
        if (dst_w <= 0 || dst_h <= 0) {
            out_rgba.clear();
            return;
        }
        out_rgba.assign(static_cast<size_t>(dst_w) * static_cast<size_t>(dst_h) * 4u, 0u);
        resample_into(src, dst_w, dst_h, dst_w, 0, 0, out_rgba);
    }

    void resize_fit_square(const RgbaImage& src, int target_size, std::vector<uint8_t>& out_rgba) {
        if (target_size <= 0) {
            out_rgba.clear();
            return;
        }
        out_rgba.assign(static_cast<size_t>(target_size) * static_cast<size_t>(target_size) * 4u, 0u);
        if (src.width <= 0 || src.height <= 0 || src.rgba.empty()) return;

        const double scale =
            std::min(static_cast<double>(target_size) / src.width, static_cast<double>(target_size) / src.height);
        const int dst_w = std::clamp(static_cast<int>(std::lround(src.width * scale)), 1, target_size);
        const int dst_h = std::clamp(static_cast<int>(std::lround(src.height * scale)), 1, target_size);
        resample_into(src, dst_w, dst_h, target_size, (target_size - dst_w) / 2, (target_size - dst_h) / 2, out_rgba);
    }

} // namespace ocapps::image
