#include "ocapps/core/icon_extract.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string_view>
#include <unordered_map>
#include <vector>

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

#ifdef OCAPPS_ENABLE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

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

namespace ocapps::icon_extract {

    namespace {

        constexpr size_t kMaxEntryBytes = 96u * 1024u * 1024u;
        constexpr size_t kMaxImageBytes = 16u * 1024u * 1024u;
        constexpr uint32_t kEndOfChain = 0xFFFFFFFEu;
        constexpr uint32_t kFreeSect = 0xFFFFFFFFu;
        constexpr uint32_t kFatSect = 0xFFFFFFFDu;
        constexpr uint32_t kDifatSect = 0xFFFFFFFCu;

        struct RgbaImage {
            int width = 0;
            int height = 0;
            std::vector<uint8_t> rgba;
        };

        uint16_t rd16(const uint8_t* p) {
            return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
        }

        uint32_t rd32(const uint8_t* p) {
            return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
        }

        int32_t rdi32(const uint8_t* p) { return static_cast<int32_t>(rd32(p)); }

        std::string lower_copy(std::string_view s) {
            std::string out(s);
            for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        bool is_png_sig(const uint8_t* p, size_t n) {
            return n >= 8 && p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G' && p[4] == 0x0D &&
                p[5] == 0x0A && p[6] == 0x1A && p[7] == 0x0A;
        }

        bool is_ico_sig(const uint8_t* p, size_t n) {
            return n >= 6 && p[0] == 0 && p[1] == 0 && p[2] == 1 && p[3] == 0 && rd16(p + 4) > 0;
        }

        bool is_pe_sig(const uint8_t* p, size_t n) {
            if (n < 64 || p[0] != 'M' || p[1] != 'Z') return false;
            const uint32_t pe_off = rd32(p + 60);
            return static_cast<size_t>(pe_off) + 24u <= n && std::memcmp(p + pe_off, "PE\0\0", 4) == 0;
        }

        bool is_cfbf_sig(const uint8_t* p, size_t n) {
            static constexpr uint8_t kMagic[8] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
            return n >= 512 && std::memcmp(p, kMagic, 8) == 0;
        }

        bool is_zip_sig(const uint8_t* p, size_t n) {
            return n >= 4 && p[0] == 'P' && p[1] == 'K' && p[2] == 3 && p[3] == 4;
        }

        bool decode_stbi_bytes(const uint8_t* p, size_t n, RgbaImage& out) {
            if (!p || n == 0 || n > kMaxImageBytes) return false;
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
            if (n < 40) return false;
            const uint32_t hdr_sz = rd32(p);
            if (hdr_sz < 40 || hdr_sz > n) return false;

            const int w = rdi32(p + 4);
            const int raw_h = rdi32(p + 8);
            const uint16_t bpp = rd16(p + 14);
            const uint32_t comp = rd32(p + 16);
            const uint32_t clr_used = rd32(p + 32);

            if (w <= 0 || w > 1024 || raw_h == 0) return false;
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
                pal_off += 12u;
            }
            uint32_t pal_count = 0;
            if (bpp <= 8) {
                pal_count = (clr_used > 0 && clr_used <= (1u << bpp)) ? clr_used : (1u << bpp);
            }
            const size_t pal_bytes = static_cast<size_t>(pal_count) * 4u;
            if (pal_off + pal_bytes > n) return false;
            const uint8_t* pal = p + pal_off;

            const size_t xor_off = pal_off + pal_bytes;
            const size_t xor_stride = ((static_cast<size_t>(w) * bpp + 31u) / 32u) * 4u;
            const size_t xor_bytes = xor_stride * static_cast<size_t>(h);
            if (xor_off + xor_bytes > n) return false;
            const uint8_t* xor_ptr = p + xor_off;

            const size_t and_off = xor_off + xor_bytes;
            const size_t and_stride = ((static_cast<size_t>(w) + 31u) / 32u) * 4u;
            const size_t and_bytes = and_stride * static_cast<size_t>(h);
            const uint8_t* and_ptr = (has_and_mask && and_off + and_bytes <= n) ? (p + and_off) : nullptr;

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

        int score_icon_frame(int w, int h, int bpp, int target_size, bool is_png) {
            const int dim = std::max(w, h);
            int score = 0;
            if (dim >= target_size) {
                score += 4000 - (dim - target_size) * 4;
            } else {
                score += 1000 + dim * 30;
            }
            if (bpp >= 32) score += 2000;
            else if (bpp >= 24) score += 1400;
            else if (bpp >= 8) score += 800;
            else if (bpp >= 4) score += 300;
            if (is_png) score += 150;
            return score;
        }

        bool decode_ico_bytes(const uint8_t* data, size_t data_sz, int target_size, RgbaImage& out,
                              int* best_score_out = nullptr) {
            if (!is_ico_sig(data, data_sz)) return false;
            const uint16_t count = rd16(data + 4);
            if (data_sz < 6u + static_cast<size_t>(count) * 16u) return false;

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
                if (sz == 0 || static_cast<size_t>(off) + static_cast<size_t>(sz) > data_sz) continue;
                const bool png = is_png_sig(data + off, sz);
                const int eff_bpp = (bpp == 0 && png) ? 32 : bpp;
                cands.push_back(Cand{score_icon_frame(w, h, eff_bpp, target_size, png), w, h, off, sz});
            }

            std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });

