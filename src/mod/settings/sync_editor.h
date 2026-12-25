#pragma once

#include "settings/sync_destinations.h"

namespace sync_settings
{
struct Button {
  std::string label;
  bool        selected = false;
  bool        active   = true;
};

// A single operation owns the draft. Browsing cannot modify it. The two native
// footer buttons are the only way into an edit or across a confirmation.
struct Editor {
  enum class Page { List, Services, Edit, Add, Remove, ConfirmAdd, ConfirmFile, ConfirmOn };
  enum class Result { Stay, Commit, Close };
  static constexpr size_t visible = 6, prev = 6, next = 7, add = 8, remove = 9, connection = 10, groups_begin = 11,
                          choices = 15, token = 25, power = 26, clear = 27, controls = 28;
  explicit Editor(Draft& value)
      : draft(value)
  {
  }
  Draft&      draft;
  Page        page  = Page::List;
  size_t      index = 0, tab = 0, prior = 0;
  std::string hint, chosen;
  FileRow     file{};
  size_t      Size() const
  { return draft.files.size() + draft.rows.size(); }
  bool Shared() const
  { return index < draft.files.size() && page != Page::Services; }
  bool Editing() const
  { return page == Page::Edit || page == Page::Add; }
  bool Confirming() const
  { return page == Page::ConfirmAdd || page == Page::ConfirmFile || page == Page::ConfirmOn || page == Page::Remove; }
  const FileRow& File() const
  { return page == Page::List || page == Page::Remove ? draft.files.at(index) : file; }
  const Route& Account() const
  { return draft.rows.at(index - draft.files.size()); }
  const SyncConfig& Data() const
  { return Shared() ? File().data : static_cast<const SyncConfig&>(Account().target); }
  bool On() const
  { return Shared() ? (!File().paused && SelectedCount(File().data)) : Account().enabled; }
  bool HasToken() const
  { return Shared() || !Account().target.token.empty(); }
  std::string Name(size_t i) const
  {
    const auto& host_name = [&](size_t at) {
      if (at < draft.files.size())
        return draft.files[at].name;
      const auto& r       = draft.rows.at(at - draft.files.size());
      auto        service = Service(r.target.url);
      return service == "Custom service" ? Host(r) : std::string(service);
    };
    auto host = host_name(i);
    if (host.size() > 25)
      host = host.substr(0, 10) + "…" + host.substr(host.size() - 12);
    return host;
  }
  std::string Position() const
  {
    if (page == Page::List)
      return Size() > visible ? "Destinations   " + std::to_string(index / visible + 1) + " / "
                                    + std::to_string((Size() + visible - 1) / visible)
                              : "Destinations";
    if (page == Page::Services)
      return "Choose a service";
    if (page == Page::Add)
      return "New destination";
    if (page == Page::Edit)
      return "Edit destination";
    if (page == Page::Remove)
      return "Remove destination?";
    if (page == Page::ConfirmAdd)
      return "Add destination?";
    if (page == Page::ConfirmOn)
      return "Turn uploads on?";
    return "Change shared settings?";
  }
  std::string Scope() const
  {
    if (Shared())
      return File().line ? "TOML line " + std::to_string(File().line) + " · All accounts"
                         : "TOML · All accounts using this file";
    return draft.named_profile ? "This account · Launcher profile" : "This account only";
  }
  std::string Summary() const
  {
    if (page == Page::Services)
      return "Add to this account";
    if (!Size())
      return "No web destinations";
    return std::string(On() ? "On" : "Paused") + "   ·   " + (HasToken() ? "Token set" : "Token missing");
  }
  std::string Preview() const
  {
    if (page == Page::Services)
      return chosen.empty() ? "Choose a preset or copy a trusted HTTPS URL and select Paste URL.\n\nNothing is added "
                              "until you confirm."
                            : std::string(Service(chosen))
                                  + "\n\nNext, choose data and set a token. You can save without a token while paused.";
    if (!Size())
      return "Add a service to choose the data it receives. Local export works separately.";
    std::string out = std::to_string(index + 1) + ". " + Name(index);
    if (Shared() || Service(Account().target.url) == "Custom service") {
      auto host = Shared() ? File().name : Host(Account());
      if (host.size() > 25 && Confirming()) {
        out.clear();
        for (size_t n = 0; n < host.size(); n += 24)
          out += host.substr(n, 24) + "\n";
        return out;
      }
    }
    out += "\n\n" + std::to_string(SelectedCount(Data())) + " categories selected\n";
    bool first = true;
    for (size_t k = 0; k < SyncOptions.size(); ++k)
      if (Data().*SyncOptions[k].option) {
        if (!first)
          out += ", ";
        out += categories[k];
        first = false;
      }
    if (first)
      out += "No data selected.";
    return out;
  }
  std::string Notice() const
  {
    if (page == Page::Services || !Size())
      return "A paused destination sends nothing.";
    if (page == Page::Remove)
      return Shared() ? "Clears this token from the shared settings file."
                      : "Removes the saved token for this account.";
    if (Confirming())
      return On() ? "Cached data can be sent immediately." : "No uploads while paused.";
    if (Shared())
      return "Changes affect everyone using this file.";
    if (page == Page::List)
      return "Only this account uses these settings.";
    if (!HasToken())
      return "Paste a token under Connection to turn on uploads.";
    if (!SelectedCount(Data()))
      return "Select a data category to turn on uploads.";
    return On() ? "Selected categories will sync." : "Turn uploads on under Connection when ready.";
  }
  std::string Explain() const
  {
    if (page == Page::Remove)
      return Shared()
                 ? "This stops this destination for all accounts using this file. Local exports stay as they are."
                 : "This stops uploads for this account. Your other destinations and local files stay as they are.";
    if (page == Page::ConfirmFile)
      return "This destination is shared. Save these choices to the settings file for every account using it?";
    if (page == Page::ConfirmAdd)
      return On() ? "Add this destination and start uploads for this account?"
                  : "Save this destination as paused for this account? You can enable it later.";
    if (page == Page::ConfirmOn)
      return "This service will receive the selected data for this account.";
    return {};
  }
  std::string Problem() const
  {
    if (!Editing() && !Confirming())
      return {};
    if (page == Page::Remove)
      return {};
    if (Shared())
      return file == draft.files.at(index) ? "No changes yet." : "";
    if (draft.rows == draft.original)
      return "No changes yet.";
    if (!ValidUrl(Account().target.url))
      return "Check the HTTPS URL.";
    if (Account().enabled && MatchesFile(*Config::Sync::Get(), Account()))
      return "Already set in TOML. Edit the existing destination.";
    return Invalid(draft.rows);
  }
  std::string Guidance() const
  {
    if (!hint.empty())
      return hint;
    if (page == Page::List)
      return Size() ? "Select a destination to see its settings." : "";
    if (page == Page::Services)
      return "Use an HTTPS host and path without a query or password.";
    if (Editing()) {
      if (auto issue = Problem(); !issue.empty())
        return issue;
      if (tab)
        return "Green categories are selected.";
      return Shared() ? "The existing token stays in TOML." : "Paste only a token from this service.";
    }
    return {};
  }
  std::string Left() const
  {
    if (page == Page::List)
      return "CLOSE";
    if (page == Page::Services || page == Page::Add || Confirming())
      return page == Page::Remove ? "KEEP" : "BACK";
    return "CANCEL";
  }
  Button Primary() const
  {
    if (page == Page::List)
      return {Size() ? "EDIT" : "ADD DESTINATION"};
    if (page == Page::Services)
      return {"CONTINUE", false, !chosen.empty()};
    if (page == Page::Remove)
      return {"REMOVE"};
    if (page == Page::ConfirmAdd)
      return {"CONFIRM ADD", false, Problem().empty()};
    if (page == Page::ConfirmFile)
      return {"SAVE TO TOML", false, Problem().empty()};
    if (page == Page::ConfirmOn)
      return {"TURN ON", false, Problem().empty()};
    return {(page == Page::Add || Shared() || Enabling()) ? "CONTINUE" : "SAVE CHANGES", false, Problem().empty()};
  }
  bool Enabling() const
  {
    if (Shared() || page == Page::Add || page == Page::ConfirmAdd)
      return false;
    const auto& old = draft.original.at(index - draft.files.size());
    return On() && (!old.enabled || old.target.token != Account().target.token);
  }
  Button Control(size_t n) const
  {
    if (page == Page::List) {
      if (n < visible) {
        size_t i = index / visible * visible + n;
        if (i >= Size())
          return {};
        const bool file_row = i < draft.files.size();
        const bool enabled  = file_row ? (!draft.files[i].paused && SelectedCount(draft.files[i].data))
                                       : draft.rows[i - draft.files.size()].enabled;
        return {std::to_string(i + 1) + ". " + Name(i) + (enabled ? "  ·  On" : "  ·  Paused"), i == index};
      }
      if ((n == prev || n == next) && Size() > visible)
        return {n == prev ? "Previous" : "Next", false,
                n == prev ? index >= visible : (index / visible + 1) * visible < Size()};
      if (n == add && Size())
        return {"Add destination…", false, draft.rows.size() < max_routes};
      if (n == remove && Size())
        return {"Remove…"};
      return {};
    }
    if (page == Page::Services) {
      if (n < services.size())
        return {std::string(service_names[n]), chosen == services[n]};
      if (n == services.size())
        return {"Paste URL", !chosen.empty() && Service(chosen) == "Custom service"};
      return {};
    }
    if (!Editing())
      return {};
    if (n == connection)
      return {"Connection", tab == 0};
    if (n >= groups_begin && n < choices)
      return {std::string(groups[n - groups_begin]), tab == n - groups_begin + 1};
    if (!tab) {
      if (n == power)
        return {On() ? "Pause uploads" : "Turn uploads on", On(), On() || (HasToken() && SelectedCount(Data()))};
      if (n == token && !Shared())
        return {HasToken() ? "Replace token" : "Paste token"};
      if (n == clear && !Shared() && HasToken())
        return {"Clear token"};
    } else if (n >= choices && n < token) {
      const size_t k = boundaries[tab - 1] + n - choices;
      if (k < boundaries[tab]) {
        auto i = indices[k];
        return {std::string(categories[i]), Data().*SyncOptions[i].option};
      }
    }
    return {};
  }
  void Browse()
  {
    draft.rows = draft.original;
    draft.file_change.reset();
    draft.reviewed = false;
    index          = prior;
    tab            = 0;
    hint.clear();
    chosen.clear();
    page = Page::List;
  }
  void Click(size_t n, std::string (*paste)())
  {
    auto b = Control(n);
    if (b.label.empty() || !b.active)
      return;
    hint.clear();
    if (page == Page::List) {
      if (n < visible)
        index = index / visible * visible + n;
      else if (n == prev)
        index = (index / visible - 1) * visible;
      else if (n == next)
        index = (index / visible + 1) * visible;
      else {
        prior = index;
        page  = n == remove ? Page::Remove : Page::Services;
      }
      return;
    }
    if (page == Page::Services) {
      chosen = n == services.size() ? paste() : std::string(services[n]);
      if (!ValidUrl(chosen)) {
        chosen.clear();
        hint = "Check the HTTPS URL.";
        return;
      }
      if (n < services.size()
          && std::ranges::any_of(draft.files, [&](const auto& f) { return f.name == service_names[n]; }))
        hint = "Already in TOML. Use Edit to change that destination.";
      return;
    }
    if (n == connection || (n >= groups_begin && n < choices)) {
      tab = n == connection ? 0 : n - groups_begin + 1;
      return;
    }
    if (tab) {
      auto  i      = indices[boundaries[tab - 1] + n - choices];
      auto& data   = Shared() ? file.data : static_cast<SyncConfig&>(draft.rows.at(index - draft.files.size()).target);
      auto& choice = data.*SyncOptions[i].option;
      if (Shared() && !SelectedCount(data))
        file.paused = true;
      choice = !choice;
      if (!SelectedCount(data)) {
        if (Shared())
          file.paused = true;
        else
          draft.rows.at(index - draft.files.size()).enabled = false;
      }
      return;
    }
    if (Shared()) {
      file.paused = On();
      return;
    }
    const size_t offset = index - draft.files.size();
    auto&        r      = draft.rows.at(offset);
    if (n == power)
      r.enabled = !r.enabled;
    if (n == token)
      hint = draft.SetToken(offset, paste()) ? "Token set. Uploads are paused." : "Invalid token on clipboard.";
    if (n == clear) {
      r.target.token.clear();
      r.enabled = false;
    }
  }
  Result Footer(bool primary)
  {
    if (draft.reviewed)
      return Result::Stay;
    if (!primary) {
      if (page == Page::List)
        return Result::Close;
      if (page == Page::ConfirmAdd)
        page = Page::Add;
      else if (page == Page::ConfirmFile || page == Page::ConfirmOn)
        page = Page::Edit;
      else if (page == Page::Add) {
        Browse();
        page = Page::Services;
      } else
        Browse();
      return Result::Stay;
    }
    if (!Primary().active)
      return Result::Stay;
    hint.clear();
    if (page == Page::List) {
      prior = index;
      if (Shared())
        file = draft.files.at(index);
      page = Size() ? Page::Edit : Page::Services;
      return Result::Stay;
    }
    if (page == Page::Services) {
      if (!draft.Add(chosen)) {
        hint = "Cannot add this destination.";
        return Result::Stay;
      }
      index = Size() - 1;
      tab   = 0;
      page  = Page::Add;
      return Result::Stay;
    }
    if (page == Page::Add) {
      page = Page::ConfirmAdd;
      return Result::Stay;
    }
    if (page == Page::Edit && (Shared() || Enabling())) {
      page = Shared() ? Page::ConfirmFile : Page::ConfirmOn;
      return Result::Stay;
    }
    if (Shared())
      draft.file_change = FileChange{index, File(), page == Page::Remove};
    else if (page == Page::Remove)
      draft.rows.erase(draft.rows.begin() + (index - draft.files.size()));
    draft.reviewed = true;
    return Result::Commit;
  }
};
} // namespace sync_settings
