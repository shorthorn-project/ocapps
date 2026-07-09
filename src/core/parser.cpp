#include "ocapps/core/parser.hpp"
#include <iostream>
#include <map>
#include <sstream>
#include <unordered_map>

namespace ocapps::parser {

    namespace {
        using IniData = std::map<std::string, std::map<std::string, std::string>>;

        std::string trim(const std::string& str)
        {
            if (str.empty())
                return "";

            auto first = str.find_first_not_of(" \t\r\n");

            if (first == std::string::npos)
                return "";

            auto last = str.find_last_not_of(" \t\r\n");
            return str.substr(first, (last - first + 1));
        }

        std::string unquote(const std::string& str)
        {
            std::string s = trim(str);

            if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
                return s.substr(1, s.size() - 2);

            return s;
        }

        std::string strip_comments(const std::string& line)
        {
            bool in_quotes = false;
            for (size_t i = 0; i < line.size(); ++i)
            {
                if (line[i] == '"')
                    in_quotes = !in_quotes;

                if (!in_quotes && (line[i] == '#' || line[i] == ';'))
                    return line.substr(0, i);
            }
            return line;
        }

        std::vector<std::string> split(const std::string& s, char delim)
        {
            std::vector<std::string> elems;
            std::stringstream ss(s);
            std::string item;

            while (std::getline(ss, item, delim))
                if (!item.empty())
                    elems.push_back(item);

            return elems;
        }

        IniData parse_to_ini(std::istream& is)
        {
            IniData data;
            std::string current_section;
            std::string line;

            size_t line_counter = 0;
            while (std::getline(is, line))
            {
                line_counter++;
                std::string original = line;
                line = strip_comments(line);
                std::string trimmed = trim(line);

                if (trimmed.empty())
                    continue;

                if (trimmed.front() == '[' && trimmed.back() == ']')
                {
                    current_section = trimmed.substr(1, trimmed.size() - 2);
                    data[current_section];
                }
                else
                {
                    size_t eq_pos = trimmed.find('=');
                    if (eq_pos != std::string::npos)
                    {
                        std::string key = unquote(trimmed.substr(0, eq_pos));
                        std::string val = unquote(trimmed.substr(eq_pos + 1));

                        if (!current_section.empty())
                            data[current_section][key] = val;
                    }
                }
            }
            return data;
        }
    } // namespace

    model::MainRepo parse_index(std::istream& is)
    {
        auto data = parse_to_ini(is);
        model::MainRepo index;

        auto info_it = data.find("info");
        if (info_it != data.end())
        {
            const auto& fields = info_it->second;
            if (auto it = fields.find("name"); it != fields.end())
                index.name = it->second;
            if (auto it = fields.find("author"); it != fields.end())
                index.author = it->second;
            if (auto it = fields.find("updated_at"); it != fields.end())
                index.updated_at = it->second;
        }

        auto cats_it = data.find("categories");

        if (cats_it != data.end())
            for (const auto& [id, path] : cats_it->second)
                index.categories.push_back({id, path});

        return index;
    }

    model::Category parse_category(const std::string& cat_id, std::istream& is)
    {
        auto data = parse_to_ini(is);
        model::Category cat;
        cat.id = cat_id;

        auto info_it = data.find("info");
        if (info_it != data.end())
        {
            const auto& fields = info_it->second;

            if (auto it = fields.find("name"); it != fields.end())
                cat.name = it->second;

            if (auto it = fields.find("updated_at"); it != fields.end())
                cat.updated_at = it->second;
        }

        std::vector<std::string> app_order;
        std::unordered_map<std::string, model::Application> temp_apps;

        for (const auto& [section, fields] : data)
        {
            if (section == "info")
                continue;

            auto parts = split(section, '.');

            if (parts.size() == 3 && parts[1] == "dependencies")
                continue;

            model::Application app;
            app.id = section;

            if (auto it = fields.find("name"); it != fields.end())
                app.name = it->second;

            if (auto it = fields.find("version"); it != fields.end())
                app.version = it->second;

            if (auto it = fields.find("description"); it != fields.end())
                app.description = it->second;

            if (auto it = fields.find("url"); it != fields.end())
                app.url = it->second;

            if (auto it = fields.find("checksum"); it != fields.end())
                app.checksum = it->second;

            if (auto it = fields.find("options"); it != fields.end())
                app.options = it->second;

            if (auto it = fields.find("reboot"); it != fields.end())
                app.reboot = (it->second == "true" || it->second == "1");

            temp_apps[section] = app;
            app_order.push_back(section);
        }

        for (const auto& [section, fields] : data)
        {
            auto parts = split(section, '.');
            if (parts.size() == 3 && parts[1] == "dependencies")
            {
                std::string parent_id = parts[0];
                std::string dep_id = parts[2];

                auto app_it = temp_apps.find(parent_id);
                if (app_it != temp_apps.end())
                {
                    model::Dependency dep;
                    dep.id = dep_id;

                    if (auto it = fields.find("name"); it != fields.end())
                        dep.name = it->second;

                    if (auto it = fields.find("version"); it != fields.end())
                        dep.version = it->second;

                    if (auto it = fields.find("url"); it != fields.end())
                        dep.url = it->second;

                    if (auto it = fields.find("checksum"); it != fields.end())
                        dep.checksum = it->second;

                    if (auto it = fields.find("options"); it != fields.end())
                        dep.options = it->second;

                    app_it->second.dependencies.push_back(std::move(dep));
                }
            }
        }

        for (const auto& id : app_order)
            cat.apps.push_back(temp_apps[id]);

        return cat;
    }

} // namespace ocapps::parser
