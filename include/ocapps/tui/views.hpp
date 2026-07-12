#pragma once

#include <rebuildtui.hpp>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::tui {

    std::vector<::tui::Section> to_tui_sections(const std::vector<model::Repository>& repos);

}
