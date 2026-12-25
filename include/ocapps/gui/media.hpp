#pragma once

#ifdef _WIN32
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "ocapps/core/image.hpp"
#include "ocapps/core/model.hpp"

namespace ocapps::gui::media {

    using DecodedImage = image::RgbaImage;

    bool decode_file(const std::filesystem::path& path, DecodedImage& out, int preferred_icon_size = 48);

    HBITMAP create_dib_scaled(const DecodedImage& img, int target_w, int target_h, COLORREF bg_color);
    HBITMAP create_dib_full(const DecodedImage& img, COLORREF bg_color);
    HICON create_hicon_scaled(const DecodedImage& img, int size);

    HICON extract_file_icon(const std::filesystem::path& path, int size);
    HICON default_app_icon(int size);

    std::filesystem::path find_local_pkg_binary(const model::Package& eff, const model::InstalledApp* installed,
                                                const std::filesystem::path& cache_dir);

    struct IconPair {
        HICON small_icon = nullptr;
        HICON large_icon = nullptr;
    };

    class MediaCache {
      public:
        MediaCache() = default;
        ~MediaCache();

        MediaCache(const MediaCache&) = delete;
        MediaCache& operator=(const MediaCache&) = delete;

        void init(HWND notify_hwnd, UINT notify_msg, std::filesystem::path cache_dir,
                  std::filesystem::path ca_override, bool insecure);
        void set_insecure(bool insecure);
        void shutdown();

        void request_image(const std::string& source, bool high_priority = false, int preferred_size = 48);
        std::shared_ptr<const DecodedImage> get_image(const std::string& source) const;
        bool has_failed(const std::string& source) const;

        IconPair get_or_build_pkg_icons(const std::string& pkg_key, const std::string& icon_source,
                                        const model::Package& eff, const model::InstalledApp* installed);
        void invalidate_pkg_icons();

      private:
        struct Job {
            bool is_local_exe = false;
            std::string source;
            int preferred_size = 48;
            std::string pkg_key;
            model::Package eff;
            bool has_installed = false;
            model::InstalledApp installed;
        };

        void worker_loop();
        std::filesystem::path resolve_cache_path(const std::string& source) const;
        void retire_icon_locked(HICON ico);

        HWND notify_hwnd_ = nullptr;
        UINT notify_msg_ = 0;
        std::filesystem::path cache_dir_;
        std::filesystem::path ca_override_;
        std::atomic<bool> insecure_{false};
        std::atomic<bool> stop_{false};

        mutable std::mutex mu_;
        std::condition_variable cv_;
        std::deque<Job> queue_;
        std::unordered_set<std::string> pending_;
        std::unordered_set<std::string> failed_;
        std::unordered_set<std::string> local_queued_;
        std::unordered_map<std::string, std::shared_ptr<const DecodedImage>> images_;
        std::unordered_map<std::string, IconPair> pkg_icons_;
        std::unordered_map<std::string, bool> pkg_icon_from_custom_;
        std::vector<HICON> retired_icons_;
        HICON fallback_small_ = nullptr;
        HICON fallback_large_ = nullptr;
        std::thread worker_;
    };

} // namespace ocapps::gui::media
#endif
