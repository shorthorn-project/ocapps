#include "ocapps/core/installer.hpp"
#include <algorithm>
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace ocapps::installer {

    namespace details {

        std::vector<int> parse_version(const std::string& ver_str)
        {
            std::vector<int> parts;
            std::stringstream ss(ver_str);
            std::string part;

            while (std::getline(ss, part, '.'))
            {
                try
                {
                    parts.push_back(std::stoi(part));
                }
                catch (...)
                {
                    parts.push_back(0);
                }
            }
            return parts;
        }

        int compare_versions(const std::string& v1, const std::string& v2)
        {
            auto p1 = parse_version(v1);
            auto p2 = parse_version(v2);
            size_t max_len = std::max(p1.size(), p2.size());

            p1.resize(max_len, 0);
            p2.resize(max_len, 0);

            for (size_t i = 0; i < max_len; ++i)
            {
                if (p1[i] < p2[i])
                    return -1;

                if (p1[i] > p2[i])
                    return 1;
            }
            return 0;
        }

        bool ver_matching(const std::string& installed_ver, const std::string& constraint)
        {
            if (constraint.empty() || installed_ver.empty())
                return true;

            std::string op;
            std::string ver;

            if (constraint.starts_with(">="))
            {
                op = ">=";
                ver = constraint.substr(2);
            }
            else if (constraint.starts_with("<="))
            {
                op = "<=";
                ver = constraint.substr(2);
            }
            else if (constraint.starts_with('>'))
            {
                op = ">";
                ver = constraint.substr(1);
            }
            else if (constraint.starts_with('<'))
            {
                op = "<";
                ver = constraint.substr(1);
            }
            else if (constraint.starts_with('='))
            {
                op = "=";
                ver = constraint.substr(1);
            }
            else
            {
                op = "=";
                ver = constraint;
            }

            int cmp = compare_versions(installed_ver, ver);

            if (op == ">=")
                return cmp >= 0;
            if (op == "<=")
                return cmp <= 0;
            if (op == ">")
                return cmp > 0;
            if (op == "<")
                return cmp < 0;
            if (op == "=")
                return cmp == 0;

            return false;
        }

        void resolve_dependencies(const model::Application& app, const std::vector<model::Repository>& repos,
                                  std::unordered_set<std::string>& visited, std::unordered_set<std::string>& visiting,
                                  std::vector<model::Application>& install_queue,
                                  const std::function<bool(const std::string&)>& is_installed,
                                  const std::function<std::string(const std::string&)>& get_installed_version)
        {
            if (visiting.count(app.id))
                throw std::runtime_error("Circular dependency detected: " + app.id);

            if (visited.count(app.id))
                return;

            visiting.insert(app.id);

            for (const auto& dep : app.dependencies)
            {
                bool d_ins = is_installed(dep.id);
                bool ver = false;

                if (d_ins)
                {
                    std::string installed_version = get_installed_version(dep.id);
                    ver = ver_matching(installed_version, dep.version);
                }

                if (!d_ins || !ver)
                {
                    const model::Application* dependency = nullptr;
                    for (const auto& r : repos)
                    {
                        for (const auto& cat : r.categories)
                        {
                            for (const auto& a : cat.apps)
                                if (a.id == dep.id)
                                {
                                    dependency = &a;
                                    break;
                                }

                            if (dependency)
                                break;
                        }

                        if (dependency)
                            break;
                    }

                    if (dependency)
                        resolve_dependencies(*dependency, repos, visited, visiting, install_queue, is_installed,
                                             get_installed_version);
                    else
                    {
                        model::Application f_app{.id = dep.id,
                                               .repo_id = app.repo_id,
                                               .name = dep.name,
                                               .version = dep.version,
                                               .url = dep.url,
                                               .checksum = dep.checksum,
                                               .options = dep.options};

                        resolve_dependencies(f_app, repos, visited, visiting, install_queue, is_installed,
                                             get_installed_version);
                    }
                }
            }

            visiting.erase(app.id);
            visited.insert(app.id);

            bool is_inst = is_installed(app.id);
            bool ver_match = false;
            if (is_inst)
            {
                std::string installed_version = get_installed_version(app.id);
                ver_match = ver_matching(installed_version, app.version);
            }

            if (!is_inst || !ver_match)
                install_queue.push_back(app);
        }

    } // namespace details

    std::vector<model::Application>
    get_install_queue(const std::vector<model::Application>& selected_apps, const std::vector<model::Repository>& repos,
                      const std::function<bool(const std::string&)>& is_installed,
                      const std::function<std::string(const std::string&)>& get_installed_version)
    {
        std::vector<model::Application> queue;
        std::unordered_set<std::string> visited;
        std::unordered_set<std::string> visiting;

        for (const auto& app : selected_apps)
            details::resolve_dependencies(app, repos, visited, visiting, queue, is_installed, get_installed_version);

        return queue;
    }

} // namespace ocapps::installer
