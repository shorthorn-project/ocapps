#include "ocapps/core/search.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace ocapps::search {

    namespace {
        std::string to_lower(std::string_view s) {
            std::string out;
            out.reserve(s.size());
            for (char c : s) {
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            }
            return out;
        }

        bool is_fuzzy_match(std::string_view q, std::string_view tok) {
            if (tok.find(q) != std::string_view::npos) {
                return true;
            }
            const size_t ql = q.size();
            const size_t tl = tok.size();
            if (ql <= 3 || tl <= 3) {
                return false;
            }
            const int max_d = (ql >= 6) ? 2 : 1;
            if (std::abs(static_cast<int>(ql) - static_cast<int>(tl)) > max_d) {
                return false;
            }
            return get_edit_distance(q, tok) <= max_d;
        }

        int score_item(const SearchItem& item, std::string_view raw_lower, const std::vector<std::string>& q_tokens) {
            int score = 0;
            if (item.id_lower == raw_lower) {
                score += 1000;
            } else if (item.id_lower.starts_with(raw_lower)) {
                score += 500;
            } else if (item.name_lower == raw_lower) {
                score += 400;
            } else if (item.id_lower.find(raw_lower) != std::string::npos ||
                       item.name_lower.find(raw_lower) != std::string::npos) {
                score += 200;
            }

            for (const auto& qt : q_tokens) {
                int tok_best = 0;
                for (const auto& t : item.id_name_tokens) {
                    if (t == qt) {
                        tok_best = std::max(tok_best, 120);
                    } else if (t.starts_with(qt)) {
                        tok_best = std::max(tok_best, 90);
                    } else if (is_fuzzy_match(qt, t)) {
                        tok_best = std::max(tok_best, 60);
                    }
                }
                if (tok_best == 0) {
                    for (const auto& t : item.desc_tokens) {
                        if (is_fuzzy_match(qt, t)) {
                            tok_best = 30;
                            break;
                        }
                    }
                }
                if (tok_best == 0) {
                    return 0;
                }
                score += tok_best;
            }
            return score;
        }
    } // namespace

    int get_edit_distance(std::string_view s1, std::string_view s2) {
        const size_t len1 = s1.size();
        const size_t len2 = s2.size();
        if (len1 > 32 || len2 > 32) {
            return 99;
        }

        std::array<uint8_t, 33> row{};
        for (size_t j = 0; j <= len2; ++j) {
            row[j] = static_cast<uint8_t>(j);
        }

        for (size_t i = 1; i <= len1; ++i) {
            uint8_t prev_diag = row[0];
            row[0] = static_cast<uint8_t>(i);
            for (size_t j = 1; j <= len2; ++j) {
                const uint8_t saved = row[j];
                const uint8_t cost = (s1[i - 1] == s2[j - 1]) ? 0u : 1u;
                row[j] = std::min({static_cast<uint8_t>(row[j] + 1),
                                   static_cast<uint8_t>(row[j - 1] + 1),
                                   static_cast<uint8_t>(prev_diag + cost)});
                prev_diag = saved;
            }
        }
        return static_cast<int>(row[len2]);
    }

    std::vector<std::string> tokenize(std::string_view str) {
        std::vector<std::string> tokens;
        std::string current;
        for (char c : str) {
            const unsigned char u = static_cast<unsigned char>(c);
            if (std::isalnum(u) || c == '+' || c == '-') {
                current.push_back(static_cast<char>(std::tolower(u)));
            } else if (!current.empty()) {
                tokens.push_back(std::move(current));
                current.clear();
            }
        }
        if (!current.empty()) {
            tokens.push_back(std::move(current));
        }
        return tokens;
    }

    std::vector<SearchItem> build_idx(const std::vector<model::Repository>& repos) {
        std::vector<SearchItem> index;
        for (const auto& r : repos) {
            for (const auto& cat : r.categories) {
                for (const auto& pkg : cat.packages) {
                    SearchItem item;
                    item.pkg = &pkg;
                    item.id_lower = to_lower(pkg.id);
                    item.name_lower = to_lower(pkg.name);

                    auto id_t = tokenize(pkg.id);
                    auto name_t = tokenize(pkg.name);
                    item.id_name_tokens.reserve(id_t.size() + name_t.size());
                    item.id_name_tokens.insert(item.id_name_tokens.end(), std::make_move_iterator(id_t.begin()),
                                               std::make_move_iterator(id_t.end()));
                    item.id_name_tokens.insert(item.id_name_tokens.end(), std::make_move_iterator(name_t.begin()),
                                               std::make_move_iterator(name_t.end()));
                    std::sort(item.id_name_tokens.begin(), item.id_name_tokens.end());
                    item.id_name_tokens.erase(std::unique(item.id_name_tokens.begin(), item.id_name_tokens.end()),
                                              item.id_name_tokens.end());

                    item.desc_tokens = tokenize(pkg.description);
                    std::sort(item.desc_tokens.begin(), item.desc_tokens.end());
                    item.desc_tokens.erase(std::unique(item.desc_tokens.begin(), item.desc_tokens.end()),
                                           item.desc_tokens.end());

                    index.push_back(std::move(item));
                }
            }
        }
        return index;
    }

    std::vector<const model::Package*> search(const std::vector<SearchItem>& index, std::string_view query) {
        const auto q_tokens = tokenize(query);
        if (q_tokens.empty()) {
            return {};
        }
        const std::string raw_lower = to_lower(query);

        struct Ranked {
            int score;
            const model::Package* pkg;
        };
        std::vector<Ranked> scored;
        for (const auto& item : index) {
            if (const int s = score_item(item, raw_lower, q_tokens); s > 0) {
                scored.push_back({s, item.pkg});
            }
        }

        std::stable_sort(scored.begin(), scored.end(),
                         [](const Ranked& a, const Ranked& b) { return a.score > b.score; });

        std::vector<const model::Package*> results;
        results.reserve(scored.size());
        for (const auto& r : scored) {
            results.push_back(r.pkg);
        }
        return results;
    }

} // namespace ocapps::search
