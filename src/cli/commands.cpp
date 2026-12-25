#include "ocapps/cli/commands.hpp"

#include <cctype>
#include <iostream>
#include "ocapps/cli/progress.hpp"
#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/net.hpp"
#include "ocapps/core/oca.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/search.hpp"
#include "ocapps/core/system.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/core/version.hpp"

namespace ocapps::cli {

    namespace {

        repo::SyncOptions make_sync_opts(const ParsedArgs& args, const model::AppConfig& ctx, bool force_update) {
            repo::SyncOptions opts;
            opts.force_update = force_update;
            opts.insecure = args.insecure;
            opts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
            opts.base_dir = ctx.app_dir;
            return opts;
        }

        int cmd_update(const ParsedArgs& args, const model::AppConfig& ctx) {
            const auto sources = repo::load_sources_config(ctx.config_path);
            if (sources.empty()) {
                std::cout << "No repository sources configured.\n";
                return 0;
            }
            repo::SyncStats stats;
            const auto repos = repo::load_cache(ctx.cache_dir, sources, make_sync_opts(args, ctx, true), &stats);
            for (const auto& err : stats.errors) {
                std::cerr << "[repo] " << err << "\n";
            }
            std::cout << "Synced " << repos.size() << " repo(s): " << stats.categories_downloaded
                      << " category file(s) updated, " << stats.categories_skipped << " unchanged.\n";
            return stats.errors.empty() ? 0 : 1;
        }

        int cmd_source(const ParsedArgs& args, const model::AppConfig& ctx) {
            if (args.source_action == "list" || args.source_action.empty()) {
                const auto sources = repo::load_sources_config(ctx.config_path);
                if (sources.empty()) {
                    std::cout << "No sources configured in " << ctx.config_path.string() << "\n";
                    return 0;
                }
                for (const auto& s : sources) {
                    std::cout << "  " << s.id << " = " << s.path_or_url << "\n";
                }
                return 0;
            }
            if (args.source_action == "add") {
                if (args.source_id.empty() || args.source_target.empty()) {
                    std::cerr << "Usage: ocapps source add <id> <url_or_path>\n";
                    return 1;
                }
                repo::add_source(ctx.config_path, args.source_id, args.source_target);
                std::cout << "Added source '" << args.source_id << "' -> " << args.source_target << "\n";
                return 0;
            }
            if (args.source_action == "rm") {
                if (args.source_id.empty()) {
                    std::cerr << "Usage: ocapps source rm <id>\n";
                    return 1;
                }
                if (!repo::remove_source(ctx.config_path, args.source_id)) {
                    std::cerr << "Source not found: " << args.source_id << "\n";
                    return 1;
                }
                std::cout << "Removed source '" << args.source_id << "'\n";
                return 0;
            }
            std::cerr << "Unknown source action: " << args.source_action << " (expected add|rm|list)\n";
            return 1;
        }

        int cmd_search(const ParsedArgs& args, const model::AppConfig& ctx) {
            const auto sources = repo::load_sources_config(ctx.config_path);
            const auto repos = repo::load_cache(ctx.cache_dir, sources, make_sync_opts(args, ctx, false));

            std::string query;
            for (size_t i = 0; i < args.target_apps.size(); ++i) {
                if (i > 0) query.push_back(' ');
                query += args.target_apps[i];
            }

            const auto idx = search::build_idx(repos);
            const auto results = search::search(idx, query);
            if (results.empty()) {
                std::cout << "No matching packages found.\n";
                return 0;
            }

            for (const auto* pkg : results) {
                std::cout << "  * " << pkg->id << " - " << pkg->name;
                if (!pkg->version.empty()) std::cout << " (v" << pkg->version << ")";
                std::cout << "\n";
                if (!pkg->description.empty()) {
                    std::cout << "    " << pkg->description << "\n";
                }
            }
            return 0;
        }

