#include "ocapps/core/oca_releases.hpp"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>
#include <variant>
#include "ocapps/core/net.hpp"

namespace ocapps::oca_releases {

    namespace {

        namespace fs = std::filesystem;

        struct JsonVal;
        using JsonObj = std::map<std::string, JsonVal>;
        using JsonArr = std::vector<JsonVal>;

        struct JsonVal {
            std::variant<std::monostate, bool, int64_t, double, std::string, JsonArr, JsonObj> v;

            const std::string* as_str() const { return std::get_if<std::string>(&v); }
            const JsonArr* as_arr() const { return std::get_if<JsonArr>(&v); }
            const JsonObj* as_obj() const { return std::get_if<JsonObj>(&v); }
            bool as_bool(bool def = false) const {
                if (const auto* b = std::get_if<bool>(&v)) return *b;
                return def;
            }
            uint64_t as_u64() const {
                if (const auto* i = std::get_if<int64_t>(&v)) return (*i > 0) ? static_cast<uint64_t>(*i) : 0;
                if (const auto* d = std::get_if<double>(&v)) return (*d > 0.0) ? static_cast<uint64_t>(*d) : 0;
                return 0;
            }
            const JsonVal* get(const std::string& key) const {
                const auto* o = as_obj();
                if (!o) return nullptr;
                auto it = o->find(key);
                return (it != o->end()) ? &it->second : nullptr;
            }
            std::string get_str(const std::string& key) const {
                if (const auto* p = get(key)) {
                    if (const auto* s = p->as_str()) return *s;
                }
                return {};
            }
        };

        class JsonParser {
        public:
            explicit JsonParser(std::string_view src) : s_(src) {}

            bool parse(JsonVal& out) {
                skip_ws();
                if (!parse_val(out)) return false;
                skip_ws();
                return true;
            }

        private:
            std::string_view s_;
            size_t pos_ = 0;

            void skip_ws() {
                while (pos_ < s_.size() &&
                       (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
                    ++pos_;
                }
            }

            bool consume(char c) {
                skip_ws();
                if (pos_ < s_.size() && s_[pos_] == c) {
                    ++pos_;
                    return true;
                }
                return false;
            }

            static void append_utf8(std::string& out, uint32_t cp) {
                if (cp <= 0x7Fu) {
                    out.push_back(static_cast<char>(cp));
                } else if (cp <= 0x7FFu) {
                    out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                } else if (cp <= 0xFFFFu) {
                    out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                } else if (cp <= 0x10FFFFu) {
                    out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                }
            }

            bool parse_hex4(uint32_t& out) {
                if (pos_ + 4 > s_.size()) return false;
                uint32_t v = 0;
                for (int i = 0; i < 4; ++i) {
                    const char ch = s_[pos_++];
                    v <<= 4;
                    if (ch >= '0' && ch <= '9') v |= static_cast<uint32_t>(ch - '0');
                    else if (ch >= 'a' && ch <= 'f') v |= static_cast<uint32_t>(ch - 'a' + 10);
                    else if (ch >= 'A' && ch <= 'F') v |= static_cast<uint32_t>(ch - 'A' + 10);
                    else return false;
                }
                out = v;
                return true;
            }

            bool parse_string(std::string& out) {
                if (!consume('"')) return false;
                out.clear();
                while (pos_ < s_.size()) {
                    const char ch = s_[pos_++];
                    if (ch == '"') return true;
                    if (ch == '\\') {
                        if (pos_ >= s_.size()) return false;
                        const char esc = s_[pos_++];
                        switch (esc) {
                        case '"': out.push_back('"'); break;
                        case '\\': out.push_back('\\'); break;
                        case '/': out.push_back('/'); break;
                        case 'b': out.push_back('\b'); break;
                        case 'f': out.push_back('\f'); break;
                        case 'n': out.push_back('\n'); break;
                        case 'r': out.push_back('\r'); break;
                        case 't': out.push_back('\t'); break;
                        case 'u': {
                            uint32_t cp = 0;
                            if (!parse_hex4(cp)) return false;
                            if (cp >= 0xD800u && cp <= 0xDBFFu && pos_ + 2 <= s_.size() &&
                                s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                uint32_t lo = 0;
                                if (!parse_hex4(lo)) return false;
                                if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                                    cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                                }
                            }
                            append_utf8(out, cp);
                            break;
                        }
                        default:
                            out.push_back(esc);
                            break;
                        }
                    } else {
                        out.push_back(ch);
                    }
                }
                return false;
            }

