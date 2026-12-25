#include "ocapps/core/installer.hpp"

#include <algorithm>
#include <cctype>
#include <iostream>
#include <stdexcept>
#include <unordered_set>
#include "ocapps/core/inspect.hpp"
#include "ocapps/core/net.hpp"
#include "ocapps/core/oca.hpp"
#include "ocapps/core/pe.hpp"
#include "ocapps/core/repo.hpp"
#include "ocapps/core/utils.hpp"
#include "ocapps/core/version.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace ocapps::installer {

    namespace {

        bool is_safe_uninstall_dir(const std::filesystem::path& raw_dir) {
            if (raw_dir.empty()) return false;
            std::error_code ec;
            std::filesystem::path p = std::filesystem::weakly_canonical(raw_dir, ec);
            if (ec || p.empty()) p = raw_dir.lexically_normal();

            const std::filesystem::path rel = p.relative_path();
            int depth = 0;
            for (const auto& part : rel) {
                if (!part.empty() && part != "." && part != "/" && part != "\\") {
                    ++depth;
                }
            }
            if (depth < 2) return false;

            const std::string low = utils::lower_copy(p.string());
            auto is_protected = [&](const char* env_expr) {
                const std::string exp = utils::lower_copy(utils::expand_env_vars(env_expr));
                return !exp.empty() && exp.find('%') == std::string::npos && (low == exp || low == exp + "\\");
            };
            if (is_protected("%SystemRoot%") || is_protected("%ProgramFiles%") || is_protected("%ProgramFiles(x86)%") ||
                is_protected("%USERPROFILE%") || is_protected("%APPDATA%") || is_protected("%LOCALAPPDATA%")) {
                return false;
            }
            return true;
        }

        bool is_pkg_satisfied(const model::Package& pkg, std::string_view constraint, const db::StateDB& state_db,
                              const RuntimeDetector& detector, std::string& detected_source) {
            if (state_db.is_installed(pkg.id)) {
                const std::string ver = state_db.get_version(pkg.id);
                if (version::satisfies(ver, constraint)) {
                    detected_source = "StateDB (" + ver + ")";
                    return true;
                }
            }
            if (detector) {
                if (auto det = detector(pkg)) {
                    if (constraint.empty() || version::satisfies(*det, constraint) || *det == "detected") {
                        detected_source = "host runtime (" + *det + ")";
                        return true;
                    }
                }
            }
            return false;
        }

        void check_pkg_compat(const model::Package& pkg, const system::SystemInfo& sys, bool force, InstallPlan& plan) {
            const auto compat = system::check_compatibility(pkg, sys);
            if (!compat.compatible) {
                for (const auto& reason : compat.reasons) {
                    const std::string msg = pkg.id + ": " + reason;
                    if (force) {
                        plan.warnings.push_back("[forced] " + msg);
                    } else {
                        plan.errors.push_back(msg);
                    }
                }
            }
        }

        model::Arch dep_arch_for(const model::Package& dep_pkg, model::Arch parent_arch) {
            if (parent_arch == model::Arch::X86 && dep_pkg.arch_x86) return model::Arch::X86;
            if (parent_arch == model::Arch::X64 && dep_pkg.arch_x64) return model::Arch::X64;
            return model::Arch::Any;
        }

        void resolve_dfs(const model::Package& raw_pkg, bool is_root, model::Arch preferred_arch,
                         const std::vector<model::Repository>& repos, const db::StateDB& state_db,
                         const system::SystemInfo& sys, bool skip_deps, bool force, const RuntimeDetector& detector,
                         std::unordered_set<std::string>& visited, std::unordered_set<std::string>& visiting,
                         std::unordered_set<std::string>& opt_seen, InstallPlan& plan) {
            if (visiting.count(raw_pkg.id)) {
                throw std::runtime_error("Circular dependency detected: " + raw_pkg.id);
            }
            if (visited.count(raw_pkg.id)) {
                return;
            }

            visiting.insert(raw_pkg.id);

            const auto resolved = system::resolve_package(raw_pkg, sys, preferred_arch);
            if (!resolved.available) {
                plan.errors.push_back(raw_pkg.id + ": " + resolved.reason);
                visiting.erase(raw_pkg.id);
                visited.insert(raw_pkg.id);
                return;
            }
            if (resolved.fallback_used) {
                plan.warnings.push_back(raw_pkg.id + ": using " +
                                        std::string(model::arch_to_string(resolved.selected_arch)) + " (" +
                                        resolved.reason + ")");
            }

            const model::Package& pkg = resolved.effective;
            check_pkg_compat(pkg, sys, force, plan);

            if (!skip_deps) {
                for (const auto& dep : pkg.deps) {
                    const model::Package* dep_pkg = repo::find_package(repos, dep.id);
                    if (!dep_pkg) {
                        plan.errors.push_back(pkg.id + ": missing required dependency '" + dep.id + "'");
                        continue;
                    }
                    const model::Arch dep_arch = dep_arch_for(*dep_pkg, resolved.selected_arch);
                    const auto dep_resolved = system::resolve_package(*dep_pkg, sys, dep_arch);
                    std::string det_src;
                    if (dep_resolved.available &&
                        is_pkg_satisfied(dep_resolved.effective, dep.constraint, state_db, detector, det_src)) {
                        plan.skipped_detected.push_back(dep.id + " (" + det_src + ")");
                        continue;
                    }
                    resolve_dfs(*dep_pkg, false, dep_arch, repos, state_db, sys, skip_deps, force, detector, visited,
                                visiting, opt_seen, plan);
                }

                for (const auto& opt : pkg.optional_deps) {
                    if (opt_seen.count(opt.id) || visited.count(opt.id)) {
                        continue;
                    }
                    const model::Package* opt_pkg = repo::find_package(repos, opt.id);
                    if (!opt_pkg) {
                        plan.warnings.push_back(pkg.id + ": optional dependency '" + opt.id + "' not found in repos");
                        continue;
                    }
                    const model::Arch opt_arch = dep_arch_for(*opt_pkg, resolved.selected_arch);
                    const auto opt_resolved = system::resolve_package(*opt_pkg, sys, opt_arch);
                    if (!opt_resolved.available) {
                        plan.warnings.push_back(pkg.id + ": optional dependency '" + opt.id + "' skipped (" +
                                                opt_resolved.reason + ")");
                        continue;
                    }
                    std::string det_src;
                    if (is_pkg_satisfied(opt_resolved.effective, opt.constraint, state_db, detector, det_src)) {
                        plan.skipped_detected.push_back(opt.id + " (" + det_src + ")");
                        continue;
                    }
                    if (!opt.constraint.empty() && !opt_resolved.effective.version.empty() &&
                        !version::satisfies(opt_resolved.effective.version, opt.constraint)) {
                        plan.warnings.push_back(pkg.id + ": optional dependency '" + opt.id + "' version " +
                                                opt_resolved.effective.version + " does not satisfy " + opt.constraint);
                        continue;
                    }
                    opt_seen.insert(opt.id);
                    plan.optional_deps.push_back(opt_resolved.effective);
                }
            }

            visiting.erase(pkg.id);
            visited.insert(pkg.id);

            std::string det_src;
            const std::string ver_constraint = pkg.version.empty() ? std::string{} : (">= " + pkg.version);
            if (!is_root) {
                plan.required_deps.push_back(pkg);
            } else if (!is_pkg_satisfied(pkg, ver_constraint, state_db, detector, det_src) || force) {
                plan.requested.push_back(pkg);
            } else {
                plan.skipped_detected.push_back(pkg.id + " (" + det_src + ")");
            }
        }

#ifdef _WIN32
        std::wstring utf8_to_wide(std::string_view s) {
            if (s.empty()) return {};
            int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            if (len <= 0) return {};
            std::wstring w(static_cast<size_t>(len), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), len);
            return w;
        }

        bool run_win_command(const std::string& cmdline, DWORD& exit_code, std::string& err_out) {
            std::wstring wcmd = utf8_to_wide(cmdline);
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                err_out = "CreateProcessW failed (error " + std::to_string(GetLastError()) + ")";
                return false;
            }
            WaitForSingleObject(pi.hProcess, INFINITE);
            exit_code = 1;
            GetExitCodeProcess(pi.hProcess, &exit_code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return true;
        }
