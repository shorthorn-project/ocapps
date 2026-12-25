#include "ocapps/core/version.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace ocapps::model {

    namespace {
        std::string lower_copy(std::string_view s) {
            std::string out;
            out.reserve(s.size());
            for (char c : s) {
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            }
            return out;
        }
    } // namespace

    std::string_view arch_to_string(Arch arch) {
        switch (arch) {
        case Arch::X86: return "x86";
        case Arch::X64: return "x64";
        case Arch::Any:
        default: return "any";
        }
    }

    Arch parse_arch(std::string_view s) {
        const std::string low = lower_copy(s);
        if (low == "x86" || low == "i386" || low == "i686" || low == "win32") return Arch::X86;
        if (low == "x64" || low == "x86_64" || low == "amd64") return Arch::X64;
        return Arch::Any;
    }

    std::string_view cpu_to_string(CpuLevel cpu) {
        switch (cpu) {
        case CpuLevel::I586: return "i586";
        case CpuLevel::Pentium2: return "pentium2";
        case CpuLevel::Mmx: return "mmx";
        case CpuLevel::Sse: return "sse";
        case CpuLevel::Sse2: return "sse2";
        case CpuLevel::Sse3: return "sse3";
        case CpuLevel::Ssse3: return "ssse3";
        case CpuLevel::Sse4_1: return "sse4_1";
        case CpuLevel::Sse4_2: return "sse4_2";
        case CpuLevel::Avx: return "avx";
        case CpuLevel::Avx2: return "avx2";
        case CpuLevel::Auto:
        default: return "auto";
        }
    }

    std::string_view cpu_to_display_string(CpuLevel cpu) {
        switch (cpu) {
        case CpuLevel::I586: return "i586";
        case CpuLevel::Pentium2: return "Pentium II";
        case CpuLevel::Mmx: return "MMX";
        case CpuLevel::Sse: return "SSE";
        case CpuLevel::Sse2: return "SSE2";
        case CpuLevel::Sse3: return "SSE3";
        case CpuLevel::Ssse3: return "SSSE3";
        case CpuLevel::Sse4_1: return "SSE 4.1";
        case CpuLevel::Sse4_2: return "SSE 4.2";
        case CpuLevel::Avx: return "AVX";
        case CpuLevel::Avx2: return "AVX2";
        case CpuLevel::Auto:
        default: return "Auto";
        }
    }

    CpuLevel parse_cpu(std::string_view s) {
        const std::string low = lower_copy(s);
        if (low == "i586" || low == "pentium") return CpuLevel::I586;
        if (low == "pentium2" || low == "p2" || low == "i686" || low == "ppro") return CpuLevel::Pentium2;
        if (low == "mmx") return CpuLevel::Mmx;
        if (low == "sse") return CpuLevel::Sse;
        if (low == "sse2") return CpuLevel::Sse2;
        if (low == "sse3") return CpuLevel::Sse3;
        if (low == "ssse3") return CpuLevel::Ssse3;
        if (low == "sse4_1" || low == "sse4.1") return CpuLevel::Sse4_1;
        if (low == "sse4_2" || low == "sse4.2") return CpuLevel::Sse4_2;
        if (low == "avx") return CpuLevel::Avx;
        if (low == "avx2") return CpuLevel::Avx2;
        return CpuLevel::Auto;
    }

    std::string_view package_type_to_string(PackageType type) {
        switch (type) {
        case PackageType::Exe: return "exe";
        case PackageType::Msi: return "msi";
        case PackageType::Zip: return "zip";
        case PackageType::Auto:
        default: return "auto";
        }
    }

    PackageType parse_package_type(std::string_view s) {
        const std::string low = lower_copy(s);
        if (low == "exe") return PackageType::Exe;
        if (low == "msi") return PackageType::Msi;
        if (low == "zip") return PackageType::Zip;
        return PackageType::Auto;
    }

} // namespace ocapps::model

namespace ocapps::version {

    namespace {
        struct Segment {
            bool is_num = true;
            uint64_t num = 0;
            std::string text;
        };

        struct ParsedVersion {
            std::vector<Segment> main_parts;
            std::string prerelease;
        };

