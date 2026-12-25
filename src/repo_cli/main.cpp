#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "ocapps/core/icon_extract.hpp"
#include "ocapps/core/inspect.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/net.hpp"
#include "ocapps/core/parser.hpp"
#include "ocapps/core/pe.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/core/version.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include "ocapps/gui/i18n.hpp"
#include "ocapps/repo_gui/app.hpp"
#endif

namespace fs = std::filesystem;
using namespace ocapps;

namespace {

    void print_usage() {
        std::cout << "ocapps-repo - TOML Repository Maintainer CLI\n\n"
                  << "Commands:\n"
                  << "  init <dir> --name <Name> --author <Author>\n"
                  << "  cat add <dir> <cat_id> --name <Title>\n"
                  << "  cat rm <dir> <cat_id>\n"
                  << "  pkg add|edit <dir> <cat_id> <pkg_id> [flags]\n"
                  << "  pkg rm <dir> <cat_id> <pkg_id> [--arch x86|x64]\n"
                  << "  inspect <path>\n"
                  << "  icon <input> <out.png> [--hint <name>] [--size <N>]\n"
                  << "  reindex <dir>\n\n"
                  << "Package flags:\n"
                  << "  --name, --version, --desc, --icon, --screenshot <url|path> (repeatable)\n"
                  << "  --clear-screenshots, --url, --sha256, --options, --type, --install-dir\n"
                  << "  --reboot, --deps \"a >= 1.0,b\", --opt-deps \"c\", --detect-reg, --detect-file\n"
                  << "  --min-oca, --min-cpu, --arch, --installer-spoof, --spoof, --wined3d\n"
                  << "  --layers \"A,B\", --targets \"path1,path2\"\n"
                  << "  --file <installer_or_zip>    Auto-fill sha256, type & icon (if unset)\n"
                  << "  --extract-icon <path>        Extract icon into icons/<pkg_id>.png\n"
                  << "  --inspect <exe|zip|dir>      Auto-fill arch, min_cpu & suggested deps\n";
    }

    std::vector<std::string> split_csv(std::string_view raw) {
        std::vector<std::string> out;
        size_t pos = 0;
        while (pos <= raw.size()) {
            const size_t comma = raw.find(',', pos);
            std::string_view part = (comma == std::string_view::npos) ? raw.substr(pos) : raw.substr(pos, comma - pos);
            while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
            while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
            if (!part.empty()) out.emplace_back(part);
            if (comma == std::string_view::npos) break;
            pos = comma + 1;
        }
        return out;
    }

    bool reindex_repo(const fs::path& dir, bool force_bump) {
        const fs::path index_path = dir / "index.toml";
        model::RepoIndex index = parser::parse_index_file(index_path);
        const std::string now = utils::utc_now_iso8601();
        bool changed = force_bump;

        for (auto& ref : index.categories) {
            const fs::path cat_path = dir / ref.file;
            if (!fs::exists(cat_path)) {
                std::cerr << "Warning: category file missing: " << cat_path.string() << "\n";
                continue;
            }
            const std::string sha = net::sha256_file(cat_path);
            if (sha != ref.sha256) {
                ref.sha256 = sha;
                ref.updated_at = now;
                changed = true;
            }
        }

        if (changed) {
            index.revision = std::max<int64_t>(1, index.revision + 1);
            index.updated_at = now;
            parser::write_file_atomic(index_path, parser::serialize_index(index));
        }
        return changed;
    }

    int cmd_init(int argc, char* argv[]) {
        if (argc < 3) {
            std::cerr << "Usage: ocapps-repo init <dir> --name <Name> --author <Author>\n";
            return 1;
        }
        const fs::path dir = argv[2];
        model::RepoIndex index;
        index.name = "Repository";
        index.author = "maintainer";
        index.revision = 1;
        index.updated_at = utils::utc_now_iso8601();

        for (int i = 3; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--name" && i + 1 < argc) index.name = argv[++i];
            else if (arg == "--author" && i + 1 < argc) index.author = argv[++i];
        }

        fs::create_directories(dir);
        parser::write_file_atomic(dir / "index.toml", parser::serialize_index(index));
        std::cout << "Initialized repository at " << dir.string() << " (revision 1)\n";
        return 0;
    }

