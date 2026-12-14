#pragma once
#include "page_catalog.h"
#include "text.h"
#include <cctype>
#include <sstream>

namespace mod_settings
{
inline std::string SearchWords(std::string_view text)
{
  std::string result;
  for (unsigned char c : text)
    // TOML underscores, dots and UI spaces should be interchangeable. Preserve
    // UTF-8 bytes; current catalog labels/keys use ASCII for searchable words.
    result += c == '_' || c == '.' || c == '-' ? ' ' : static_cast<char>(std::tolower(c));
  return result;
}
struct SettingsSearchEntry {
  std::string                   page, item, label, location, key, words;
  ActionSetting::SearchBindings search_bindings;
};
class SettingsSearch
{
public:
  static constexpr std::size_t ResultLimit = 32;
  static constexpr int         QueryLimit  = 128;
  void                         Build(const std::vector<PageCatalog::Page>& pages)
  {
    entries_.clear();
    const auto path = [&](const PageCatalog::Page& page) {
      std::string text   = page.label;
      auto        parent = page.parent;
      for (std::size_t depth = 0; depth < pages.size() && parent != "community_mod.settings"; ++depth) {
        auto it = std::ranges::find(pages, parent, &PageCatalog::Page::id);
        if (it == pages.end())
          break;
        text   = it->label + " > " + text;
        parent = it->parent;
      }
      return text;
    };
    for (const auto& page : pages) {
      const auto               location = path(page);
      std::vector<std::string> seen;
      // A compound editor owns one key. Its other settings are still searchable on their own.
      if (page.metadata) {
        seen.push_back(page.metadata->TomlKey());
        Add(page.id, {}, page.label, location, seen.back(), page.metadata->description);
      }
      std::string section;
      for (const auto& item : page.items)
        std::visit(
            [&](const auto& value) {
              using T = std::decay_t<decltype(value)>;
              if constexpr (std::is_same_v<T, PageCatalog::Heading>) {
                section = value.label;
              } else {
                const auto& setting = [&]() -> const auto& {
                  if constexpr (std::is_same_v<T, BooleanSetting*> || std::is_same_v<T, ActionSetting*>)
                    return *value;
                  else
                    return value->state();
                }();
                const SettingMetadata* metadata = nullptr;
                std::string            label;
                if constexpr (std::is_same_v<T, ActionSetting*>) {
                  metadata = setting.metadata;
                  label    = setting.label;
                  if (!metadata)
                    return;
                } else {
                  metadata = &setting.metadata();
                  label    = setting.label();
                  if constexpr (std::is_same_v<T, SliderSetting*>)
                    if (value->exact_editor)
                      label = value->exact_editor->label;
                }
                const auto key = metadata->TomlKey();
                if (!key.empty()) {
                  if (std::ranges::find(seen, key) != seen.end())
                    return;
                  seen.push_back(key);
                }
                Add(page.id, setting.id(), label, location + (section.empty() ? "" : " > " + section), key,
                    metadata->description);
                if constexpr (std::is_same_v<T, ActionSetting*>)
                  entries_.back().search_bindings = setting.search_bindings;
              }
            },
            item);
    }
  }
  std::vector<const SettingsSearchEntry*> Find(std::string_view query) const
  {
    query = StripAsciiWhitespace(query.substr(0, QueryLimit));
    if (query.empty())
      return {};
    const auto split = [](const std::string& text) {
      std::vector<std::string> words;
      std::istringstream       input{text};
      for (std::string word; input >> word;)
        words.push_back(std::move(word));
      return words;
    };
    const auto exact  = SearchWords(query);
    const auto tokens = split(exact);
    const auto chord  = ChordText(query);
    struct Term {
      std::vector<std::string> words;
      std::string              binding;
    };
    std::vector<Term> terms;
    for (const auto& term : split(std::string(query)))
      terms.push_back({split(SearchWords(term)), ChordText(term)});
    // Standalone separator keys must survive the normalization used for names.
    const bool requires_binding = std::ranges::any_of(terms, [](const Term& term) { return term.words.empty(); });

    // Keep single-key searches visible within the result limit. Preserve catalog
    // order within exact names, exact bindings and broader matches.
    std::vector<const SettingsSearchEntry*> result, bound, broad;
    for (const auto& entry : entries_) {
      const auto matches_words = [&](const std::vector<std::string>& words) {
        return !words.empty()
               && std::ranges::all_of(words, [&](const auto& word) { return entry.words.contains(word); });
      };
      bool       found = !requires_binding && matches_words(tokens);
      const auto name  = std::string_view(entry.key).substr(entry.key.find('.') + 1);
      if (found
          && (SearchWords(entry.key) == exact || SearchWords(name) == exact || SearchWords(entry.label) == exact)) {
        result.push_back(&entry);
        continue;
      }
      if (entry.search_bindings && !chord.empty()) {
        auto keys = entry.search_bindings();
        for (auto& key : keys)
          key = ChordText(key);
        if (std::ranges::contains(keys, chord)) {
          bound.push_back(&entry);
          continue;
        }
        // Joined keys match within one alternative. Space-separated words
        // can describe different bindings or the action itself.
        found = found || std::ranges::all_of(terms, [&](const Term& term) {
                  return matches_words(term.words)
                         || (!term.binding.empty()
                             && std::ranges::any_of(keys, [&](const auto& key) { return key.contains(term.binding); }));
                });
      }
      if (found)
        broad.push_back(&entry);
    }
    result.insert(result.end(), bound.begin(), bound.end());
    result.insert(result.end(), broad.begin(), broad.end());
    return result;
  }

private:
  // Rank CTRL-G, Ctrl+G and Ctrl G equally for exact hits. Keep punctuation keys,
  // including a trailing +, distinct from modifier separators.
  static std::string ChordText(std::string_view text)
  {
    auto result = AsciiStrToLower(text);
    std::erase_if(result, [](char c) { return c == '-' || c == ' ' || c == '\t' || c == '+'; });
    if (text == "-" || text.ends_with("--") || text.ends_with("+-"))
      result += "minus";
    if (text.ends_with('+'))
      result += '+';
    return result;
  }
  void Add(std::string page, std::string item, std::string label, std::string location, std::string key,
           std::string_view description = {})
  {
    auto words = SearchWords(label + " " + key + " " + location + " " + std::string(description));
    entries_.push_back(
        {std::move(page), std::move(item), std::move(label), std::move(location), std::move(key), std::move(words)});
  }
  std::vector<SettingsSearchEntry> entries_;
};
} // namespace mod_settings