        std::string_view trim_sv(std::string_view s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
                s.remove_prefix(1);
            }
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
                s.remove_suffix(1);
            }
            return s;
        }

        ParsedVersion parse_ver(std::string_view raw) {
            ParsedVersion pv;
            raw = trim_sv(raw);
            if (!raw.empty() && (raw.front() == 'v' || raw.front() == 'V')) {
                raw.remove_prefix(1);
            }
            if (size_t plus = raw.find('+'); plus != std::string_view::npos) {
                raw = raw.substr(0, plus);
            }
            if (size_t dash = raw.find('-'); dash != std::string_view::npos) {
                pv.prerelease = std::string(raw.substr(dash + 1));
                for (char& c : pv.prerelease) {
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
                raw = raw.substr(0, dash);
            }

            size_t i = 0;
            while (i < raw.size()) {
                const unsigned char ch = static_cast<unsigned char>(raw[i]);
                if (ch == '.' || ch == '_') {
                    ++i;
                    continue;
                }
                if (std::isdigit(ch)) {
                    uint64_t val = 0;
                    while (i < raw.size() && std::isdigit(static_cast<unsigned char>(raw[i]))) {
                        val = val * 10 + static_cast<uint64_t>(raw[i] - '0');
                        ++i;
                    }
                    pv.main_parts.push_back(Segment{true, val, {}});
                } else if (std::isalpha(ch)) {
                    std::string letters;
                    while (i < raw.size() && std::isalpha(static_cast<unsigned char>(raw[i]))) {
                        letters.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i]))));
                        ++i;
                    }
                    if (letters == "u" && i < raw.size() && std::isdigit(static_cast<unsigned char>(raw[i]))) {
                        continue;
                    }
                    pv.main_parts.push_back(Segment{false, 0, std::move(letters)});
                } else {
                    ++i;
                }
            }
            return pv;
        }
    } // namespace

    int compare(std::string_view a, std::string_view b) {
        const ParsedVersion pa = parse_ver(a);
        const ParsedVersion pb = parse_ver(b);

        const size_t n = std::max(pa.main_parts.size(), pb.main_parts.size());
        for (size_t i = 0; i < n; ++i) {
            const Segment sa = (i < pa.main_parts.size()) ? pa.main_parts[i] : Segment{true, 0, {}};
            const Segment sb = (i < pb.main_parts.size()) ? pb.main_parts[i] : Segment{true, 0, {}};

            if (sa.is_num && sb.is_num) {
                if (sa.num < sb.num) return -1;
                if (sa.num > sb.num) return 1;
            } else if (!sa.is_num && !sb.is_num) {
                if (sa.text < sb.text) return -1;
                if (sa.text > sb.text) return 1;
            } else {
                if (sa.is_num) {
                    return (sa.num == 0 && i >= pa.main_parts.size()) ? -1 : 1;
                }
                return (sb.num == 0 && i >= pb.main_parts.size()) ? 1 : -1;
            }
        }

        if (pa.prerelease.empty() && pb.prerelease.empty()) return 0;
        if (pa.prerelease.empty()) return 1;
        if (pb.prerelease.empty()) return -1;
        if (pa.prerelease < pb.prerelease) return -1;
        if (pa.prerelease > pb.prerelease) return 1;
        return 0;
    }

    bool satisfies(std::string_view installed_ver, std::string_view constraint) {
        constraint = trim_sv(constraint);
        installed_ver = trim_sv(installed_ver);
        if (constraint.empty()) {
            return true;
        }
        if (installed_ver.empty()) {
            return false;
        }

        std::string_view op = "=";
        std::string_view rhs = constraint;

        if (constraint.starts_with(">=")) {
            op = ">="; rhs = trim_sv(constraint.substr(2));
        } else if (constraint.starts_with("<=")) {
            op = "<="; rhs = trim_sv(constraint.substr(2));
        } else if (constraint.starts_with("==")) {
            op = "="; rhs = trim_sv(constraint.substr(2));
        } else if (constraint.starts_with(">")) {
            op = ">"; rhs = trim_sv(constraint.substr(1));
        } else if (constraint.starts_with("<")) {
            op = "<"; rhs = trim_sv(constraint.substr(1));
        } else if (constraint.starts_with("=")) {
            op = "="; rhs = trim_sv(constraint.substr(1));
        }

        if (rhs.empty()) {
            return true;
        }

        const int cmp = compare(installed_ver, rhs);
        if (op == ">=") return cmp >= 0;
        if (op == "<=") return cmp <= 0;
        if (op == ">") return cmp > 0;
        if (op == "<") return cmp < 0;
        return cmp == 0;
    }

    model::DepSpec parse_dep_spec(std::string_view raw) {
        raw = trim_sv(raw);
        model::DepSpec spec;
        if (raw.empty()) {
            return spec;
        }

        size_t pos = raw.find_first_of(" \t><=");
        if (pos == std::string_view::npos) {
            spec.id = std::string(raw);
            return spec;
        }

        spec.id = std::string(raw.substr(0, pos));
        spec.constraint = std::string(trim_sv(raw.substr(pos)));
        return spec;
    }

    std::string format_dep_spec(const model::DepSpec& dep) {
        if (dep.constraint.empty()) {
            return dep.id;
        }
        return dep.id + " " + dep.constraint;
    }

} // namespace ocapps::version
