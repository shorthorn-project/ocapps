#pragma once

#ifdef _WIN32
#include <windows.h>
#include <filesystem>

namespace ocapps::repo_gui {

    int run(HINSTANCE instance, int show_cmd, const std::filesystem::path& initial_repo = {});

} // namespace ocapps::repo_gui
#endif