    int cmd_cat(int argc, char* argv[]) {
        if (argc < 5) {
            std::cerr << "Usage: ocapps-repo cat add|rm <dir> <cat_id> [--name <Title>]\n";
            return 1;
        }
        const std::string_view action = argv[2];
        const fs::path dir = argv[3];
        const std::string cat_id = argv[4];
        const fs::path index_path = dir / "index.toml";
        model::RepoIndex index = parser::parse_index_file(index_path);
        const std::string now = utils::utc_now_iso8601();

        if (action == "add") {
            std::string title = cat_id;
            for (int i = 5; i < argc; ++i) {
                if (std::string_view(argv[i]) == "--name" && i + 1 < argc) {
                    title = argv[++i];
                }
            }
            const std::string filename = cat_id + ".toml";
            const fs::path cat_path = dir / filename;
            if (!fs::exists(cat_path)) {
                model::Category cat;
                cat.id = cat_id;
                cat.name = title;
                cat.updated_at = now;
                parser::write_file_atomic(cat_path, parser::serialize_category(cat));
            }
            const std::string sha = net::sha256_file(cat_path);
            bool found = false;
            for (auto& ref : index.categories) {
                if (ref.id == cat_id) {
                    ref.file = filename;
                    ref.sha256 = sha;
                    ref.updated_at = now;
                    found = true;
                }
            }
            if (!found) {
                index.categories.push_back(model::CategoryRef{cat_id, filename, sha, now});
            }
            index.revision++;
            index.updated_at = now;
            parser::write_file_atomic(index_path, parser::serialize_index(index));
            std::cout << "Added category '" << cat_id << "' (revision " << index.revision << ")\n";
            return 0;
        }

        if (action == "rm") {
            std::string file_to_rm;
            index.categories.erase(std::remove_if(index.categories.begin(), index.categories.end(),
                                                  [&](const model::CategoryRef& r) {
                                                      if (r.id == cat_id) {
                                                          file_to_rm = r.file;
                                                          return true;
                                                      }
                                                      return false;
                                                  }),
                                   index.categories.end());
            if (file_to_rm.empty()) {
                std::cerr << "Category not found: " << cat_id << "\n";
                return 1;
            }
            std::error_code ec;
            fs::remove(dir / file_to_rm, ec);
            index.revision++;
            index.updated_at = now;
            parser::write_file_atomic(index_path, parser::serialize_index(index));
            std::cout << "Removed category '" << cat_id << "' (revision " << index.revision << ")\n";
            return 0;
        }

        std::cerr << "Unknown cat action: " << action << "\n";
        return 1;
    }