            bool parse_val(JsonVal& out) {
                skip_ws();
                if (pos_ >= s_.size()) return false;
                const char c = s_[pos_];
                if (c == '"') {
                    std::string str;
                    if (!parse_string(str)) return false;
                    out.v = std::move(str);
                    return true;
                }
                if (c == '{') {
                    ++pos_;
                    JsonObj obj;
                    if (consume('}')) {
                        out.v = std::move(obj);
                        return true;
                    }
                    for (;;) {
                        std::string key;
                        if (!parse_string(key) || !consume(':')) return false;
                        JsonVal val;
                        if (!parse_val(val)) return false;
                        obj[std::move(key)] = std::move(val);
                        if (consume('}')) {
                            out.v = std::move(obj);
                            return true;
                        }
                        if (!consume(',')) return false;
                    }
                }
                if (c == '[') {
                    ++pos_;
                    JsonArr arr;
                    if (consume(']')) {
                        out.v = std::move(arr);
                        return true;
                    }
                    for (;;) {
                        JsonVal elem;
                        if (!parse_val(elem)) return false;
                        arr.push_back(std::move(elem));
                        if (consume(']')) {
                            out.v = std::move(arr);
                            return true;
                        }
                        if (!consume(',')) return false;
                    }
                }
                if (s_.substr(pos_, 4) == "true") {
                    pos_ += 4;
                    out.v = true;
                    return true;
                }
                if (s_.substr(pos_, 5) == "false") {
                    pos_ += 5;
                    out.v = false;
                    return true;
                }
                if (s_.substr(pos_, 4) == "null") {
                    pos_ += 4;
                    out.v = std::monostate{};
                    return true;
                }
                if (c == '-' || (c >= '0' && c <= '9')) {
                    const size_t start = pos_;
                    if (s_[pos_] == '-') ++pos_;
                    bool is_float = false;
                    while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
                    if (pos_ < s_.size() && s_[pos_] == '.') {
                        is_float = true;
                        ++pos_;
                        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
                    }
                    if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
                        is_float = true;
                        ++pos_;
                        if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
                        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
                    }
                    const std::string num_s(s_.substr(start, pos_ - start));
                    try {
                        if (is_float) out.v = std::stod(num_s);
                        else out.v = static_cast<int64_t>(std::stoll(num_s));
                        return true;
                    } catch (...) {
                        return false;
                    }
                }
                return false;
            }
        };

        std::string lower_copy(std::string_view s) {
            std::string out(s);
            for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        std::string read_text_file(const fs::path& p) {
            std::ifstream in(p, std::ios::binary);
            if (!in) return {};
            std::ostringstream ss;
            ss << in.rdbuf();
            return ss.str();
        }

        void write_text_file(const fs::path& p, std::string_view content) {
            std::error_code ec;
            if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            if (out) out.write(content.data(), static_cast<std::streamsize>(content.size()));
        }

        bool is_safe_rel_path(const fs::path& rel) {
            if (rel.is_absolute()) return false;
            for (const auto& part : rel) {
                if (part == "..") return false;
            }
            return true;
        }

    } // namespace

    std::string_view channel_to_string(Channel ch) { return (ch == Channel::Canary) ? "canary" : "stable"; }

    std::string_view channel_api_url(Channel ch) {
        return (ch == Channel::Canary)
            ? "https://api.github.com/repos/shorthorn-project/One-Core-API-Binaries-Canary/releases?per_page=15"
            : "https://api.github.com/repos/shorthorn-project/One-Core-API-Binaries/releases?per_page=15";
    }

    std::string_view channel_web_url(Channel ch) {
        return (ch == Channel::Canary)
            ? "https://github.com/shorthorn-project/One-Core-API-Binaries-Canary/releases"
            : "https://github.com/shorthorn-project/One-Core-API-Binaries/releases";
    }

    std::vector<Release> parse_releases_json(std::string_view json, Channel channel) {
        std::vector<Release> out;
        JsonVal root;
        JsonParser parser(json);
        if (!parser.parse(root)) {
            return out;
        }
        const auto* arr = root.as_arr();
        if (!arr) {
            return out;
        }
        out.reserve(arr->size());
        for (const auto& item : *arr) {
            if (!item.as_obj()) continue;
            if (const auto* draft = item.get("draft"); draft && draft->as_bool()) continue;

            Release rel;
            rel.channel = channel;
            rel.tag = item.get_str("tag_name");
            rel.name = item.get_str("name");
            if (rel.name.empty()) rel.name = rel.tag;
            rel.published_at = item.get_str("published_at");
            if (rel.published_at.size() >= 10) {
                rel.published_at.resize(10);
            }
            rel.html_url = item.get_str("html_url");
            rel.body_markdown = item.get_str("body");
            if (const auto* pre = item.get("prerelease")) rel.prerelease = pre->as_bool();

            if (const auto* assets_v = item.get("assets")) {
                if (const auto* assets_arr = assets_v->as_arr()) {
                    for (const auto& av : *assets_arr) {
                        Asset a;
                        a.name = av.get_str("name");
                        a.download_url = av.get_str("browser_download_url");
                        if (const auto* sz = av.get("size")) a.size = sz->as_u64();
                        const std::string low_name = lower_copy(a.name);
                        const bool is_pkg = low_name.ends_with(".zip") || low_name.ends_with(".exe");
                        if (is_pkg && !a.name.empty() && !a.download_url.empty()) {
                            rel.assets.push_back(std::move(a));
                        }
                    }
                }
            }
            if (!rel.tag.empty()) {
                out.push_back(std::move(rel));
            }
        }
        return out;
    }

