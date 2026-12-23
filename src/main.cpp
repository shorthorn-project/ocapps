#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include <rebuildtui.hpp>

#include "ocapps/cli/args.hpp"
#include "ocapps/cli/commands.hpp"
#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/search.hpp"
#include "ocapps/core/system.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/tui/views.hpp"
#include "ocapps/tui/watchdog.hpp"

namespace fs = std::filesystem;

namespace {

    std::vector<ocapps::model::Repository> filter_repos(const std::vector<ocapps::model::Repository>& repos,
                                                        std::string_view query) {
        if (query.empty()) {
            return repos;
        }
        const auto idx = ocapps::search::build_idx(repos);
        const auto matched = ocapps::search::search(idx, query);

        std::unordered_set<std::string> matched_ids;
        matched_ids.reserve(matched.size());
        for (const auto* pkg : matched) {
            matched_ids.insert(pkg->id);
        }

        std::vector<ocapps::model::Repository> filtered;
        for (const auto& r : repos) {
            ocapps::model::Repository fr = r;
            fr.categories.clear();
            for (const auto& cat : r.categories) {
                ocapps::model::Category fc = cat;
                fc.packages.clear();
                for (const auto& pkg : cat.packages) {
                    if (matched_ids.count(pkg.id)) {
                        fc.packages.push_back(pkg);
                    }
                }
                if (!fc.packages.empty()) {
                    fr.categories.push_back(std::move(fc));
                }
            }
            if (!fr.categories.empty()) {
                filtered.push_back(std::move(fr));
            }
        }
        return filtered;
    }

} // namespace