    int cmd_pkg(int argc, char* argv[]) {
        if (argc < 6) {
            std::cerr << "Usage: ocapps-repo pkg add|edit|rm <dir> <cat_id> <pkg_id> [flags]\n";
            return 1;
        }
        const std::string_view action = argv[2];
        const fs::path dir = argv[3];
        const std::string cat_id = argv[4];
        const std::string pkg_id = argv[5];

        const fs::path index_path = dir / "index.toml";
        model::RepoIndex index = parser::parse_index_file(index_path);
        std::string cat_file;
        for (const auto& r : index.categories) {
            if (r.id == cat_id) {
                cat_file = r.file;
                break;
            }
        }
        if (cat_file.empty()) {
            std::cerr << "Category '" << cat_id << "' not found in index.toml\n";
            return 1;
        }

        const fs::path cat_path = dir / cat_file;
        model::Category cat = parser::parse_category_file(cat_id, cat_path);
        const std::string now = utils::utc_now_iso8601();

        if (action == "rm") {
            model::Arch rm_arch = model::Arch::Any;
            for (int i = 6; i < argc; ++i) {
                if (std::string_view(argv[i]) == "--arch" && i + 1 < argc) {
                    rm_arch = model::parse_arch(argv[++i]);
                }
            }

            if (rm_arch != model::Arch::Any) {
                bool found = false;
                for (auto it = cat.packages.begin(); it != cat.packages.end(); ++it) {
                    if (it->id != pkg_id) continue;
                    auto& slot = (rm_arch == model::Arch::X64) ? it->arch_x64 : it->arch_x86;
                    if (!slot) {
                        std::cerr << "Arch '" << model::arch_to_string(rm_arch) << "' not found in package '" << pkg_id
                                  << "'\n";
                        return 1;
                    }
                    slot.reset();
                    found = true;
                    if (!it->has_arch_variants() && it->url.empty()) {
                        cat.packages.erase(it);
                    }
                    break;
                }
                if (!found) {
                    std::cerr << "Package not found: " << pkg_id << "\n";
                    return 1;
                }
                cat.updated_at = now;
                parser::write_file_atomic(cat_path, parser::serialize_category(cat));
                reindex_repo(dir, true);
                std::cout << "Removed arch '" << model::arch_to_string(rm_arch) << "' from '" << pkg_id << "'\n";
                return 0;
            }

            const size_t before = cat.packages.size();
            cat.packages.erase(std::remove_if(cat.packages.begin(), cat.packages.end(),
                                              [&](const model::Package& p) { return p.id == pkg_id; }),
                               cat.packages.end());
            if (cat.packages.size() == before) {
                std::cerr << "Package not found: " << pkg_id << "\n";
                return 1;
            }
            cat.updated_at = now;
            parser::write_file_atomic(cat_path, parser::serialize_category(cat));
            reindex_repo(dir, true);
            std::cout << "Removed package '" << pkg_id << "'\n";
            return 0;
        }

        if (action != "add" && action != "edit") {
            std::cerr << "Unknown pkg action: " << action << "\n";
            return 1;
        }

        struct PkgPatch {
            std::optional<std::string> name, version, description, icon, url, sha256, options, install_dir, detect_reg,
                detect_file, min_oca, installer_spoof, spoof;
            std::optional<model::PackageType> type;
            std::optional<model::CpuLevel> min_cpu;
            std::optional<model::Arch> arch;
            std::optional<bool> reboot, wined3d;
            std::optional<std::vector<std::string>> layers, targets;
            std::vector<std::string> screenshots_add;
            bool clear_screenshots = false;
            std::optional<std::vector<model::DepSpec>> deps, optional_deps;
            std::vector<std::string> suggested_deps;
            fs::path file_path;
            fs::path extract_icon_path;
            model::Arch inspected_arch = model::Arch::Any;
            pe::InstallerType detected_installer = pe::InstallerType::UNKNOWN;
            bool had_file = false;
        } patch;

        for (int i = 6; i < argc; ++i) {
            const std::string_view flag = argv[i];
            auto next = [&]() -> std::string { return (i + 1 < argc) ? std::string(argv[++i]) : std::string{}; };

            if (flag == "--name") patch.name = next();
            else if (flag == "--version") patch.version = next();
            else if (flag == "--desc") patch.description = next();
            else if (flag == "--icon") patch.icon = next();
            else if (flag == "--screenshot") {
                std::string s = next();
                if (!s.empty()) patch.screenshots_add.push_back(std::move(s));
            } else if (flag == "--clear-screenshots") {
                patch.clear_screenshots = true;
            } else if (flag == "--url") patch.url = next();
            else if (flag == "--sha256") patch.sha256 = next();
            else if (flag == "--options") patch.options = next();
            else if (flag == "--type") patch.type = model::parse_package_type(next());
            else if (flag == "--install-dir") patch.install_dir = next();
            else if (flag == "--detect-reg") patch.detect_reg = next();
            else if (flag == "--detect-file") patch.detect_file = next();
            else if (flag == "--reboot") patch.reboot = true;
            else if (flag == "--no-reboot") patch.reboot = false;
            else if (flag == "--min-oca") patch.min_oca = next();
            else if (flag == "--min-cpu") patch.min_cpu = model::parse_cpu(next());
            else if (flag == "--arch") patch.arch = model::parse_arch(next());
            else if (flag == "--installer-spoof") patch.installer_spoof = next();
            else if (flag == "--spoof") patch.spoof = next();
            else if (flag == "--wined3d") patch.wined3d = true;
            else if (flag == "--no-wined3d") patch.wined3d = false;
            else if (flag == "--layers") patch.layers = split_csv(next());
            else if (flag == "--targets") patch.targets = split_csv(next());
            else if (flag == "--deps") {
                std::vector<model::DepSpec> list;
                for (const auto& s : split_csv(next())) list.push_back(version::parse_dep_spec(s));
                patch.deps = std::move(list);
            } else if (flag == "--opt-deps") {
                std::vector<model::DepSpec> list;
                for (const auto& s : split_csv(next())) list.push_back(version::parse_dep_spec(s));
                patch.optional_deps = std::move(list);
            } else if (flag == "--file") {
                const fs::path payload = next();
                if (!fs::exists(payload)) {
                    std::cerr << "Payload file not found: " << payload.string() << "\n";
                    return 1;
                }
                patch.file_path = payload;
                patch.sha256 = net::sha256_file(payload);
                patch.had_file = true;
                const auto detected = pe::detect(payload);
                patch.detected_installer = detected;
                if (detected == pe::InstallerType::ZIP) patch.type = model::PackageType::Zip;
                else if (detected == pe::InstallerType::MSI) patch.type = model::PackageType::Msi;
                else if (detected != pe::InstallerType::UNKNOWN) {
                    patch.type = model::PackageType::Exe;
                }
            } else if (flag == "--extract-icon") {
                patch.extract_icon_path = next();
                if (!fs::exists(patch.extract_icon_path)) {
                    std::cerr << "Icon source file not found: " << patch.extract_icon_path.string() << "\n";
                    return 1;
                }
            } else if (flag == "--inspect") {
                const fs::path inspect_target = next();
                const auto rep = inspect::inspect_path(inspect_target);
                if (!rep.valid_pe) {
                    std::cerr << "Warning: no valid PE binaries found at " << inspect_target.string() << "\n";
                } else {
                    if (rep.arch != model::Arch::Any) patch.inspected_arch = rep.arch;
                    if (!patch.min_cpu) patch.min_cpu = rep.mandatory_cpu;
                    patch.suggested_deps = rep.suggested_deps;
                }
            }
        }

        model::Package* target = nullptr;
        for (auto& p : cat.packages) {
            if (p.id == pkg_id) {
                target = &p;
                break;
            }
        }
        if (action == "edit" && !target) {
            std::cerr << "Package not found for edit: " << pkg_id << "\n";
            return 1;
        }
        if (!target) {
            model::Package fresh;
            fresh.id = pkg_id;
            fresh.name = pkg_id;
            cat.packages.push_back(std::move(fresh));
            target = &cat.packages.back();
        }

        if (patch.name) target->name = *patch.name;
        if (patch.version) target->version = *patch.version;
        if (patch.description) target->description = *patch.description;
        if (patch.icon) target->icon = *patch.icon;
        if (!patch.extract_icon_path.empty() || (!patch.icon && target->icon.empty() && !patch.file_path.empty())) {
            const fs::path& src_bin = !patch.extract_icon_path.empty() ? patch.extract_icon_path : patch.file_path;
            const fs::path out_png = dir / "icons" / (pkg_id + ".png");
            icon_extract::ExtractOptions iopts;
            iopts.hint_name = pkg_id;
            iopts.target_size = 64;
            if (icon_extract::extract_to_png(src_bin, out_png, iopts)) {
                target->icon = "icons/" + pkg_id + ".png";
                std::cout << "Extracted icon -> " << target->icon << "\n";
            } else if (!patch.extract_icon_path.empty()) {
                std::cerr << "Warning: failed to extract icon from " << src_bin.string() << "\n";
            }
        }
        if (patch.clear_screenshots) target->screenshots.clear();
        for (const auto& ss : patch.screenshots_add) {
            if (std::find(target->screenshots.begin(), target->screenshots.end(), ss) == target->screenshots.end()) {
                target->screenshots.push_back(ss);
            }
        }
        if (patch.reboot) target->reboot = *patch.reboot;
        if (patch.min_oca) target->requires_sys.min_oca = *patch.min_oca;
        if (patch.installer_spoof) target->oca.installer_spoof = *patch.installer_spoof;
        if (patch.spoof) target->oca.spoof = *patch.spoof;
        if (patch.wined3d) target->oca.wined3d = *patch.wined3d;
        if (patch.layers) target->oca.layers = *patch.layers;

        const model::Arch target_arch =
            (patch.arch && *patch.arch != model::Arch::Any) ? *patch.arch : patch.inspected_arch;

        auto append_suggested = [&](std::vector<model::DepSpec>& dst) {
            for (const auto& dep_id : patch.suggested_deps) {
                const bool already = std::any_of(dst.begin(), dst.end(),
                                                 [&](const model::DepSpec& d) { return d.id == dep_id; });
                if (!already) dst.push_back(model::DepSpec{dep_id, ""});
            }
        };

        if (target_arch == model::Arch::X86 || target_arch == model::Arch::X64) {
            if (!target->has_arch_variants() && !target->url.empty()) {
                const model::Arch old_arch = (target->requires_sys.arch != model::Arch::Any)
                    ? target->requires_sys.arch
                    : (target_arch == model::Arch::X64 ? model::Arch::X86 : model::Arch::X64);
                model::PackageVariant migrated;
                migrated.url = std::move(target->url);
                migrated.sha256 = std::move(target->sha256);
                migrated.options = std::move(target->options);
                migrated.install_dir = std::move(target->install_dir);
                migrated.detect_reg = std::move(target->detect_reg);
                migrated.detect_file = std::move(target->detect_file);
                migrated.type = target->type;
                migrated.min_cpu = target->requires_sys.min_cpu;
                migrated.deps = std::move(target->deps);
                migrated.optional_deps = std::move(target->optional_deps);
                migrated.oca_targets = std::move(target->oca.targets);
                target->type = model::PackageType::Auto;
                target->requires_sys.min_cpu = model::CpuLevel::Auto;
                if (old_arch == model::Arch::X64) target->arch_x64 = std::move(migrated);
                else target->arch_x86 = std::move(migrated);
            }
            target->requires_sys.arch = model::Arch::Any;

            auto& slot = (target_arch == model::Arch::X64) ? target->arch_x64 : target->arch_x86;
            if (!slot) slot.emplace();
            if (patch.url) slot->url = *patch.url;
            if (patch.sha256) slot->sha256 = *patch.sha256;
            if (patch.options) slot->options = *patch.options;
            if (patch.install_dir) slot->install_dir = *patch.install_dir;
            if (patch.detect_reg) slot->detect_reg = *patch.detect_reg;
            if (patch.detect_file) slot->detect_file = *patch.detect_file;
            if (patch.type) slot->type = *patch.type;
            if (patch.min_cpu) slot->min_cpu = *patch.min_cpu;
            if (patch.deps) slot->deps = *patch.deps;
            if (patch.optional_deps) slot->optional_deps = *patch.optional_deps;
            if (patch.targets) slot->oca_targets = *patch.targets;
            append_suggested(slot->deps);
        } else {
            if (patch.url) target->url = *patch.url;
            if (patch.sha256) target->sha256 = *patch.sha256;
            if (patch.options) target->options = *patch.options;
            if (patch.install_dir) target->install_dir = *patch.install_dir;
            if (patch.detect_reg) target->detect_reg = *patch.detect_reg;
            if (patch.detect_file) target->detect_file = *patch.detect_file;
            if (patch.type) target->type = *patch.type;
            if (patch.min_cpu) target->requires_sys.min_cpu = *patch.min_cpu;
            if (patch.arch) target->requires_sys.arch = *patch.arch;
            if (patch.deps) target->deps = *patch.deps;
            if (patch.optional_deps) target->optional_deps = *patch.optional_deps;
            if (patch.targets) target->oca.targets = *patch.targets;
            append_suggested(target->deps);
        }

        cat.updated_at = now;
        parser::write_file_atomic(cat_path, parser::serialize_category(cat));
        reindex_repo(dir, true);

        const auto updated_idx = parser::parse_index_file(index_path);
        std::cout << "Saved package '" << pkg_id << "'";
        if (target_arch != model::Arch::Any) {
            std::cout << " [" << model::arch_to_string(target_arch) << "]";
        }
        std::cout << " in '" << cat_id << "' (revision " << updated_idx.revision << ")\n";
        if (patch.had_file) {
            const std::string auto_args = pe::get_silent_args(patch.detected_installer);
            std::cout << "Installer: " << pe::installer_type_to_string(patch.detected_installer);
            if (!auto_args.empty()) {
                std::cout << " (auto silent args: " << auto_args << ")";
            } else if (patch.detected_installer != pe::InstallerType::ZIP && !patch.options) {
                std::cout << " (unknown silent flags; pass --options if needed)";
            }
            std::cout << "\n";
        }
        return 0;
    }

