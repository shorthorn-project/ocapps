#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::system {

    struct SystemInfo {
        model::CpuLevel cpu_level = model::CpuLevel::I586;
        bool hw_avx = false;
        bool hw_avx2 = false;
        bool hw_pae = false;
        bool pae_enabled = false;
        uint64_t total_ram_mb = 0;
        model::Arch os_arch = model::Arch::X86;
        bool oca_installed = false;
        std::string oca_version;
        std::string os_name;
        uint32_t os_major = 0;
        uint32_t os_minor = 0;
        uint32_t os_build = 0;

        [[nodiscard]] bool is_x64() const { return os_arch == model::Arch::X64; }
    };

    struct CompatCheck {
        bool compatible = true;
        std::vector<std::string> reasons;
    };

    struct ResolvedPackage {
        model::Package effective;
        model::Arch selected_arch = model::Arch::Any;
        bool available = true;
        bool fallback_used = false;
        std::string reason;
    };

    model::CpuLevel detect_cpu_level();
    model::Arch detect_os_arch();
    std::pair<bool, std::string> detect_oca_version();
    SystemInfo probe_system();

    std::optional<std::string> detect_runtime_installed(const model::Package& pkg);

    ResolvedPackage resolve_package(const model::Package& pkg, const SystemInfo& sys,
                                    model::Arch preferred_arch = model::Arch::Any);

    CompatCheck check_compatibility(const model::Package& pkg, const SystemInfo& sys,
                                    model::Arch preferred_arch = model::Arch::Any);

} // namespace ocapps::system
