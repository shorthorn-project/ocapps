#pragma once

#include <string>
#include <vector>

#include <rebuildtui.hpp>
#include <ui/section_builder.hpp>

#include "ocapps/core/model.hpp"

namespace ocapps::tui {

    inline std::vector<::tui::Section> to_tui_sections(const std::vector<model::Repository>& repos)
    {
        std::vector<::tui::Section> tui_sections;

        for (const auto& repo : repos)
        {
            for (const auto& cat : repo.categories)
            {
                std::string section_name = cat.name + " [" + repo.name + "]";
                ::tui::SectionBuilder builder(section_name);

                if (!cat.updated_at.empty())
                    builder.description("Author: " + repo.author + " | Updated: " + cat.updated_at);
                else
                    builder.description("Author: " + repo.author);

                for (const auto& app : cat.apps)
                {
                    ::tui::SelectableItem item(app.name, app.description);
                    item.set_user_data<model::Application>(app);
                    item.selected = false;
                    builder.add_item(item);
                }

                tui_sections.push_back(builder.build());
            }
        }

        return tui_sections;
    }

} // namespace ocapps::tui