    int cmd_inspect(int argc, char* argv[]) {
        if (argc < 3) {
            std::cerr << "Usage: ocapps-repo inspect <path>\n";
            return 1;
        }
        const fs::path target = argv[2];
        if (!fs::exists(target)) {
            std::cerr << "Path not found: " << target.string() << "\n";
            return 1;
        }
        const auto rep = inspect::inspect_path(target);
        std::cout << "Path:            " << target.string() << "\n";
        if (fs::is_regular_file(target)) {
            std::cout << "SHA-256:         " << net::sha256_file(target) << "\n";
            std::cout << "Installer Type:  " << pe::installer_type_to_string(rep.installer_type) << "\n";
            const std::string silent_args = pe::get_silent_args(rep.installer_type);
            if (!silent_args.empty()) {
                std::cout << "Silent Args:     " << silent_args << "\n";
            }
        }
        std::cout << "Valid PE:        " << (rep.valid_pe ? "yes" : "no") << "\n"
                  << "Arch:            " << model::arch_to_string(rep.arch) << "\n"
                  << "Mandatory CPU:   " << model::cpu_to_string(rep.mandatory_cpu) << "\n"
                  << "Max Seen CPU:    " << model::cpu_to_string(rep.max_seen_cpu) << "\n"
                  << "CPUID Dispatch:  " << (rep.has_cpuid_dispatch ? "yes" : "no") << "\n";
        if (!rep.imported_dlls.empty()) {
            std::cout << "Imported DLLs:   ";
            for (size_t i = 0; i < rep.imported_dlls.size(); ++i) {
                if (i > 0) std::cout << ", ";
                std::cout << rep.imported_dlls[i];
            }
            std::cout << "\n";
        }
        if (!rep.suggested_deps.empty()) {
            std::cout << "Suggested Deps:  ";
            for (size_t i = 0; i < rep.suggested_deps.size(); ++i) {
                if (i > 0) std::cout << ", ";
                std::cout << rep.suggested_deps[i];
            }
            std::cout << "\n";
        }
        return 0;
    }

