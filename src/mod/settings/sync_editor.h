#pragma once

#include "settings/sync_destinations.h"

namespace sync_settings
{
struct ControlState {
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
                          choices = 15, token = 25, power = 26, clear = 27, defaults = 28, controls = 29;
  static constexpr size_t tabs = choices - connection;
  static_assert(tabs == groups.size() + 1 && groups_begin == connection + 1);
  static constexpr bool IsTab(size_t n)
  { return n >= connection && n < choices; }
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
  std::string_view Section() const
  { return Editing() && tab ? groups[tab - 1] : ""; }
  std::string SectionCount() const
  {
    if (Section().empty())
      return {};
    const auto  first = boundaries[tab - 1], end = boundaries[tab];
    const auto& data     = Data();
    size_t      selected = 0;
    for (size_t i = first; i < end; ++i)
      selected += data.*SyncOptions[indices[i]].option;
    return std::to_string(selected) + " of " + std::to_string(end - first) + " selected";
  }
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
  std::string Reference(size_t i) const
  {
    if (i < draft.files.size())
      return std::to_string(i + 1) + ". ";
    return "#" + std::to_string(draft.rows.at(i - draft.files.size()).id) + " ";
  }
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
  const ServiceGuide* Guide() const
  {
    if (page == Page::Services)
      return GuideFor(chosen);
    if (!Size())
      return nullptr;
    return Shared() ? File().guide : GuideFor(Account().target.url);
  }
  // Keep warnings visible while browsing, editing and confirming. They are
  // advisory, including when opening categories saved by a previous build.
  std::string Warning() const
  {
    if (page == Page::Services || page == Page::Remove)
      return {};
    auto* guide = Guide();
    if (!guide)
      return {};
    bool off = false, unknown = false;
    for (size_t i = 0; i < SyncOptions.size(); ++i)
      if (Data().*SyncOptions[i].option) {
        off |= guide->advice[i] == Advice::GuideOff;
        unknown |= guide->advice[i] == Advice::Unverified;
      }
    if (off && unknown)
      return "! Off in setup guide\n? Support unverified";
    if (off)
      return "! The setup guide leaves these off.";
    if (unknown)
      return "? Support unverified. Check with the service.";
    return {};
  }
  static std::string Selection(const SyncConfig& data, const ServiceGuide* guide)
  {
    std::string list;
    for (size_t i = 0; i < SyncOptions.size(); ++i)
      if (data.*SyncOptions[i].option) {
        if (!list.empty())
          list += ", ";
        list += categories[i];
        if (SyncOptions[i].option == &SyncConfig::resources)
          list += " (incl. alliance bank)";
        if (guide && guide->advice[i] == Advice::GuideOff)
          list += "!";
        if (guide && guide->advice[i] == Advice::Unverified)
          list += "?";
      }
    return list.empty() ? "No data selected." : list;
  }
  std::string WrappedHost() const
  {
    if (!Confirming() || !Size() || Guide())
      return {};
    auto host = Shared() ? File().name : Host(Account());
    return host.size() > 25 ? host : std::string{};
  }
  std::string Preview() const
  {
    auto* guide = Guide();
    if (page == Page::Services) {
      if (chosen.empty())
        return "Choose a preset or copy a trusted HTTPS URL and select Paste URL.\n\nNothing is added until you "
               "confirm.";
      if (!guide)
        return "Custom service\n\nStarts paused with no categories. Check which data the service accepts.";
      SyncConfig defaults;
      guide->ApplyDefaults(defaults);
      return std::string(guide->name) + "\n\n" + std::to_string(SelectedCount(defaults)) + " default categories\n"
             + Selection(defaults, guide) + "\n\nStarts paused. You can change these choices.";
    }
    if (!Size())
      return "Add a service to choose the data it receives. Local export works separately.";
    std::string out = Reference(index) + Name(index);
    if (auto host = WrappedHost(); !host.empty()) {
      out = Reference(index) + "\n";
      for (size_t n = 0; n < host.size(); n += 24)
        out += host.substr(n, 24) + "\n";
      return out;
    }
    out += "\n\n" + std::to_string(SelectedCount(Data())) + " categories selected";
    if (guide && guide->MatchesDefaults(Data()))
      out += " · Defaults";
    return out + "\n" + Selection(Data(), guide);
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
    return On() ? "Uploads are on for selected categories." : "Check Enable uploads under Connection when ready.";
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
      return "Start sending the selected data for this account?";
    return {};
  }
  bool HasChanges() const
  { return Shared() ? file != draft.files.at(index) : draft.rows != draft.original; }
  std::string Problem() const
  {
    if (!Editing() && !Confirming())
      return {};
    if (page == Page::Remove)
      return {};
    if (Shared())
      return {};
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
    if (auto issue = Problem(); !issue.empty())
      return issue;
    if (auto warning = Warning(); !warning.empty())
      return warning;
    // A long custom host needs the full preview. Use the three-line status
    // area for the selection instead, keeping the bank disclosure visible.
    if (page != Page::Remove && !WrappedHost().empty()) {
      auto list = Selection(Data(), nullptr);
      if (list.size() > 46)
        list = Data().resources ? "Includes alliance bank.\nBack to review data." : "Back to review data.";
      return std::to_string(SelectedCount(Data())) + " categories selected\n" + list;
    }
    if (page == Page::List)
      return Size() ? "Select a destination to see its settings." : "";
    if (page == Page::Services)
      return "Use an HTTPS host and path without a query or password.";
    if (Editing()) {
      if (!HasChanges())
        return "No changes yet.";
      if (!Guide())
        return "Check which categories this service accepts.";
      if (tab)
        return "Check the categories you want to send.";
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
  ControlState Primary() const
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
      return {"SAVE TO TOML", false, HasChanges()};
    if (page == Page::ConfirmOn)
      return {"TURN ON", false, Problem().empty()};
    return {(page == Page::Add || Shared() || Enabling()) ? "CONTINUE" : "SAVE CHANGES", false,
            HasChanges() && Problem().empty()};
  }
  bool Enabling() const
  {
    if (Shared() || page == Page::Add || page == Page::ConfirmAdd)
      return false;
    const auto& old = draft.original.at(index - draft.files.size());
    return On() && (!old.enabled || old.target.token != Account().target.token);
  }
  ControlState Control(size_t n) const
  {
    if (page == Page::List) {
      if (n < visible) {
        size_t i = index / visible * visible + n;
        if (i >= Size())
          return {};
        const bool file_row = i < draft.files.size();
        const bool enabled  = file_row ? (!draft.files[i].paused && SelectedCount(draft.files[i].data))
                                       : draft.rows[i - draft.files.size()].enabled;
        return {Reference(i) + Name(i) + (enabled ? "  ·  On" : "  ·  Paused"), i == index};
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
        return {std::string(services[n].name), chosen == services[n].url};
      if (n == services.size())
        return {"Paste URL", !chosen.empty() && Service(chosen) == "Custom service"};
      return {};
    }
    if (!Editing())
      return {};
    if (IsTab(n))
      return {n == connection ? "Connection" : std::string(groups[n - groups_begin]), tab == n - connection};
    if (!tab) {
      if (n == defaults && Guide())
        return {"Use defaults", false, !Guide()->MatchesDefaults(Data())};
      if (n == power)
        return {"Enable uploads", On(), On() || (HasToken() && SelectedCount(Data()))};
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
  static constexpr bool IsCheckbox(size_t n)
  { return n == power || (n >= choices && n < token); }

  // Poll only the current tab. Reading the same value on the next frame
  // must leave the selection alone.
  template <class Read> bool ReadChecks(Read read, bool& changed)
  {
    changed = false;
    if (!Editing())
      return true;
    const auto first = tab ? choices : power;
    const auto count = tab ? boundaries[tab] - boundaries[tab - 1] : 1;
    for (size_t slot = 0; slot < count; ++slot) {
      const auto n     = first + slot;
      const auto value = read(n);
      if (!value)
        return false;
      const bool checked = tab ? Data().*SyncOptions[indices[boundaries[tab - 1] + slot]].option : On();
      if (*value == checked)
        continue;
      if (!Control(n).active)
        return false;
      SetCheck(n, *value);
      changed = true;
    }
    return true;
  }

private:
  void SetCheck(size_t n, bool checked)
  {
    hint.clear();
    if (n == power) {
      if (Shared())
        file.paused = !checked;
      else
        draft.rows.at(index - draft.files.size()).enabled = checked;
      return;
    }
    const auto i    = indices[boundaries[tab - 1] + n - choices];
    auto&      data = Shared() ? file.data : static_cast<SyncConfig&>(draft.rows.at(index - draft.files.size()).target);
    if (Shared() && !SelectedCount(data))
      file.paused = true;
    data.*SyncOptions[i].option = checked;
    if (auto* guide = Guide(); checked && guide) {
      if (guide->advice[i] == Advice::GuideOff)
        hint = "! The setup guide leaves " + std::string(categories[i]) + " off.";
      if (guide->advice[i] == Advice::Unverified)
        hint = "? Support unverified for " + std::string(categories[i]) + ".";
    }
    if (!SelectedCount(data)) {
      if (Shared())
        file.paused = true;
      else
        draft.rows.at(index - draft.files.size()).enabled = false;
    }
  }

public:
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
      chosen = n == services.size() ? paste() : std::string(services[n].url);
      if (!ValidUrl(chosen)) {
        chosen.clear();
        hint = "Check the HTTPS URL.";
        return;
      }
      if (auto* guide = Guide();
          guide && std::ranges::any_of(draft.files, [&](const auto& f) { return f.guide == guide; }))
        hint = "Already in TOML. Use Edit to change that destination.";
      return;
    }
    if (IsTab(n)) {
      tab = n - connection;
      return;
    }
    if (IsCheckbox(n)) {
      SetCheck(n, !b.selected);
      return;
    }
    if (n == defaults) {
      auto& data = Shared() ? file.data : static_cast<SyncConfig&>(draft.rows.at(index - draft.files.size()).target);
      if (Shared() && !On())
        file.paused = true;
      Guide()->ApplyDefaults(data);
      hint = "Default categories selected. Review before saving.";
      return;
    }
    if (Shared())
      return;
    const size_t offset = index - draft.files.size();
    auto&        r      = draft.rows.at(offset);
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
