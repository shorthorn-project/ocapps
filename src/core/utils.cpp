#include "ocapps/core/utils.hpp"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include "ocapps/core/net.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#else
#include <unistd.h>
#endif

namespace ocapps::utils {

    namespace {
#ifdef _WIN32
        std::filesystem::path query_shell_folder(int csidl) {
            wchar_t buf[MAX_PATH]{};
            if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, buf)) &&
                buf[0] != L'\0') {
                return std::filesystem::path(buf);
            }
            return {};
        }

        std::filesystem::path query_env_path(const wchar_t* name) {
            wchar_t buf[MAX_PATH]{};
            const DWORD len = GetEnvironmentVariableW(name, buf, MAX_PATH);
            if (len > 0 && len < MAX_PATH) {
                return std::filesystem::path(buf);
            }
            return {};
        }
#endif
    } // namespace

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
#ifdef _WIN32
        std::error_code ec;
        if (std::filesystem::exists(cfg.app_dir / "portable.flag", ec)) {
            cfg.portable = true;
            cfg.config_path = cfg.app_dir / "config" / "sources.toml";
            cfg.cache_dir = cfg.app_dir / "cache";
            cfg.db_path = cfg.app_dir / "config" / "state.toml";
            return cfg;
        }

        std::filesystem::path roaming = query_shell_folder(CSIDL_APPDATA);
        if (roaming.empty()) {
            roaming = query_env_path(L"APPDATA");
        }
        std::filesystem::path local = query_shell_folder(CSIDL_LOCAL_APPDATA);
        if (local.empty()) {
            local = roaming;
        }
        if (roaming.empty()) {
            cfg.portable = true;
            cfg.config_path = cfg.app_dir / "config" / "sources.toml";
            cfg.cache_dir = cfg.app_dir / "cache";
            cfg.db_path = cfg.app_dir / "config" / "state.toml";
            return cfg;
        }

        const std::filesystem::path data_dir = roaming / "ocapps";
        cfg.config_path = data_dir / "sources.toml";
        cfg.db_path = data_dir / "state.toml";
        cfg.cache_dir = local / "ocapps" / "cache";

        if (!std::filesystem::exists(cfg.config_path, ec)) {
            const std::filesystem::path seed = cfg.app_dir / "config" / "sources.toml";
            if (std::filesystem::exists(seed, ec)) {
                std::filesystem::create_directories(data_dir, ec);
                std::filesystem::copy_file(seed, cfg.config_path, std::filesystem::copy_options::skip_existing, ec);
            }
        }
        return cfg;
#else
        cfg.portable = true;
        cfg.config_path = cfg.app_dir / "config" / "sources.toml";
        cfg.cache_dir = cfg.app_dir / "cache";
        cfg.db_path = cfg.app_dir / "config" / "state.toml";
        return cfg;
#endif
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
