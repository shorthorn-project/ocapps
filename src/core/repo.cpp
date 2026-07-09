#include "ocapps/core/repo.hpp"
#include <cpr/cpr.h>
#include <fstream>
#include "ocapps/core/parser.hpp"

namespace ocapps::repo {

    std::vector<Source> load_sources_config(const std::filesystem::path& config_path)
    {
        std::vector<Source> sources;
        std::ifstream file(config_path.string());
        if (!file.is_open())
            return sources;

        std::string line;
        bool in_sources_section = false;

        while (std::getline(file, line))
        {
            line.erase(0, line.find_first_not_of(" \t\r\n"));
            line.erase(line.find_last_not_of(" \t\r\n") + 1);
            if (line.empty() || line[0] == '#' || line[0] == ';')
                continue;

            if (line.front() == '[' && line.back() == ']')
            {
                in_sources_section = (line == "[sources]");
                continue;
            }

            if (in_sources_section)
            {
                size_t eq_pos = line.find('=');
                if (eq_pos != std::string::npos)
                {
                    auto repo_id = line.substr(0, eq_pos);
                    repo_id.erase(0, repo_id.find_first_not_of(" \t"));
                    repo_id.erase(repo_id.find_last_not_of(" \t") + 1);

                    auto path_or_url = line.substr(eq_pos + 1);
                    path_or_url.erase(0, path_or_url.find_first_not_of(" \t\""));
                    path_or_url.erase(path_or_url.find_last_not_of(" \t\"") + 1);

                    sources.push_back({repo_id, path_or_url});
                }
            }
        }
        return sources;
    }

    std::vector<model::Repository> load_cache(const std::filesystem::path& cache_dir,
                                              const std::vector<Source>& active_sources, bool force_update)
    {
        std::vector<model::Repository> repos;
        std::filesystem::create_directories(cache_dir);

        for (const auto& src : active_sources)
        {
            std::filesystem::path repo_cache_dir = cache_dir / src.id;
            std::filesystem::create_directories(repo_cache_dir);

            std::filesystem::path local_index = repo_cache_dir / "index.ocapps";
            bool is_remote = (src.path_or_url.rfind("http://", 0) == 0 || src.path_or_url.rfind("https://", 0) == 0);

            if (is_remote)
            {
                if (force_update || !std::filesystem::exists(local_index))
                {
                    std::string remote_index_url = src.path_or_url;
                    if (remote_index_url.back() != '/')
                        remote_index_url += '/';

                    remote_index_url += "index.ocapps";

                    std::ofstream ofs(local_index.string(), std::ios::binary);
                    if (ofs.is_open())
                    {
                        cpr::Download(ofs, cpr::Url{remote_index_url}, cpr::Redirect{true}, cpr::VerifySsl{false});
                        ofs.close();
                    }
                }
            }
            else
            {
                std::filesystem::path source_index = std::filesystem::path(src.path_or_url) / "index.ocapps";

                if (std::filesystem::exists(source_index))
                    std::filesystem::copy_file(source_index, local_index,
                                               std::filesystem::copy_options::overwrite_existing);
            }

            if (!std::filesystem::exists(local_index))
                continue;

            std::ifstream index_file(local_index.string());
            model::MainRepo index = parser::parse_index(index_file);
            index_file.close();

            model::Repository repo{
                .id = src.id, .name = index.name, .author = index.author, .updated_at = index.updated_at};

            for (const auto& [cat_id, cat_filename] : index.categories)
            {
                std::filesystem::path local_cat = repo_cache_dir / (cat_id + ".ocapps");

                if (is_remote)
                {
                    if (force_update || !std::filesystem::exists(local_cat))
                    {
                        std::string remote_cat_url = cat_filename;

                        if (remote_cat_url.rfind("http://", 0) != 0 && remote_cat_url.rfind("https://", 0) != 0)
                        {
                            std::string base = src.path_or_url;

                            if (base.back() != '/')
                                base += '/';

                            remote_cat_url = base + cat_filename;
                        }

                        std::ofstream ofs(local_cat.string(), std::ios::binary);
                        if (ofs.is_open())
                        {
                            cpr::Download(ofs, cpr::Url{remote_cat_url}, cpr::Redirect{true});
                            ofs.close();
                        }
                    }
                }
                else
                {
                    std::filesystem::path source_cat = std::filesystem::path(src.path_or_url) / cat_filename;

                    if (std::filesystem::exists(source_cat))
                        std::filesystem::copy_file(source_cat, local_cat,
                                                   std::filesystem::copy_options::overwrite_existing);
                }

                if (std::filesystem::exists(local_cat))
                {
                    std::ifstream cat_file(local_cat.string());
                    model::Category cat = parser::parse_category(cat_id, cat_file);
                    cat_file.close();

                    for (auto& app : cat.apps)
                        app.repo_id = src.id;

                    repo.categories.push_back(std::move(cat));
                }
            }
            repos.push_back(std::move(repo));
        }
        return repos;
    }

} // namespace ocapps::repo