#endif

        std::vector<std::string> discover_exe_targets(const model::Package& pkg,
                                                      const std::filesystem::path& install_dir) {
            std::vector<std::string> targets;
            for (const auto& t : pkg.oca.targets) {
                targets.push_back(utils::expand_env_vars(t));
            }
            if (!targets.empty() || install_dir.empty()) {
                return targets;
            }
            std::error_code ec;
            if (!std::filesystem::exists(install_dir, ec) || !std::filesystem::is_directory(install_dir, ec)) {
                return targets;
            }
            for (auto it = std::filesystem::recursive_directory_iterator(
                     install_dir, std::filesystem::directory_options::skip_permission_denied, ec);
                 !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                std::error_code item_ec;
                if (!it->is_regular_file(item_ec) || item_ec) continue;
                if (utils::equals_ci(it->path().extension().string(), ".exe")) {
                    targets.push_back(it->path().string());
                }
            }
            return targets;
        }

    } // namespace

    std::string package_download_filename(const model::Package& pkg) {
        std::string safe_id = utils::is_safe_id(pkg.id) ? pkg.id : std::string("package");
        std::string ext;
        if (pkg.type == model::PackageType::Zip) ext = ".zip";
        else if (pkg.type == model::PackageType::Msi) ext = ".msi";
        else if (pkg.type == model::PackageType::Exe) ext = ".exe";
        else {
            std::string_view url = pkg.url;
            if (size_t q = url.find_first_of("?#"); q != std::string_view::npos) url = url.substr(0, q);
            if (size_t slash = url.find_last_of("/\\"); slash != std::string_view::npos) url = url.substr(slash + 1);
            if (size_t dot = url.rfind('.'); dot != std::string_view::npos && url.size() - dot <= 5) {
                std::string_view cand = url.substr(dot);
                bool ok_ext = cand.size() >= 2;
                for (size_t i = 1; i < cand.size() && ok_ext; ++i) {
                    if (!std::isalnum(static_cast<unsigned char>(cand[i]))) ok_ext = false;
                }
                if (ok_ext) ext = std::string(cand);
            }
        }
        if (ext.empty()) ext = ".bin";
        return safe_id + ext;
    }

    std::vector<model::Package> InstallPlan::ordered_queue(bool include_deps, bool include_optional) const {
        std::vector<model::Package> q;
        std::unordered_set<std::string> seen;
        auto push_unique = [&](const std::vector<model::Package>& src) {
            for (const auto& p : src) {
                if (seen.insert(p.id).second) {
                    q.push_back(p);
                }
            }
        };
        if (include_deps) push_unique(required_deps);
        if (include_optional) push_unique(optional_deps);
        push_unique(requested);
        return q;
    }

    std::vector<model::Package> InstallPlan::ordered_queue_selected(
        bool include_deps, const std::unordered_set<std::string>& selected_opt_ids) const {
        std::vector<model::Package> q;
        std::unordered_set<std::string> seen;
        auto push_unique = [&](const std::vector<model::Package>& src) {
            for (const auto& p : src) {
                if (seen.insert(p.id).second) {
                    q.push_back(p);
                }
            }
        };
        if (include_deps) push_unique(required_deps);
        for (const auto& p : optional_deps) {
            if (selected_opt_ids.count(p.id) && seen.insert(p.id).second) {
                q.push_back(p);
            }
        }
        push_unique(requested);
        return q;
    }

    InstallPlan build_install_plan(const std::vector<model::Package>& selected_pkgs,
                                   const std::vector<model::Repository>& repos, const db::StateDB& state_db,
                                   const system::SystemInfo& sys, bool skip_deps, bool force,
                                   RuntimeDetector runtime_detector, model::Arch preferred_arch) {
        if (!runtime_detector) {
            runtime_detector = system::detect_runtime_installed;
        }

        InstallPlan plan;
        std::unordered_set<std::string> visited;
        std::unordered_set<std::string> visiting;
        std::unordered_set<std::string> opt_seen;

        for (const auto& pkg : selected_pkgs) {
            resolve_dfs(pkg, true, preferred_arch, repos, state_db, sys, skip_deps, force, runtime_detector, visited,
                        visiting, opt_seen, plan);
        }
        return plan;
    }

    ActionResult install_package(const model::Package& raw_pkg, db::StateDB& state_db, const system::SystemInfo& sys,
                                 const InstallOptions& opts) {
        ActionResult res;
        model::Package resolved_storage;
        const model::Package* pkg_ptr = &raw_pkg;
        if (raw_pkg.has_arch_variants()) {
            const auto resolved = system::resolve_package(raw_pkg, sys);
            if (!resolved.available) {
                res.error = raw_pkg.id + ": " + resolved.reason;
                return res;
            }
            resolved_storage = resolved.effective;
            pkg_ptr = &resolved_storage;
        }
        const model::Package& pkg = *pkg_ptr;
        const std::filesystem::path dl_dir =
            opts.download_dir.empty() ? std::filesystem::temp_directory_path() : opts.download_dir;
        std::error_code ec;
        std::filesystem::create_directories(dl_dir, ec);

        auto is_cancelled = [&]() { return opts.cancel && opts.cancel->load(std::memory_order_relaxed); };
        auto report = [&](Stage s, uint64_t done = 0, uint64_t total = 0) {
            if (opts.on_progress) opts.on_progress(s, done, total);
        };

        if (is_cancelled()) {
            res.cancelled = true;
            res.error = "Cancelled";
            return res;
        }

        if (!utils::is_safe_id(pkg.id)) {
            res.error = "Unsafe package id: '" + pkg.id + "'";
            return res;
        }
        const std::filesystem::path payload = dl_dir / package_download_filename(pkg);
        bool sha_verified = false;

        if (utils::is_http_url(pkg.url)) {
            const bool cached_ok = !opts.skip_checksum && !pkg.sha256.empty() && std::filesystem::exists(payload, ec) &&
                utils::equals_ci(net::sha256_file(payload), pkg.sha256);
            if (cached_ok) {
                sha_verified = true;
            } else {
                report(Stage::Downloading, 0, 0);
                net::DownloadOptions dl_opts;
                dl_opts.insecure = opts.insecure;
                dl_opts.resume = true;
                dl_opts.ca_override = opts.ca_override;
                dl_opts.cancel = opts.cancel;
                if (opts.on_progress) {
                    dl_opts.on_progress = [&](uint64_t done, uint64_t total) {
                        opts.on_progress(Stage::Downloading, done, total);
                    };
                }
                const auto dl = net::download_file(pkg.url, payload, dl_opts);
                if (!dl.ok) {
                    res.cancelled = dl.cancelled;
                    res.error = dl.cancelled ? "Cancelled" : ("Download failed for " + pkg.id + ": " + dl.error);
                    return res;
                }
            }
        } else if (!pkg.url.empty() && std::filesystem::exists(pkg.url, ec)) {
            std::filesystem::copy_file(pkg.url, payload, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                res.error = "Failed copying local payload: " + ec.message();
                return res;
            }
        } else {
            res.error = "Invalid or missing package URL: " + pkg.url;
            return res;
        }

        if (is_cancelled()) {
            res.cancelled = true;
            res.error = "Cancelled";
            return res;
        }

        if (!sha_verified && !opts.skip_checksum && !pkg.sha256.empty()) {
            report(Stage::Verifying);
            const std::string actual = net::sha256_file(payload);
            if (!utils::equals_ci(actual, pkg.sha256)) {
                std::filesystem::remove(payload, ec);
                std::filesystem::remove(payload.string() + ".part", ec);
                res.error = "SHA-256 mismatch for " + pkg.id + " (expected " + pkg.sha256 + ", got " + actual + ")";
                return res;
            }
        }

        report(Stage::Inspecting);
        pe::InstallerType inst_type = pe::InstallerType::UNKNOWN;
        if (pkg.type == model::PackageType::Zip) inst_type = pe::InstallerType::ZIP;
        else if (pkg.type == model::PackageType::Msi) inst_type = pe::InstallerType::MSI;
        else inst_type = pe::detect(payload);

        if (pkg.requires_sys.min_cpu == model::CpuLevel::Auto &&
            (inst_type == pe::InstallerType::ZIP || inst_type == pe::InstallerType::UNKNOWN)) {
            const auto rep = (inst_type == pe::InstallerType::ZIP) ? inspect::inspect_zip(payload)
                                                                   : inspect::inspect_pe(payload, inst_type);
            if (rep.valid_pe && static_cast<int>(rep.mandatory_cpu) > static_cast<int>(sys.cpu_level)) {
                const std::string warn = pkg.id + ": binary appears to require CPU " +
                    std::string(model::cpu_to_display_string(rep.mandatory_cpu)) + " (host has " +
                    std::string(model::cpu_to_display_string(sys.cpu_level)) + ")";
                res.warnings.push_back(warn);
                if (opts.on_cpu_warning && !opts.force && !opts.on_cpu_warning(warn)) {
                    res.cancelled = true;
                    res.error = "Aborted due to CPU ISA warning";
                    return res;
                }
            }
        }

        if (is_cancelled()) {
            res.cancelled = true;
            res.error = "Cancelled";
            return res;
        }

        const auto uninstall_before = oca::snapshot_uninstall_keys();

        std::string spoof_err;
        oca::ScopedInstallerSpoof temp_spoof(payload.string(), pkg.oca.installer_spoof, &spoof_err);
        if (!pkg.oca.installer_spoof.empty() && !temp_spoof.active() && !spoof_err.empty()) {
            res.warnings.push_back("Could not set temporary installer_spoof: " + spoof_err);
        }

        std::filesystem::path install_dir;
        if (!pkg.install_dir.empty()) {
            install_dir = utils::expand_env_vars(pkg.install_dir);
        }
        std::string uninstall_cmd;

        if (inst_type == pe::InstallerType::ZIP) {
            report(Stage::Extracting);
            if (install_dir.empty()) {
#ifdef _WIN32
                install_dir = utils::expand_env_vars("%ProgramFiles%\\" + pkg.id);
#else
                install_dir = dl_dir / "installed" / pkg.id;
#endif
            }
            std::string zip_err;
            if (!pe::extract_zip(payload, install_dir, nullptr, &zip_err)) {
                res.error = zip_err;
                return res;
            }
        } else {
            report(Stage::Installing);
#ifdef _WIN32
            const std::string args = opts.silent ? pe::get_silent_args(inst_type, pkg.options) : pkg.options;
            std::string cmd;
            if (inst_type == pe::InstallerType::MSI) {
                cmd = "msiexec.exe /i \"" + payload.string() + "\"";
                if (!args.empty()) cmd += " " + args;
                uninstall_cmd = "msiexec.exe /x \"" + payload.string() + "\" /qn /norestart";
            } else {
                cmd = "\"" + payload.string() + "\"";
                if (!args.empty()) cmd += " " + args;
            }
            DWORD exit_code = 0;
            std::string proc_err;
            if (!run_win_command(cmd, exit_code, proc_err)) {
                res.error = proc_err;
                return res;
            }
            // 3010 = ERROR_SUCCESS_REBOOT_REQUIRED
            if (exit_code != 0 && exit_code != 3010) {
                res.error = "Installer exited with code " + std::to_string(exit_code);
                return res;
            }
            if (exit_code == 3010 && !opts.norestart) {
                res.reboot_required = true;
            }
#else
            res.error = "Executing Windows EXE/MSI installers is only supported on Windows (portable ZIP works on all platforms)";
            return res;
#endif
        }

        if (pkg.reboot && !opts.norestart) {
            res.reboot_required = true;
        }

        if (auto added = oca::diff_uninstall_keys(uninstall_before, oca::snapshot_uninstall_keys())) {
            if (install_dir.empty() && !added->install_location.empty()) {
                install_dir = added->install_location;
            }
            if (!added->uninstall_string.empty()) {
                uninstall_cmd = added->uninstall_string;
            }
        }

        const auto targets = discover_exe_targets(pkg, install_dir);
        if (pkg.requires_sys.min_cpu == model::CpuLevel::Auto &&
            (inst_type == pe::InstallerType::INNO || inst_type == pe::InstallerType::NSIS ||
             inst_type == pe::InstallerType::MSI)) {
            for (const auto& t : targets) {
                const auto rep = inspect::inspect_pe(t);
                if (rep.valid_pe && static_cast<int>(rep.mandatory_cpu) > static_cast<int>(sys.cpu_level)) {
                    res.warnings.push_back(t + ": requires CPU " +
                                           std::string(model::cpu_to_display_string(rep.mandatory_cpu)) + " (host has " +
                                           std::string(model::cpu_to_display_string(sys.cpu_level)) + ")");
                }
            }
        }

        model::InstalledApp record;
        record.id = pkg.id;
        record.repo_id = pkg.repo_id;
        record.version = pkg.version;
        if (pkg.requires_sys.arch != model::Arch::Any) {
            record.arch = std::string(model::arch_to_string(pkg.requires_sys.arch));
        }
        record.install_dir = install_dir.string();
        record.uninstall_cmd = uninstall_cmd;

        if (!targets.empty() && (!pkg.oca.spoof.empty() || !pkg.oca.layers.empty() || pkg.oca.wined3d)) {
            report(Stage::ApplyingOca);
        }
        std::unordered_set<std::string> wined3d_dirs_done;
        for (const auto& target : targets) {
            if (!pkg.oca.spoof.empty()) {
                std::string oca_err;
                if (oca::set_compat_version(target, pkg.oca.spoof, &oca_err)) {
                    record.oca_targets.push_back(target);
                } else {
                    res.warnings.push_back("OCA spoof skipped for " + target + ": " + oca_err);
                }
            }
            if (!pkg.oca.layers.empty()) {
                std::string layer_err;
                if (oca::set_compat_layers(target, pkg.oca.layers, &layer_err)) {
                    record.layer_targets.push_back(target);
                } else {
                    res.warnings.push_back("AppCompat layers skipped for " + target + ": " + layer_err);
                }
            }
            if (pkg.oca.wined3d) {
                const auto dir = std::filesystem::path(target).parent_path();
                if (!dir.empty() && wined3d_dirs_done.insert(dir.string()).second) {
                    std::string wd_err;
                    auto copied = oca::install_wined3d(dir, {}, &wd_err);
                    if (copied.empty() && !wd_err.empty()) {
                        res.warnings.push_back("WineD3D skipped for " + dir.string() + ": " + wd_err);
                    } else {
                        record.wined3d_files.insert(record.wined3d_files.end(),
                                                    std::make_move_iterator(copied.begin()),
                                                    std::make_move_iterator(copied.end()));
                    }
                }
            }
        }

        report(Stage::SavingState);
        state_db.register_install(std::move(record));
        report(Stage::Done);
        res.ok = true;
        return res;
    }

    ActionResult uninstall_package(const std::string& pkg_id, db::StateDB& state_db) {
        ActionResult res;
        const auto app = state_db.get(pkg_id);
        if (!app) {
            res.error = "Package '" + pkg_id + "' is not installed";
            return res;
        }

        for (const auto& target : app->oca_targets) {
            oca::clear_compat_version(target);
        }
        for (const auto& target : app->layer_targets) {
            oca::clear_compat_layers(target);
        }
        oca::remove_wined3d(app->wined3d_files);

        if (!app->uninstall_cmd.empty()) {
#ifdef _WIN32
            DWORD exit_code = 0;
            std::string proc_err;
            if (!run_win_command(app->uninstall_cmd, exit_code, proc_err)) {
                res.warnings.push_back("Uninstaller failed to launch: " + proc_err);
            } else if (exit_code != 0 && exit_code != 3010) {
                res.warnings.push_back("Uninstaller exited with code " + std::to_string(exit_code));
            }
#else
            res.warnings.push_back("Skipped Windows uninstall_cmd on non-Windows host");
#endif
        } else if (!app->install_dir.empty()) {
            const std::filesystem::path dir_path(utils::expand_env_vars(app->install_dir));
            std::error_code ec;
            if (!is_safe_uninstall_dir(dir_path)) {
                res.warnings.push_back("Refused to remove unsafe install_dir: " + dir_path.string());
            } else if (std::filesystem::exists(dir_path, ec)) {
                std::filesystem::remove_all(dir_path, ec);
                if (ec) {
                    res.warnings.push_back("Could not fully remove " + dir_path.string() + ": " + ec.message());
                }
            }
        }

        state_db.unregister_install(pkg_id);
        res.ok = true;
        return res;
    }

} // namespace ocapps::installer
