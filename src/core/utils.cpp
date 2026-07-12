#include "ocapps/core/utils.hpp"
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ocapps::utils {

    std::filesystem::path get_executable_directory()
    {
#ifdef _WIN32
        wchar_t buffer[MAX_PATH];
        if (GetModuleFileNameW(nullptr, buffer, MAX_PATH) != 0)
        {
            return std::filesystem::path(buffer).parent_path();
        }
#endif
        return std::filesystem::current_path();
    }

    void init_ssl_cert_path(const std::filesystem::path& base_path)
    {
#ifdef _WIN32
        std::filesystem::path cert_path = base_path / "curl-ca-bundle.crt";
        if (std::filesystem::exists(cert_path))
        {
            std::string env_bundle = "CURL_CA_BUNDLE=" + cert_path.string();
            std::string env_ssl_file = "SSL_CERT_FILE=" + cert_path.string();
            _putenv(env_bundle.c_str());
            _putenv(env_ssl_file.c_str());
        }
#else
        if (std::filesystem::exists("curl-ca-bundle.crt"))
        {
            setenv("CURL_CA_BUNDLE", "curl-ca-bundle.crt", 1);
            setenv("SSL_CERT_FILE", "curl-ca-bundle.crt", 1);
        }
#endif
    }

    model::AppConfig initialize_config()
    {
        model::AppConfig cfg;
        cfg.app_dir = get_executable_directory();
        cfg.config_path = cfg.app_dir / "config" / "sources.ocapps";
        cfg.cache_dir = cfg.app_dir / "cache";
        cfg.db_path = cfg.app_dir / "config" / "state.db";
        return cfg;
    }

} // namespace ocapps::utils
