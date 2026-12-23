#pragma once

#include <ui/section.hpp>
#include <vector>
#include "ocapps/core/db.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/system.hpp"

namespace ocapps::tui {

    std::vector<::tui::Section> to_tui_sections(const std::vector<model::Repository>& repos,
                                                const db::StateDB& state_db, const system::SystemInfo& sys,
                                                model::Arch preferred_arch = model::Arch::Any);

} // namespace ocapps::tui