    FetchResult fetch_releases(Channel channel, const fs::path& cache_dir, const FetchOptions& opts) {
        FetchResult res;
        const fs::path oca_dir = cache_dir / "oca";
        const std::string base(channel_to_string(channel));
        const fs::path json_path = oca_dir / (base + ".json");
        const fs::path etag_path = oca_dir / (base + ".etag");

        std::error_code ec;
        const bool has_cache = fs::exists(json_path, ec);

        if (opts.cache_only) {
            if (has_cache) {
                res.releases = parse_releases_json(read_text_file(json_path), channel);
                res.ok = !res.releases.empty();
                res.from_cache = true;
            }
            return res;
        }
        if (!opts.force_refresh && has_cache) {
            res.releases = parse_releases_json(read_text_file(json_path), channel);
            res.ok = !res.releases.empty();
            res.from_cache = true;
            return res;
        }

        net::DownloadOptions dl;
        dl.insecure = opts.insecure;
        dl.ca_override = opts.ca_override;
        dl.timeout_sec = opts.timeout_sec;
        dl.cancel = opts.cancel;
        if (has_cache) {
            dl.if_none_match = read_text_file(etag_path);
            while (!dl.if_none_match.empty() &&
                   (dl.if_none_match.back() == '\r' || dl.if_none_match.back() == '\n')) {
                dl.if_none_match.pop_back();
            }
        }

        const auto dl_res = net::download_file(channel_api_url(channel), json_path, dl);
        if (dl_res.cancelled) {
            res.cancelled = true;
            res.error = "Cancelled";
            return res;
        }
        if (dl_res.not_modified && has_cache) {
            res.releases = parse_releases_json(read_text_file(json_path), channel);
            res.ok = true;
            res.from_cache = true;
            res.not_modified = true;
            return res;
        }
        if (!dl_res.ok) {
            res.error = dl_res.error;
            if (has_cache) {
                res.releases = parse_releases_json(read_text_file(json_path), channel);
                res.from_cache = true;
                res.ok = !res.releases.empty();
            }
            return res;
        }
        if (!dl_res.etag.empty()) {
            write_text_file(etag_path, dl_res.etag);
        }

        res.releases = parse_releases_json(read_text_file(json_path), channel);
        res.ok = !res.releases.empty();
        if (!res.ok) {
            res.error = "Failed to parse GitHub releases JSON";
        }
        return res;
    }

    Channel detect_installed_channel(const system::SystemInfo& sys, const std::vector<Release>& stable,
                                     const std::vector<Release>& canary, Channel fallback) {
        if (!sys.oca_installed || sys.oca_version.empty()) {
            return fallback;
        }
        const std::string low = lower_copy(sys.oca_version);
        if (low.find("canary") != std::string::npos || low.find("beta") != std::string::npos) {
            return Channel::Canary;
        }
        bool in_stable = false;
        bool in_canary = false;
        for (const auto& r : stable) {
            if (r.tag == sys.oca_version) in_stable = true;
        }
        for (const auto& r : canary) {
            if (r.tag == sys.oca_version) in_canary = true;
        }
        if (in_canary && !in_stable) return Channel::Canary;
        if (in_stable && !in_canary) return Channel::Stable;
        return fallback;
    }

    AssetAdvice evaluate_asset(const Asset& asset, const system::SystemInfo& sys) {
        const std::string n = lower_copy(asset.name);
        const bool is_x64 = n.find("x64") != std::string::npos || n.find("amd64") != std::string::npos;
        const bool is_avx = n.find("avx") != std::string::npos;
        const bool is_pae = n.find("pae") != std::string::npos;
        const bool is_win2k = (sys.os_major == 5 && sys.os_minor == 0);
        const bool has_4gb_ram = (sys.total_ram_mb >= 4096ull) || (sys.pae_enabled && sys.total_ram_mb >= 3584ull);

        if (sys.os_arch == model::Arch::X64) {
            if (is_x64) return {AssetSuitability::Recommended, ""};
            return {AssetSuitability::Unsupported, "x86_on_x64"};
        }

        if (is_x64) {
            return {AssetSuitability::Unsupported, "x64_only"};
        }
        if (is_avx) {
            if (!sys.hw_avx) return {AssetSuitability::Unsupported, "no_avx"};
            if (is_win2k) return {AssetSuitability::Unsupported, "win2k_no_avx"};
            return {AssetSuitability::Recommended, ""};
        }
        if (is_pae) {
            if (!sys.hw_pae) return {AssetSuitability::Unsupported, "no_pae"};
            if (!has_4gb_ram) return {AssetSuitability::Unnecessary, "ram_under_4gb"};
            return {AssetSuitability::Compatible, ""};
        }
        return {AssetSuitability::Compatible, ""};
    }

