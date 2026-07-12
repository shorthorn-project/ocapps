#pragma once

#include <fmt/format.h>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ocapps::model {

    struct Dependency
    {
        std::string id;
        std::string name;
        std::string version;
        std::string url;
        std::string checksum;
        std::string options;
    };

    struct Application
    {
        std::string id;
        std::string repo_id;
        std::string name;
        std::string version;
        std::string description;
        bool reboot = false;
        std::string url;
        std::string checksum;
        std::string options;
        std::vector<Dependency> dependencies;
    };

    struct Category
    {
        std::string id;
        std::string name;
        std::string updated_at;
        std::vector<Application> apps;
    };

    struct Repository
    {
        std::string id;
        std::string name;
        std::string author;
        std::string updated_at;
        std::vector<Category> categories;

        inline Category& operator[](const std::string& category_id)
        {
            for (auto& cat : categories)
                if (cat.id == category_id)
                    return cat;

            Category new_cat = {.id = category_id};
            categories.push_back(new_cat);
            return categories.back();
        };

        inline const Category& at(const std::string& category_id) const
        {
            for (const auto& cat : categories)
                if (cat.id == category_id)
                    return cat;

            throw std::out_of_range(fmt::format("Category not found {}", category_id));
        };
    };

    struct MainRepo
    {
        std::string name;
        std::string author;
        std::string updated_at;
        std::vector<std::pair<std::string, std::string>> categories;
    };

    struct AppConfig
    {
        std::filesystem::path app_dir;
        std::filesystem::path config_path;
        std::filesystem::path cache_dir;
        std::filesystem::path db_path;
    };
} // namespace ocapps::model
