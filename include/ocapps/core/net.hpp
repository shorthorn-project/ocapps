#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace ocapps::net {

    struct DownloadOptions {
        std::string if_none_match;
        bool insecure = false;
        bool resume = false;
        std::filesystem::path ca_override;
        long timeout_sec = 0;
        long low_speed_limit = 1024;
        long low_speed_time_sec = 30;
        const std::atomic<bool>* cancel = nullptr;
        std::function<void(uint64_t done, uint64_t total)> on_progress;
    };

    struct DownloadResult {
        bool ok = false;
        bool not_modified = false;
        bool cancelled = false;
        long http_code = 0;
        std::string etag;
        std::string error;
    };

    struct ProbeResult {
        bool ok = false;
        bool cancelled = false;
        long http_code = 0;
        int64_t content_length = -1;
        std::string error;
    };

    DownloadResult download_file(std::string_view url, const std::filesystem::path& dest,
                                 const DownloadOptions& opts = {});

    ProbeResult probe_url(std::string_view url, const DownloadOptions& opts = {});

    std::string sha256_bytes(std::string_view data);
    std::string sha256_file(const std::filesystem::path& path);

} // namespace ocapps::net
