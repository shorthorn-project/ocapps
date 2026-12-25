#include "ocapps/core/parser.hpp"
#include "ocapps/core/utils.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <tomlc17.h>
#include "ocapps/core/version.hpp"

namespace ocapps::parser {

    namespace {

        struct TomlDoc {
            toml_result_t res{};

            TomlDoc(std::string_view text, std::string_view source_name) {
                std::string name_copy(source_name);
                res = toml_parse_named(text.data(), static_cast<int>(text.size()),
                                       name_copy.empty() ? nullptr : name_copy.c_str());
                if (!res.ok) {
                    std::string err = res.errmsg[0] ? std::string(res.errmsg) : "TOML syntax error";
                    toml_free(res);
                    throw std::runtime_error(err);
                }
            }

            ~TomlDoc() { toml_free(res); }

            TomlDoc(const TomlDoc&) = delete;
            TomlDoc& operator=(const TomlDoc&) = delete;
        };

        std::string read_file_all(const std::filesystem::path& path) {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs.is_open()) {
                throw std::runtime_error("Cannot open file: " + path.string());
            }
            std::ostringstream oss;
            oss << ifs.rdbuf();
            return oss.str();
        }

        std::string get_str(toml_datum_t tab, const char* key, const std::string& def = {}) {
            toml_datum_t d = toml_get(tab, key);
            if (d.type == TOML_STRING && d.u.str.ptr != nullptr) {
                return std::string(d.u.str.ptr, static_cast<size_t>(d.u.str.len));
            }
            return def;
        }

        bool get_bool(toml_datum_t tab, const char* key, bool def = false) {
            toml_datum_t d = toml_get(tab, key);
            return (d.type == TOML_BOOLEAN) ? d.u.boolean : def;
        }

        int64_t get_int(toml_datum_t tab, const char* key, int64_t def = 0) {
            toml_datum_t d = toml_get(tab, key);
            return (d.type == TOML_INT64) ? d.u.int64 : def;
        }

        std::vector<std::string> get_str_array(toml_datum_t tab, const char* key) {
            std::vector<std::string> out;
            toml_datum_t arr = toml_get(tab, key);
            if (arr.type != TOML_ARRAY) {
                return out;
            }
            out.reserve(static_cast<size_t>(arr.u.arr.size));
            for (int32_t i = 0; i < arr.u.arr.size; ++i) {
                const toml_datum_t& elem = arr.u.arr.elem[i];
                if (elem.type == TOML_STRING && elem.u.str.ptr != nullptr) {
                    out.emplace_back(elem.u.str.ptr, static_cast<size_t>(elem.u.str.len));
                }
            }
            return out;
        }

        bool is_bare_key(std::string_view key) {
            if (key.empty()) return false;
            for (char c : key) {
                const unsigned char u = static_cast<unsigned char>(c);
                if (!(std::isalnum(u) || c == '_' || c == '-')) {
                    return false;
                }
            }
            return true;
        }

