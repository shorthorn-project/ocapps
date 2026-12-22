#include "ocapps/core/system.hpp"

#include <cstdint>
#include <filesystem>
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

    } // namespace

    model::CpuLevel detect_cpu_level() {
#if defined(__i386__) || defined(__x86_64__)
        if (!has_cpuid()) {
            return model::CpuLevel::I586;
        }

        uint32_t max_leaf = 0, ebx = 0, ecx = 0, edx = 0;
        run_cpuid(0, 0, max_leaf, ebx, ecx, edx);
        if (max_leaf < 1) {
            return model::CpuLevel::I586;
        }

        uint32_t eax1 = 0, ebx1 = 0, ecx1 = 0, edx1 = 0;
        run_cpuid(1, 0, eax1, ebx1, ecx1, edx1);

        model::CpuLevel level = model::CpuLevel::I586;
        if (edx1 & (1u << 15)) level = model::CpuLevel::Pentium2;
        if (edx1 & (1u << 23)) level = model::CpuLevel::Mmx;
        if (edx1 & (1u << 25)) level = model::CpuLevel::Sse;
        if (edx1 & (1u << 26)) level = model::CpuLevel::Sse2;
        if (ecx1 & (1u << 0)) level = model::CpuLevel::Sse3;
        if (ecx1 & (1u << 9)) level = model::CpuLevel::Ssse3;
        if (ecx1 & (1u << 19)) level = model::CpuLevel::Sse4_1;
        if (ecx1 & (1u << 20)) level = model::CpuLevel::Sse4_2;

        const bool has_osxsave = (ecx1 & (1u << 27)) != 0;
        const bool has_avx = (ecx1 & (1u << 28)) != 0;
        if (has_osxsave && has_avx && ((read_xcr0() & 0x6u) == 0x6u)) {
            level = model::CpuLevel::Avx;
            if (max_leaf >= 7) {
                uint32_t eax7 = 0, ebx7 = 0, ecx7 = 0, edx7 = 0;
                run_cpuid(7, 0, eax7, ebx7, ecx7, edx7);
                if (ebx7 & (1u << 5)) {
                    level = model::CpuLevel::Avx2;
                }
            }
        }
        return level;
#else
        return model::CpuLevel::Pentium2;
#endif
    }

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
        info.cpu_level = detect_cpu_level();
        info.os_arch = detect_os_arch();
        auto [oca_ok, oca_ver] = detect_oca_version();
        info.oca_installed = oca_ok;
        info.oca_version = std::move(oca_ver);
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

    CompatCheck check_compatibility(const model::Package& pkg, const SystemInfo& sys) {
        CompatCheck result;

        if (pkg.requires_sys.arch == model::Arch::X64 && sys.os_arch != model::Arch::X64) {
            result.compatible = false;
            result.reasons.push_back("requires x64 OS (host is " +
                                     std::string(model::arch_to_string(sys.os_arch)) + ")");
        }

        if (pkg.requires_sys.min_cpu != model::CpuLevel::Auto &&
            static_cast<int>(sys.cpu_level) < static_cast<int>(pkg.requires_sys.min_cpu)) {
            result.compatible = false;
            result.reasons.push_back("requires CPU " + std::string(model::cpu_to_string(pkg.requires_sys.min_cpu)) +
                                     " (host has " + std::string(model::cpu_to_string(sys.cpu_level)) + ")");
        }

        if (!pkg.requires_sys.min_oca.empty()) {
            if (!sys.oca_installed) {
                result.compatible = false;
                result.reasons.push_back("requires One-Core-API >= " + pkg.requires_sys.min_oca +
                                         " (OCA not detected)");
            } else if (!sys.oca_version.empty() &&
                       version::compare(sys.oca_version, pkg.requires_sys.min_oca) < 0) {
                result.compatible = false;
                result.reasons.push_back("requires One-Core-API >= " + pkg.requires_sys.min_oca +
                                         " (installed: " + sys.oca_version + ")");
            }
        }

        return result;
    }

} // namespace ocapps::system
