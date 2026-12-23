#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace ocapps::net {

    struct DownloadOptions {
        std::string if_none_match;
        bool insecure = false;
        std::filesystem::path ca_override;
        long timeout_sec = 60;
        std::function<void(uint64_t done, uint64_t total)> on_progress;
    };

    struct DownloadResult {
        bool ok = false;
        bool not_modified = false;
        long http_code = 0;
        std::string etag;
        std::string error;
    };

    DownloadResult download_file(std::string_view url, const std::filesystem::path& dest,
                                 const DownloadOptions& opts = {});

    std::string sha256_bytes(std::string_view data);
    std::string sha256_file(const std::filesystem::path& path);

} // namespace ocapps::net