        int cmd_info(const ParsedArgs& args, const model::AppConfig& ctx) {
            if (args.target_apps.empty()) {
                std::cerr << "Usage: ocapps --info <pkg_id>\n";
                return 1;
            }
            const auto sources = repo::load_sources_config(ctx.config_path);
            const auto repos = repo::load_cache(ctx.cache_dir, sources, make_sync_opts(args, ctx, false));
            const model::Package* pkg = repo::find_package(repos, args.target_apps.front());
            if (!pkg) {
                std::cerr << "Package not found: " << args.target_apps.front() << "\n";
                return 1;
            }

            db::StateDB state_db(ctx.db_path);
            const auto sys = system::probe_system();
            const auto resolved = system::resolve_package(*pkg, sys, args.arch);
            const auto compat = system::check_compatibility(*pkg, sys, args.arch);
            const model::Package& eff = resolved.effective;

            std::cout << "ID:          " << eff.id << "\n"
                      << "Name:        " << eff.name << "\n"
                      << "Version:     " << eff.version << "\n"
                      << "Repo:        " << eff.repo_id << "\n"
                      << "Type:        " << model::package_type_to_string(eff.type) << "\n";
            if (pkg->has_arch_variants()) {
                std::cout << "Arches:      ";
                if (pkg->arch_x64) std::cout << "x64";
                if (pkg->arch_x64 && pkg->arch_x86) std::cout << ", ";
                if (pkg->arch_x86) std::cout << "x86";
                if (resolved.available && resolved.selected_arch != model::Arch::Any) {
                    std::cout << " (selected: " << model::arch_to_string(resolved.selected_arch);
                    if (resolved.fallback_used) std::cout << ", fallback: " << resolved.reason;
                    std::cout << ")";
                }
                std::cout << "\n";
            } else if (eff.requires_sys.arch != model::Arch::Any) {
                std::cout << "Arch:        " << model::arch_to_string(eff.requires_sys.arch) << "\n";
            }
            if (!eff.url.empty()) std::cout << "URL:         " << eff.url << "\n";
            if (!eff.description.empty()) std::cout << "Description: " << eff.description << "\n";
            if (!eff.sha256.empty()) std::cout << "SHA-256:     " << eff.sha256 << "\n";
            if (!eff.deps.empty()) {
                std::cout << "Deps:        ";
                for (size_t i = 0; i < eff.deps.size(); ++i) {
                    if (i > 0) std::cout << ", ";
                    std::cout << version::format_dep_spec(eff.deps[i]);
                }
                std::cout << "\n";
            }
            if (!eff.optional_deps.empty()) {
                std::cout << "Optional:    ";
                for (size_t i = 0; i < eff.optional_deps.size(); ++i) {
                    if (i > 0) std::cout << ", ";
                    std::cout << version::format_dep_spec(eff.optional_deps[i]);
                }
                std::cout << "\n";
            }
            if (!eff.requires_sys.min_oca.empty()) std::cout << "Min OCA:     " << eff.requires_sys.min_oca << "\n";
            if (eff.requires_sys.min_cpu != model::CpuLevel::Auto) {
                std::cout << "Min CPU:     " << model::cpu_to_string(eff.requires_sys.min_cpu) << "\n";
            }
            if (!eff.oca.spoof.empty()) {
                std::cout << "OCA Spoof:   " << oca::resolve_spoof_version(eff.oca.spoof) << "\n";
            }
            if (eff.oca.wined3d) std::cout << "WineD3D:     yes\n";
            if (auto inst = state_db.get(pkg->id)) {
                std::cout << "Installed:   " << inst->version;
                if (!inst->arch.empty()) std::cout << " [" << inst->arch << "]";
                std::cout << "\n";
            } else {
                std::cout << "Installed:   no\n";
            }
            if (!compat.compatible) {
                std::cout << "Compat:      INCOMPATIBLE\n";
                for (const auto& r : compat.reasons) {
                    std::cout << "             - " << r << "\n";
                }
            }
            return 0;
        }

