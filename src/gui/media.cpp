#ifdef _WIN32
#include "ocapps/gui/media.hpp"

#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include "ocapps/core/net.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/gui/i18n.hpp"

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

namespace ocapps::gui::media {

    namespace {

        constexpr size_t kMaxMediaBytes = 8u * 1024u * 1024u;

        bool is_http_url(std::string_view s) {
            return s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0;
        }

        std::string lower_copy(std::string_view s) {
            std::string out(s);
            for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        uint64_t fnv1a_64(std::string_view s) {
            uint64_t h = 14695981039346656037ull;
            for (unsigned char c : s) {
                h ^= c;
                h *= 1099511628211ull;
            }
            return h;
        }

        std::string hex_hash(std::string_view s) {
            const uint64_t h1 = fnv1a_64(s);
            const uint64_t h2 = fnv1a_64(std::string(s) + "#ocapps");
            char buf[33]{};
            std::snprintf(buf, sizeof(buf), "%016llx%016llx", static_cast<unsigned long long>(h1),
                          static_cast<unsigned long long>(h2));
            return buf;
        }

        std::string guess_ext(std::string_view url) {
            const size_t q = url.find_first_of("?#");
            const std::string_view clean = (q == std::string_view::npos) ? url : url.substr(0, q);
            const size_t dot = clean.rfind('.');
            const size_t slash = clean.rfind('/');
            if (dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash)) {
                const std::string ext = lower_copy(clean.substr(dot));
                if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".gif" ||
                    ext == ".ico") {
                    return ext;
                }
            }
            return ".img";
        }

