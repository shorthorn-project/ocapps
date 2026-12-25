#ifdef _WIN32
#include "ocapps/gui/media.hpp"

#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include "ocapps/core/net.hpp"
#include "ocapps/core/utils.hpp"

namespace ocapps::gui::media {

    namespace {

        constexpr size_t kMaxMediaBytes = 8u * 1024u * 1024u;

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
            const size_t slash = clean.find_last_of("/\\");
            if (dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash)) {
                const std::string ext = utils::lower_copy(clean.substr(dot));
                if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".gif" ||
                    ext == ".ico") {
                    return ext;
                }
            }
            return ".img";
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
            const size_t slash = clean.find_last_of("/\\");
            std::string_view name = (slash == std::string_view::npos) ? clean : clean.substr(slash + 1);
            if (!utils::is_safe_id(name)) return {};
            return std::string(name);
        }

        bool is_safe_local_media_path(std::string_view source) {
            if (source.empty()) return false;
            if (source.starts_with("\\\\") || source.starts_with("//")) return false;
            std::filesystem::path p(source);
            for (const auto& part : p) {
                if (part == "..") return false;
            }
            return true;
        }

        HBITMAP rgba_to_dib(const uint8_t* rgba, int w, int h, COLORREF bg_color) {
            if (!rgba || w <= 0 || h <= 0) return nullptr;
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h;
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
            const size_t pixels = static_cast<size_t>(w) * static_cast<size_t>(h);

            for (size_t i = 0; i < pixels; ++i) {
                const int sr = rgba[i * 4 + 0];
                const int sg = rgba[i * 4 + 1];
                const int sb = rgba[i * 4 + 2];
                const int a = rgba[i * 4 + 3];
                const int inv = 255 - a;
                dst[i * 4 + 0] = static_cast<uint8_t>((sb * a + bg_b * inv) / 255);
                dst[i * 4 + 1] = static_cast<uint8_t>((sg * a + bg_g * inv) / 255);
                dst[i * 4 + 2] = static_cast<uint8_t>((sr * a + bg_r * inv) / 255);
                dst[i * 4 + 3] = 255;
            }
            return bmp;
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

        if (image::is_ico_sig(buf.data(), buf.size())) {
            return image::decode_ico_bytes(buf.data(), buf.size(), preferred_icon_size, out);
        }
        return image::decode_stbi_bytes(buf.data(), buf.size(), out, kMaxMediaBytes);
    }

    HBITMAP create_dib_scaled(const DecodedImage& img, int target_w, int target_h, COLORREF bg_color) {
        if (img.width <= 0 || img.height <= 0 || target_w <= 0 || target_h <= 0) return nullptr;
        std::vector<uint8_t> scaled;
        image::resize_rgba(img, target_w, target_h, scaled);
        return rgba_to_dib(scaled.data(), target_w, target_h, bg_color);
    }

    HBITMAP create_dib_full(const DecodedImage& img, COLORREF bg_color) {
        if (img.width <= 0 || img.height <= 0 || img.rgba.empty()) return nullptr;
        return rgba_to_dib(img.rgba.data(), img.width, img.height, bg_color);
    }

    HICON create_hicon_scaled(const DecodedImage& img, int size) {
        if (img.width <= 0 || img.height <= 0 || size <= 0) return nullptr;
        std::vector<uint8_t> scaled;
        image::resize_rgba(img, size, size, scaled);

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
            const std::string ext = utils::lower_copy(p.extension().string());
            if ((ext == ".exe" || ext == ".msi") && std::filesystem::is_regular_file(p, ec)) {
                return p;
            }
        }
        if (installed) {
            if (!installed->install_dir.empty()) {
                const std::filesystem::path dir(utils::expand_env_vars(installed->install_dir));
                if (std::filesystem::is_directory(dir, ec)) {
                    std::filesystem::path fallback;
                    const std::string id_low = utils::lower_copy(eff.id);
                    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                        std::error_code item_ec;
                        if (!entry.is_regular_file(item_ec) || item_ec) continue;
                        if (!utils::equals_ci(entry.path().extension().string(), ".exe")) continue;
                        const std::string fn = utils::lower_copy(entry.path().filename().string());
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
                const std::string ext = utils::lower_copy(dl.extension().string());
                if ((ext == ".exe" || ext == ".msi") && std::filesystem::is_regular_file(dl, ec)) {
                    return dl;
                }
            }
        }
        return {};
    }

    MediaCache::~MediaCache() { shutdown(); }

    void MediaCache::retire_icon_locked(HICON ico) {
        if (ico && ico != fallback_small_ && ico != fallback_large_) {
            retired_icons_.push_back(ico);
        }
    }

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
        local_queued_.clear();
        for (auto& [k, pair] : pkg_icons_) {
            if (pair.small_icon && pair.small_icon != fallback_small_) DestroyIcon(pair.small_icon);
            if (pair.large_icon && pair.large_icon != fallback_large_) DestroyIcon(pair.large_icon);
        }
        pkg_icons_.clear();
        pkg_icon_from_custom_.clear();
        for (HICON h : retired_icons_) DestroyIcon(h);
        retired_icons_.clear();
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
        local_queued_.clear();
        for (auto& [k, pair] : pkg_icons_) {
            if (pair.small_icon && pair.small_icon != fallback_small_) DestroyIcon(pair.small_icon);
            if (pair.large_icon && pair.large_icon != fallback_large_) DestroyIcon(pair.large_icon);
        }
        pkg_icons_.clear();
        pkg_icon_from_custom_.clear();
        for (HICON h : retired_icons_) DestroyIcon(h);
        retired_icons_.clear();
    }

    std::filesystem::path MediaCache::resolve_cache_path(const std::string& source) const {
        if (!utils::is_http_url(source)) {
            if (!is_safe_local_media_path(source)) return {};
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
        Job job;
        job.is_local_exe = false;
        job.source = source;
        job.preferred_size = preferred_size;
        if (high_priority) queue_.push_front(std::move(job));
        else queue_.push_back(std::move(job));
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
                retire_icon_locked(it->second.small_icon);
                retire_icon_locked(it->second.large_icon);
                pkg_icons_.erase(it);
            }
        }

        if (decoded) {
            IconPair pair{};
            pair.small_icon = create_hicon_scaled(*decoded, 16);
            pair.large_icon = create_hicon_scaled(*decoded, 48);
            std::lock_guard<std::mutex> lock(mu_);
            if (!pair.small_icon) pair.small_icon = fallback_small_;
            if (!pair.large_icon) pair.large_icon = fallback_large_;
            pkg_icons_[pkg_key] = pair;
            pkg_icon_from_custom_[pkg_key] = true;
            return pair;
        }

        if (!icon_source.empty()) {
            request_image(icon_source, false, 48);
        }

        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!local_queued_.count(pkg_key)) {
                local_queued_.insert(pkg_key);
                Job job;
                job.is_local_exe = true;
                job.pkg_key = pkg_key;
                job.source = icon_source;
                job.eff = eff;
                if (installed) {
                    job.has_installed = true;
                    job.installed = *installed;
                }
                queue_.push_back(std::move(job));
                cv_.notify_one();
            }
            return IconPair{fallback_small_, fallback_large_};
        }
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

            if (job.is_local_exe) {
                const auto bin_path =
                    find_local_pkg_binary(job.eff, job.has_installed ? &job.installed : nullptr, cache_dir_);
                if (stop_.load()) break;
                if (!bin_path.empty()) {
                    HICON sm = extract_file_icon(bin_path, 16);
                    HICON lg = extract_file_icon(bin_path, 48);
                    bool updated = false;
                    {
                        std::lock_guard<std::mutex> lock(mu_);
                        if (!stop_.load() && !pkg_icon_from_custom_[job.pkg_key]) {
                            auto it = pkg_icons_.find(job.pkg_key);
                            if (it != pkg_icons_.end()) {
                                retire_icon_locked(it->second.small_icon);
                                retire_icon_locked(it->second.large_icon);
                            }
                            IconPair pair{sm ? sm : fallback_small_, lg ? lg : fallback_large_};
                            pkg_icons_[job.pkg_key] = pair;
                            pkg_icon_from_custom_[job.pkg_key] = false;
                            updated = (sm != nullptr || lg != nullptr);
                            sm = nullptr;
                            lg = nullptr;
                        }
                    }
                    if (sm) DestroyIcon(sm);
                    if (lg) DestroyIcon(lg);
                    if (updated && notify_hwnd_ && !stop_.load()) {
                        auto* payload = new std::string("pkg:" + job.pkg_key);
                        PostMessageW(notify_hwnd_, notify_msg_, 0, reinterpret_cast<LPARAM>(payload));
                    }
                }
                continue;
            }

            const std::filesystem::path local_path = resolve_cache_path(job.source);
            std::error_code ec;
            bool file_ready = !local_path.empty() && std::filesystem::is_regular_file(local_path, ec);

            if (!file_ready && !local_path.empty() && utils::is_http_url(job.source)) {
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