            for (const auto& c : cands) {
                const uint8_t* ptr = data + c.off;
                bool ok = false;
                if (is_png_sig(ptr, c.sz)) {
                    ok = decode_stbi_bytes(ptr, c.sz, out);
                } else {
                    ok = decode_dib_icon_frame(ptr, c.sz, c.w, c.h, out);
                }
                if (ok) {
                    if (best_score_out) *best_score_out = c.score;
                    return true;
                }
            }
            return false;
        }

        struct PeSec {
            uint32_t vaddr = 0;
            uint32_t vsize = 0;
            uint32_t raw_ptr = 0;
            uint32_t raw_size = 0;
        };

        bool pe_rva_to_off(const std::vector<PeSec>& secs, uint32_t rva, uint64_t& off) {
            for (const auto& s : secs) {
                const uint32_t span = std::max(s.vsize, s.raw_size);
                if (rva >= s.vaddr && rva < s.vaddr + span) {
                    const uint32_t delta = rva - s.vaddr;
                    if (delta >= s.raw_size) return false;
                    off = static_cast<uint64_t>(s.raw_ptr) + delta;
                    return true;
                }
            }
            return false;
        }

        struct RsrcData {
            uint32_t rva = 0;
            uint32_t size = 0;
        };

        bool pe_first_leaf(const uint8_t* rsrc, size_t rsrc_sz, uint32_t dir_off, RsrcData& out) {
            if (static_cast<size_t>(dir_off) + 16u > rsrc_sz) return false;
            const uint32_t total = static_cast<uint32_t>(rd16(rsrc + dir_off + 12)) + rd16(rsrc + dir_off + 14);
            for (uint32_t i = 0; i < total; ++i) {
                const size_t e = static_cast<size_t>(dir_off) + 16u + static_cast<size_t>(i) * 8u;
                if (e + 8u > rsrc_sz) return false;
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((sub & 0x80000000u) == 0 && static_cast<size_t>(sub) + 16u <= rsrc_sz) {
                    out.rva = rd32(rsrc + sub);
                    out.size = rd32(rsrc + sub + 4);
                    if (out.size > 0) return true;
                }
            }
            return false;
        }

        bool decode_pe_icon(const uint8_t* data, size_t data_sz, int target_size, RgbaImage& out) {
            if (!is_pe_sig(data, data_sz)) return false;
            const uint32_t pe_off = rd32(data + 60);
            const uint16_t num_secs = rd16(data + pe_off + 6);
            const uint16_t opt_sz = rd16(data + pe_off + 20);
            const size_t opt_off = static_cast<size_t>(pe_off) + 24u;
            if (opt_off + opt_sz > data_sz || opt_sz < 120) return false;

            const uint16_t magic = rd16(data + opt_off);
            const size_t dd_off = (magic == 0x20bu) ? (opt_off + 112u) : (magic == 0x10bu ? (opt_off + 96u) : 0u);
            if (dd_off == 0u || dd_off + 24u > opt_off + opt_sz) return false;

            const uint32_t rsrc_rva = rd32(data + dd_off + 16u);
            const uint32_t rsrc_va_sz = rd32(data + dd_off + 20u);
            if (rsrc_rva == 0 || rsrc_va_sz < 16) return false;

            const size_t sec_off = opt_off + opt_sz;
            if (sec_off + static_cast<size_t>(num_secs) * 40u > data_sz) return false;
            std::vector<PeSec> secs;
            secs.reserve(num_secs);
            for (uint16_t i = 0; i < num_secs; ++i) {
                const uint8_t* sp = data + sec_off + static_cast<size_t>(i) * 40u;
                secs.push_back(PeSec{rd32(sp + 12), rd32(sp + 8), rd32(sp + 20), rd32(sp + 16)});
            }

            uint64_t rsrc_file_off = 0;
            if (!pe_rva_to_off(secs, rsrc_rva, rsrc_file_off) || rsrc_file_off >= data_sz) return false;
            const size_t rsrc_sz = static_cast<size_t>(std::min<uint64_t>(rsrc_va_sz, data_sz - rsrc_file_off));
            const uint8_t* rsrc = data + rsrc_file_off;
            if (rsrc_sz < 16) return false;

            uint32_t grp_dir = 0;
            uint32_t ico_dir = 0;
            const uint32_t root_total = static_cast<uint32_t>(rd16(rsrc + 12)) + rd16(rsrc + 14);
            for (uint32_t i = 0; i < root_total; ++i) {
                const size_t e = 16u + static_cast<size_t>(i) * 8u;
                if (e + 8u > rsrc_sz) break;
                const uint32_t id = rd32(rsrc + e);
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((id & 0x80000000u) == 0 && (sub & 0x80000000u) != 0) {
                    if (id == 14u) grp_dir = sub & 0x7FFFFFFFu;
                    else if (id == 3u) ico_dir = sub & 0x7FFFFFFFu;
                }
            }
            if (grp_dir == 0 || ico_dir == 0 || static_cast<size_t>(grp_dir) + 16u > rsrc_sz ||
                static_cast<size_t>(ico_dir) + 16u > rsrc_sz) {
                return false;
            }

            std::unordered_map<uint16_t, RsrcData> icon_map;
            const uint32_t ico_total = static_cast<uint32_t>(rd16(rsrc + ico_dir + 12)) + rd16(rsrc + ico_dir + 14);
            for (uint32_t i = 0; i < ico_total; ++i) {
                const size_t e = static_cast<size_t>(ico_dir) + 16u + static_cast<size_t>(i) * 8u;
                if (e + 8u > rsrc_sz) break;
                const uint32_t id = rd32(rsrc + e);
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((id & 0x80000000u) == 0 && (sub & 0x80000000u) != 0) {
                    RsrcData rd{};
                    if (pe_first_leaf(rsrc, rsrc_sz, sub & 0x7FFFFFFFu, rd)) {
                        icon_map[static_cast<uint16_t>(id & 0xFFFFu)] = rd;
                    }
                }
            }

            const uint32_t grp_total = static_cast<uint32_t>(rd16(rsrc + grp_dir + 12)) + rd16(rsrc + grp_dir + 14);
            bool found_any = false;
            int best_group_score = -1000000;
            RgbaImage best_img;

            for (uint32_t gi = 0; gi < grp_total; ++gi) {
                const size_t e = static_cast<size_t>(grp_dir) + 16u + static_cast<size_t>(gi) * 8u;
                if (e + 8u > rsrc_sz) break;
                const uint32_t sub = rd32(rsrc + e + 4);
                if ((sub & 0x80000000u) == 0) continue;

                RsrcData grp_data{};
                if (!pe_first_leaf(rsrc, rsrc_sz, sub & 0x7FFFFFFFu, grp_data) || grp_data.size < 6) continue;
                uint64_t grp_off = 0;
                if (!pe_rva_to_off(secs, grp_data.rva, grp_off) || grp_off + grp_data.size > data_sz) continue;

                const uint8_t* gp = data + grp_off;
                if (rd16(gp) != 0 || rd16(gp + 2) != 1) continue;
                const uint16_t icon_count = rd16(gp + 4);
                if (icon_count == 0 || 6u + static_cast<size_t>(icon_count) * 14u > grp_data.size) continue;

                struct FrameRef {
                    uint8_t hdr[8];
                    const uint8_t* ptr;
                    uint32_t sz;
                };
                std::vector<FrameRef> frames;
                frames.reserve(icon_count);
                for (uint16_t k = 0; k < icon_count; ++k) {
                    const uint8_t* ge = gp + 6u + static_cast<size_t>(k) * 14u;
                    const auto it = icon_map.find(rd16(ge + 12));
                    if (it == icon_map.end()) continue;
                    uint64_t foff = 0;
                    if (!pe_rva_to_off(secs, it->second.rva, foff) || foff + it->second.size > data_sz) continue;
                    FrameRef fr{};
                    std::memcpy(fr.hdr, ge, 8);
                    fr.ptr = data + foff;
                    fr.sz = it->second.size;
                    frames.push_back(fr);
                }
                if (frames.empty()) continue;

                std::vector<uint8_t> ico_buf;
                const uint16_t n = static_cast<uint16_t>(frames.size());
                uint32_t total_sz = 6u + static_cast<uint32_t>(n) * 16u;
                for (const auto& f : frames) total_sz += f.sz;
                ico_buf.resize(total_sz);
                ico_buf[0] = 0;
                ico_buf[1] = 0;
                ico_buf[2] = 1;
                ico_buf[3] = 0;
                ico_buf[4] = static_cast<uint8_t>(n & 0xFFu);
                ico_buf[5] = static_cast<uint8_t>(n >> 8);
                uint32_t off = 6u + static_cast<uint32_t>(n) * 16u;
                for (size_t k = 0; k < frames.size(); ++k) {
                    uint8_t* ent = ico_buf.data() + 6u + k * 16u;
                    std::memcpy(ent, frames[k].hdr, 8);
                    std::memcpy(ent + 8, &frames[k].sz, 4);
                    std::memcpy(ent + 12, &off, 4);
                    std::memcpy(ico_buf.data() + off, frames[k].ptr, frames[k].sz);
                    off += frames[k].sz;
                }

                RgbaImage cand_img;
                int fscore = 0;
                if (decode_ico_bytes(ico_buf.data(), ico_buf.size(), target_size, cand_img, &fscore)) {
                    const int gscore = fscore + (gi == 0 ? 500 : 0);
                    if (!found_any || gscore > best_group_score) {
                        found_any = true;
                        best_group_score = gscore;
                        best_img = std::move(cand_img);
                    }
                }
            }

            if (found_any) {
                out = std::move(best_img);
                return true;
            }
            return false;
        }

        std::string decode_msi_stream_name(const uint8_t* utf16_bytes, size_t byte_len) {
            static constexpr char kAlpha[65] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._";
            std::string out;
            const size_t chars = byte_len / 2u;
            for (size_t i = 0; i < chars; ++i) {
                const uint16_t c = rd16(utf16_bytes + i * 2u);
                if (c == 0) break;
                if (c >= 0x3800u && c < 0x4800u) {
                    const uint16_t v = static_cast<uint16_t>(c - 0x3800u);
                    out.push_back(kAlpha[v & 63u]);
                    out.push_back(kAlpha[(v >> 6) & 63u]);
                } else if (c >= 0x4800u && c < 0x4840u) {
                    out.push_back(kAlpha[c - 0x4800u]);
                } else if (c == 0x4840u) {
                    out.push_back('!');
                } else if (c < 128u) {
                    out.push_back(static_cast<char>(c));
                }
            }
            return out;
        }

