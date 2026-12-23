#pragma once

#ifdef _WIN32
#include <windows.h>
#include "ocapps/cli/args.hpp"
#include "ocapps/core/model.hpp"

namespace ocapps::gui {

    int run(HINSTANCE instance, const model::AppConfig& ctx, const cli::ParsedArgs& args, int show_cmd);

} // namespace ocapps::gui
#endif
