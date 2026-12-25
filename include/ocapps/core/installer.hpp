#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#include "ocapps/core/db.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/system.hpp"

namespace ocapps::installer {

    using RuntimeDetector = std::function<std::optional<std::string>(const model::Package&)>;

    enum class Stage {
        Downloading,
        Verifying,
        Inspecting,
        Extracting,
        Installing,
        ApplyingOca,
        SavingState,
        Done
    };

    struct InstallPlan {
        std::vector<model::Package> requested;
        std::vector<model::Package> required_deps;
        std::vector<model::Package> optional_deps;
        std::vector<std::string> skipped_detected;
        std::vector<std::string> warnings;
        std::vector<std::string> errors;

        [[nodiscard]] std::vector<model::Package> ordered_queue(bool include_deps, bool include_optional) const;
        [[nodiscard]] std::vector<model::Package> ordered_queue_selected(
            bool include_deps, const std::unordered_set<std::string>& selected_opt_ids) const;
    };

    struct InstallOptions {
        bool skip_checksum = false;
        bool silent = true;
        bool norestart = false;
        bool force = false;
        bool insecure = false;
        std::filesystem::path ca_override;
        std::filesystem::path download_dir;
        const std::atomic<bool>* cancel = nullptr;
        std::function<void(Stage stage, uint64_t done, uint64_t total)> on_progress;
        std::function<bool(std::string_view warning)> on_cpu_warning;
    };

    struct ActionResult {
        bool ok = false;
        bool cancelled = false;
        bool reboot_required = false;
        std::string error;
        std::vector<std::string> warnings;
    };

    InstallPlan build_install_plan(const std::vector<model::Package>& selected_pkgs,
                                   const std::vector<model::Repository>& repos, const db::StateDB& state_db,
                                   const system::SystemInfo& sys, bool skip_deps = false, bool force = false,
                                   RuntimeDetector runtime_detector = {},
                                   model::Arch preferred_arch = model::Arch::Any);

    std::string package_download_filename(const model::Package& pkg);

    ActionResult install_package(const model::Package& pkg, db::StateDB& state_db, const system::SystemInfo& sys,
                                 const InstallOptions& opts);

    ActionResult uninstall_package(const std::string& pkg_id, db::StateDB& state_db);

} // namespace ocapps::installer