#ifdef OCAPPS_ENABLE_LIBARCHIVE
        bool decode_libarchive_memory(const uint8_t* data, size_t size, const std::string& hint_name, int target_size,
                                      RgbaImage& out);
#endif

        bool decode_msi_icon(const uint8_t* data, size_t data_sz, const std::string& hint_name, int target_size,
                             RgbaImage& out) {
            if (!is_cfbf_sig(data, data_sz)) return false;

            const uint16_t major_ver = rd16(data + 26);
            const uint16_t sec_shift = rd16(data + 30);
            const uint16_t mini_shift = rd16(data + 32);
            if ((sec_shift != 9 && sec_shift != 12) || mini_shift < 3 || mini_shift > sec_shift) return false;

            const size_t sec_sz = size_t{1} << sec_shift;
            const size_t mini_sz = size_t{1} << mini_shift;
            const uint32_t first_dir = rd32(data + 48);
            const uint32_t mini_cutoff = rd32(data + 56);
            const uint32_t first_minifat = rd32(data + 60);
            const uint32_t num_minifat = rd32(data + 64);
            const uint32_t first_difat = rd32(data + 68);
            const uint32_t num_difat = rd32(data + 72);

            auto sector_ptr = [&](uint32_t sec) -> const uint8_t* {
                const uint64_t off = (static_cast<uint64_t>(sec) + 1ull) * sec_sz;
                if (off + sec_sz > data_sz) return nullptr;
                return data + off;
            };

            std::vector<uint32_t> fat_secs;
            for (int i = 0; i < 109; ++i) {
                const uint32_t s = rd32(data + 76 + i * 4);
                if (s < kDifatSect) fat_secs.push_back(s);
            }
            uint32_t cur_difat = first_difat;
            for (uint32_t step = 0; step < num_difat && cur_difat < kDifatSect && step < 1024; ++step) {
                const uint8_t* dp = sector_ptr(cur_difat);
                if (!dp) break;
                const size_t entries = sec_sz / 4u - 1u;
                for (size_t i = 0; i < entries; ++i) {
                    const uint32_t s = rd32(dp + i * 4u);
                    if (s < kDifatSect) fat_secs.push_back(s);
                }
                cur_difat = rd32(dp + entries * 4u);
            }

            std::vector<uint32_t> fat;
            fat.reserve(fat_secs.size() * (sec_sz / 4u));
            for (uint32_t fs : fat_secs) {
                const uint8_t* fp = sector_ptr(fs);
                if (!fp) break;
                for (size_t i = 0; i < sec_sz / 4u; ++i) {
                    fat.push_back(rd32(fp + i * 4u));
                }
            }
            if (fat.empty()) return false;

            auto read_fat_chain = [&](uint32_t start, uint64_t max_bytes) -> std::vector<uint8_t> {
                std::vector<uint8_t> buf;
                if (start >= fat.size() || max_bytes == 0 || max_bytes > kMaxEntryBytes) return buf;
                buf.reserve(static_cast<size_t>(std::min<uint64_t>(max_bytes, 4u * 1024u * 1024u)));
                uint32_t cur = start;
                const size_t max_hops = std::min<size_t>(fat.size(), static_cast<size_t>(max_bytes / sec_sz) + 8u);
                for (size_t hop = 0; hop < max_hops && cur < fat.size(); ++hop) {
                    const uint8_t* sp = sector_ptr(cur);
                    if (!sp) break;
                    const size_t take = static_cast<size_t>(std::min<uint64_t>(sec_sz, max_bytes - buf.size()));
                    buf.insert(buf.end(), sp, sp + take);
                    if (buf.size() >= max_bytes) break;
                    const uint32_t nxt = fat[cur];
                    if (nxt >= kDifatSect || nxt == kEndOfChain || nxt == kFreeSect || nxt == kFatSect) break;
                    cur = nxt;
                }
                return buf;
            };

            std::vector<uint32_t> minifat;
            if (num_minifat > 0 && first_minifat < fat.size()) {
                const auto mf_raw = read_fat_chain(first_minifat, static_cast<uint64_t>(num_minifat) * sec_sz);
                minifat.reserve(mf_raw.size() / 4u);
                for (size_t i = 0; i + 4u <= mf_raw.size(); i += 4u) {
                    minifat.push_back(rd32(mf_raw.data() + i));
                }
            }

            const auto dir_raw = read_fat_chain(first_dir, 8u * 1024u * 1024u);
            if (dir_raw.size() < 128) return false;

            struct StreamEntry {
                std::string name;
                uint32_t start_sec = kEndOfChain;
                uint64_t size = 0;
                int score = 0;
            };

            uint32_t mini_root_sec = kEndOfChain;
            uint64_t mini_root_sz = 0;
            std::vector<StreamEntry> streams;
            std::vector<StreamEntry> cab_streams;
            const std::string hint_low = lower_copy(hint_name);

            for (size_t off = 0; off + 128u <= dir_raw.size(); off += 128u) {
                const uint8_t* de = dir_raw.data() + off;
                const uint16_t name_bytes = std::min<uint16_t>(rd16(de + 64), 64u);
                const uint8_t obj_type = de[66];
                const uint32_t ssec = rd32(de + 116);
                uint64_t ssz = rd32(de + 120);
                if (major_ver >= 4) {
                    ssz |= static_cast<uint64_t>(rd32(de + 124)) << 32;
                }

                if (obj_type == 5) {
                    mini_root_sec = ssec;
                    mini_root_sz = ssz;
                } else if (obj_type == 2 && ssz >= 64 && ssz <= kMaxEntryBytes) {
                    const std::string decoded_name = decode_msi_stream_name(de, name_bytes);
                    const std::string low = lower_copy(decoded_name);
                    if (ssz <= kMaxImageBytes) {
                        int sc = 0;
                        if (low.rfind("icon.", 0) == 0) sc += 300;
                        else if (low.find("icon") != std::string::npos) sc += 150;
                        else if (low.rfind("binary.", 0) == 0) sc -= 80;
                        if (!hint_low.empty() && low.find(hint_low) != std::string::npos) sc += 80;
                        if (low.find("unins") != std::string::npos || low.find("banner") != std::string::npos ||
                            low.find("dialog") != std::string::npos) {
                            sc -= 200;
                        }
                        streams.push_back(StreamEntry{decoded_name, ssec, ssz, sc});
                    }
                    const bool is_cab_name = low.size() >= 4 && low.compare(low.size() - 4, 4, ".cab") == 0;
                    const bool is_large_blob = !decoded_name.empty() && decoded_name[0] != '!' &&
                                               static_cast<unsigned char>(decoded_name[0]) >= 32 && ssz >= 65536;
                    if (is_cab_name || is_large_blob) {
                        cab_streams.push_back(StreamEntry{decoded_name, ssec, ssz, is_cab_name ? 100 : 10});
                    }
                }
            }

            std::vector<uint8_t> ministream;
            if (mini_root_sz > 0 && mini_root_sec < fat.size()) {
                ministream = read_fat_chain(mini_root_sec, mini_root_sz);
            }

            auto read_stream = [&](const StreamEntry& se) -> std::vector<uint8_t> {
                if (se.size < mini_cutoff && !ministream.empty() && !minifat.empty()) {
                    std::vector<uint8_t> buf;
                    buf.reserve(static_cast<size_t>(se.size));
                    uint32_t cur = se.start_sec;
                    const size_t max_hops = std::min<size_t>(minifat.size(), static_cast<size_t>(se.size / mini_sz) + 8u);
                    for (size_t hop = 0; hop < max_hops && cur < minifat.size(); ++hop) {
                        const uint64_t moff = static_cast<uint64_t>(cur) * mini_sz;
                        if (moff >= ministream.size()) break;
                        const size_t avail = static_cast<size_t>(std::min<uint64_t>(mini_sz, ministream.size() - moff));
                        const size_t take = static_cast<size_t>(std::min<uint64_t>(avail, se.size - buf.size()));
                        buf.insert(buf.end(), ministream.data() + moff, ministream.data() + moff + take);
                        if (buf.size() >= se.size) break;
                        const uint32_t nxt = minifat[cur];
                        if (nxt >= kDifatSect) break;
                        cur = nxt;
                    }
                    return buf;
                }
                return read_fat_chain(se.start_sec, se.size);
            };

            std::sort(streams.begin(), streams.end(),
                      [](const StreamEntry& a, const StreamEntry& b) { return a.score > b.score; });

            for (const auto& se : streams) {
                if (se.score < 0) continue;
                const auto bytes = read_stream(se);
                if (bytes.size() < 64) continue;
                if (is_ico_sig(bytes.data(), bytes.size()) &&
                    decode_ico_bytes(bytes.data(), bytes.size(), target_size, out)) {
                    return true;
                }
                if (is_pe_sig(bytes.data(), bytes.size()) &&
                    decode_pe_icon(bytes.data(), bytes.size(), target_size, out)) {
                    return true;
                }
                if (is_png_sig(bytes.data(), bytes.size()) && decode_stbi_bytes(bytes.data(), bytes.size(), out)) {
                    return true;
                }
            }

#ifdef OCAPPS_ENABLE_LIBARCHIVE
            std::sort(cab_streams.begin(), cab_streams.end(),
                      [](const StreamEntry& a, const StreamEntry& b) { return a.score > b.score; });
            for (const auto& ce : cab_streams) {
                const auto bytes = read_stream(ce);
                if (bytes.size() >= 64 && std::memcmp(bytes.data(), "MSCF", 4) == 0 &&
                    decode_libarchive_memory(bytes.data(), bytes.size(), hint_name, target_size, out)) {
                    return true;
                }
            }
#else
            (void)cab_streams;
#endif
            return false;
        }

        int score_candidate_name(std::string_view rel_path, uint64_t size_bytes, const std::string& hint_low) {
            const std::filesystem::path p(rel_path);
            const std::string ext = lower_copy(p.extension().string());
            const std::string fn = lower_copy(p.filename().string());
            const std::string stem = lower_copy(p.stem().string());

            int sc = -1000;
            if (ext == ".exe") sc = 100;
            else if (ext == ".ico") sc = 90;
            else if (ext == ".png") sc = 70;
            else if (ext == ".dll") sc = 20;
            else return -1000;

            if (!hint_low.empty() && stem.find(hint_low) != std::string::npos) sc += 70;
            if (ext == ".ico" || ext == ".png") {
                if (stem == "icon" || stem == "app" || stem == "logo" || stem.find("icon") != std::string::npos) {
                    sc += 25;
                }
            }
            static constexpr const char* kBadTokens[] = {"unins", "updater", "update", "crash", "helper", "redist",
                                                         "vc_redist", "dxsetup", "elevate", "reporter", "launcher"};
            for (const char* bad : kBadTokens) {
                if (fn.find(bad) != std::string::npos) sc -= 140;
            }
            if (ext == ".exe") {
                sc += static_cast<int>(std::min<uint64_t>(25u, size_bytes / (256u * 1024u)));
            }
            const int depth = static_cast<int>(std::count(rel_path.begin(), rel_path.end(), '/')) +
                static_cast<int>(std::count(rel_path.begin(), rel_path.end(), '\\'));
            sc -= depth * 8;
            return sc;
        }

        bool decode_any_blob(const uint8_t* data, size_t n, const std::string& hint_name, int target_size,
                             RgbaImage& out) {
            if (!data || n == 0) return false;
            if (is_ico_sig(data, n)) return decode_ico_bytes(data, n, target_size, out);
            if (is_pe_sig(data, n)) return decode_pe_icon(data, n, target_size, out);
            if (is_cfbf_sig(data, n)) return decode_msi_icon(data, n, hint_name, target_size, out);
            return decode_stbi_bytes(data, n, out);
        }

        bool decode_zip_icon(const std::filesystem::path& zip_path, const std::string& hint_name, int target_size,
                             RgbaImage& out) {
            mz_zip_archive zip{};
            if (!mz_zip_reader_init_file(&zip, zip_path.string().c_str(), 0)) return false;

            struct ZipCand {
                mz_uint index = 0;
                int score = 0;
            };
            const std::string hint_low = lower_copy(hint_name);
            const mz_uint count = mz_zip_reader_get_num_files(&zip);
            std::vector<ZipCand> cands;

            for (mz_uint i = 0; i < count; ++i) {
                if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
                mz_zip_archive_file_stat st{};
                if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;
                if (st.m_uncomp_size == 0 || st.m_uncomp_size > kMaxEntryBytes) continue;
                const int sc = score_candidate_name(st.m_filename, st.m_uncomp_size, hint_low);
                if (sc > -500) cands.push_back(ZipCand{i, sc});
            }

            std::sort(cands.begin(), cands.end(), [](const ZipCand& a, const ZipCand& b) { return a.score > b.score; });

            bool ok = false;
            for (const auto& c : cands) {
                size_t sz = 0;
                void* mem = mz_zip_reader_extract_to_heap(&zip, c.index, &sz, 0);
                if (!mem) continue;
                ok = decode_any_blob(static_cast<const uint8_t*>(mem), sz, hint_name, target_size, out);
                mz_free(mem);
                if (ok) break;
            }
            mz_zip_reader_end(&zip);
            return ok;
        }