    std::vector<int> eligible_asset_indices(const Release& rel, const system::SystemInfo& sys) {
        std::vector<int> out;
        out.reserve(rel.assets.size());
        for (size_t i = 0; i < rel.assets.size(); ++i) {
            const auto adv = evaluate_asset(rel.assets[i], sys);
            if (adv.suitability == AssetSuitability::Recommended || adv.suitability == AssetSuitability::Compatible) {
                out.push_back(static_cast<int>(i));
            }
        }
        if (out.empty()) {
            for (size_t i = 0; i < rel.assets.size(); ++i) {
                out.push_back(static_cast<int>(i));
            }
        }
        return out;
    }

    int recommend_asset_index(const Release& rel, const system::SystemInfo& sys) {
        if (rel.assets.empty()) return -1;
        auto find_pred = [&](auto pred) -> int {
            for (size_t i = 0; i < rel.assets.size(); ++i) {
                if (pred(lower_copy(rel.assets[i].name))) return static_cast<int>(i);
            }
            return -1;
        };

        if (sys.os_arch == model::Arch::X64) {
            if (int idx = find_pred([](const std::string& n) { return n.find("x64") != std::string::npos; }); idx >= 0) {
                return idx;
            }
            return 0;
        }

        const bool is_win2k = (sys.os_major == 5 && sys.os_minor == 0);
        const bool has_4gb_ram = (sys.total_ram_mb >= 4096ull) || (sys.pae_enabled && sys.total_ram_mb >= 3584ull);

        if (sys.hw_avx && !is_win2k) {
            if (int idx = find_pred([](const std::string& n) { return n.find("x86-avx") != std::string::npos; });
                idx >= 0) {
                return idx;
            }
        }
        if (sys.hw_pae && has_4gb_ram) {
            if (int idx = find_pred([](const std::string& n) { return n.find("x86-pae") != std::string::npos; });
                idx >= 0) {
                return idx;
            }
        }
        if (int idx = find_pred([](const std::string& n) {
                return n.find("x86") != std::string::npos && n.find("avx") == std::string::npos &&
                    n.find("pae") == std::string::npos;
            });
            idx >= 0) {
            return idx;
        }
        if (int idx = find_pred([](const std::string& n) { return n.find("x86") != std::string::npos; }); idx >= 0) {
            return idx;
        }
        return 0;
    }

    bool extract_oca_pack(const fs::path& zip_path, const fs::path& out_dir, fs::path& installer_exe_out,
                          std::string& err_out) {
        installer_exe_out.clear();
        mz_zip_archive zip{};
        if (!mz_zip_reader_init_file(&zip, zip_path.string().c_str(), 0)) {
            err_out = "Failed to open ZIP archive: " + zip_path.string();
            return false;
        }

        std::error_code ec;
        fs::create_directories(out_dir, ec);
        const mz_uint count = mz_zip_reader_get_num_files(&zip);
        fs::path fallback_exe;

        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat st{};
            if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;
            const fs::path rel(st.m_filename);
            if (!is_safe_rel_path(rel)) continue;
            const fs::path dst = out_dir / rel;
            if (mz_zip_reader_is_file_a_directory(&zip, i)) {
                fs::create_directories(dst, ec);
                continue;
            }
            if (dst.has_parent_path()) fs::create_directories(dst.parent_path(), ec);
            if (!mz_zip_reader_extract_to_file(&zip, i, dst.string().c_str(), 0)) {
                mz_zip_reader_end(&zip);
                err_out = "Failed to extract: " + std::string(st.m_filename);
                return false;
            }
            const std::string fn = lower_copy(dst.filename().string());
            if (fn.size() > 4 && fn.substr(fn.size() - 4) == ".exe") {
                if (fn.find("one-core-api") != std::string::npos || fn.find("setup") != std::string::npos ||
                    fn.find("pack") != std::string::npos) {
                    installer_exe_out = dst;
                } else if (fallback_exe.empty()) {
                    fallback_exe = dst;
                }
            }
        }
        mz_zip_reader_end(&zip);

        if (installer_exe_out.empty()) installer_exe_out = fallback_exe;
        if (installer_exe_out.empty()) {
            err_out = "No installer executable found inside archive";
            return false;
        }
        return true;
    }

} // namespace ocapps::oca_releases