int main(int argc, char* argv[]) {
    try {
        const ocapps::model::AppConfig ctx = ocapps::utils::initialize_config();
        std::error_code ec;
        fs::current_path(ctx.app_dir, ec);

        const ocapps::cli::ParsedArgs args = ocapps::cli::parse(argc, argv);
        if (args.cmd != ocapps::cli::Command::NONE) {
            return ocapps::cli::execute(args, ctx);
        }

        ocapps::repo::SyncOptions sync_opts;
        sync_opts.force_update = false;
        sync_opts.insecure = args.insecure;
        sync_opts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";

        auto sources = ocapps::repo::load_sources_config(ctx.config_path);
        auto active_repos = ocapps::repo::load_cache(ctx.cache_dir, sources, sync_opts);

        ocapps::db::StateDB state_db(ctx.db_path);
        const ocapps::system::SystemInfo sys = ocapps::system::probe_system();
        auto sections = ocapps::tui::to_tui_sections(active_repos, state_db, sys, args.arch);

        ocapps::tui::Watchdog watchdog(ctx.config_path);
        std::unique_ptr<::tui::NavigationTUI> tui_interface;
        std::string active_query;

        tui_interface =
            ::tui::NavigationBuilder()
                .theme_minimal()
                .text_titles("ocapps package manager", "")
                .text_help("Enter: open | /: search | i/F10: install | q/Esc: quit",
                           "Space/Enter: toggle | /: search | i/F10: install | b/Esc: back")
                .theme_unicode(false)
                .layout_centering(true, true)
                .layout_content_width(40, 96)
                .add_sections(sections)
                .keys_custom_shortcut('/', "Search")
                .on_custom_command([&](const char key, ::tui::NavigationTUI::NavigationState) -> bool {
                    if (key == '/') {
                        auto query = tui_interface->prompt_input("Search packages (empty resets):", active_query);
                        if (!query.has_value()) {
                            return true;
                        }
                        active_query = *query;
                        const auto filtered = filter_repos(active_repos, active_query);
                        auto new_sections = ocapps::tui::to_tui_sections(filtered, state_db, sys, args.arch);
                        tui_interface->clear_all_selections();
                        tui_interface->clear_sections();
                        tui_interface->add_sections(std::move(new_sections));
                        tui_interface->refresh_items();
                        return true;
                    }
                    return false;
                })
                .on_update([&]() {
                    if (watchdog.tick()) {
                        sources = ocapps::repo::load_sources_config(ctx.config_path);
                        ocapps::repo::SyncOptions upd_opts = sync_opts;
                        upd_opts.force_update = true;
                        active_repos = ocapps::repo::load_cache(ctx.cache_dir, sources, upd_opts);
                        const auto filtered = filter_repos(active_repos, active_query);
                        auto new_sections = ocapps::tui::to_tui_sections(filtered, state_db, sys, args.arch);
                        tui_interface->clear_all_selections();
                        tui_interface->clear_sections();
                        tui_interface->add_sections(std::move(new_sections));
                        tui_interface->refresh_items();
                    }
                })
                .build();

        const ::tui::RunResult result = tui_interface->run();
        if (result == ::tui::RunResult::Cancelled) {
            return 0;
        }

        const auto selected_keys = tui_interface->get_selected_keys();
        std::vector<ocapps::model::Package> selected_pkgs;
        for (const auto& key : selected_keys) {
            if (const auto* pkg = ocapps::repo::find_package(active_repos, key)) {
                selected_pkgs.push_back(*pkg);
            }
        }

        if (selected_pkgs.empty()) {
            std::cout << "No packages selected.\n";
            return 0;
        }

        const auto plan = ocapps::installer::build_install_plan(selected_pkgs, active_repos, state_db, sys,
                                                                args.skip_deps, args.force, {}, args.arch);

        if (!plan.errors.empty()) {
            std::cerr << "Cannot proceed due to compatibility/dependency errors:\n";
            for (const auto& e : plan.errors) {
                std::cerr << "  - " << e << "\n";
            }
            return 1;
        }

        if (plan.requested.empty() && plan.required_deps.empty()) {
            std::cout << "All selected packages are already installed and up to date.\n";
            return 0;
        }

        auto fmt_item = [](const ocapps::model::Package& p) {
            std::string s = p.name + " (" + p.version + ")";
            if (p.requires_sys.arch != ocapps::model::Arch::Any) {
                s += " [" + std::string(ocapps::model::arch_to_string(p.requires_sys.arch)) + "]";
            }
            return s;
        };

        std::vector<std::string> lines;
        lines.push_back("Selected packages:");
        for (const auto& p : plan.requested) {
            lines.push_back("  + " + fmt_item(p));
        }
        if (!plan.required_deps.empty()) {
            lines.push_back("Required dependencies:");
            for (const auto& p : plan.required_deps) {
                lines.push_back("  + " + fmt_item(p));
            }
        }
        if (!plan.optional_deps.empty()) {
            lines.push_back("Optional dependencies:");
            for (const auto& p : plan.optional_deps) {
                lines.push_back("  ? " + fmt_item(p));
            }
        }
        for (const auto& s : plan.skipped_detected) {
            lines.push_back("  = Already present: " + s);
        }
        for (const auto& w : plan.warnings) {
            lines.push_back("  ! " + w);
        }

        std::vector<std::pair<char, std::string>> choices = {{'Y', "Install all"}};
        if (!plan.required_deps.empty()) {
            choices.push_back({'S', "Selected only"});
        }
        if (!plan.optional_deps.empty()) {
            choices.push_back({'O', "Include optional"});
        }
        choices.push_back({'N', "Cancel"});

        const char choice = tui_interface->confirm_dialog("Confirm Installation", lines, choices);
        if (choice == '\0' || choice == 'N' || choice == 'n') {
            std::cout << "Installation cancelled.\n";
            return 0;
        }

        const bool include_deps = (choice != 'S' && choice != 's');
        const bool include_optional = (choice == 'O' || choice == 'o');
        const auto queue = plan.ordered_queue(include_deps, include_optional);

        std::cout << "Selected packages:\n";
        for (const auto& p : plan.requested) {
            std::cout << "  + " << fmt_item(p) << "\n";
        }
        if (include_deps && !plan.required_deps.empty()) {
            std::cout << "Required dependencies:\n";
            for (const auto& p : plan.required_deps) {
                std::cout << "  + " << fmt_item(p) << "\n";
            }
        }
        if (include_optional && !plan.optional_deps.empty()) {
            std::cout << "Optional dependencies:\n";
            for (const auto& p : plan.optional_deps) {
                std::cout << "  + " << fmt_item(p) << "\n";
            }
        }
        std::cout << "\n";

        ocapps::installer::InstallOptions iopts;
        iopts.skip_checksum = args.skip_checksum;
        iopts.silent = true;
        iopts.norestart = args.norestart;
        iopts.force = args.force;
        iopts.insecure = args.insecure;
        iopts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
        iopts.download_dir = ctx.cache_dir / "downloads";
        iopts.on_cpu_warning = [&](std::string_view warn) -> bool {
            const char c = tui_interface->confirm_dialog("CPU Compatibility Warning",
                                                         {std::string(warn), "Install anyway?"},
                                                         {{'Y', "Continue"}, {'N', "Abort"}});
            return c == 'Y' || c == 'y';
        };

        bool reboot_needed = false;
        for (size_t i = 0; i < queue.size(); ++i) {
            const auto& pkg = queue[i];
            std::cout << "[" << (i + 1) << "/" << queue.size() << "] Installing " << pkg.name << " (" << pkg.version
                      << ")...\n";
            const auto res = ocapps::installer::install_package(pkg, state_db, sys, iopts);
            for (const auto& w : res.warnings) {
                std::cerr << "  Warning: " << w << "\n";
            }
            if (!res.ok) {
                std::cerr << "  Error: " << res.error << "\n";
                continue;
            }
            reboot_needed = reboot_needed || res.reboot_required;
            std::cout << "  Done.\n";
        }

        if (reboot_needed) {
            std::cout << "\nA system restart is recommended to finish installation.\n";
        }
        std::cout << "\nFinished. Press Enter to exit...\n";
        std::cin.get();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
}