#ifdef OCAPPS_ENABLE_LIBARCHIVE
        template <typename OpenFn>
        bool decode_libarchive_common(OpenFn open_arc, const std::string& hint_name, int target_size,
                                      bool allow_extensionless, RgbaImage& out) {
            struct ArcCand {
                std::string name;
                int score = 0;
            };
            const std::string hint_low = lower_copy(hint_name);
            std::vector<ArcCand> cands;
            std::vector<ArcCand> fallback_cands;

            archive* a1 = open_arc();
            if (!a1) return false;
            archive_entry* ent = nullptr;
            while (archive_read_next_header(a1, &ent) == ARCHIVE_OK) {
                const char* pn = archive_entry_pathname(ent);
                const int64_t sz = archive_entry_size(ent);
                if (pn && archive_entry_filetype(ent) == AE_IFREG && sz > 0 &&
                    static_cast<uint64_t>(sz) <= kMaxEntryBytes) {
                    const int sc = score_candidate_name(pn, static_cast<uint64_t>(sz), hint_low);
                    if (sc > -500) {
                        cands.push_back(ArcCand{pn, sc});
                    } else if (allow_extensionless && sz >= 8192 &&
                               std::filesystem::path(pn).extension().empty()) {
                        const std::string low = lower_copy(pn);
                        const int fsc = (!hint_low.empty() && low.find(hint_low) != std::string::npos) ? 50 : 0;
                        fallback_cands.push_back(ArcCand{pn, fsc});
                    }
                }
                archive_read_data_skip(a1);
            }
            archive_read_free(a1);
            if (cands.empty()) cands = std::move(fallback_cands);
            if (cands.empty()) return false;

            std::sort(cands.begin(), cands.end(), [](const ArcCand& x, const ArcCand& y) { return x.score > y.score; });
            if (cands.size() > 6) cands.resize(6);

            std::unordered_map<std::string, std::vector<uint8_t>> extracted;
            archive* a2 = open_arc();
            if (!a2) return false;
            while (archive_read_next_header(a2, &ent) == ARCHIVE_OK) {
                const char* pn = archive_entry_pathname(ent);
                bool wanted = false;
                if (pn) {
                    for (const auto& c : cands) {
                        if (c.name == pn) {
                            wanted = true;
                            break;
                        }
                    }
                }
                if (wanted) {
                    std::vector<uint8_t> buf;
                    uint8_t chunk[32768];
                    la_ssize_t r = 0;
                    while ((r = archive_read_data(a2, chunk, sizeof(chunk))) > 0) {
                        if (buf.size() + static_cast<size_t>(r) > kMaxEntryBytes) {
                            buf.clear();
                            break;
                        }
                        buf.insert(buf.end(), chunk, chunk + r);
                    }
                    if (!buf.empty()) extracted[pn] = std::move(buf);
                } else {
                    archive_read_data_skip(a2);
                }
            }
            archive_read_free(a2);

            for (const auto& c : cands) {
                const auto it = extracted.find(c.name);
                if (it == extracted.end()) continue;
                if (decode_any_blob(it->second.data(), it->second.size(), hint_name, target_size, out)) {
                    return true;
                }
            }
            return false;
        }

        bool decode_libarchive_icon(const std::filesystem::path& arc_path, const std::string& hint_name,
                                    int target_size, RgbaImage& out) {
            auto open_arc = [&]() -> archive* {
                archive* a = archive_read_new();
                archive_read_support_filter_all(a);
                archive_read_support_format_all(a);
                if (archive_read_open_filename(a, arc_path.string().c_str(), 16384) != ARCHIVE_OK) {
                    archive_read_free(a);
                    return nullptr;
                }
                return a;
            };
            return decode_libarchive_common(open_arc, hint_name, target_size, false, out);
        }

        bool decode_libarchive_memory(const uint8_t* data, size_t size, const std::string& hint_name, int target_size,
                                      RgbaImage& out) {
            auto open_arc = [&]() -> archive* {
                archive* a = archive_read_new();
                archive_read_support_filter_all(a);
                archive_read_support_format_all(a);
                if (archive_read_open_memory(a, data, size) != ARCHIVE_OK) {
                    archive_read_free(a);
                    return nullptr;
                }
                return a;
            };
            return decode_libarchive_common(open_arc, hint_name, target_size, true, out);
        }
