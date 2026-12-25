#include "ocapps/core/repo.hpp"

#include <algorithm>
#include <fstream>
#include <optional>
#include <unordered_map>
#include "ocapps/core/net.hpp"
#include "ocapps/core/parser.hpp"
#include "ocapps/core/utils.hpp"

namespace ocapps::repo {

    namespace {

        std::string join_url(std::string_view base, std::string_view rel) {
            if (utils::is_http_url(rel)) {
                return std::string(rel);
            }
            std::string out(base);
            if (!out.empty() && out.back() != '/') {
                out.push_back('/');
            }
            while (!rel.empty() && rel.front() == '/') {
                rel.remove_prefix(1);
            }
            out.append(rel.data(), rel.size());
            return out;
        }

        std::string read_small_text(const std::filesystem::path& path) {
            std::ifstream ifs(path);
            std::string line;
            if (ifs.is_open() && std::getline(ifs, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
                    line.pop_back();
                }
                return line;
            }
            return {};
        }

        std::filesystem::path resolve_local_root(std::string_view path_str, const std::filesystem::path& base_dir) {
            std::filesystem::path p(path_str);
            if (!base_dir.empty() && p.is_relative()) {
                return base_dir / p;
            }
            return p;
        }

        void push_err(SyncStats* stats, std::string msg) {
            if (stats) stats->errors.push_back(std::move(msg));
        }

        bool is_safe_rel_url(std::string_view rel) {
            if (rel.empty() || rel.find('\0') != std::string_view::npos) return false;
            if (rel.front() == '/' || rel.front() == '\\') return false;
            size_t pos = 0;
            while (pos < rel.size()) {
                const size_t sep = rel.find_first_of("/\\", pos);
                const std::string_view comp =
                    (sep == std::string_view::npos) ? rel.substr(pos) : rel.substr(pos, sep - pos);
                if (comp == "..") return false;
                if (sep == std::string_view::npos) break;
                pos = sep + 1;
            }
            return true;
        }

        bool copy_verified(const std::filesystem::path& src, const std::filesystem::path& dst,
                           std::string_view expected_sha256, SyncStats* stats) {
            std::error_code ec;
            if (!std::filesystem::exists(src, ec)) {
                push_err(stats, "Local file not found: " + src.string());
                return false;
            }
            const std::filesystem::path part = dst.string() + ".part";
            std::filesystem::copy_file(src, part, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                push_err(stats, "Failed copying " + src.string() + ": " + ec.message());
                return false;
            }
            if (!expected_sha256.empty()) {
                const std::string actual = net::sha256_file(part);
                if (!utils::equals_ci(actual, expected_sha256)) {
                    std::filesystem::remove(part, ec);
                    push_err(stats, "SHA-256 mismatch for " + src.filename().string());
                    return false;
                }
            }
            std::string repl_err;
            if (!utils::atomic_replace_file(part, dst, &repl_err)) {
                std::filesystem::remove(part, ec);
                push_err(stats, "Failed replacing " + dst.filename().string() + ": " + repl_err);
                return false;
            }
            return true;
        }

    } // namespace

    std::vector<model::Source> load_sources_config(const std::filesystem::path& config_path) {
        std::error_code ec;
        if (!std::filesystem::exists(config_path, ec)) {
            return {};
        }
        return parser::parse_sources_file(config_path);
    }

    void save_sources_config(const std::filesystem::path& config_path, const std::vector<model::Source>& sources) {
        parser::write_file_atomic(config_path, parser::serialize_sources(sources));
    }

    bool add_source(const std::filesystem::path& config_path, const std::string& id, const std::string& path_or_url) {
        if (!utils::is_safe_id(id) || path_or_url.empty()) {
            return false;
        }
        auto sources = load_sources_config(config_path);
        for (auto& s : sources) {
            if (s.id == id) {
                s.path_or_url = path_or_url;
                save_sources_config(config_path, sources);
                return true;
            }
        }
        sources.push_back(model::Source{id, path_or_url});
        save_sources_config(config_path, sources);
        return true;
    }