    int cmd_icon(int argc, char* argv[]) {
        if (argc < 4) {
            std::cerr << "Usage: ocapps-repo icon <input> <out.png> [--hint <name>] [--size <N>]\n";
            return 1;
        }
        const fs::path input = argv[2];
        const fs::path out_png = argv[3];
        if (!fs::exists(input)) {
            std::cerr << "Input path not found: " << input.string() << "\n";
            return 1;
        }
        icon_extract::ExtractOptions opts;
        for (int i = 4; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--hint" && i + 1 < argc) {
                opts.hint_name = argv[++i];
            } else if (arg == "--size" && i + 1 < argc) {
                const int sz = std::atoi(argv[++i]);
                if (sz >= 16 && sz <= 256) opts.target_size = sz;
            }
        }
        if (!icon_extract::extract_to_png(input, out_png, opts)) {
            std::cerr << "Failed to extract icon from: " << input.string() << "\n";
            return 1;
        }
        std::cout << "Extracted icon -> " << out_png.string() << "\n";
        return 0;
    }

#ifdef _WIN32
    void attach_parent_console_if_needed() {
        const HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
        const DWORD out_type = (h_out && h_out != INVALID_HANDLE_VALUE) ? GetFileType(h_out) : FILE_TYPE_UNKNOWN;
        const bool redirected = (out_type == FILE_TYPE_PIPE || out_type == FILE_TYPE_DISK);
        if (!redirected) {
            HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
            using AttachFn = BOOL(WINAPI*)(DWORD);
            auto attach_fn = k32 ? reinterpret_cast<AttachFn>(
                                       reinterpret_cast<void*>(GetProcAddress(k32, "AttachConsole")))
                                 : nullptr;
            constexpr DWORD kAttachParent = static_cast<DWORD>(-1);
            if (!attach_fn || !attach_fn(kAttachParent)) {
                AllocConsole();
            }
            HANDLE con_out = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                         nullptr, OPEN_EXISTING, 0, nullptr);
            if (con_out != INVALID_HANDLE_VALUE) {
                SetStdHandle(STD_OUTPUT_HANDLE, con_out);
                SetStdHandle(STD_ERROR_HANDLE, con_out);
            }
            std::FILE* fp = std::freopen("CONOUT$", "w", stdout);
            (void)fp;
            fp = std::freopen("CONOUT$", "w", stderr);
            (void)fp;
        }
        std::ios::sync_with_stdio(true);
        std::cout.clear();
        std::cerr.clear();
    }
