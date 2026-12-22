#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "ocapps/core/model.hpp"

namespace ocapps::parser {

    std::vector<model::Source> parse_sources_str(std::string_view toml_text, std::string_view source_name = "sources.toml");
    model::RepoIndex parse_index_str(std::string_view toml_text, std::string_view source_name = "index.toml");
    model::Category parse_category_str(const std::string& cat_id, std::string_view toml_text,
                                       std::string_view source_name = "category.toml");
    std::vector<model::InstalledApp> parse_state_db_str(std::string_view toml_text,
                                                        std::string_view source_name = "state.toml");

    std::vector<model::Source> parse_sources_file(const std::filesystem::path& path);
    model::RepoIndex parse_index_file(const std::filesystem::path& path);
    model::Category parse_category_file(const std::string& cat_id, const std::filesystem::path& path);
    std::vector<model::InstalledApp> parse_state_db_file(const std::filesystem::path& path);

    std::string serialize_sources(const std::vector<model::Source>& sources);
    std::string serialize_index(const model::RepoIndex& index);
    std::string serialize_category(const model::Category& category);
    std::string serialize_state_db(const std::vector<model::InstalledApp>& apps);

    void write_file_atomic(const std::filesystem::path& path, std::string_view content);

} // namespace ocapps::parser