    bool remove_source(const std::filesystem::path& config_path, const std::string& id) {
        auto sources = load_sources_config(config_path);
        const size_t before = sources.size();
        sources.erase(std::remove_if(sources.begin(), sources.end(),
                                     [&](const model::Source& s) { return s.id == id; }),
                      sources.end());
        if (sources.size() == before) {
            return false;
        }
        save_sources_config(config_path, sources);
        return true;
    }

    std::vector<model::Repository> load_cache(const std::filesystem::path& cache_dir,
                                              const std::vector<model::Source>& active_sources,
                                              const SyncOptions& opts, SyncStats* stats) {
        std::vector<model::Repository> repos;
        std::error_code ec;
        std::filesystem::create_directories(cache_dir, ec);

        auto is_cancelled = [&]() { return opts.cancel && opts.cancel->load(std::memory_order_relaxed); };

        for (const auto& src : active_sources) {
            if (is_cancelled()) break;
            if (!utils::is_safe_id(src.id)) {
                push_err(stats, "Rejected unsafe source id: '" + src.id + "'");
                continue;
            }
            const std::filesystem::path repo_cache = cache_dir / src.id;
            std::filesystem::create_directories(repo_cache, ec);

            const std::filesystem::path local_index_path = repo_cache / "index.toml";
            const std::filesystem::path etag_path = repo_cache / "index.etag";
            const bool is_remote = utils::is_http_url(src.path_or_url);
            const std::filesystem::path local_root =
                is_remote ? std::filesystem::path{} : resolve_local_root(src.path_or_url, opts.base_dir);

            std::optional<model::RepoIndex> cached_index;
            std::unordered_map<std::string, std::string> cached_cat_sha;
            if (std::filesystem::exists(local_index_path, ec)) {
                try {
                    cached_index = parser::parse_index_file(local_index_path);
                    for (const auto& ref : cached_index->categories) {
                        if (!ref.sha256.empty()) {
                            cached_cat_sha[ref.id] = ref.sha256;
                        }
                    }
                } catch (...) {
                    cached_index.reset();
                }
            }

            const bool should_sync = opts.force_update || !cached_index.has_value();
            if (should_sync) {
                if (opts.on_progress) opts.on_progress(src.id, "index.toml");
                const std::filesystem::path staged_index_path = repo_cache / "index.toml.staged";
                bool have_new_index = false;
                bool not_modified = false;
                std::string new_etag;

                if (is_remote) {
                    net::DownloadOptions dl_opts;
                    dl_opts.insecure = opts.insecure;
                    dl_opts.ca_override = opts.ca_override;
                    dl_opts.timeout_sec = opts.timeout_sec;
                    dl_opts.cancel = opts.cancel;
                    if (cached_index.has_value()) {
                        dl_opts.if_none_match = read_small_text(etag_path);
                    }
                    const auto res =
                        net::download_file(join_url(src.path_or_url, "index.toml"), staged_index_path, dl_opts);
                    if (res.cancelled) {
                        break;
                    } else if (res.ok && res.not_modified) {
                        not_modified = true;
                    } else if (res.ok) {
                        have_new_index = true;
                        new_etag = res.etag;
                    } else {
                        push_err(stats, "Failed to fetch index for '" + src.id + "': " + res.error);
                    }
                } else {
                    const std::filesystem::path src_index = local_root / "index.toml";
                    if (std::filesystem::exists(src_index, ec)) {
                        std::filesystem::copy_file(src_index, staged_index_path,
                                                   std::filesystem::copy_options::overwrite_existing, ec);
                        have_new_index = !ec;
                        if (ec) {
                            push_err(stats, "Failed copying index for '" + src.id + "': " + ec.message());
                        }
                    } else {
                        push_err(stats, "Local index.toml not found for '" + src.id + "': " + src_index.string());
                    }
                }

                if (not_modified) {
                    if (stats && cached_index.has_value()) {
                        stats->categories_skipped += cached_index->categories.size();
                    }
                } else if (have_new_index) {
                    try {
                        model::RepoIndex new_index = parser::parse_index_file(staged_index_path);
                        bool all_cats_ok = true;

                        for (const auto& ref : new_index.categories) {
                            if (is_cancelled()) {
                                all_cats_ok = false;
                                break;
                            }
                            if (!utils::is_safe_id(ref.id)) {
                                push_err(stats, "Rejected unsafe category id '" + ref.id + "' in '" + src.id + "'");
                                all_cats_ok = false;
                                continue;
                            }
                            const std::filesystem::path local_cat = repo_cache / (ref.id + ".toml");
                            bool unchanged = false;

                            if (std::filesystem::exists(local_cat, ec) && !ref.sha256.empty()) {
                                auto it = cached_cat_sha.find(ref.id);
                                if (it != cached_cat_sha.end() && utils::equals_ci(it->second, ref.sha256)) {
                                    unchanged = true;
                                } else if (utils::equals_ci(net::sha256_file(local_cat), ref.sha256)) {
                                    unchanged = true;
                                }
                            }

                            if (unchanged) {
                                if (stats) stats->categories_skipped++;
                                continue;
                            }

                            if (opts.on_progress) opts.on_progress(src.id, ref.file);
                            bool cat_ok = false;
                            if (is_remote) {
                                if (!utils::is_http_url(ref.file) && !is_safe_rel_url(ref.file)) {
                                    push_err(stats, "Rejected unsafe category file '" + ref.file + "' in '" + src.id + "'");
                                    all_cats_ok = false;
                                    continue;
                                }
                                const std::filesystem::path tmp_cat = local_cat.string() + ".dl";
                                net::DownloadOptions dl_opts;
                                dl_opts.insecure = opts.insecure;
                                dl_opts.ca_override = opts.ca_override;
                                dl_opts.timeout_sec = opts.timeout_sec;
                                dl_opts.cancel = opts.cancel;
                                const auto res =
                                    net::download_file(join_url(src.path_or_url, ref.file), tmp_cat, dl_opts);
                                if (res.cancelled) {
                                    all_cats_ok = false;
                                    break;
                                } else if (res.ok) {
                                    if (!ref.sha256.empty() && !utils::equals_ci(net::sha256_file(tmp_cat), ref.sha256)) {
                                        std::filesystem::remove(tmp_cat, ec);
                                        push_err(stats, "SHA-256 mismatch for category '" + ref.id + "' in '" + src.id + "'");
                                    } else {
                                        std::string repl_err;
                                        cat_ok = utils::atomic_replace_file(tmp_cat, local_cat, &repl_err);
                                        if (!cat_ok) {
                                            std::filesystem::remove(tmp_cat, ec);
                                            push_err(stats, "Failed updating category '" + ref.id + "': " + repl_err);
                                        }
                                    }
                                } else {
                                    push_err(stats, "Failed to fetch category '" + ref.id + "': " + res.error);
                                }
                            } else {
                                const auto src_cat = utils::safe_join_under(local_root, ref.file);
                                if (!src_cat) {
                                    push_err(stats, "Rejected unsafe local category file '" + ref.file + "' in '" + src.id + "'");
                                    all_cats_ok = false;
                                    continue;
                                }
                                cat_ok = copy_verified(*src_cat, local_cat, ref.sha256, stats);
                            }

                            if (cat_ok) {
                                if (stats) stats->categories_downloaded++;
                            } else {
                                all_cats_ok = false;
                            }
                        }

                        if (all_cats_ok) {
                            std::string repl_err;
                            if (utils::atomic_replace_file(staged_index_path, local_index_path, &repl_err)) {
                                if (!new_etag.empty()) {
                                    parser::write_file_atomic(etag_path, new_etag + "\n");
                                }
                            } else {
                                std::filesystem::remove(staged_index_path, ec);
                                push_err(stats, "Failed replacing index.toml for '" + src.id + "': " + repl_err);
                            }
                        } else {
                            std::filesystem::remove(staged_index_path, ec);
                        }
                    } catch (const std::exception& e) {
                        std::filesystem::remove(staged_index_path, ec);
                        push_err(stats, "Invalid index.toml for '" + src.id + "': " + e.what());
                    }
                }
            }

            if (is_cancelled() || !std::filesystem::exists(local_index_path, ec)) {
                continue;
            }

            try {
                model::RepoIndex index = parser::parse_index_file(local_index_path);
                model::Repository repo;
                repo.id = src.id;
                repo.name = index.name.empty() ? src.id : index.name;
                repo.author = index.author;
                repo.updated_at = index.updated_at;
                repo.revision = index.revision;

                for (const auto& ref : index.categories) {
                    if (!utils::is_safe_id(ref.id)) {
                        continue;
                    }
                    const std::filesystem::path local_cat = repo_cache / (ref.id + ".toml");
                    if (!std::filesystem::exists(local_cat, ec)) {
                        continue;
                    }
                    try {
                        model::Category cat = parser::parse_category_file(ref.id, local_cat);
                        auto resolve_media = [&](std::string& ref_str) {
                            if (ref_str.empty() || utils::is_http_url(ref_str)) return;
                            if (is_remote) {
                                if (is_safe_rel_url(ref_str)) {
                                    ref_str = join_url(src.path_or_url, ref_str);
                                } else {
                                    ref_str.clear();
                                }
                            } else {
                                if (auto safe_p = utils::safe_join_under(local_root, ref_str)) {
                                    ref_str = safe_p->string();
                                } else {
                                    ref_str.clear();
                                }
                            }
                        };
                        for (auto& pkg : cat.packages) {
                            pkg.repo_id = src.id;
                            resolve_media(pkg.icon);
                            for (auto& ss : pkg.screenshots) {
                                resolve_media(ss);
                            }
                        }
                        repo.categories.push_back(std::move(cat));
                    } catch (const std::exception& e) {
                        push_err(stats, "Invalid category '" + ref.id + "': " + e.what());
                    }
                }
                repos.push_back(std::move(repo));
            } catch (const std::exception& e) {
                push_err(stats, "Failed reading cached index for '" + src.id + "': " + e.what());
            }
        }

        return repos;
    }