        int cmd_download(const ParsedArgs& args, const model::AppConfig& ctx) {
            if (args.target_apps.empty()) {
                std::cerr << "Usage: ocapps -d <pkg_id...>\n";
                return 1;
            }
            const auto sources = repo::load_sources_config(ctx.config_path);
            const auto repos = repo::load_cache(ctx.cache_dir, sources, make_sync_opts(args, ctx, false));
            const auto sys = system::probe_system();

            for (const auto& app_id : args.target_apps) {
                const model::Package* raw_pkg = repo::find_package(repos, app_id);
                if (!raw_pkg) {
                    std::cerr << "Error: package not found: " << app_id << "\n";
                    return 1;
                }
                const auto resolved = system::resolve_package(*raw_pkg, sys, args.arch);
                if (!resolved.available) {
                    std::cerr << "Error: " << raw_pkg->id << ": " << resolved.reason << "\n";
                    return 1;
                }
                const model::Package& pkg = resolved.effective;
                if (!utils::is_safe_id(pkg.id)) {
                    std::cerr << "Error: unsafe package id: " << pkg.id << "\n";
                    return 1;
                }
                const std::filesystem::path dest = ctx.app_dir / installer::package_download_filename(pkg);
                ConsoleProgress progress;
                net::DownloadOptions dl_opts;
                dl_opts.insecure = args.insecure;
                dl_opts.resume = true;
                dl_opts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
                dl_opts.on_progress = [&](uint64_t done, uint64_t total) { progress.on_download(done, total); };

                std::cout << "Downloading " << pkg.name << " from " << pkg.url << "...\n";
                const auto res = net::download_file(pkg.url, dest, dl_opts);
                progress.finish();
                if (!res.ok) {
                    std::cerr << "Download failed: " << res.error << "\n";
                    return 1;
                }
                if (!args.skip_checksum && !pkg.sha256.empty()) {
                    const std::string actual = net::sha256_file(dest);
                    if (!utils::equals_ci(actual, pkg.sha256)) {
                        std::error_code rm_ec;
                        std::filesystem::remove(dest, rm_ec);
                        std::cerr << "SHA-256 mismatch for " << pkg.id << " (file removed)\n";
                        return 1;
                    }
                }
                std::cout << "Saved to: " << dest.string() << "\n";
            }
            return 0;
        }

