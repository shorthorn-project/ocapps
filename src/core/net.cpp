#include "ocapps/core/net.hpp"

#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <curl/curl.h>
#include <fstream>
#include <mbedtls/sha256.h>
#include "ocapps/core/utils.hpp"
#include "ocapps/platform/ca_bundle.hpp"

namespace ocapps::net {

    namespace {

        struct CurlGlobalGuard {
            CurlGlobalGuard() { curl_global_init(CURL_GLOBAL_DEFAULT); }
            ~CurlGlobalGuard() { curl_global_cleanup(); }
        };

        void ensure_curl_init() {
            static CurlGlobalGuard guard;
            (void)guard;
        }

        struct EasyHandle {
            CURL* ptr = nullptr;
            EasyHandle() : ptr(curl_easy_init()) {}
            ~EasyHandle() {
                if (ptr) curl_easy_cleanup(ptr);
            }
            EasyHandle(const EasyHandle&) = delete;
            EasyHandle& operator=(const EasyHandle&) = delete;
        };

        struct HeaderList {
            curl_slist* ptr = nullptr;
            ~HeaderList() {
                if (ptr) curl_slist_free_all(ptr);
            }
            void append(const std::string& line) { ptr = curl_slist_append(ptr, line.c_str()); }
        };

        struct WriteContext {
            CURL* curl = nullptr;
            std::filesystem::path part_path;
            uint64_t existing_size = 0;
            uint64_t* resume_base = nullptr;
            std::ofstream ofs;
            bool opened = false;
            bool truncated = false;
        };

        size_t write_file_cb(char* data, size_t size, size_t nmemb, void* userdata) {
            auto* ctx = static_cast<WriteContext*>(userdata);
            const size_t total = size * nmemb;
            if (!ctx->opened) {
                long code = 0;
                curl_easy_getinfo(ctx->curl, CURLINFO_RESPONSE_CODE, &code);
                if (code != 200 && code != 206) {
                    return total;
                }
                if (ctx->existing_size > 0 && code == 206) {
                    ctx->ofs.open(ctx->part_path, std::ios::binary | std::ios::app);
                    if (ctx->resume_base) *ctx->resume_base = ctx->existing_size;
                } else {
                    ctx->ofs.open(ctx->part_path, std::ios::binary | std::ios::trunc);
                    ctx->truncated = true;
                    if (ctx->resume_base) *ctx->resume_base = 0;
                }
                if (!ctx->ofs.is_open()) {
                    return 0;
                }
                ctx->opened = true;
            }
            ctx->ofs.write(data, static_cast<std::streamsize>(total));
            return ctx->ofs.good() ? total : 0;
        }

