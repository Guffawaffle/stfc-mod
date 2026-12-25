#pragma once

#include "settings/sync_destinations.h"

namespace sync_settings
{
// Presentation and navigation use only named button slots. Neither tokens nor full URLs reach TMP.
struct Button {
  std::string label;
  bool        selected = false;
  bool        active   = true;
};
struct Editor {
  enum class Page { Setup, Add, Data, Review, Remove };
  explicit Editor(Draft& value)
      : draft(value)
      , page(value.rows.empty() ? Page::Add : Page::Setup)
  {
  }
  Draft&                  draft;
  Page                    page;
  size_t                  index = 0, group = 0;
  std::string             hint;
  static constexpr size_t review = 20;
  const Route*            Selected() const
  { return index < draft.rows.size() ? &draft.rows[index] : nullptr; }
  std::string Problem() const
  {
    if (!draft.Changed())
      return "No changes yet.";
    return Invalid(draft.rows);
  }
  std::vector<std::string> review_pages;
  size_t                   review_index = 0;
  void                     PrepareReview()
  {
    review_index = 0;
    review_pages.clear();
    auto append = [&](const Route& r, bool removed) {
      const auto  previous = std::ranges::find(draft.original, r.id, &Route::id);
      const auto  tag      = removed ? "Remove" : !r.enabled ? "Paused" : "Enabled";
      const auto  title    = "#" + std::to_string(r.id) + "  ·  " + tag;
      std::string host     = Host(r);
      // Keep the whole recipient readable, including long custom hosts.
      std::string wrapped;
      for (size_t n = 0; n < host.size(); n += 22)
        wrapped += host.substr(n, 22) + "\n";
      if (host.size() > 66) {
        for (size_t n = 0; n < wrapped.size(); n += 184)
          review_pages.push_back(title + "  ·  Host\n" + wrapped.substr(n, 184));
        wrapped = "Host on preceding page\n";
      }
      std::string text = title + "\n" + wrapped;
      if (removed)
        text += "The saved token will be removed.";
      else {
        if (previous == draft.original.end())
          text += "New destination\n";
        else if (previous->target.token != r.target.token)
          text += r.target.token.empty() ? "Clear token\n" : "Replace token\n";
        if (!Count(r))
          text += "No categories";
        size_t count = 0;
        for (size_t k = 0; k < SyncOptions.size(); ++k)
          if (r.target.*SyncOptions[k].option) {
            if (count == 8) {
              review_pages.push_back(text);
              text  = title + "  ·  More data\n" + wrapped;
              count = 0;
            }
            if (count++)
              text += ", ";
            text += categories[k];
          }
      }
      review_pages.push_back(text);
    };
    for (auto& r : draft.rows)
      append(r, false);
    for (auto& r : draft.original)
      if (std::ranges::find(draft.rows, r.id, &Route::id) == draft.rows.end())
        append(r, true);
  }
  bool CanApply() const
  { return page == Page::Review && review_index + 1 == review_pages.size() && Problem().empty(); }
  std::string Position() const
  {
    if (page == Page::Add)
      return "Add a destination";
    if (page == Page::Review)
      return "Review " + std::to_string(review_index + 1) + " of " + std::to_string(review_pages.size());
    if (!Selected())
      return "No destinations";
    return "Destination " + std::to_string(index + 1) + " of " + std::to_string(draft.rows.size());
  }
  Button Control(size_t n) const
  {
    auto* r = Selected();
    if (n == review) {
      if (page == Page::Review)
        return {"Back to settings"};
      return {"Review changes", false, draft.Changed() && page != Page::Remove};
    }
    if (page == Page::Review) {
      if (n == 0)
        return {"Previous", false, review_index > 0};
      if (n == 1)
        return {"Next", false, review_index + 1 < review_pages.size()};
      return {};
    }
    if (page == Page::Remove) {
      if (n == 0)
        return {"Keep"};
      if (n == 1)
        return {"Remove"};
      return {};
    }
    if (page == Page::Add) {
      if (n == 0)
        return {"Spock's Club"};
      if (n == 1)
        return {"STFC Data"};
      if (n == 2)
        return {"Next Spock's"};
      if (n == 3)
        return {"Paste URL"};
      if (n == 4 && !draft.rows.empty())
        return {"Back"};
      return {};
    }
    if (!r)
      return {};
    if (n == 0 || n == 1)
      return {n ? "Next" : "Previous", false, draft.rows.size() > 1};
    if (n == 2)
      return {"Add", false, draft.rows.size() < max_routes};
    if (n == 3)
      return {"Remove"};
    if (n == 4 || n == 5)
      return {n == 4 ? "Setup" : "Data", page == (n == 4 ? Page::Setup : Page::Data)};
    if (page == Page::Setup) {
      if (n == 6)
        return {r->target.token.empty() ? "Paste token" : "Replace token"};
      if (n == 7)
        return {r->enabled ? "Enabled" : "Paused", r->enabled, Ready(*r)};
      if (n == 8)
        return {"Clear token", false, !r->target.token.empty()};
    } else {
      if (n < 10)
        return {std::string(groups[n - 6]), group == n - 6};
      const size_t k = boundaries[group] + n - 10;
      if (k < boundaries[group + 1]) {
        const auto i = indices[k];
        return {std::string(categories[i]), r->target.*SyncOptions[i].option};
      }
    }
    return {};
  }
  std::string Summary() const
  {
    if (page == Page::Review) {
      size_t added = 0, edited = 0, removed = 0;
      for (auto& r : draft.rows) {
        auto before = std::ranges::find(draft.original, r.id, &Route::id);
        if (before == draft.original.end())
          ++added;
        else if (r != *before)
          ++edited;
      }
      removed = draft.original.size() + added - draft.rows.size();
      return std::to_string(added) + " new   " + std::to_string(edited) + " edited   " + std::to_string(removed)
             + " removed";
    }
    if (page == Page::Remove)
      return "Remove from this account?";
    if (page == Page::Add)
      return "Choose a service or paste an HTTPS URL.";
    auto* r = Selected();
    if (!r)
      return "No web uploads";
    return std::string(r->enabled ? "Enabled" : "Paused") + "    ·    Token "
           + (r->target.token.empty() ? "missing" : "set");
  }
  std::string Preview() const
  {
    if (page == Page::Add)
      return "Each destination gets its own token and data choices.\n\nNew destinations start paused.\n\nPaste URL "
             "accepts an HTTPS host and path without a query or password.";
    if (page == Page::Review) {
      return review_pages.at(review_index);
    }
    auto* r = Selected();
    if (!r)
      return "No web destinations on this account.";
    if (page == Page::Remove)
      return DisplayName(*r)
             + "\n\nRemove this destination and its saved token on Apply. Local exports stay as they are.";
    std::string out = DisplayName(*r) + "\n\n" + (r->enabled ? "Will send" : "Selected while paused") + "  ·  "
                      + std::to_string(Count(*r)) + " of " + std::to_string(SyncOptions.size()) + "\n";
    for (size_t i = 0; i < SyncOptions.size(); ++i)
      if (r->target.*SyncOptions[i].option) {
        if (out.back() != '\n')
          out += ", ";
        out += categories[i];
      }
    if (!Count(*r))
      out += "Choose categories under Data.";
    if (page == Page::Setup && !Ready(*r))
      out += "\n\nA token and data are required to enable.";
    return out;
  }
  static std::string DisplayName(const Route& r)
  {
    auto name = Host(r);
    if (name.size() > 34)
      name = name.substr(0, 14) + "…" + name.substr(name.size() - 16);
    return "#" + std::to_string(r.id) + "  " + name;
  }
  void Click(size_t n, std::string (*paste)())
  {
    const auto b = Control(n);
    if (b.label.empty() || !b.active)
      return;
    hint.clear();
    if (n == review) {
      if (page == Page::Review)
        page = Selected() ? Page::Setup : Page::Add;
      else {
        PrepareReview();
        page = Page::Review;
      }
      return;
    }
    if (page == Page::Review) {
      if (n == 0)
        --review_index;
      else
        ++review_index;
      return;
    }
    if (page == Page::Add) {
      if (n == 4) {
        page = Page::Setup;
        return;
      }
      if (!draft.Add(n == 3 ? paste() : std::string(services[n]))) {
        hint = "Check the HTTPS URL.";
        return;
      }
      index = draft.rows.size() - 1;
      group = 0;
      page  = Page::Setup;
      return;
    }
    if (page == Page::Remove) {
      if (n == 1) {
        draft.rows.erase(draft.rows.begin() + index);
        if (index && index == draft.rows.size())
          --index;
      }
      page = Selected() ? Page::Setup : Page::Add;
      return;
    }
    if (n <= 1) {
      index = (index + (n ? 1 : draft.rows.size() - 1)) % draft.rows.size();
      return;
    }
    if (n == 2) {
      page = Page::Add;
      return;
    }
    if (n == 3) {
      page = Page::Remove;
      return;
    }
    if (n == 4 || n == 5) {
      page = n == 4 ? Page::Setup : Page::Data;
      return;
    }
    auto& r = draft.rows[index];
    if (page == Page::Setup) {
      if (n == 6)
        hint = draft.SetToken(index, paste()) ? "Token set. Review before enabling." : "Invalid token on clipboard.";
      if (n == 7)
        r.enabled = !r.enabled;
      if (n == 8) {
        r.target.token.clear();
        r.enabled = false;
      }
    } else if (n < 10)
      group = n - 6;
    else {
      auto& option = r.target.*SyncOptions[indices[boundaries[group] + n - 10]].option;
      option       = !option;
      if (!Count(r))
        r.enabled = false;
    }
  }
};
} // namespace sync_settings
