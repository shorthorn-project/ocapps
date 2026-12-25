#include "ocapps/core/system.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include "ocapps/core/utils.hpp"
#include "ocapps/core/version.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace ocapps::system {

    namespace {

#if defined(__i386__) || defined(__x86_64__)
        bool has_cpuid() {
#if defined(__x86_64__)
            return true;
#else
            uint32_t before = 0;
            uint32_t after = 0;
            __asm__ volatile(
                "pushfl\n\t"
                "popl %0\n\t"
                "movl %0, %1\n\t"
                "xorl $0x200000, %0\n\t"
                "pushl %0\n\t"
                "popfl\n\t"
                "pushfl\n\t"
                "popl %0\n\t"
                "pushl %1\n\t"
                "popfl\n\t"
                : "=&r"(after), "=&r"(before)
                :
                : "cc");
            return ((before ^ after) & 0x200000u) != 0;
#endif
        }

        void run_cpuid(uint32_t leaf, uint32_t subleaf, uint32_t& eax, uint32_t& ebx, uint32_t& ecx, uint32_t& edx) {
            __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(leaf), "c"(subleaf));
        }

        uint64_t read_xcr0() {
            uint32_t lo = 0, hi = 0;
            // raw xgetbv for -march=pentium2
            __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0));
            return (static_cast<uint64_t>(hi) << 32) | lo;
        }
#endif

#ifdef _WIN32
        bool parse_hive(std::string_view spec, HKEY& hive, std::string& subkey, std::string& value_name) {
            const size_t pipe = spec.find('|');
            std::string_view key_part = (pipe == std::string_view::npos) ? spec : spec.substr(0, pipe);
            value_name = (pipe == std::string_view::npos) ? std::string{} : std::string(spec.substr(pipe + 1));

            const size_t slash = key_part.find('\\');
            if (slash == std::string_view::npos) {
                return false;
            }
            const std::string_view root = key_part.substr(0, slash);
            subkey = std::string(key_part.substr(slash + 1));

            if (root == "HKLM" || root == "HKEY_LOCAL_MACHINE") {
                hive = HKEY_LOCAL_MACHINE;
            } else if (root == "HKCU" || root == "HKEY_CURRENT_USER") {
                hive = HKEY_CURRENT_USER;
            } else if (root == "HKCR" || root == "HKEY_CLASSES_ROOT") {
                hive = HKEY_CLASSES_ROOT;
            } else {
                return false;
            }
            return true;
        }

        std::optional<std::string> query_reg_value(HKEY root, const std::string& subkey, const std::string& value_name,
                                                   REGSAM extra_flags = 0) {
            HKEY hKey = nullptr;
            if (RegOpenKeyExA(root, subkey.c_str(), 0, KEY_READ | extra_flags, &hKey) != ERROR_SUCCESS) {
                return std::nullopt;
            }

            if (value_name.empty()) {
                RegCloseKey(hKey);
                return std::string("detected");
            }

            DWORD type = 0;
            DWORD size = 0;
            if (RegQueryValueExA(hKey, value_name.c_str(), nullptr, &type, nullptr, &size) != ERROR_SUCCESS) {
                RegCloseKey(hKey);
                return std::nullopt;
            }

            if (type == REG_SZ || type == REG_EXPAND_SZ) {
                std::string buf(size, '\0');
                if (RegQueryValueExA(hKey, value_name.c_str(), nullptr, &type,
                                     reinterpret_cast<LPBYTE>(buf.data()), &size) == ERROR_SUCCESS) {
                    while (!buf.empty() && buf.back() == '\0') {
                        buf.pop_back();
                    }
                    RegCloseKey(hKey);
                    return buf;
                }
            } else if (type == REG_DWORD && size >= sizeof(DWORD)) {
                DWORD val = 0;
                if (RegQueryValueExA(hKey, value_name.c_str(), nullptr, &type,
                                     reinterpret_cast<LPBYTE>(&val), &size) == ERROR_SUCCESS) {
                    RegCloseKey(hKey);
                    if (val == 0) {
                        return std::nullopt;
                    }
                    return std::to_string(val);
                }
            }

            RegCloseKey(hKey);
            return std::nullopt;
        }
