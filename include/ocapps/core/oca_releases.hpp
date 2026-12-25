#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include "ocapps/core/system.hpp"

namespace ocapps::oca_releases {

    enum class Channel {
        Stable,
        Canary
    };

    struct Asset {
        std::string name;
        std::string download_url;
        uint64_t size = 0;
    };

    struct Release {
        Channel channel = Channel::Stable;
        std::string tag;
        std::string name;
        std::string published_at;
        std::string html_url;
        std::string body_markdown;
        bool prerelease = false;
        std::vector<Asset> assets;
    };

    struct FetchOptions {
        bool force_refresh = false;
        bool cache_only = false;
        bool insecure = false;
        std::filesystem::path ca_override;
        long timeout_sec = 25;
        const std::atomic<bool>* cancel = nullptr;
    };

    struct FetchResult {
        bool ok = false;
        bool from_cache = false;
        bool not_modified = false;
        bool cancelled = false;
        std::vector<Release> releases;
        std::string error;
    };

    std::string_view channel_to_string(Channel ch);
    std::string_view channel_api_url(Channel ch);
    std::string_view channel_web_url(Channel ch);

    std::vector<Release> parse_releases_json(std::string_view json, Channel channel);

    FetchResult fetch_releases(Channel channel, const std::filesystem::path& cache_dir,
                               const FetchOptions& opts = {});

    enum class AssetSuitability {
        Recommended,
        Compatible,
        Unnecessary,
        Unsupported
    };

    struct AssetAdvice {
        AssetSuitability suitability = AssetSuitability::Compatible;
        std::string reason_key;
    };

    Channel detect_installed_channel(const system::SystemInfo& sys, const std::vector<Release>& stable,
                                     const std::vector<Release>& canary, Channel fallback);

    AssetAdvice evaluate_asset(const Asset& asset, const system::SystemInfo& sys);
    std::vector<int> eligible_asset_indices(const Release& rel, const system::SystemInfo& sys);
    int recommend_asset_index(const Release& rel, const system::SystemInfo& sys);

    bool extract_oca_pack(const std::filesystem::path& zip_path, const std::filesystem::path& out_dir,
                          std::filesystem::path& installer_exe_out, std::string& err_out);

} // namespace ocapps::oca_releases
