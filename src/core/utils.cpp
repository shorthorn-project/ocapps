#include "ocapps/core/utils.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>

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

    std::string utc_now_iso8601() {
        const std::time_t now = std::time(nullptr);
        std::tm utc{};
#ifdef _WIN32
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

    std::string lower_copy(std::string_view s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        return out;
    }

    bool equals_ci(std::string_view a, std::string_view b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
                return false;
            }
        }
        return true;
    }

    bool is_http_url(std::string_view s) {
        return (s.size() >= 7 && equals_ci(s.substr(0, 7), "http://")) ||
            (s.size() >= 8 && equals_ci(s.substr(0, 8), "https://"));
    }

    bool is_safe_id(std::string_view id) {
        if (id.empty() || id == "." || id == ".." || id.size() > 128) return false;
        if (id.front() == ' ' || id.back() == ' ' || id.back() == '.') return false;
        for (unsigned char c : id) {
            if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
                c == '>' || c == '|') {
                return false;
            }
        }
        return true;
    }

    std::optional<std::filesystem::path> safe_join_under(const std::filesystem::path& root, std::string_view rel) {
        if (rel.empty() || rel.find('\0') != std::string_view::npos) return std::nullopt;
        if (rel.front() == '/' || rel.front() == '\\') return std::nullopt;
        if (rel.size() >= 2 && std::isalpha(static_cast<unsigned char>(rel[0])) && rel[1] == ':') return std::nullopt;

        std::filesystem::path out = root;
        size_t pos = 0;
        int depth = 0;
        while (pos < rel.size()) {
            const size_t sep = rel.find_first_of("/\\", pos);
            const std::string_view comp =
                (sep == std::string_view::npos) ? rel.substr(pos) : rel.substr(pos, sep - pos);
            if (comp == "..") return std::nullopt;
            if (!comp.empty() && comp != ".") {
                if (comp.find(':') != std::string_view::npos) return std::nullopt;
                out /= std::filesystem::path(comp);
                ++depth;
            }
            if (sep == std::string_view::npos) break;
            pos = sep + 1;
        }
        if (depth == 0) return std::nullopt;
        return out.lexically_normal();
    }

    bool atomic_replace_file(const std::filesystem::path& src, const std::filesystem::path& dst,
                             std::string* err_out) {
#ifdef _WIN32
        const std::wstring wsrc = src.wstring();
        const std::wstring wdst = dst.wstring();
        if (MoveFileExW(wsrc.c_str(), wdst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        const DWORD err = GetLastError();
        if (err_out) *err_out = "MoveFileExW failed (error " + std::to_string(err) + ")";
        return false;
#else
        std::error_code ec;
        std::filesystem::rename(src, dst, ec);
        if (!ec) return true;
        if (err_out) *err_out = ec.message();
        return false;
#endif
    }

} // namespace ocapps::utils
