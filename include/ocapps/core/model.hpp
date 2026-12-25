#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocapps::model {

    enum class Arch {
        Any,
        X86,
        X64
    };

    enum class CpuLevel {
        Auto = 0,
        I586,
        Pentium2,
        Mmx,
        Sse,
        Sse2,
        Sse3,
        Ssse3,
        Sse4_1,
        Sse4_2,
        Avx,
        Avx2
    };

    enum class PackageType {
        Auto,
        Exe,
        Msi,
        Zip
    };

    struct DepSpec {
        std::string id;
        std::string constraint;
    };

    struct SysRequirements {
        std::string min_oca;
        CpuLevel min_cpu = CpuLevel::Auto;
        Arch arch = Arch::Any;
    };

    struct OcaConfig {
        std::string installer_spoof;
        std::string spoof;
        bool wined3d = false;
        std::vector<std::string> layers;
        std::vector<std::string> targets;
    };

    struct PackageVariant {
        std::string url;
        std::string sha256;
        std::string options;
        std::string install_dir;
        std::string detect_reg;
        std::string detect_file;
        PackageType type = PackageType::Auto;
        CpuLevel min_cpu = CpuLevel::Auto;
        std::vector<DepSpec> deps;
        std::vector<DepSpec> optional_deps;
        std::vector<std::string> oca_targets;
    };

    struct Package {
        std::string id;
        std::string repo_id;
        std::string name;
        std::string version;
        std::string description;
        std::string icon;
        std::vector<std::string> screenshots;
        std::string url;
        std::string sha256;
        std::string options;
        std::string install_dir;
        std::string detect_reg;
        std::string detect_file;
        PackageType type = PackageType::Auto;
        bool reboot = false;
        std::vector<DepSpec> deps;
        std::vector<DepSpec> optional_deps;
        SysRequirements requires_sys;
        OcaConfig oca;
        std::optional<PackageVariant> arch_x86;
        std::optional<PackageVariant> arch_x64;

        [[nodiscard]] bool has_arch_variants() const { return arch_x86.has_value() || arch_x64.has_value(); }
    };

    struct Category {
        std::string id;
        std::string name;
        std::string updated_at;
        std::vector<Package> packages;
    };

    struct CategoryRef {
        std::string id;
        std::string file;
        std::string sha256;
        std::string updated_at;
    };

    struct RepoIndex {
        std::string name;
        std::string author;
        std::string updated_at;
        int64_t revision = 0;
        std::vector<CategoryRef> categories;
    };

    struct Repository {
        std::string id;
        std::string name;
        std::string author;
        std::string updated_at;
        int64_t revision = 0;
        std::vector<Category> categories;
    };

    struct Source {
        std::string id;
        std::string path_or_url;
    };

    struct InstalledApp {
        std::string id;
        std::string repo_id;
        std::string version;
        std::string arch;
        std::string install_dir;
        std::string uninstall_cmd;
        std::vector<std::string> oca_targets;
        std::vector<std::string> wined3d_files;
        std::vector<std::string> layer_targets;
    };

    struct AppConfig {
        std::filesystem::path app_dir;
        std::filesystem::path config_path;
        std::filesystem::path cache_dir;
        std::filesystem::path db_path;
        bool portable = false;
    };

    std::string_view arch_to_string(Arch arch);
    Arch parse_arch(std::string_view s);

    std::string_view cpu_to_string(CpuLevel cpu);
    std::string_view cpu_to_display_string(CpuLevel cpu);
    CpuLevel parse_cpu(std::string_view s);

    std::string_view package_type_to_string(PackageType type);
    PackageType parse_package_type(std::string_view s);

} // namespace ocapps::model
