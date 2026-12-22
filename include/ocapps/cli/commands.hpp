#pragma once

#include "ocapps/cli/args.hpp"
#include "ocapps/core/model.hpp"

namespace ocapps::cli {

    int execute(const ParsedArgs& args, const model::AppConfig& ctx);

} // namespace ocapps::cli