        int cmd_install(const ParsedArgs& args, const model::AppConfig& ctx) {
            if (args.target_apps.empty()) {
                std::cerr << "Usage: ocapps -i <pkg_id...>\n";
                return 1;
            }
            const auto sources = repo::load_sources_config(ctx.config_path);
            const auto repos = repo::load_cache(ctx.cache_dir, sources, make_sync_opts(args, ctx, false));
            db::StateDB state_db(ctx.db_path);
            const auto sys = system::probe_system();

            std::vector<model::Package> selected;
            for (const auto& id : args.target_apps) {
                const model::Package* pkg = repo::find_package(repos, id);
                if (!pkg) {
                    std::cerr << "Error: package not found: " << id << "\n";
                    return 1;
                }
                selected.push_back(*pkg);
            }

            const auto plan =
                installer::build_install_plan(selected, repos, state_db, sys, args.skip_deps, args.force, {}, args.arch);

            for (const auto& w : plan.warnings) {
                std::cerr << "Warning: " << w << "\n";
            }
            if (!plan.errors.empty()) {
                for (const auto& e : plan.errors) {
                    std::cerr << "Error: " << e << "\n";
                }
                std::cerr << "Use --force to override compatibility checks.\n";
                return 1;
            }

            if (plan.requested.empty() && plan.required_deps.empty()) {
                std::cout << "All targeted packages are already installed and up to date.\n";
                return 0;
            }

            auto fmt_arch = [](model::Arch a) -> std::string {
                return (a != model::Arch::Any) ? (" [" + std::string(model::arch_to_string(a)) + "]") : "";
            };
            std::cout << "Install plan:\n";
            for (const auto& p : plan.requested) {
                std::cout << "  [pkg]  " << p.id << " (" << p.version << ")" << fmt_arch(p.requires_sys.arch) << "\n";
            }
            for (const auto& p : plan.required_deps) {
                std::cout << "  [dep]  " << p.id << " (" << p.version << ")" << fmt_arch(p.requires_sys.arch) << "\n";
            }
            for (const auto& p : plan.optional_deps) {
                std::cout << "  [opt]  " << p.id << " (" << p.version << ")" << fmt_arch(p.requires_sys.arch) << "\n";
            }
            for (const auto& s : plan.skipped_detected) {
                std::cout << "  [skip] " << s << "\n";
            }

            bool include_optional = false;
            if (!args.yes) {
                if (!plan.optional_deps.empty()) {
                    std::cout << "Proceed? [y] Install / [o] Include optional / [N] Cancel: ";
                } else {
                    std::cout << "Proceed with installation? [y/N]: ";
                }
                std::string ans;
                if (!std::getline(std::cin, ans) || ans.empty()) {
                    std::cout << "Cancelled.\n";
                    return 0;
                }
                const char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ans[0])));
                if (ch == 'o' && !plan.optional_deps.empty()) {
                    include_optional = true;
                } else if (ch != 'y') {
                    std::cout << "Cancelled.\n";
                    return 0;
                }
            }

            const auto queue = plan.ordered_queue(!args.skip_deps, include_optional);
            installer::InstallOptions iopts;
            iopts.skip_checksum = args.skip_checksum;
            iopts.silent = args.silent;
            iopts.norestart = args.norestart;
            iopts.force = args.force;
            iopts.insecure = args.insecure;
            iopts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
            iopts.download_dir = ctx.cache_dir / "downloads";
            iopts.on_cpu_warning = [&](std::string_view warn) -> bool {
                std::cerr << "Warning: " << warn << "\n";
                if (args.yes || args.force) return true;
                std::cout << "Continue anyway? [y/N]: ";
                std::string line;
                return std::getline(std::cin, line) && !line.empty() &&
                    std::tolower(static_cast<unsigned char>(line[0])) == 'y';
            };

            bool reboot_needed = false;
            for (size_t i = 0; i < queue.size(); ++i) {
                const auto& pkg = queue[i];
                std::cout << "[" << (i + 1) << "/" << queue.size() << "] Installing " << pkg.name << " (" << pkg.version
                          << ")...\n";
                ConsoleProgress progress;
                iopts.on_progress = [&](installer::Stage st, uint64_t done, uint64_t total) {
                    progress.on_stage(st, done, total);
                };
                const auto res = installer::install_package(pkg, state_db, sys, iopts);
                progress.finish();
                for (const auto& w : res.warnings) {
                    std::cerr << "  Warning: " << w << "\n";
                }
                if (!res.ok) {
                    std::cerr << "  Error: " << res.error << "\n";
                    return 1;
                }
                reboot_needed = reboot_needed || res.reboot_required;
                std::cout << "  Done.\n";
            }

            if (reboot_needed) {
                std::cout << "A system restart is recommended to finish installation.\n";
            }
            return 0;
        }

        int cmd_uninstall(const ParsedArgs& args, const model::AppConfig& ctx) {
            if (args.target_apps.empty()) {
                std::cerr << "Usage: ocapps -u <pkg_id...>\n";
                return 1;
            }
            db::StateDB state_db(ctx.db_path);
            for (const auto& id : args.target_apps) {
                std::cout << "Uninstalling " << id << "...\n";
                const auto res = installer::uninstall_package(id, state_db);
                for (const auto& w : res.warnings) {
                    std::cerr << "  Warning: " << w << "\n";
                }
                if (!res.ok) {
                    std::cerr << "  Error: " << res.error << "\n";
                    return 1;
                }
                std::cout << "  Uninstalled.\n";
            }
            return 0;
        }

    } // namespace

    int execute(const ParsedArgs& args, const model::AppConfig& ctx) {
        switch (args.cmd) {
        case Command::HELP:
            print_help();
            return 0;
        case Command::UPDATE:
            return cmd_update(args, ctx);
        case Command::SOURCE:
            return cmd_source(args, ctx);
        case Command::SEARCH:
            return cmd_search(args, ctx);
        case Command::INFO:
            return cmd_info(args, ctx);
        case Command::DOWNLOAD:
            return cmd_download(args, ctx);
        case Command::INSTALL:
            return cmd_install(args, ctx);
        case Command::UNINSTALL:
            return cmd_uninstall(args, ctx);
        case Command::NONE:
        default:
            return 1;
        }
    }

} // namespace ocapps::cli