    const model::Package* find_package(const std::vector<model::Repository>& repos, std::string_view pkg_id) {
        std::string_view repo_filter;
        std::string_view id_part = pkg_id;
        if (const size_t slash = pkg_id.find('/'); slash != std::string_view::npos) {
            repo_filter = pkg_id.substr(0, slash);
            id_part = pkg_id.substr(slash + 1);
        }
        for (const auto& r : repos) {
            if (!repo_filter.empty() && r.id != repo_filter) {
                continue;
            }
            for (const auto& cat : r.categories) {
                for (const auto& pkg : cat.packages) {
                    if (pkg.id == id_part) {
                        return &pkg;
                    }
                }
            }
        }
        return nullptr;
    }

    bool reindex_repo(const std::filesystem::path& repo_dir, model::RepoIndex& index, bool force_bump,
                      std::vector<std::string>* missing_out) {
        const std::string now = utils::utc_now_iso8601();
        bool changed = force_bump;
        for (auto& ref : index.categories) {
            const auto cat_path_opt = utils::safe_join_under(repo_dir, ref.file);
            std::error_code ec;
            if (!cat_path_opt || !std::filesystem::exists(*cat_path_opt, ec)) {
                if (missing_out) missing_out->push_back(cat_path_opt ? cat_path_opt->string() : ref.file);
                continue;
            }
            const std::string sha = net::sha256_file(*cat_path_opt);
            if (!utils::equals_ci(sha, ref.sha256)) {
                ref.sha256 = sha;
                ref.updated_at = now;
                changed = true;
            }
        }
        if (changed) {
            index.revision = std::max<int64_t>(1, index.revision + 1);
            index.updated_at = now;
            parser::write_file_atomic(repo_dir / "index.toml", parser::serialize_index(index));
        }
        return changed;
    }

    bool reindex_repo(const std::filesystem::path& repo_dir, bool force_bump, model::RepoIndex* out_index,
                      std::vector<std::string>* missing_out) {
        model::RepoIndex index = parser::parse_index_file(repo_dir / "index.toml");
        const bool changed = reindex_repo(repo_dir, index, force_bump, missing_out);
        if (out_index) *out_index = std::move(index);
        return changed;
    }

} // namespace ocapps::repo
