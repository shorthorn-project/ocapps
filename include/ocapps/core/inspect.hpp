#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "ocapps/core/model.hpp"
#include "ocapps/core/pe.hpp"

namespace ocapps::inspect {

    struct BinaryReport {
        bool valid_pe = false;
        model::Arch arch = model::Arch::Any;
        model::CpuLevel mandatory_cpu = model::CpuLevel::I586;
        model::CpuLevel max_seen_cpu = model::CpuLevel::I586;
        bool has_cpuid_dispatch = false;
        std::vector<std::string> imported_dlls;
        std::vector<std::string> suggested_deps;
        pe::InstallerType installer_type = pe::InstallerType::UNKNOWN;
    };

    BinaryReport inspect_pe_buffer(const uint8_t* data, size_t size);
    BinaryReport inspect_pe(const std::filesystem::path& path,
                            std::optional<pe::InstallerType> predetected_type = std::nullopt);
    BinaryReport inspect_zip(const std::filesystem::path& zip_path);
    BinaryReport inspect_path(const std::filesystem::path& path);

} // namespace ocapps::inspect
