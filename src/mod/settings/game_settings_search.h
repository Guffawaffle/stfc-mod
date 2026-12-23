#pragma once
#include "settings_search.h"
#include <set>

namespace mod_settings
{
// The game computes visibility per option. A disabled category must not make
// its children reachable through a search on the parent page.
enum class GameOptionState : int32_t { Visible, Disabled, Hidden };
struct GameSearchOption {
  GameOptionState state;
  bool            category;
  std::string     label, identifier;
};

// Project a list for the current panel. Keep the original contexts, order,
// parent links and callbacks intact. An empty query restores direct children.
template <class Row, class Host>
std::optional<std::vector<Row*>> GameSearchRows(Host& host, Row* scope, Row* mod_root, std::string_view query)
{
  query = StripAsciiWhitespace(query);
  std::istringstream       input(SearchWords(query.substr(0, SettingsSearch::QueryLimit)));
  std::vector<std::string> terms;
  for (std::string term; input >> term;)
    terms.push_back(std::move(term));

  std::vector<Row*> rows;
  std::set<Row*>    seen{scope};
  const auto        visit = [&](auto& self, Row* parent, const std::string& path, int depth) -> bool {
    if (depth >= 16)
      return false;
    const auto children = host.Children(parent);
    if (!children)
      return false;
    for (Row* row : *children) {
      if (!row || !seen.insert(row).second || seen.size() > 2048)
        return false;
      const auto option = host.Read(row, parent, !query.empty() && row != mod_root);
      if (!option)
        return false;
      if (option->state != GameOptionState::Visible && option->state != GameOptionState::Disabled)
        continue;
      if (query.empty()) {
        rows.push_back(row);
        continue;
      }
      if (row == mod_root) {
        // Never project mod controls outside the visit that owns them.
        if (host.ModMatches(query))
          rows.push_back(row);
        continue;
      }
      const auto words = path + " " + SearchWords(option->label) + " " + SearchWords(option->identifier);
      if (option->category) {
        if (option->state == GameOptionState::Visible && !self(self, row, words, depth + 1))
          return false;
      } else if (!terms.empty() && std::ranges::all_of(terms, [&](const auto& word) { return words.contains(word); })) {
        rows.push_back(row);
      }
    }
    return true;
  };
  if (!visit(visit, scope, {}, 0))
    return std::nullopt;
  return rows;
}
} // namespace mod_settings