#endif

        struct CpuCaps {
            model::CpuLevel level = model::CpuLevel::I586;
            bool hw_avx = false;
            bool hw_avx2 = false;
            bool hw_pae = false;
        };

        CpuCaps probe_cpu_caps() {
            CpuCaps caps;
#if defined(__i386__) || defined(__x86_64__)
            if (!has_cpuid()) {
                return caps;
            }

            uint32_t max_leaf = 0, ebx = 0, ecx = 0, edx = 0;
            run_cpuid(0, 0, max_leaf, ebx, ecx, edx);
            if (max_leaf < 1) {
                return caps;
            }

            uint32_t eax1 = 0, ebx1 = 0, ecx1 = 0, edx1 = 0;
            run_cpuid(1, 0, eax1, ebx1, ecx1, edx1);

            if (edx1 & (1u << 6)) caps.hw_pae = true;
            if (edx1 & (1u << 15)) caps.level = model::CpuLevel::Pentium2;
            if (edx1 & (1u << 23)) caps.level = model::CpuLevel::Mmx;
            if (edx1 & (1u << 25)) caps.level = model::CpuLevel::Sse;
            if (edx1 & (1u << 26)) caps.level = model::CpuLevel::Sse2;
            if (ecx1 & (1u << 0)) caps.level = model::CpuLevel::Sse3;
            if (ecx1 & (1u << 9)) caps.level = model::CpuLevel::Ssse3;
            if (ecx1 & (1u << 19)) caps.level = model::CpuLevel::Sse4_1;
            if (ecx1 & (1u << 20)) caps.level = model::CpuLevel::Sse4_2;

            const bool has_osxsave = (ecx1 & (1u << 27)) != 0;
            const bool has_avx = (ecx1 & (1u << 28)) != 0;
            caps.hw_avx = has_avx;
            if (max_leaf >= 7) {
                uint32_t eax7 = 0, ebx7 = 0, ecx7 = 0, edx7 = 0;
                run_cpuid(7, 0, eax7, ebx7, ecx7, edx7);
                caps.hw_avx2 = has_avx && ((ebx7 & (1u << 5)) != 0);
            }
            if (has_osxsave && has_avx && ((read_xcr0() & 0x6u) == 0x6u)) {
                caps.level = caps.hw_avx2 ? model::CpuLevel::Avx2 : model::CpuLevel::Avx;
            }
#else
            caps.level = model::CpuLevel::Pentium2;
#endif
            return caps;
        }

        uint64_t detect_total_ram_mb() {
#ifdef _WIN32
            HMODULE k32 = GetModuleHandleA("kernel32.dll");
            if (k32) {
                using GetPhysMem_t = BOOL(WINAPI*)(PULONGLONG);
                auto fn_phys = reinterpret_cast<GetPhysMem_t>(
                    reinterpret_cast<void*>(GetProcAddress(k32, "GetPhysicallyInstalledSystemMemory")));
                ULONGLONG kb = 0;
                if (fn_phys && fn_phys(&kb) && kb > 0) {
                    return static_cast<uint64_t>(kb / 1024ull);
                }

                using GlobalMemEx_t = BOOL(WINAPI*)(LPMEMORYSTATUSEX);
                auto fn_ex = reinterpret_cast<GlobalMemEx_t>(
                    reinterpret_cast<void*>(GetProcAddress(k32, "GlobalMemoryStatusEx")));
                MEMORYSTATUSEX ms{};
                ms.dwLength = sizeof(ms);
                if (fn_ex && fn_ex(&ms) && ms.ullTotalPhys > 0) {
                    return static_cast<uint64_t>(ms.ullTotalPhys / (1024ull * 1024ull));
                }
            }
            MEMORYSTATUS ms32{};
            ms32.dwLength = sizeof(ms32);
            GlobalMemoryStatus(&ms32);
            return static_cast<uint64_t>(ms32.dwTotalPhys / (1024ull * 1024ull));
#else
            std::ifstream in("/proc/meminfo");
            std::string key;
            uint64_t kb = 0;
            while (in >> key >> kb) {
                if (key == "MemTotal:") return kb / 1024ull;
                in.ignore(256, '\n');
            }
            return 0;
#endif
        }

        bool detect_pae_enabled() {
#ifdef _WIN32
            return IsProcessorFeaturePresent(PF_PAE_ENABLED) != FALSE;
#else
            return false;
#endif
        }

    } // namespace

    model::CpuLevel detect_cpu_level() { return probe_cpu_caps().level; }

    model::Arch detect_os_arch() {
#ifdef _WIN32
#if defined(_WIN64)
        return model::Arch::X64;
#else
        HMODULE hKernel = GetModuleHandleA("kernel32.dll");
        if (hKernel) {
            using IsWow64Process_t = BOOL(WINAPI*)(HANDLE, PBOOL);
            auto fn = reinterpret_cast<IsWow64Process_t>(
                reinterpret_cast<void*>(GetProcAddress(hKernel, "IsWow64Process")));
            BOOL wow64 = FALSE;
            if (fn && fn(GetCurrentProcess(), &wow64) && wow64) {
                return model::Arch::X64;
            }
        }
        return model::Arch::X86;
#endif
#elif defined(__x86_64__)
        return model::Arch::X64;
#else
        return model::Arch::X86;
#endif
    }

    std::pair<bool, std::string> detect_oca_version() {
#ifdef _WIN32
        const bool is64 = (detect_os_arch() == model::Arch::X64);
        const REGSAM flags = is64 ? KEY_WOW64_64KEY : 0;

        auto ver = query_reg_value(HKEY_LOCAL_MACHINE,
                                   "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OCAB",
                                   "DisplayVersion", flags);
        if (!ver && is64) {
            ver = query_reg_value(HKEY_LOCAL_MACHINE,
                                  "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OCAB",
                                  "DisplayVersion", 0);
        }
        if (ver && !ver->empty()) {
            return {true, *ver};
        }

        auto hotfix = query_reg_value(HKEY_LOCAL_MACHINE,
                                      "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Hotfix\\OCAB", "", flags);
        if (hotfix) {
            return {true, ""};
        }
#endif
        return {false, ""};
    }

    SystemInfo probe_system() {
        SystemInfo info;
        const CpuCaps caps = probe_cpu_caps();
        info.cpu_level = caps.level;
        info.hw_avx = caps.hw_avx;
        info.hw_avx2 = caps.hw_avx2;
        info.hw_pae = caps.hw_pae;
        info.pae_enabled = detect_pae_enabled();
        info.total_ram_mb = detect_total_ram_mb();
        info.os_arch = detect_os_arch();
        auto [oca_ok, oca_ver] = detect_oca_version();
        info.oca_installed = oca_ok;
        info.oca_version = std::move(oca_ver);
#ifdef _WIN32
        OSVERSIONINFOEXA osvi{};
        osvi.dwOSVersionInfoSize = sizeof(osvi);
        BOOL ok = GetVersionExA(reinterpret_cast<OSVERSIONINFOA*>(&osvi));
        if (!ok) {
            osvi.dwOSVersionInfoSize = sizeof(OSVERSIONINFOA);
            ok = GetVersionExA(reinterpret_cast<OSVERSIONINFOA*>(&osvi));
        }
        if (ok) {
            info.os_major = osvi.dwMajorVersion;
            info.os_minor = osvi.dwMinorVersion;
            info.os_build = osvi.dwBuildNumber;
            std::string name;
            if (info.os_major == 5 && info.os_minor == 0) {
                name = "Windows 2000";
            } else if (info.os_major == 5 && info.os_minor == 1) {
                name = "Windows XP";
            } else if (info.os_major == 5 && info.os_minor == 2) {
                name = (osvi.wProductType == VER_NT_WORKSTATION && info.os_arch == model::Arch::X64)
                    ? "Windows XP x64 Edition"
                    : "Windows Server 2003";
            } else if (info.os_major == 6 && info.os_minor == 0) {
                name = (osvi.wProductType == VER_NT_WORKSTATION) ? "Windows Vista" : "Windows Server 2008";
            } else if (info.os_major == 6 && info.os_minor == 1) {
                name = "Windows 7";
            } else {
                name = "Windows NT " + std::to_string(info.os_major) + "." + std::to_string(info.os_minor);
            }
            if (osvi.szCSDVersion[0] != '\0') {
                name += " ";
                name += osvi.szCSDVersion;
            }
            info.os_name = std::move(name);
        } else {
            info.os_name = "Windows";
        }
#else
        info.os_name = "Linux";
#endif
        return info;
    }

    std::optional<std::string> detect_runtime_installed(const model::Package& pkg) {
#ifdef _WIN32
        if (!pkg.detect_reg.empty()) {
            HKEY hive = nullptr;
            std::string subkey, value_name;
            if (parse_hive(pkg.detect_reg, hive, subkey, value_name)) {
                if (auto val = query_reg_value(hive, subkey, value_name, 0)) {
                    return val;
                }
                if (detect_os_arch() == model::Arch::X64) {
                    if (auto val = query_reg_value(hive, subkey, value_name, KEY_WOW64_64KEY)) {
                        return val;
                    }
                }
            }
        }
#endif
        if (!pkg.detect_file.empty()) {
            const std::string expanded = utils::expand_env_vars(pkg.detect_file);
            std::error_code ec;
            if (std::filesystem::exists(expanded, ec)) {
                return pkg.version.empty() ? std::string("detected") : pkg.version;
            }
        }
        return std::nullopt;
    }

    namespace {

        model::Package apply_variant(const model::Package& base, model::Arch arch, const model::PackageVariant& v) {
            model::Package eff = base;
            eff.arch_x86.reset();
            eff.arch_x64.reset();
            eff.requires_sys.arch = arch;
            if (!v.url.empty()) eff.url = v.url;
            if (!v.sha256.empty()) eff.sha256 = v.sha256;
            if (!v.options.empty()) eff.options = v.options;
            if (!v.install_dir.empty()) eff.install_dir = v.install_dir;
            if (!v.detect_reg.empty()) eff.detect_reg = v.detect_reg;
            if (!v.detect_file.empty()) eff.detect_file = v.detect_file;
            if (v.type != model::PackageType::Auto) eff.type = v.type;
            if (v.min_cpu != model::CpuLevel::Auto) eff.requires_sys.min_cpu = v.min_cpu;
            if (!v.deps.empty()) eff.deps = v.deps;
            if (!v.optional_deps.empty()) eff.optional_deps = v.optional_deps;
            if (!v.oca_targets.empty()) eff.oca.targets = v.oca_targets;
            return eff;
        }

        bool cpu_ok(model::CpuLevel required, model::CpuLevel host) {
            return required == model::CpuLevel::Auto || static_cast<int>(host) >= static_cast<int>(required);
        }

    } // namespace

    ResolvedPackage resolve_package(const model::Package& pkg, const SystemInfo& sys, model::Arch preferred_arch) {
        ResolvedPackage out;
        if (!pkg.has_arch_variants()) {
            out.effective = pkg;
            out.selected_arch = pkg.requires_sys.arch;
            if (preferred_arch != model::Arch::Any && pkg.requires_sys.arch != model::Arch::Any &&
                pkg.requires_sys.arch != preferred_arch) {
                out.available = false;
                out.reason = "no " + std::string(model::arch_to_string(preferred_arch)) + " variant available";
            }
            return out;
        }

        if (preferred_arch == model::Arch::X86) {
            if (pkg.arch_x86) {
                out.effective = apply_variant(pkg, model::Arch::X86, *pkg.arch_x86);
                out.selected_arch = model::Arch::X86;
            } else {
                out.effective = pkg;
                out.available = false;
                out.reason = "no x86 variant available";
            }
            return out;
        }

        if (preferred_arch == model::Arch::X64) {
            if (pkg.arch_x64) {
                out.effective = apply_variant(pkg, model::Arch::X64, *pkg.arch_x64);
                out.selected_arch = model::Arch::X64;
            } else {
                out.effective = pkg;
                out.available = false;
                out.reason = "no x64 variant available";
            }
            return out;
        }

        if (sys.os_arch == model::Arch::X64) {
            if (pkg.arch_x64) {
                const model::CpuLevel x64_cpu =
                    (pkg.arch_x64->min_cpu != model::CpuLevel::Auto) ? pkg.arch_x64->min_cpu : pkg.requires_sys.min_cpu;
                if (!cpu_ok(x64_cpu, sys.cpu_level) && pkg.arch_x86) {
                    const model::CpuLevel x86_cpu = (pkg.arch_x86->min_cpu != model::CpuLevel::Auto)
                        ? pkg.arch_x86->min_cpu
                        : pkg.requires_sys.min_cpu;
                    if (cpu_ok(x86_cpu, sys.cpu_level)) {
                        out.effective = apply_variant(pkg, model::Arch::X86, *pkg.arch_x86);
                        out.selected_arch = model::Arch::X86;
                        out.fallback_used = true;
                        out.reason = "x64 requires CPU " + std::string(model::cpu_to_display_string(x64_cpu)) +
                            " (host has " + std::string(model::cpu_to_display_string(sys.cpu_level)) + ")";
                        return out;
                    }
                }
                out.effective = apply_variant(pkg, model::Arch::X64, *pkg.arch_x64);
                out.selected_arch = model::Arch::X64;
                return out;
            }
            out.effective = apply_variant(pkg, model::Arch::X86, *pkg.arch_x86);
            out.selected_arch = model::Arch::X86;
            out.fallback_used = true;
            out.reason = "no x64 variant";
            return out;
        }

        if (pkg.arch_x86) {
            out.effective = apply_variant(pkg, model::Arch::X86, *pkg.arch_x86);
            out.selected_arch = model::Arch::X86;
            return out;
        }

        out.effective = apply_variant(pkg, model::Arch::X64, *pkg.arch_x64);
        out.selected_arch = model::Arch::X64;
        return out;
    }

    CompatCheck check_compatibility(const model::Package& pkg, const SystemInfo& sys, model::Arch preferred_arch) {
        CompatCheck result;
        const ResolvedPackage resolved = resolve_package(pkg, sys, preferred_arch);
        if (!resolved.available) {
            result.compatible = false;
            result.reasons.push_back(resolved.reason);
            return result;
        }
        const model::Package& eff = resolved.effective;

        if (eff.requires_sys.arch == model::Arch::X64 && sys.os_arch != model::Arch::X64) {
            result.compatible = false;
            result.reasons.push_back("requires x64 OS (host is " +
                                     std::string(model::arch_to_string(sys.os_arch)) + ")");
        }

        if (eff.requires_sys.min_cpu != model::CpuLevel::Auto &&
            static_cast<int>(sys.cpu_level) < static_cast<int>(eff.requires_sys.min_cpu)) {
            result.compatible = false;
            result.reasons.push_back("requires CPU " + std::string(model::cpu_to_display_string(eff.requires_sys.min_cpu)) +
                                     " (host has " + std::string(model::cpu_to_display_string(sys.cpu_level)) + ")");
        }

        if (!eff.requires_sys.min_oca.empty()) {
            std::string min_oca_low = eff.requires_sys.min_oca;
            for (char& c : min_oca_low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const bool any_installed = (min_oca_low == "installed" || min_oca_low == "any");
            if (!sys.oca_installed) {
                result.compatible = false;
                result.reasons.push_back(any_installed
                    ? "requires One-Core-API (OCA not detected)"
                    : "requires One-Core-API >= " + eff.requires_sys.min_oca + " (OCA not detected)");
            } else if (!any_installed && !sys.oca_version.empty() &&
                       version::compare(sys.oca_version, eff.requires_sys.min_oca) < 0) {
                result.compatible = false;
                result.reasons.push_back("requires One-Core-API >= " + eff.requires_sys.min_oca +
                                         " (installed: " + sys.oca_version + ")");
            }
        }

        return result;
    }

} // namespace ocapps::system
