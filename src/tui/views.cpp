#include "ocapps/tui/views.hpp"

#include <ui/section_builder.hpp>

namespace ocapps::tui {

    std::vector<::tui::Section> to_tui_sections(const std::vector<model::Repository>& repos,
                                                const db::StateDB& state_db, const system::SystemInfo& sys,
                                                model::Arch preferred_arch) {
        std::vector<::tui::Section> tui_sections;

        for (const auto& repo : repos) {
            for (const auto& cat : repo.categories) {
                const std::string section_name = cat.name + " [" + repo.name + "]";
                ::tui::SectionBuilder builder(section_name);

                if (!cat.updated_at.empty()) {
                    builder.description("Author: " + repo.author + " | Updated: " + cat.updated_at);
                } else {
                    builder.description("Author: " + repo.author);
                }

                for (const auto& pkg : cat.packages) {
                    const auto resolved = system::resolve_package(pkg, sys, preferred_arch);
                    const auto compat = system::check_compatibility(pkg, sys, preferred_arch);
                    const model::Package& eff = resolved.effective;

                    std::string label = eff.name;
                    if (!eff.version.empty()) {
                        label += " v" + eff.version;
                    }
                    if (pkg.has_arch_variants() && resolved.available && resolved.selected_arch != model::Arch::Any) {
                        label += " [" + std::string(model::arch_to_string(resolved.selected_arch)) + "]";
                    }
                    if (state_db.is_installed(pkg.id)) {
                        label += " [installed]";
                    }
                    if (!compat.compatible && !compat.reasons.empty()) {
                        label += " [! incompat]";
                    }

                    std::string desc = eff.description;
                    if (resolved.fallback_used && !resolved.reason.empty()) {
                        if (!desc.empty()) desc += " | ";
                        desc += "Arch: " + std::string(model::arch_to_string(resolved.selected_arch)) + " (" +
                            resolved.reason + ")";
                    }
                    if (!eff.oca.spoof.empty()) {
                        if (!desc.empty()) desc += " | ";
                        desc += "OCA: " + eff.oca.spoof;
                        if (eff.oca.wined3d) desc += " + WineD3D";
                    }
                    if (!compat.compatible && !compat.reasons.empty()) {
                        if (!desc.empty()) desc += "\n";
                        desc += "! ";
                        for (size_t i = 0; i < compat.reasons.size(); ++i) {
                            if (i > 0) desc += "; ";
                            desc += compat.reasons[i];
                        }
                    }

                    ::tui::SelectableItem item(std::move(label), std::move(desc));
                    item.key = repo.id + "/" + pkg.id;
                    item.selected = false;
                    builder.add_item(item);
                }

                tui_sections.push_back(builder.build());
            }
        }

        return tui_sections;
    }

} // namespace ocapps::tui
