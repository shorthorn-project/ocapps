#include "ocapps/core/utils.hpp"
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <openssl/sha.h>
#include <sstream>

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

    std::string calculate_sha256(const std::filesystem::path& file_path)
    {
        std::ifstream file(file_path.string(), std::ios::binary);
        if (!file.is_open())
        {
            return "";
        }

        SHA256_CTX sha256;
        // FIXME: idk if i need to rewrite using openssl/evp.h, but well...
        SHA256_Init(&sha256);

        char buffer[32768];
        while (file.read(buffer, sizeof(buffer)))
        {
            SHA256_Update(&sha256, buffer, file.gcount());
        }
        SHA256_Update(&sha256, buffer, file.gcount());

        unsigned char hash[SHA256_DIGEST_LENGTH];
        SHA256_Final(hash, &sha256);

        std::stringstream ss;
        for (int i = 0; i < SHA256_DIGEST_LENGTH; ++i)
        {
            ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(hash[i]);
        }
        return ss.str();
    }

} // namespace ocapps::utils
