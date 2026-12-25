#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include <rebuildtui.hpp>

#include "ocapps/cli/args.hpp"
#include "ocapps/cli/commands.hpp"
#include "ocapps/cli/progress.hpp"
#include "ocapps/core/db.hpp"
#include "ocapps/core/installer.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/search.hpp"
#include "ocapps/core/system.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/tui/views.hpp"
#include "ocapps/tui/watchdog.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include "ocapps/gui/app.hpp"
#include "ocapps/gui/i18n.hpp"
#endif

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

    int run_tui(const ocapps::cli::ParsedArgs& args, const ocapps::model::AppConfig& ctx) {
        ocapps::repo::SyncOptions sync_opts;
        sync_opts.force_update = false;
        sync_opts.insecure = args.insecure;
        sync_opts.ca_override = ctx.app_dir / "curl-ca-bundle.crt";
        sync_opts.base_dir = ctx.app_dir;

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
        iopts.silent = args.silent;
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
        bool had_error = false;
        for (size_t i = 0; i < queue.size(); ++i) {
            const auto& pkg = queue[i];
            std::cout << "[" << (i + 1) << "/" << queue.size() << "] Installing " << fmt_item(pkg) << "...\n";
            ocapps::cli::ConsoleProgress progress;
            iopts.on_progress = [&](ocapps::installer::Stage st, uint64_t done, uint64_t total) {
                progress.on_stage(st, done, total);
            };
            const auto res = ocapps::installer::install_package(pkg, state_db, sys, iopts);
            progress.finish();
            for (const auto& w : res.warnings) {
                std::cerr << "  Warning: " << w << "\n";
            }
            if (!res.ok) {
                std::cerr << "  Error: " << res.error << "\n";
                had_error = true;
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
        return had_error ? 1 : 0;
    }

#ifdef _WIN32
    bool ensure_console_attached(bool force_interactive_console) {
        const HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
        const DWORD out_type = (h_out && h_out != INVALID_HANDLE_VALUE) ? GetFileType(h_out) : FILE_TYPE_UNKNOWN;
        const bool redirected = (out_type == FILE_TYPE_PIPE || out_type == FILE_TYPE_DISK);
        if (redirected && !force_interactive_console) {
            return false;
        }

        bool allocated = false;
        if (GetConsoleWindow() == nullptr) {
            using AttachConsole_t = BOOL(WINAPI*)(DWORD);
            HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
            auto attach_fn = k32 ? reinterpret_cast<AttachConsole_t>(
                                       reinterpret_cast<void*>(GetProcAddress(k32, "AttachConsole")))
                                 : nullptr;
            constexpr DWORD kAttachParent = static_cast<DWORD>(-1);
            if (!attach_fn || !attach_fn(kAttachParent)) {
                if (AllocConsole()) {
                    allocated = true;
                }
            }
        }

        if (force_interactive_console || !redirected) {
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
        const HANDLE h_in = GetStdHandle(STD_INPUT_HANDLE);
        const DWORD in_type = (h_in && h_in != INVALID_HANDLE_VALUE) ? GetFileType(h_in) : FILE_TYPE_UNKNOWN;
        if (force_interactive_console || (in_type != FILE_TYPE_PIPE && in_type != FILE_TYPE_DISK)) {
            HANDLE con_in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr, OPEN_EXISTING, 0, nullptr);
            if (con_in != INVALID_HANDLE_VALUE) {
                SetStdHandle(STD_INPUT_HANDLE, con_in);
            }
            std::FILE* fp = std::freopen("CONIN$", "r", stdin);
            (void)fp;
        }
        std::ios::sync_with_stdio(true);
        std::cout.clear();
        std::cerr.clear();
        std::cin.clear();
        return allocated;
    }
#endif

} // namespace

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    try {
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
            for (auto& s : utf8_args) {
                argv_ptrs.push_back(s.data());
            }
            LocalFree(wargv);
        }

        const ocapps::model::AppConfig ctx = ocapps::utils::initialize_config();
        std::error_code ec;
        fs::current_path(ctx.app_dir, ec);

        const ocapps::cli::ParsedArgs args =
            ocapps::cli::parse(static_cast<int>(argv_ptrs.size()), argv_ptrs.data());

        if (!args.parse_error.empty()) {
            ensure_console_attached(false);
            std::cerr << "Error: " << args.parse_error << "\n";
            ocapps::cli::print_help();
            return 1;
        }

        if (args.cmd == ocapps::cli::Command::NONE && !args.tui) {
            return ocapps::gui::run(hInstance, ctx, args, nCmdShow);
        }

        ensure_console_attached(args.tui);
        if (args.cmd != ocapps::cli::Command::NONE) {
            return ocapps::cli::execute(args, ctx);
        }
        return run_tui(args, ctx);
    } catch (const std::exception& e) {
        MessageBoxW(nullptr, ocapps::gui::i18n::utf8_to_wide(e.what()).c_str(), L"XP-Apps", MB_ICONERROR | MB_OK);
        return 1;
    }
}
#else
int main(int argc, char* argv[]) {
    try {
        const ocapps::model::AppConfig ctx = ocapps::utils::initialize_config();
        std::error_code ec;
        fs::current_path(ctx.app_dir, ec);

        const ocapps::cli::ParsedArgs args = ocapps::cli::parse(argc, argv);
        if (!args.parse_error.empty()) {
            std::cerr << "Error: " << args.parse_error << "\n";
            ocapps::cli::print_help();
            return 1;
        }
        if (args.cmd != ocapps::cli::Command::NONE) {
            return ocapps::cli::execute(args, ctx);
        }
        return run_tui(args, ctx);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
}
#endif
