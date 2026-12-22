#include "ocapps/core/utils.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include "ocapps/core/net.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace ocapps::utils {

    std::filesystem::path get_executable_directory() {
#ifdef _WIN32
        wchar_t buffer[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, buffer, MAX_PATH) != 0) {
            return std::filesystem::path(buffer).parent_path();
        }
#else
        char buf[4096]{};
        const ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
        if (len > 0) {
            buf[len] = '\0';
            std::filesystem::path exe_dir = std::filesystem::path(buf).parent_path();
            if (std::filesystem::exists(exe_dir / "config")) {
                return exe_dir;
            }
        }
#endif
        return std::filesystem::current_path();
    }

    model::AppConfig initialize_config() {
        model::AppConfig cfg;
        cfg.app_dir = get_executable_directory();
        cfg.config_path = cfg.app_dir / "config" / "sources.toml";
        cfg.cache_dir = cfg.app_dir / "cache";
        cfg.db_path = cfg.app_dir / "config" / "state.toml";
        return cfg;
    }

    std::string calculate_sha256(const std::filesystem::path& file_path) { return net::sha256_file(file_path); }

    std::string utc_now_iso8601() {
        const std::time_t now = std::time(nullptr);
        std::tm utc{};
#ifdef _WIN32
        // gmtime_s requires Vista+
        if (const std::tm* p = std::gmtime(&now)) {
            utc = *p;
        }
#else
        gmtime_r(&now, &utc);
#endif
        char buf[32]{};
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
        return buf;
    }

    std::string expand_env_vars(std::string_view input) {
        if (input.find('%') == std::string_view::npos) {
            return std::string(input);
        }
#ifdef _WIN32
        std::string src(input);
        DWORD needed = ExpandEnvironmentStringsA(src.c_str(), nullptr, 0);
        if (needed > 0) {
            std::string out(needed, '\0');
            DWORD written = ExpandEnvironmentStringsA(src.c_str(), out.data(), needed);
            if (written > 0 && written <= needed) {
                out.resize(written - 1);
                return out;
            }
        }
        return src;
#else
        std::string out;
        out.reserve(input.size());
        for (size_t i = 0; i < input.size();) {
            if (input[i] == '%') {
                const size_t end = input.find('%', i + 1);
                if (end != std::string_view::npos && end > i + 1) {
                    const std::string var(input.substr(i + 1, end - i - 1));
                    if (const char* val = std::getenv(var.c_str())) {
                        out += val;
                    } else {
                        out.append(input.substr(i, end - i + 1));
                    }
                    i = end + 1;
                    continue;
                }
            }
            out.push_back(input[i++]);
        }
        return out;
#endif
    }

} // namespace ocapps::utils