#endif

        bool read_file_bytes(const std::filesystem::path& p, size_t max_bytes, std::vector<uint8_t>& out) {
            std::error_code ec;
            const uint64_t fsz = std::filesystem::file_size(p, ec);
            if (ec || fsz == 0 || fsz > max_bytes) return false;
            std::ifstream in(p, std::ios::binary);
            if (!in) return false;
            out.resize(static_cast<size_t>(fsz));
            in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
            return static_cast<bool>(in);
        }

        bool decode_directory_icon(const std::filesystem::path& dir, const std::string& hint_name, int target_size,
                                   RgbaImage& out) {
            struct DirCand {
                std::filesystem::path path;
                int score = 0;
            };
            const std::string hint_low = lower_copy(hint_name);
            std::vector<DirCand> cands;
            std::error_code ec;

            auto scan = [&](const std::filesystem::path& cur, int depth) {
                for (const auto& entry : std::filesystem::directory_iterator(cur, ec)) {
                    if (entry.is_regular_file(ec)) {
                        const uint64_t sz = entry.file_size(ec);
                        if (ec || sz == 0 || sz > kMaxEntryBytes) continue;
                        const auto rel = std::filesystem::relative(entry.path(), dir, ec);
                        const int sc = score_candidate_name(rel.string(), sz, hint_low);
                        if (sc > -500) cands.push_back(DirCand{entry.path(), sc});
                    } else if (depth == 0 && entry.is_directory(ec)) {
                        for (const auto& sub : std::filesystem::directory_iterator(entry.path(), ec)) {
                            if (!sub.is_regular_file(ec)) continue;
                            const uint64_t sz = sub.file_size(ec);
                            if (ec || sz == 0 || sz > kMaxEntryBytes) continue;
                            const auto rel = std::filesystem::relative(sub.path(), dir, ec);
                            const int sc = score_candidate_name(rel.string(), sz, hint_low);
                            if (sc > -500) cands.push_back(DirCand{sub.path(), sc});
                        }
                    }
                }
            };
            scan(dir, 0);

            std::sort(cands.begin(), cands.end(), [](const DirCand& a, const DirCand& b) { return a.score > b.score; });
            for (const auto& c : cands) {
                std::vector<uint8_t> buf;
                if (read_file_bytes(c.path, kMaxEntryBytes, buf) &&
                    decode_any_blob(buf.data(), buf.size(), hint_name, target_size, out)) {
                    return true;
                }
            }
            return false;
        }

        void resize_fit_square(const RgbaImage& src, int target_size, std::vector<uint8_t>& out_rgba) {
            out_rgba.assign(static_cast<size_t>(target_size) * static_cast<size_t>(target_size) * 4u, 0u);
            if (src.width <= 0 || src.height <= 0 || src.rgba.empty()) return;

            const double scale =
                std::min(static_cast<double>(target_size) / src.width, static_cast<double>(target_size) / src.height);
            const int dst_w = std::clamp(static_cast<int>(std::lround(src.width * scale)), 1, target_size);
            const int dst_h = std::clamp(static_cast<int>(std::lround(src.height * scale)), 1, target_size);
            const int ox = (target_size - dst_w) / 2;
            const int oy = (target_size - dst_h) / 2;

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

                    const size_t di = (static_cast<size_t>(oy + y) * static_cast<size_t>(target_size) +
                                       static_cast<size_t>(ox + x)) *
                        4u;
                    out_rgba[di + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(r)), 0, 255));
                    out_rgba[di + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(g)), 0, 255));
                    out_rgba[di + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(b)), 0, 255));
                    out_rgba[di + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(a)), 0, 255));
                }
            }
        }

        bool write_rgba_png(const std::filesystem::path& out_png, const uint8_t* rgba, int w, int h) {
            size_t png_sz = 0;
            void* png = tdefl_write_image_to_png_file_in_memory_ex(rgba, w, h, 4, &png_sz, 6, MZ_FALSE);
            if (!png || png_sz == 0) {
                if (png) mz_free(png);
                return false;
            }
            std::error_code ec;
            if (out_png.has_parent_path()) {
                std::filesystem::create_directories(out_png.parent_path(), ec);
            }
            std::ofstream out(out_png, std::ios::binary | std::ios::trunc);
            bool ok = false;
            if (out) {
                out.write(static_cast<const char*>(png), static_cast<std::streamsize>(png_sz));
                ok = out.good();
            }
            mz_free(png);
            return ok;
        }

    } // namespace

    bool extract_to_rgba(const std::filesystem::path& input, RgbaBitmap& out, const ExtractOptions& opts) {
        std::error_code ec;
        if (!std::filesystem::exists(input, ec)) return false;
        const int target = std::clamp(opts.target_size, 16, 256);

        RgbaImage img;
        bool ok = false;

        if (std::filesystem::is_directory(input, ec)) {
            ok = decode_directory_icon(input, opts.hint_name, target, img);
        } else if (std::filesystem::is_regular_file(input, ec)) {
            std::array<uint8_t, 512> head{};
            size_t head_got = 0;
            {
                std::ifstream f(input, std::ios::binary);
                if (!f) return false;
                f.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
                head_got = static_cast<size_t>(f.gcount());
            }
            if (head_got < 4) return false;

            if (is_zip_sig(head.data(), head_got)) {
                ok = decode_zip_icon(input, opts.hint_name, target, img);
            } else {
                std::vector<uint8_t> buf;
                if (read_file_bytes(input, kMaxEntryBytes, buf)) {
                    ok = decode_any_blob(buf.data(), buf.size(), opts.hint_name, target, img);
                }
            }
#ifdef OCAPPS_ENABLE_LIBARCHIVE
            if (!ok) {
                ok = decode_libarchive_icon(input, opts.hint_name, target, img);
            }
#endif
        }

        if (!ok || img.width <= 0 || img.height <= 0 || img.rgba.empty()) {
            return false;
        }

        out.width = target;
        out.height = target;
        resize_fit_square(img, target, out.pixels);
        return true;
    }

    bool save_rgba_png(const RgbaBitmap& bmp, const std::filesystem::path& out_png) {
        if (bmp.width <= 0 || bmp.height <= 0 ||
            bmp.pixels.size() < static_cast<size_t>(bmp.width) * static_cast<size_t>(bmp.height) * 4u) {
            return false;
        }
        return write_rgba_png(out_png, bmp.pixels.data(), bmp.width, bmp.height);
    }

    bool decode_image_file_rgba(const std::filesystem::path& image_path, RgbaBitmap& out) {
        std::vector<uint8_t> buf;
        if (!read_file_bytes(image_path, kMaxImageBytes, buf)) return false;
        RgbaImage img;
        bool ok = false;
        if (is_ico_sig(buf.data(), buf.size())) {
            ok = decode_ico_bytes(buf.data(), buf.size(), 64, img);
        } else {
            ok = decode_stbi_bytes(buf.data(), buf.size(), img);
        }
        if (!ok || img.width <= 0 || img.height <= 0 || img.rgba.empty()) return false;
        out.width = img.width;
        out.height = img.height;
        out.pixels = std::move(img.rgba);
        return true;
    }

    bool extract_to_png(const std::filesystem::path& input, const std::filesystem::path& out_png,
                        const ExtractOptions& opts) {
        RgbaBitmap bmp;
        if (!extract_to_rgba(input, bmp, opts)) return false;
        return save_rgba_png(bmp, out_png);
    }

} // namespace ocapps::icon_extract
