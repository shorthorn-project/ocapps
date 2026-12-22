#include "ocapps/tui/views.hpp"

#include <ui/section_builder.hpp>

namespace ocapps::tui {

    std::vector<::tui::Section> to_tui_sections(const std::vector<model::Repository>& repos,
                                                const db::StateDB& state_db, const system::SystemInfo& sys) {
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
                    std::string label = pkg.name;
                    if (!pkg.version.empty()) {
                        label += " v" + pkg.version;
                    }
                    if (state_db.is_installed(pkg.id)) {
                        label += " [installed]";
                    }
                    const auto compat = system::check_compatibility(pkg, sys);
                    if (!compat.compatible && !compat.reasons.empty()) {
                        label += " [! incompat]";
                    }

                    std::string desc = pkg.description;
                    if (!pkg.oca.spoof.empty()) {
                        if (!desc.empty()) desc += " | ";
                        desc += "OCA: " + pkg.oca.spoof;
                        if (pkg.oca.wined3d) desc += " + WineD3D";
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
                    item.key = pkg.id;
                    item.selected = false;
                    builder.add_item(item);
                }

                tui_sections.push_back(builder.build());
            }
        }

        return tui_sections;
    }

} // namespace ocapps::tui