        size_t header_cb(char* buffer, size_t size, size_t nitems, void* userdata) {
            const size_t total = size * nitems;
            std::string_view line(buffer, total);
            auto* etag_out = static_cast<std::string*>(userdata);

            if (line.size() >= 5 && (line.starts_with("HTTP/") || line.starts_with("http/"))) {
                etag_out->clear();
                return total;
            }

            if (line.size() >= 5) {
                std::string prefix;
                prefix.reserve(5);
                for (size_t i = 0; i < 5; ++i) {
                    prefix.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(line[i]))));
                }
                if (prefix == "etag:") {
                    std::string_view val = line.substr(5);
                    while (!val.empty() && std::isspace(static_cast<unsigned char>(val.front()))) {
                        val.remove_prefix(1);
                    }
                    while (!val.empty() && std::isspace(static_cast<unsigned char>(val.back()))) {
                        val.remove_suffix(1);
                    }
                    *etag_out = std::string(val);
                }
            }
            return total;
        }

        struct ProgressContext {
            const std::function<void(uint64_t, uint64_t)>* on_progress = nullptr;
            const std::atomic<bool>* cancel = nullptr;
            const uint64_t* resume_base = nullptr;
        };

        int progress_cb(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
            auto* ctx = static_cast<const ProgressContext*>(clientp);
            if (ctx->cancel && ctx->cancel->load(std::memory_order_relaxed)) {
                return 1;
            }
            if (ctx->on_progress && *ctx->on_progress) {
                const uint64_t base = ctx->resume_base ? *ctx->resume_base : 0u;
                const uint64_t now = dlnow > 0 ? static_cast<uint64_t>(dlnow) : 0u;
                const uint64_t tot = dltotal > 0 ? (base + static_cast<uint64_t>(dltotal)) : 0u;
                (*ctx->on_progress)(base + now, tot);
            }
            return 0;
        }

        struct ProbeWriteContext {
            bool stop_on_data = false;
            bool stopped = false;
        };

        size_t probe_write_cb(char*, size_t size, size_t nmemb, void* userdata) {
            const size_t total = size * nmemb;
            auto* ctx = static_cast<ProbeWriteContext*>(userdata);
            if (ctx && ctx->stop_on_data && total > 0) {
                ctx->stopped = true;
                return 0;
            }
            return total;
        }

        size_t probe_header_cb(char* buffer, size_t size, size_t nitems, void* userdata) {
            const size_t total = size * nitems;
            auto* clen = static_cast<int64_t*>(userdata);
            std::string_view line(buffer, total);
            if (line.size() >= 14) {
                std::string prefix;
                prefix.reserve(14);
                for (size_t i = 0; i < 14; ++i) {
                    prefix.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(line[i]))));
                }
                if (prefix == "content-range:") {
                    const size_t slash = line.rfind('/');
                    if (slash != std::string_view::npos && slash + 1 < line.size()) {
                        const char* p = line.data() + slash + 1;
                        char* endp = nullptr;
                        const long long v = std::strtoll(p, &endp, 10);
                        if (endp != p && v >= 0) *clen = static_cast<int64_t>(v);
                    }
                }
            }
            return total;
        }

        void apply_tls_options(CURL* curl, const DownloadOptions& opts) {
            if (opts.insecure) {
                curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
                curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
            } else {
                curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
                curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);

                std::string ca_path;
                if (!opts.ca_override.empty() && std::filesystem::exists(opts.ca_override)) {
                    ca_path = opts.ca_override.string();
                } else if (const char* env_ca = std::getenv("CURL_CA_BUNDLE");
                           env_ca && env_ca[0] && std::filesystem::exists(env_ca)) {
                    ca_path = env_ca;
                }

                if (!ca_path.empty()) {
                    curl_easy_setopt(curl, CURLOPT_CAINFO, ca_path.c_str());
                } else {
                    curl_blob blob{};
                    blob.data = const_cast<unsigned char*>(ocapps_ca_bundle_pem);
                    blob.len = ocapps_ca_bundle_pem_len;
                    blob.flags = CURL_BLOB_NOCOPY;
                    curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
                }
            }
        }

        std::string to_hex_lower(const unsigned char digest[32]) {
            static constexpr char kHex[] = "0123456789abcdef";
            std::string out(64, '0');
            for (size_t i = 0; i < 32; ++i) {
                out[i * 2] = kHex[(digest[i] >> 4) & 0x0F];
                out[i * 2 + 1] = kHex[digest[i] & 0x0F];
            }
            return out;
        }

    } // namespace

    DownloadResult download_file(std::string_view url, const std::filesystem::path& dest, const DownloadOptions& opts) {
        ensure_curl_init();
        DownloadResult result;

        if (opts.cancel && opts.cancel->load(std::memory_order_relaxed)) {
            result.cancelled = true;
            result.error = "Cancelled";
            return result;
        }

        EasyHandle curl;
        if (!curl.ptr) {
            result.error = "curl_easy_init failed";
            return result;
        }

        if (dest.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(dest.parent_path(), ec);
        }

        const std::filesystem::path part_path = dest.string() + ".part";
        std::error_code ec;
        uint64_t existing_size = 0;
        if (opts.resume && std::filesystem::exists(part_path, ec)) {
            const uintmax_t sz = std::filesystem::file_size(part_path, ec);
            if (!ec && sz > 0) {
                existing_size = static_cast<uint64_t>(sz);
            }
        }
        uint64_t resume_base = existing_size;

        WriteContext wctx;
        wctx.curl = curl.ptr;
        wctx.part_path = part_path;
        wctx.existing_size = existing_size;
        wctx.resume_base = &resume_base;

        const std::string url_str(url);
        curl_easy_setopt(curl.ptr, CURLOPT_URL, url_str.c_str());
        curl_easy_setopt(curl.ptr, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl.ptr, CURLOPT_MAXREDIRS, 10L);
        curl_easy_setopt(curl.ptr, CURLOPT_USERAGENT, "ocapps/0.2");
        curl_easy_setopt(curl.ptr, CURLOPT_CONNECTTIMEOUT, 15L);
        if (opts.timeout_sec > 0) {
            curl_easy_setopt(curl.ptr, CURLOPT_TIMEOUT, opts.timeout_sec);
        }
        if (opts.low_speed_limit > 0 && opts.low_speed_time_sec > 0) {
            curl_easy_setopt(curl.ptr, CURLOPT_LOW_SPEED_LIMIT, opts.low_speed_limit);
            curl_easy_setopt(curl.ptr, CURLOPT_LOW_SPEED_TIME, opts.low_speed_time_sec);
        }
        if (existing_size > 0) {
            curl_easy_setopt(curl.ptr, CURLOPT_RESUME_FROM_LARGE, static_cast<curl_off_t>(existing_size));
        }
        curl_easy_setopt(curl.ptr, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl.ptr, CURLOPT_WRITEFUNCTION, write_file_cb);
        curl_easy_setopt(curl.ptr, CURLOPT_WRITEDATA, &wctx);
        curl_easy_setopt(curl.ptr, CURLOPT_HEADERFUNCTION, header_cb);
        curl_easy_setopt(curl.ptr, CURLOPT_HEADERDATA, &result.etag);

        HeaderList headers;
        if (!opts.if_none_match.empty()) {
            headers.append("If-None-Match: " + opts.if_none_match);
            curl_easy_setopt(curl.ptr, CURLOPT_HTTPHEADER, headers.ptr);
        }

        ProgressContext prog_ctx{&opts.on_progress, opts.cancel, &resume_base};
        if (opts.on_progress || opts.cancel) {
            curl_easy_setopt(curl.ptr, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl.ptr, CURLOPT_XFERINFOFUNCTION, progress_cb);
            curl_easy_setopt(curl.ptr, CURLOPT_XFERINFODATA, &prog_ctx);
        }

        apply_tls_options(curl.ptr, opts);

        const CURLcode rc = curl_easy_perform(curl.ptr);
        curl_easy_getinfo(curl.ptr, CURLINFO_RESPONSE_CODE, &result.http_code);
        bool write_ok = true;
        if (wctx.ofs.is_open()) {
            wctx.ofs.flush();
            write_ok = wctx.ofs.good();
            wctx.ofs.close();
            if (!wctx.ofs.good()) write_ok = false;
        }

        if ((rc == CURLE_RANGE_ERROR || result.http_code == 416) && existing_size > 0) {
            std::filesystem::remove(part_path, ec);
            DownloadOptions retry_opts = opts;
            retry_opts.resume = false;
            return download_file(url, dest, retry_opts);
        }

        if (rc != CURLE_OK || !write_ok) {
            if (!opts.resume) {
                std::filesystem::remove(part_path, ec);
            }
            if (rc == CURLE_ABORTED_BY_CALLBACK && opts.cancel && opts.cancel->load(std::memory_order_relaxed)) {
                result.cancelled = true;
                result.error = "Cancelled";
            } else if (!write_ok) {
                result.error = "Failed writing downloaded data to disk";
            } else {
                result.error = curl_easy_strerror(rc);
            }
            return result;
        }

        if (result.http_code == 304) {
            if (!opts.resume) std::filesystem::remove(part_path, ec);
            result.ok = true;
            result.not_modified = true;
            return result;
        }

        if (result.http_code != 200 && result.http_code != 206) {
            if (!opts.resume || wctx.truncated) {
                std::filesystem::remove(part_path, ec);
            }
            result.error = "HTTP status " + std::to_string(result.http_code);
            return result;
        }

        if (!wctx.opened) {
            if (result.http_code == 200 || existing_size == 0) {
                std::ofstream empty_ofs(part_path, std::ios::binary | std::ios::trunc);
                if (!empty_ofs.good()) {
                    result.error = "Failed creating empty output file";
                    return result;
                }
            }
        }

        std::string repl_err;
        if (!utils::atomic_replace_file(part_path, dest, &repl_err)) {
            result.error = "Failed to move downloaded file into place: " + repl_err;
            return result;
        }

        result.ok = true;
        return result;
    }

    ProbeResult probe_url(std::string_view url, const DownloadOptions& opts) {
        ensure_curl_init();
        ProbeResult res;

        if (opts.cancel && opts.cancel->load(std::memory_order_relaxed)) {
            res.cancelled = true;
            res.error = "Cancelled";
            return res;
        }

        auto run_once = [&](bool use_range_get) -> CURLcode {
            EasyHandle curl;
            if (!curl.ptr) {
                res.error = "curl_easy_init failed";
                return CURLE_FAILED_INIT;
            }
            const std::string url_str(url);
            curl_easy_setopt(curl.ptr, CURLOPT_URL, url_str.c_str());
            curl_easy_setopt(curl.ptr, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl.ptr, CURLOPT_MAXREDIRS, 10L);
            curl_easy_setopt(curl.ptr, CURLOPT_USERAGENT, "ocapps/0.2");
            curl_easy_setopt(curl.ptr, CURLOPT_CONNECTTIMEOUT, 10L);
            curl_easy_setopt(curl.ptr, CURLOPT_TIMEOUT, opts.timeout_sec > 0 ? opts.timeout_sec : 20L);
            curl_easy_setopt(curl.ptr, CURLOPT_NOSIGNAL, 1L);
            ProbeWriteContext pwctx{use_range_get, false};
            curl_easy_setopt(curl.ptr, CURLOPT_WRITEFUNCTION, probe_write_cb);
            curl_easy_setopt(curl.ptr, CURLOPT_WRITEDATA, &pwctx);
            if (use_range_get) {
                curl_easy_setopt(curl.ptr, CURLOPT_NOBODY, 0L);
                curl_easy_setopt(curl.ptr, CURLOPT_RANGE, "0-0");
                curl_easy_setopt(curl.ptr, CURLOPT_HEADERFUNCTION, probe_header_cb);
                curl_easy_setopt(curl.ptr, CURLOPT_HEADERDATA, &res.content_length);
            } else {
                curl_easy_setopt(curl.ptr, CURLOPT_NOBODY, 1L);
            }

            ProgressContext prog_ctx{nullptr, opts.cancel, nullptr};
            if (opts.cancel) {
                curl_easy_setopt(curl.ptr, CURLOPT_NOPROGRESS, 0L);
                curl_easy_setopt(curl.ptr, CURLOPT_XFERINFOFUNCTION, progress_cb);
                curl_easy_setopt(curl.ptr, CURLOPT_XFERINFODATA, &prog_ctx);
            }

            apply_tls_options(curl.ptr, opts);
            CURLcode rc = curl_easy_perform(curl.ptr);
            curl_easy_getinfo(curl.ptr, CURLINFO_RESPONSE_CODE, &res.http_code);
            if (rc == CURLE_WRITE_ERROR && pwctx.stopped && res.http_code > 0) {
                rc = CURLE_OK;
            }
            if (res.content_length < 0) {
                curl_off_t cl = -1;
                if (curl_easy_getinfo(curl.ptr, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl) == CURLE_OK && cl >= 0) {
                    res.content_length = static_cast<int64_t>(cl);
                }
            }
            return rc;
        };

        CURLcode rc = run_once(false);
        if (rc == CURLE_OK && (res.http_code == 405 || res.http_code == 403 || res.http_code == 501 || res.http_code == 400)) {
            res.content_length = -1;
            rc = run_once(true);
        }

        if (rc != CURLE_OK) {
            if (rc == CURLE_ABORTED_BY_CALLBACK && opts.cancel && opts.cancel->load(std::memory_order_relaxed)) {
                res.cancelled = true;
                res.error = "Cancelled";
            } else {
                res.error = curl_easy_strerror(rc);
            }
            return res;
        }

        res.ok = (res.http_code >= 200 && res.http_code < 300);
        if (!res.ok) {
            res.error = "HTTP " + std::to_string(res.http_code);
        }
        return res;
    }

    std::string sha256_file(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            return {};
        }

        mbedtls_sha256_context ctx;
        mbedtls_sha256_init(&ctx);
        mbedtls_sha256_starts(&ctx, 0);

        std::array<char, 32768> buf{};
        while (file.read(buf.data(), static_cast<std::streamsize>(buf.size())) || file.gcount() > 0) {
            mbedtls_sha256_update(&ctx, reinterpret_cast<const unsigned char*>(buf.data()),
                                  static_cast<size_t>(file.gcount()));
        }

        unsigned char digest[32]{};
        mbedtls_sha256_finish(&ctx, digest);
        mbedtls_sha256_free(&ctx);
        return to_hex_lower(digest);
    }

} // namespace ocapps::net
