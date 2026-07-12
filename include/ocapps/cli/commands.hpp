#pragma once

#include <memory>
#include "args.hpp"
#include "ocapps/core/model.hpp"

namespace ocapps::cli {

    class ICommand
    {
    public:
        virtual ~ICommand() = default;
        virtual int execute(const ParsedArgs& args, const model::AppConfig& ctx) = 0;
    };

    std::unique_ptr<ICommand> make_command(Command cmd);

    int execute(const ParsedArgs& args, const model::AppConfig& ctx);

} // namespace ocapps::cli