#endif

    int run_repo_cli(int argc, char* argv[]) {
        try {
            if (argc < 2) {
                print_usage();
                return 1;
            }
            const std::string_view cmd = argv[1];
            if (cmd == "-h" || cmd == "--help") {
                print_usage();
                return 0;
            }
            if (cmd == "init") return cmd_init(argc, argv);
            if (cmd == "cat") return cmd_cat(argc, argv);
            if (cmd == "pkg") return cmd_pkg(argc, argv);
            if (cmd == "inspect") return cmd_inspect(argc, argv);
            if (cmd == "icon") return cmd_icon(argc, argv);
            if (cmd == "reindex") {
                if (argc < 3) {
                    std::cerr << "Usage: ocapps-repo reindex <dir>\n";
                    return 1;
                }
                const bool changed = reindex_repo(argv[2], false);
                std::cout << (changed ? "Repository reindexed and revision bumped.\n"
                                      : "Repository already up to date.\n");
                return 0;
            }
            std::cerr << "Unknown command: " << cmd << "\n";
            print_usage();
            return 1;
        } catch (const std::exception& e) {
            std::cerr << "Error: " << e.what() << "\n";
            return 1;
        }
    }

} // namespace

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    int argc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> utf8_args;
    std::vector<char*> argv_ptrs;
    if (wargv) {
        utf8_args.reserve(static_cast<size_t>(argc));
        argv_ptrs.reserve(static_cast<size_t>(argc));
        for (int i = 0; i < argc; ++i) {
            utf8_args.push_back(ocapps::gui::i18n::wide_to_utf8(wargv[i]));
        }
        for (auto& s : utf8_args) argv_ptrs.push_back(s.data());
        LocalFree(wargv);
    }

    if (argv_ptrs.size() <= 1) {
        return ocapps::repo_gui::run(hInstance, nCmdShow);
    }

    const std::string_view arg1 = argv_ptrs[1];
    if (arg1 == "--gui") {
        fs::path init_dir;
        if (argv_ptrs.size() >= 3) init_dir = fs::path(argv_ptrs[2]);
        return ocapps::repo_gui::run(hInstance, nCmdShow, init_dir);
    }

    if (argv_ptrs.size() == 2) {
        std::error_code ec;
        const fs::path p(arg1);
        if (fs::is_directory(p, ec)) {
            return ocapps::repo_gui::run(hInstance, nCmdShow, p);
        }
        if (p.filename() == "index.toml" && fs::is_regular_file(p, ec)) {
            return ocapps::repo_gui::run(hInstance, nCmdShow, p.parent_path());
        }
    }

    attach_parent_console_if_needed();
    return run_repo_cli(static_cast<int>(argv_ptrs.size()), argv_ptrs.data());
}
#else
int main(int argc, char* argv[]) {
    return run_repo_cli(argc, argv);
}
#endif
