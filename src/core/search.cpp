#include "ocapps/core/search.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <vector>

namespace ocapps::search {

    int get_edit_distance(std::string_view s1, std::string_view s2)
    {
        size_t len1 = s1.size();
        size_t len2 = s2.size();

        if (len1 > 32 || len2 > 32)
            return 99;

        std::array<std::array<int, 33>, 33> dp;

        for (size_t i = 0; i <= len1; ++i)
            dp[i][0] = static_cast<int>(i);

        for (size_t j = 0; j <= len2; ++j)
            dp[0][j] = static_cast<int>(j);

        for (size_t i = 1; i <= len1; ++i)
        {
            for (size_t j = 1; j <= len2; ++j)
            {
                int cost = (s1[i - 1] == s2[j - 1]) ? 0 : 1;
                dp[i][j] = std::min({dp[i - 1][j] + 1, dp[i][j - 1] + 1, dp[i - 1][j - 1] + cost});
            }
        }

        return dp[len1][len2];
    }

    std::vector<std::string> tokenize(std::string_view str)
    {
        std::vector<std::string> tokens;
        std::string current;

        for (char c : str)
        {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-')
                current.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            else if (!current.empty())
            {
                tokens.push_back(current);
                current.clear();
            }
        }

        if (!current.empty())
            tokens.push_back(std::move(current));

        return tokens;
    }

    std::vector<SearchItem> build_idx(const std::vector<model::Repository>& repos)
    {
        std::vector<SearchItem> index;

        for (const auto& r : repos)
        {
            for (const auto& cat : r.categories)
            {
                for (const auto& app : cat.apps)
                {
                    SearchItem item;
                    item.app = &app;
                    auto id_t = tokenize(app.id);
                    auto name_t = tokenize(app.name);
                    auto desc_t = tokenize(app.description);

                    item.tokens.insert(item.tokens.end(), id_t.begin(), id_t.end());
                    item.tokens.insert(item.tokens.end(), name_t.begin(), name_t.end());
                    item.tokens.insert(item.tokens.end(), desc_t.begin(), desc_t.end());

                    std::sort(item.tokens.begin(), item.tokens.end());
                    item.tokens.erase(std::unique(item.tokens.begin(), item.tokens.end()), item.tokens.end());

                    index.push_back(std::move(item));
                }
            }
        }

        return index;
    }

    namespace {
        bool is_fuzzy_match(const std::string& query, const std::string& token)
        {
            if (token.find(query) != std::string_view::npos)
                return true;

            size_t q_len = query.size();
            size_t a_len = token.size();

            if (q_len <= 3 || a_len <= 3)
                return false;

            int max_d = 0;
            if (q_len >= 4 && q_len <= 5)
                max_d = 1;
            else if (q_len >= 6)
                max_d = 2;

            if (std::abs(static_cast<int>(q_len) - static_cast<int>(a_len)) > max_d)
                return false;

            return get_edit_distance(query, token) <= max_d;
        }

        bool match_app(const SearchItem& item, const std::vector<std::string>& query)
        {
            for (const auto& token : query)
            {
                bool match = false;
                for (const auto& item_token : item.tokens)
                {
                    if (is_fuzzy_match(token, item_token))
                    {
                        match = true;
                        break;
                    }
                }
                if (!match)
                    return false;
            }
            return true;
        }
    } // namespace

    std::vector<const model::Application*> search(const std::vector<SearchItem>& index, std::string_view query)
    {
        std::vector<const model::Application*> results;
        auto query_t = tokenize(query);

        if (query_t.empty())
            return results;

        for (const auto& item : index)
        {
            if (match_app(item, query_t))
                results.push_back(item.app);
        }

        return results;
    }

} // namespace ocapps::search