        std::string escape_string(std::string_view s) {
            std::string out;
            out.reserve(s.size() + 2);
            out.push_back('"');
            for (char c : s) {
                switch (c) {
                case '\\': out += "\\\\"; break;
                case '"': out += "\\\""; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
                        out += buf;
                    } else {
                        out.push_back(c);
                    }
                    break;
                }
            }
            out.push_back('"');
            return out;
        }

        std::string format_key(std::string_view key) {
            return is_bare_key(key) ? std::string(key) : escape_string(key);
        }

        std::string format_str_array(const std::vector<std::string>& arr) {
            std::string out = "[";
            for (size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) out += ", ";
                out += escape_string(arr[i]);
            }
            out.push_back(']');
            return out;
        }

        std::string format_dep_array(const std::vector<model::DepSpec>& deps) {
            std::vector<std::string> raw;
            raw.reserve(deps.size());
            for (const auto& d : deps) {
                raw.push_back(version::format_dep_spec(d));
            }
            return format_str_array(raw);
        }

        model::PackageVariant parse_variant(const toml_datum_t& vtab) {
            model::PackageVariant v;
            v.url = get_str(vtab, "url");
            v.sha256 = get_str(vtab, "sha256");
            if (v.sha256.empty()) {
                v.sha256 = get_str(vtab, "checksum");
            }
            v.options = get_str(vtab, "options");
            v.install_dir = get_str(vtab, "install_dir");
            v.detect_reg = get_str(vtab, "detect_reg");
            v.detect_file = get_str(vtab, "detect_file");
            v.type = model::parse_package_type(get_str(vtab, "type", "auto"));
            v.min_cpu = model::parse_cpu(get_str(vtab, "min_cpu", "auto"));
            for (const auto& raw_dep : get_str_array(vtab, "deps")) {
                auto spec = version::parse_dep_spec(raw_dep);
                if (!spec.id.empty()) v.deps.push_back(std::move(spec));
            }
            for (const auto& raw_opt : get_str_array(vtab, "optional_deps")) {
                auto spec = version::parse_dep_spec(raw_opt);
                if (!spec.id.empty()) v.optional_deps.push_back(std::move(spec));
            }
            v.oca_targets = get_str_array(vtab, "targets");
            return v;
        }

        void serialize_variant(std::string& out, const std::string& pkey, std::string_view arch_name,
                               const model::PackageVariant& v) {
            out += "\n[pkg." + pkey + ".arch." + std::string(arch_name) + "]\n";
            if (!v.url.empty()) out += "url = " + escape_string(v.url) + "\n";
            if (!v.sha256.empty()) out += "sha256 = " + escape_string(v.sha256) + "\n";
            if (v.type != model::PackageType::Auto) {
                out += "type = " + escape_string(model::package_type_to_string(v.type)) + "\n";
            }
            if (!v.options.empty()) out += "options = " + escape_string(v.options) + "\n";
            if (!v.install_dir.empty()) out += "install_dir = " + escape_string(v.install_dir) + "\n";
            if (!v.detect_reg.empty()) out += "detect_reg = " + escape_string(v.detect_reg) + "\n";
            if (!v.detect_file.empty()) out += "detect_file = " + escape_string(v.detect_file) + "\n";
            if (v.min_cpu != model::CpuLevel::Auto) {
                out += "min_cpu = " + escape_string(model::cpu_to_string(v.min_cpu)) + "\n";
            }
            if (!v.deps.empty()) out += "deps = " + format_dep_array(v.deps) + "\n";
            if (!v.optional_deps.empty()) out += "optional_deps = " + format_dep_array(v.optional_deps) + "\n";
            if (!v.oca_targets.empty()) out += "targets = " + format_str_array(v.oca_targets) + "\n";
        }

    } // namespace

    std::vector<model::Source> parse_sources_str(std::string_view toml_text, std::string_view source_name) {
        TomlDoc doc(toml_text, source_name);
        std::vector<model::Source> sources;

        toml_datum_t tab = toml_get(doc.res.toptab, "sources");
        if (tab.type != TOML_TABLE) {
            return sources;
        }
        sources.reserve(static_cast<size_t>(tab.u.tab.size));
        for (int32_t i = 0; i < tab.u.tab.size; ++i) {
            const toml_datum_t& val = tab.u.tab.value[i];
            if (val.type == TOML_STRING && val.u.str.ptr != nullptr) {
                sources.push_back(model::Source{
                    std::string(tab.u.tab.key[i], static_cast<size_t>(tab.u.tab.len[i])),
                    std::string(val.u.str.ptr, static_cast<size_t>(val.u.str.len)),
                });
            }
        }
        return sources;
    }

    model::RepoIndex parse_index_str(std::string_view toml_text, std::string_view source_name) {
        TomlDoc doc(toml_text, source_name);
        model::RepoIndex index;

        toml_datum_t info = toml_get(doc.res.toptab, "info");
        if (info.type == TOML_TABLE) {
            index.name = get_str(info, "name");
            index.author = get_str(info, "author");
            index.updated_at = get_str(info, "updated_at");
            index.revision = get_int(info, "revision", 0);
        }

        toml_datum_t cats = toml_get(doc.res.toptab, "categories");
        if (cats.type == TOML_TABLE) {
            index.categories.reserve(static_cast<size_t>(cats.u.tab.size));
            for (int32_t i = 0; i < cats.u.tab.size; ++i) {
                model::CategoryRef ref;
                ref.id = std::string(cats.u.tab.key[i], static_cast<size_t>(cats.u.tab.len[i]));
                const toml_datum_t& val = cats.u.tab.value[i];
                if (val.type == TOML_STRING && val.u.str.ptr != nullptr) {
                    ref.file = std::string(val.u.str.ptr, static_cast<size_t>(val.u.str.len));
                } else if (val.type == TOML_TABLE) {
                    ref.file = get_str(val, "file");
                    ref.sha256 = get_str(val, "sha256");
                    ref.updated_at = get_str(val, "updated_at");
                }
                if (!ref.file.empty()) {
                    index.categories.push_back(std::move(ref));
                }
            }
        }
        return index;
    }

    model::Category parse_category_str(const std::string& cat_id, std::string_view toml_text,
                                       std::string_view source_name) {
        TomlDoc doc(toml_text, source_name);
        model::Category cat;
        cat.id = cat_id;

        toml_datum_t info = toml_get(doc.res.toptab, "info");
        if (info.type == TOML_TABLE) {
            cat.name = get_str(info, "name", cat_id);
            cat.updated_at = get_str(info, "updated_at");
        } else {
            cat.name = cat_id;
        }

        toml_datum_t pkgs = toml_get(doc.res.toptab, "pkg");
        if (pkgs.type != TOML_TABLE) {
            return cat;
        }

        cat.packages.reserve(static_cast<size_t>(pkgs.u.tab.size));
        for (int32_t i = 0; i < pkgs.u.tab.size; ++i) {
            const toml_datum_t& ptab = pkgs.u.tab.value[i];
            if (ptab.type != TOML_TABLE) {
                continue;
            }

            model::Package pkg;
            pkg.id = std::string(pkgs.u.tab.key[i], static_cast<size_t>(pkgs.u.tab.len[i]));
            pkg.name = get_str(ptab, "name", pkg.id);
            pkg.version = get_str(ptab, "version");
            pkg.description = get_str(ptab, "description");
            pkg.icon = get_str(ptab, "icon");
            pkg.screenshots = get_str_array(ptab, "screenshots");
            pkg.url = get_str(ptab, "url");
            pkg.sha256 = get_str(ptab, "sha256");
            if (pkg.sha256.empty()) {
                pkg.sha256 = get_str(ptab, "checksum");
            }
            pkg.options = get_str(ptab, "options");
            pkg.install_dir = get_str(ptab, "install_dir");
            pkg.detect_reg = get_str(ptab, "detect_reg");
            pkg.detect_file = get_str(ptab, "detect_file");
            pkg.type = model::parse_package_type(get_str(ptab, "type", "auto"));
            pkg.reboot = get_bool(ptab, "reboot", false);

            for (const auto& raw_dep : get_str_array(ptab, "deps")) {
                auto spec = version::parse_dep_spec(raw_dep);
                if (!spec.id.empty()) {
                    pkg.deps.push_back(std::move(spec));
                }
            }
            for (const auto& raw_opt : get_str_array(ptab, "optional_deps")) {
                auto spec = version::parse_dep_spec(raw_opt);
                if (!spec.id.empty()) {
                    pkg.optional_deps.push_back(std::move(spec));
                }
            }

            toml_datum_t req = toml_get(ptab, "requires");
            if (req.type == TOML_TABLE) {
                pkg.requires_sys.min_oca = get_str(req, "min_oca");
                pkg.requires_sys.min_cpu = model::parse_cpu(get_str(req, "min_cpu", "auto"));
                pkg.requires_sys.arch = model::parse_arch(get_str(req, "arch", "any"));
            }

            toml_datum_t oca = toml_get(ptab, "oca");
            if (oca.type == TOML_TABLE) {
                pkg.oca.installer_spoof = get_str(oca, "installer_spoof");
                pkg.oca.spoof = get_str(oca, "spoof");
                pkg.oca.wined3d = get_bool(oca, "wined3d", false);
                pkg.oca.layers = get_str_array(oca, "layers");
                pkg.oca.targets = get_str_array(oca, "targets");
            }

            toml_datum_t arch_tab = toml_get(ptab, "arch");
            if (arch_tab.type == TOML_TABLE) {
                toml_datum_t v86 = toml_get(arch_tab, "x86");
                if (v86.type == TOML_TABLE) {
                    pkg.arch_x86 = parse_variant(v86);
                }
                toml_datum_t v64 = toml_get(arch_tab, "x64");
                if (v64.type == TOML_TABLE) {
                    pkg.arch_x64 = parse_variant(v64);
                }
            }

            cat.packages.push_back(std::move(pkg));
        }
        return cat;
    }

    std::vector<model::InstalledApp> parse_state_db_str(std::string_view toml_text, std::string_view source_name) {
        TomlDoc doc(toml_text, source_name);
        std::vector<model::InstalledApp> apps;

        toml_datum_t tab = toml_get(doc.res.toptab, "installed");
        if (tab.type != TOML_TABLE) {
            return apps;
        }
        apps.reserve(static_cast<size_t>(tab.u.tab.size));
        for (int32_t i = 0; i < tab.u.tab.size; ++i) {
            const toml_datum_t& atab = tab.u.tab.value[i];
            if (atab.type != TOML_TABLE) {
                continue;
            }
            model::InstalledApp app;
            app.id = std::string(tab.u.tab.key[i], static_cast<size_t>(tab.u.tab.len[i]));
            app.repo_id = get_str(atab, "repo_id");
            app.version = get_str(atab, "version");
            app.arch = get_str(atab, "arch");
            app.install_dir = get_str(atab, "install_dir");
            app.uninstall_cmd = get_str(atab, "uninstall_cmd");
            app.oca_targets = get_str_array(atab, "oca_targets");
            app.wined3d_files = get_str_array(atab, "wined3d_files");
            app.layer_targets = get_str_array(atab, "layer_targets");
            apps.push_back(std::move(app));
        }
        return apps;
    }

    std::vector<model::Source> parse_sources_file(const std::filesystem::path& path) {
        return parse_sources_str(read_file_all(path), path.string());
    }

    model::RepoIndex parse_index_file(const std::filesystem::path& path) {
        return parse_index_str(read_file_all(path), path.string());
    }

    model::Category parse_category_file(const std::string& cat_id, const std::filesystem::path& path) {
        return parse_category_str(cat_id, read_file_all(path), path.string());
    }

    std::vector<model::InstalledApp> parse_state_db_file(const std::filesystem::path& path) {
        return parse_state_db_str(read_file_all(path), path.string());
    }

    std::string serialize_sources(const std::vector<model::Source>& sources) {
        std::string out = "[sources]\n";
        for (const auto& s : sources) {
            out += format_key(s.id) + " = " + escape_string(s.path_or_url) + "\n";
        }
        return out;
    }

    std::string serialize_index(const model::RepoIndex& index) {
        std::string out = "[info]\n";
        out += "name = " + escape_string(index.name) + "\n";
        out += "author = " + escape_string(index.author) + "\n";
        out += "revision = " + std::to_string(index.revision) + "\n";
        if (!index.updated_at.empty()) {
            out += "updated_at = " + escape_string(index.updated_at) + "\n";
        }
        for (const auto& cat : index.categories) {
            out += "\n[categories." + format_key(cat.id) + "]\n";
            out += "file = " + escape_string(cat.file) + "\n";
            if (!cat.sha256.empty()) {
                out += "sha256 = " + escape_string(cat.sha256) + "\n";
            }
            if (!cat.updated_at.empty()) {
                out += "updated_at = " + escape_string(cat.updated_at) + "\n";
            }
        }
        return out;
    }

    std::string serialize_category(const model::Category& category) {
        std::string out = "[info]\n";
        out += "name = " + escape_string(category.name) + "\n";
        if (!category.updated_at.empty()) {
            out += "updated_at = " + escape_string(category.updated_at) + "\n";
        }

        for (const auto& pkg : category.packages) {
            const std::string pkey = format_key(pkg.id);
            out += "\n[pkg." + pkey + "]\n";
            out += "name = " + escape_string(pkg.name) + "\n";
            if (!pkg.version.empty()) out += "version = " + escape_string(pkg.version) + "\n";
            if (!pkg.description.empty()) out += "description = " + escape_string(pkg.description) + "\n";
            if (!pkg.icon.empty()) out += "icon = " + escape_string(pkg.icon) + "\n";
            if (!pkg.screenshots.empty()) out += "screenshots = " + format_str_array(pkg.screenshots) + "\n";
            if (!pkg.url.empty()) out += "url = " + escape_string(pkg.url) + "\n";
            if (!pkg.sha256.empty()) out += "sha256 = " + escape_string(pkg.sha256) + "\n";
            if (pkg.type != model::PackageType::Auto) {
                out += "type = " + escape_string(model::package_type_to_string(pkg.type)) + "\n";
            }
            if (!pkg.options.empty()) out += "options = " + escape_string(pkg.options) + "\n";
            if (!pkg.install_dir.empty()) out += "install_dir = " + escape_string(pkg.install_dir) + "\n";
            if (!pkg.detect_reg.empty()) out += "detect_reg = " + escape_string(pkg.detect_reg) + "\n";
            if (!pkg.detect_file.empty()) out += "detect_file = " + escape_string(pkg.detect_file) + "\n";
            if (!pkg.deps.empty()) out += "deps = " + format_dep_array(pkg.deps) + "\n";
            if (!pkg.optional_deps.empty()) out += "optional_deps = " + format_dep_array(pkg.optional_deps) + "\n";
            if (pkg.reboot) out += "reboot = true\n";

            const bool has_req = !pkg.requires_sys.min_oca.empty() ||
                pkg.requires_sys.min_cpu != model::CpuLevel::Auto ||
                pkg.requires_sys.arch != model::Arch::Any;
            if (has_req) {
                out += "\n[pkg." + pkey + ".requires]\n";
                if (!pkg.requires_sys.min_oca.empty()) {
                    out += "min_oca = " + escape_string(pkg.requires_sys.min_oca) + "\n";
                }
                if (pkg.requires_sys.min_cpu != model::CpuLevel::Auto) {
                    out += "min_cpu = " + escape_string(model::cpu_to_string(pkg.requires_sys.min_cpu)) + "\n";
                }
                if (pkg.requires_sys.arch != model::Arch::Any) {
                    out += "arch = " + escape_string(model::arch_to_string(pkg.requires_sys.arch)) + "\n";
                }
            }

            const bool has_oca = !pkg.oca.installer_spoof.empty() || !pkg.oca.spoof.empty() || pkg.oca.wined3d ||
                !pkg.oca.layers.empty() || !pkg.oca.targets.empty();
            if (has_oca) {
                out += "\n[pkg." + pkey + ".oca]\n";
                if (!pkg.oca.installer_spoof.empty()) {
                    out += "installer_spoof = " + escape_string(pkg.oca.installer_spoof) + "\n";
                }
                if (!pkg.oca.spoof.empty()) out += "spoof = " + escape_string(pkg.oca.spoof) + "\n";
                if (pkg.oca.wined3d) out += "wined3d = true\n";
                if (!pkg.oca.layers.empty()) out += "layers = " + format_str_array(pkg.oca.layers) + "\n";
                if (!pkg.oca.targets.empty()) out += "targets = " + format_str_array(pkg.oca.targets) + "\n";
            }

            if (pkg.arch_x64) serialize_variant(out, pkey, "x64", *pkg.arch_x64);
            if (pkg.arch_x86) serialize_variant(out, pkey, "x86", *pkg.arch_x86);
        }
        return out;
    }

    std::string serialize_state_db(const std::vector<model::InstalledApp>& apps) {
        std::string out;
        for (const auto& app : apps) {
            if (!out.empty()) out.push_back('\n');
            out += "[installed." + format_key(app.id) + "]\n";
            if (!app.repo_id.empty()) out += "repo_id = " + escape_string(app.repo_id) + "\n";
            out += "version = " + escape_string(app.version) + "\n";
            if (!app.arch.empty()) out += "arch = " + escape_string(app.arch) + "\n";
            if (!app.install_dir.empty()) out += "install_dir = " + escape_string(app.install_dir) + "\n";
            if (!app.uninstall_cmd.empty()) out += "uninstall_cmd = " + escape_string(app.uninstall_cmd) + "\n";
            if (!app.oca_targets.empty()) out += "oca_targets = " + format_str_array(app.oca_targets) + "\n";
            if (!app.wined3d_files.empty()) out += "wined3d_files = " + format_str_array(app.wined3d_files) + "\n";
            if (!app.layer_targets.empty()) out += "layer_targets = " + format_str_array(app.layer_targets) + "\n";
        }
        return out;
    }

    void write_file_atomic(const std::filesystem::path& path, std::string_view content) {
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path());
        }
        const std::filesystem::path tmp = path.string() + ".tmp";
        {
            std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                throw std::runtime_error("Cannot open temp file for writing: " + tmp.string());
            }
            ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
            ofs.flush();
            if (!ofs.good()) {
                ofs.close();
                std::error_code rm_ec;
                std::filesystem::remove(tmp, rm_ec);
                throw std::runtime_error("Failed writing temp file: " + tmp.string());
            }
        }
        std::string err;
        if (!utils::atomic_replace_file(tmp, path, &err)) {
            std::error_code rm_ec;
            std::filesystem::remove(tmp, rm_ec);
            throw std::runtime_error("Failed replacing file " + path.string() + ": " + err);
        }
    }

} // namespace ocapps::parser