        bool decode_hicon_to_rgba(HICON icon, int size, DecodedImage& out) {
            if (!icon || size <= 0) return false;

            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = size;
            bmi.bmiHeader.biHeight = -size;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            HDC screen = GetDC(nullptr);
            HDC mem = CreateCompatibleDC(screen);

            void* bits_black = nullptr;
            void* bits_white = nullptr;
            HBITMAP bmp_black = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits_black, nullptr, 0);
            HBITMAP bmp_white = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits_white, nullptr, 0);

            bool ok = false;
            if (bmp_black && bmp_white && bits_black && bits_white) {
                std::memset(bits_black, 0x00, static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
                HGDIOBJ old = SelectObject(mem, bmp_black);
                DrawIconEx(mem, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);

                std::memset(bits_white, 0xFF, static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
                SelectObject(mem, bmp_white);
                DrawIconEx(mem, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
                SelectObject(mem, old);

                out.width = size;
                out.height = size;
                out.rgba.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
                const auto* pb = static_cast<const uint8_t*>(bits_black);
                const auto* pw = static_cast<const uint8_t*>(bits_white);
                const size_t pixels = static_cast<size_t>(size) * static_cast<size_t>(size);

                for (size_t i = 0; i < pixels; ++i) {
                    const uint8_t bb = pb[i * 4 + 0];
                    const uint8_t gb = pb[i * 4 + 1];
                    const uint8_t rb = pb[i * 4 + 2];
                    const uint8_t bw = pw[i * 4 + 0];
                    const uint8_t gw = pw[i * 4 + 1];
                    const uint8_t rw = pw[i * 4 + 2];

                    const int a_r = 255 - (static_cast<int>(rw) - static_cast<int>(rb));
                    const int a_g = 255 - (static_cast<int>(gw) - static_cast<int>(gb));
                    const int a_b = 255 - (static_cast<int>(bw) - static_cast<int>(bb));
                    const int alpha = std::clamp((a_r + a_g + a_b) / 3, 0, 255);

                    uint8_t r = 0, g = 0, b = 0;
                    if (alpha > 0) {
                        r = static_cast<uint8_t>(std::clamp((static_cast<int>(rb) * 255) / alpha, 0, 255));
                        g = static_cast<uint8_t>(std::clamp((static_cast<int>(gb) * 255) / alpha, 0, 255));
                        b = static_cast<uint8_t>(std::clamp((static_cast<int>(bb) * 255) / alpha, 0, 255));
                    }
                    out.rgba[i * 4 + 0] = r;
                    out.rgba[i * 4 + 1] = g;
                    out.rgba[i * 4 + 2] = b;
                    out.rgba[i * 4 + 3] = static_cast<uint8_t>(alpha);
                }
                ok = true;
            }

            if (bmp_black) DeleteObject(bmp_black);
            if (bmp_white) DeleteObject(bmp_white);
            DeleteDC(mem);
            ReleaseDC(nullptr, screen);
            return ok;
        }

        bool decode_ico_bytes(const std::vector<uint8_t>& data, int preferred_size, DecodedImage& out) {
            if (data.size() < 6) return false;
            const uint16_t reserved = static_cast<uint16_t>(data[0] | (data[1] << 8));
            const uint16_t type = static_cast<uint16_t>(data[2] | (data[3] << 8));
            const uint16_t count = static_cast<uint16_t>(data[4] | (data[5] << 8));
            if (reserved != 0 || type != 1 || count == 0) return false;
            if (data.size() < 6u + static_cast<size_t>(count) * 16u) return false;

            int best_idx = -1;
            int best_score = -1000000;
            uint32_t best_off = 0;
            uint32_t best_sz = 0;
            int best_dim = preferred_size;

            for (uint16_t i = 0; i < count; ++i) {
                const size_t e = 6u + static_cast<size_t>(i) * 16u;
                const int w = data[e + 0] == 0 ? 256 : static_cast<int>(data[e + 0]);
                const uint16_t bpp = static_cast<uint16_t>(data[e + 6] | (data[e + 7] << 8));
                uint32_t img_sz = 0;
                uint32_t img_off = 0;
                std::memcpy(&img_sz, &data[e + 8], 4);
                std::memcpy(&img_off, &data[e + 12], 4);
                if (img_sz == 0 || static_cast<size_t>(img_off) + static_cast<size_t>(img_sz) > data.size()) {
                    continue;
                }
                const int diff = std::abs(w - preferred_size);
                const int score = (w >= preferred_size ? 1000 : 0) - diff * 10 + static_cast<int>(bpp);
                if (score > best_score) {
                    best_score = score;
                    best_idx = i;
                    best_off = img_off;
                    best_sz = img_sz;
                    best_dim = w;
                }
            }
            if (best_idx < 0) return false;

            const uint8_t* ptr = data.data() + best_off;
            if (best_sz >= 8 && ptr[0] == 0x89 && ptr[1] == 'P' && ptr[2] == 'N' && ptr[3] == 'G') {
                int w = 0, h = 0, ch = 0;
                unsigned char* px = stbi_load_from_memory(ptr, static_cast<int>(best_sz), &w, &h, &ch, 4);
                if (!px || w <= 0 || h <= 0) {
                    if (px) stbi_image_free(px);
                    return false;
                }
                out.width = w;
                out.height = h;
                out.rgba.assign(px, px + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
                stbi_image_free(px);
                return true;
            }

            HICON hicon = CreateIconFromResourceEx(const_cast<PBYTE>(ptr), best_sz, TRUE, 0x00030000, best_dim,
                                                   best_dim, LR_DEFAULTCOLOR);
            if (!hicon) return false;
            const bool ok = decode_hicon_to_rgba(hicon, best_dim, out);
            DestroyIcon(hicon);
            return ok;
        }

        void resize_rgba_bilinear(const DecodedImage& src, int dst_w, int dst_h, std::vector<uint8_t>& dst) {
            dst.resize(static_cast<size_t>(dst_w) * static_cast<size_t>(dst_h) * 4u);
            if (src.width <= 0 || src.height <= 0 || src.rgba.empty()) return;

            const double scale_x = static_cast<double>(src.width) / static_cast<double>(dst_w);
            const double scale_y = static_cast<double>(src.height) / static_cast<double>(dst_h);
            const bool downscale = (scale_x > 1.5 || scale_y > 1.5);

            for (int y = 0; y < dst_h; ++y) {
                for (int x = 0; x < dst_w; ++x) {
                    double r = 0, g = 0, b = 0, a = 0;
                    if (downscale) {
                        const double x0 = x * scale_x;
                        const double y0 = y * scale_y;
                        const double x1 = std::min(static_cast<double>(src.width), (x + 1) * scale_x);
                        const double y1 = std::min(static_cast<double>(src.height), (y + 1) * scale_y);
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
                        const double fx = (x + 0.5) * scale_x - 0.5;
                        const double fy = (y + 0.5) * scale_y - 0.5;
                        const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, src.width - 1);
                        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, src.height - 1);
                        const int x1 = std::min(x0 + 1, src.width - 1);
                        const int y1 = std::min(y0 + 1, src.height - 1);
                        const double tx = std::clamp(fx - x0, 0.0, 1.0);
                        const double ty = std::clamp(fy - y0, 0.0, 1.0);
                        auto sample = [&](int sx, int sy, double wt) {
                            const size_t idx = (static_cast<size_t>(sy) * static_cast<size_t>(src.width) +
                                                static_cast<size_t>(sx)) *
                                4u;
                            r += src.rgba[idx + 0] * wt;
                            g += src.rgba[idx + 1] * wt;
                            b += src.rgba[idx + 2] * wt;
                            a += src.rgba[idx + 3] * wt;
                        };
                        sample(x0, y0, (1.0 - tx) * (1.0 - ty));
                        sample(x1, y0, tx * (1.0 - ty));
                        sample(x0, y1, (1.0 - tx) * ty);
                        sample(x1, y1, tx * ty);
                    }
                    const size_t out_idx =
                        (static_cast<size_t>(y) * static_cast<size_t>(dst_w) + static_cast<size_t>(x)) * 4u;
                    dst[out_idx + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(r)), 0, 255));
                    dst[out_idx + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(g)), 0, 255));
                    dst[out_idx + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(b)), 0, 255));
                    dst[out_idx + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(a)), 0, 255));
                }
            }
        }

        std::filesystem::path extract_cmd_exe(std::string_view cmd) {
            while (!cmd.empty() && cmd.front() == ' ') cmd.remove_prefix(1);
            if (cmd.empty()) return {};
            std::string path_s;
            if (cmd.front() == '"') {
                const size_t end = cmd.find('"', 1);
                if (end == std::string_view::npos) return {};
                path_s = std::string(cmd.substr(1, end - 1));
            } else {
                const size_t sp = cmd.find(' ');
                path_s = std::string(sp == std::string_view::npos ? cmd : cmd.substr(0, sp));
            }
            const std::filesystem::path p(utils::expand_env_vars(path_s));
            std::error_code ec;
            if (std::filesystem::is_regular_file(p, ec)) return p;
            return {};
        }

        std::string filename_from_url(std::string_view url) {
            const size_t q = url.find_first_of("?#");
            const std::string_view clean = (q == std::string_view::npos) ? url : url.substr(0, q);
            const size_t slash = clean.rfind('/');
            return std::string(slash == std::string_view::npos ? clean : clean.substr(slash + 1));
        }

    } // namespace

    bool decode_file(const std::filesystem::path& path, DecodedImage& out, int preferred_icon_size) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) return false;
        const auto sz = std::filesystem::file_size(path, ec);
        if (ec || sz == 0 || sz > kMaxMediaBytes) return false;

        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::vector<uint8_t> buf(static_cast<size_t>(sz));
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        if (!in) return false;

        if (buf.size() >= 6 && buf[0] == 0 && buf[1] == 0 && buf[2] == 1 && buf[3] == 0) {
            return decode_ico_bytes(buf, preferred_icon_size, out);
        }

        int w = 0, h = 0, ch = 0;
        unsigned char* px = stbi_load_from_memory(buf.data(), static_cast<int>(buf.size()), &w, &h, &ch, 4);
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

    HBITMAP create_dib_scaled(const DecodedImage& img, int target_w, int target_h, COLORREF bg_color) {
        if (img.width <= 0 || img.height <= 0 || target_w <= 0 || target_h <= 0) return nullptr;
        std::vector<uint8_t> scaled;
        resize_rgba_bilinear(img, target_w, target_h, scaled);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = target_w;
        bmi.bmiHeader.biHeight = -target_h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP bmp = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!bmp || !bits) {
            if (bmp) DeleteObject(bmp);
            return nullptr;
        }

        const int bg_r = GetRValue(bg_color);
        const int bg_g = GetGValue(bg_color);
        const int bg_b = GetBValue(bg_color);
        auto* dst = static_cast<uint8_t*>(bits);
        const size_t pixels = static_cast<size_t>(target_w) * static_cast<size_t>(target_h);

        for (size_t i = 0; i < pixels; ++i) {
            const int sr = scaled[i * 4 + 0];
            const int sg = scaled[i * 4 + 1];
            const int sb = scaled[i * 4 + 2];
            const int a = scaled[i * 4 + 3];
            const int inv = 255 - a;
            dst[i * 4 + 0] = static_cast<uint8_t>((sb * a + bg_b * inv) / 255);
            dst[i * 4 + 1] = static_cast<uint8_t>((sg * a + bg_g * inv) / 255);
            dst[i * 4 + 2] = static_cast<uint8_t>((sr * a + bg_r * inv) / 255);
            dst[i * 4 + 3] = 255;
        }
        return bmp;
    }

    HICON create_hicon_scaled(const DecodedImage& img, int size) {
        if (img.width <= 0 || img.height <= 0 || size <= 0) return nullptr;
        std::vector<uint8_t> scaled;
        resize_rgba_bilinear(img, size, size, scaled);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = size;
        bmi.bmiHeader.biHeight = -size;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP color_bmp = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!color_bmp || !bits) {
            if (color_bmp) DeleteObject(color_bmp);
            return nullptr;
        }

        auto* dst = static_cast<uint8_t*>(bits);
        const size_t mask_stride = (static_cast<size_t>(size) + 15u) / 16u * 2u;
        std::vector<uint8_t> mask_bits(mask_stride * static_cast<size_t>(size), 0u);

        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
                const uint8_t r = scaled[idx + 0];
                const uint8_t g = scaled[idx + 1];
                const uint8_t b = scaled[idx + 2];
                const uint8_t a = scaled[idx + 3];
                dst[idx + 0] = b;
                dst[idx + 1] = g;
                dst[idx + 2] = r;
                dst[idx + 3] = a;
                if (a < 64) {
                    mask_bits[static_cast<size_t>(y) * mask_stride + static_cast<size_t>(x / 8)] |=
                        static_cast<uint8_t>(0x80u >> (x & 7));
                }
            }
        }

        HBITMAP mask_bmp = CreateBitmap(size, size, 1, 1, mask_bits.data());
        HICON out_icon = nullptr;
        if (mask_bmp) {
            ICONINFO ii{};
            ii.fIcon = TRUE;
            ii.hbmMask = mask_bmp;
            ii.hbmColor = color_bmp;
            out_icon = CreateIconIndirect(&ii);
            DeleteObject(mask_bmp);
        }
        DeleteObject(color_bmp);
        return out_icon;
    }

    HICON extract_file_icon(const std::filesystem::path& path, int size) {
        if (path.empty()) return nullptr;
        const std::wstring wpath = path.wstring();
        HICON small_i = nullptr;
        HICON large_i = nullptr;
        if (ExtractIconExW(wpath.c_str(), 0, &large_i, &small_i, 1) > 0) {
            HICON picked = (size <= 20) ? small_i : large_i;
            HICON other = (size <= 20) ? large_i : small_i;
            if (!picked) {
                picked = other;
                other = nullptr;
            }
            if (other) DestroyIcon(other);
            if (picked) return picked;
        }
        SHFILEINFOW sfi{};
        const UINT flags = SHGFI_ICON | ((size <= 20) ? SHGFI_SMALLICON : SHGFI_LARGEICON);
        if (SHGetFileInfoW(wpath.c_str(), 0, &sfi, sizeof(sfi), flags) && sfi.hIcon) {
            return sfi.hIcon;
        }
        return nullptr;
    }

    HICON default_app_icon(int size) {
        SHFILEINFOW sfi{};
        const UINT flags = SHGFI_ICON | SHGFI_USEFILEATTRIBUTES | ((size <= 20) ? SHGFI_SMALLICON : SHGFI_LARGEICON);
        if (SHGetFileInfoW(L".exe", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), flags) && sfi.hIcon) {
            return sfi.hIcon;
        }
        return LoadIconW(nullptr, IDI_APPLICATION);
    }

    std::filesystem::path find_local_pkg_binary(const model::Package& eff, const model::InstalledApp* installed,
                                                const std::filesystem::path& cache_dir) {
        std::error_code ec;
        if (!eff.detect_file.empty()) {
            const std::filesystem::path p(utils::expand_env_vars(eff.detect_file));
            const std::string ext = lower_copy(p.extension().string());
            if ((ext == ".exe" || ext == ".msi") && std::filesystem::is_regular_file(p, ec)) {
                return p;
            }
        }
        if (installed) {
            if (!installed->install_dir.empty()) {
                const std::filesystem::path dir(utils::expand_env_vars(installed->install_dir));
                if (std::filesystem::is_directory(dir, ec)) {
                    std::filesystem::path fallback;
                    const std::string id_low = lower_copy(eff.id);
                    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                        if (!entry.is_regular_file(ec)) continue;
                        const std::string ext = lower_copy(entry.path().extension().string());
                        if (ext != ".exe") continue;
                        const std::string fn = lower_copy(entry.path().filename().string());
                        if (fn.find("unins") != std::string::npos) continue;
                        if (fn.find(id_low) != std::string::npos) return entry.path();
                        if (fallback.empty()) fallback = entry.path();
                    }
                    if (!fallback.empty()) return fallback;
                }
            }
            if (!installed->uninstall_cmd.empty()) {
                if (auto p = extract_cmd_exe(installed->uninstall_cmd); !p.empty()) {
                    return p;
                }
            }
        }
        if (!eff.url.empty() && !cache_dir.empty()) {
            const std::string fn = filename_from_url(eff.url);
            if (!fn.empty()) {
                const std::filesystem::path dl = cache_dir / "downloads" / fn;
                const std::string ext = lower_copy(dl.extension().string());
                if ((ext == ".exe" || ext == ".msi") && std::filesystem::is_regular_file(dl, ec)) {
                    return dl;
                }
            }
        }
        return {};
    }

    MediaCache::~MediaCache() { shutdown(); }

    void MediaCache::init(HWND notify_hwnd, UINT notify_msg, std::filesystem::path cache_dir,
                          std::filesystem::path ca_override, bool insecure) {
        shutdown();
        notify_hwnd_ = notify_hwnd;
        notify_msg_ = notify_msg;
        cache_dir_ = std::move(cache_dir);
        ca_override_ = std::move(ca_override);
        insecure_.store(insecure);
        stop_.store(false);
        fallback_small_ = default_app_icon(16);
        fallback_large_ = default_app_icon(48);
        worker_ = std::thread([this]() { worker_loop(); });
    }

    void MediaCache::set_insecure(bool insecure) { insecure_.store(insecure); }

    void MediaCache::shutdown() {
        stop_.store(true);
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        std::lock_guard<std::mutex> lock(mu_);
        queue_.clear();
        pending_.clear();
        for (auto& [k, pair] : pkg_icons_) {
            if (pair.small_icon && pair.small_icon != fallback_small_) DestroyIcon(pair.small_icon);
            if (pair.large_icon && pair.large_icon != fallback_large_) DestroyIcon(pair.large_icon);
        }
        pkg_icons_.clear();
        pkg_icon_from_custom_.clear();
        if (fallback_small_) {
            DestroyIcon(fallback_small_);
            fallback_small_ = nullptr;
        }
        if (fallback_large_) {
            DestroyIcon(fallback_large_);
            fallback_large_ = nullptr;
        }
    }

    void MediaCache::invalidate_pkg_icons() {
        std::lock_guard<std::mutex> lock(mu_);
        for (auto& [k, pair] : pkg_icons_) {
            if (pair.small_icon && pair.small_icon != fallback_small_) DestroyIcon(pair.small_icon);
            if (pair.large_icon && pair.large_icon != fallback_large_) DestroyIcon(pair.large_icon);
        }
        pkg_icons_.clear();
        pkg_icon_from_custom_.clear();
    }

    std::filesystem::path MediaCache::resolve_cache_path(const std::string& source) const {
        if (!is_http_url(source)) {
            return std::filesystem::path(source);
        }
        return cache_dir_ / "media" / (hex_hash(source) + guess_ext(source));
    }

    void MediaCache::request_image(const std::string& source, bool high_priority, int preferred_size) {
        if (source.empty()) return;
        std::lock_guard<std::mutex> lock(mu_);
        if (images_.count(source) || pending_.count(source) || failed_.count(source)) {
            return;
        }
        pending_.insert(source);
        if (high_priority) {
            queue_.push_front(Job{source, preferred_size});
        } else {
            queue_.push_back(Job{source, preferred_size});
        }
        cv_.notify_one();
    }

    std::shared_ptr<const DecodedImage> MediaCache::get_image(const std::string& source) const {
        std::lock_guard<std::mutex> lock(mu_);
        const auto it = images_.find(source);
        return (it != images_.end()) ? it->second : nullptr;
    }

    bool MediaCache::has_failed(const std::string& source) const {
        std::lock_guard<std::mutex> lock(mu_);
        return failed_.count(source) != 0;
    }

    IconPair MediaCache::get_or_build_pkg_icons(const std::string& pkg_key, const std::string& icon_source,
                                                const model::Package& eff, const model::InstalledApp* installed) {
        std::shared_ptr<const DecodedImage> decoded;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!icon_source.empty()) {
                if (const auto img_it = images_.find(icon_source); img_it != images_.end()) {
                    decoded = img_it->second;
                }
            }
            const auto it = pkg_icons_.find(pkg_key);
            if (it != pkg_icons_.end()) {
                if (!decoded || pkg_icon_from_custom_[pkg_key]) {
                    return it->second;
                }
                if (it->second.small_icon && it->second.small_icon != fallback_small_) {
                    DestroyIcon(it->second.small_icon);
                }
                if (it->second.large_icon && it->second.large_icon != fallback_large_) {
                    DestroyIcon(it->second.large_icon);
                }
                pkg_icons_.erase(it);
            }
        }

        IconPair pair{};
        bool from_custom = false;
        if (decoded) {
            pair.small_icon = create_hicon_scaled(*decoded, 16);
            pair.large_icon = create_hicon_scaled(*decoded, 48);
            from_custom = true;
        } else {
            if (!icon_source.empty()) {
                request_image(icon_source, false, 48);
            }
            const auto bin_path = find_local_pkg_binary(eff, installed, cache_dir_);
            if (!bin_path.empty()) {
                pair.small_icon = extract_file_icon(bin_path, 16);
                pair.large_icon = extract_file_icon(bin_path, 48);
            }
        }

        std::lock_guard<std::mutex> lock(mu_);
        if (!pair.small_icon) pair.small_icon = fallback_small_;
        if (!pair.large_icon) pair.large_icon = fallback_large_;
        pkg_icons_[pkg_key] = pair;
        pkg_icon_from_custom_[pkg_key] = from_custom;
        return pair;
    }

    void MediaCache::worker_loop() {
        while (!stop_.load()) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mu_);
                cv_.wait(lock, [this]() { return stop_.load() || !queue_.empty(); });
                if (stop_.load()) break;
                job = std::move(queue_.front());
                queue_.pop_front();
            }

            const std::filesystem::path local_path = resolve_cache_path(job.source);
            std::error_code ec;
            bool file_ready = std::filesystem::is_regular_file(local_path, ec);

            if (!file_ready && is_http_url(job.source)) {
                std::filesystem::create_directories(local_path.parent_path(), ec);
                net::DownloadOptions dl;
                dl.insecure = insecure_.load();
                dl.ca_override = ca_override_;
                dl.timeout_sec = 20;
                dl.cancel = &stop_;
                const auto res = net::download_file(job.source, local_path, dl);
                file_ready = res.ok && std::filesystem::is_regular_file(local_path, ec);
            }

            if (stop_.load()) break;

            auto img = std::make_shared<DecodedImage>();
            const bool decoded = file_ready && decode_file(local_path, *img, job.preferred_size);

            {
                std::lock_guard<std::mutex> lock(mu_);
                pending_.erase(job.source);
                if (decoded) {
                    images_[job.source] = img;
                } else {
                    failed_.insert(job.source);
                }
            }

            if (notify_hwnd_ && !stop_.load()) {
                auto* payload = new std::string(job.source);
                PostMessageW(notify_hwnd_, notify_msg_, 0, reinterpret_cast<LPARAM>(payload));
            }
        }
    }

} // namespace ocapps::gui::media
#endif
