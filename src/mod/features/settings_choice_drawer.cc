// Native single-select Settings drawer. Each opening gets its own callback identity and model snapshot.
#include "game/settings_choice_drawer.h"
#include "features/features.h"
#include "settings/native_boolean_callback.h"
#include "settings/native_choice_drawer.h"

#include <il2cpp/hook.h>
#include <map>
#include <memory>
#include <spdlog/spdlog.h>
#include <thread>

namespace
{
using namespace mod_settings;
using namespace mod_settings::native;

constexpr std::string_view kDrawerLiteral = "community-mod-choice-drawer-literal";
using ChoiceButtons                       = il2cpp::List<GenericButtonContext*>;

struct DrawerCallbackToken : il2cpp::Object {
  // Only donor metadata is used. Each token is a distinct managed receiver of the two exact Int32 signatures.
  using Class = il2cpp::Class<"mscorlib", "System.Text", "StringBuilder">;
};
struct CompactChoiceRow {
  il2cpp::GcHandle row, query, dormant;
  ChoiceSetting*   choice;
};
struct CompactChoiceView {
  il2cpp::GcHandle widget, row, value;
  PageVisitToken   visit;
  std::string      title;
  float            height = -1.0f;
};
struct CompactChoiceOpening {
  il2cpp::GcHandle                      row, receiver, drawer, dormant, controller;
  ChoiceSetting*                        choice;
  PageVisitToken                        visit;
  ValueSnapshot<int>                    snapshot;
  std::chrono::steady_clock::time_point bind_deadline;
  bool                                  bound = false;
};
struct CompactChoiceState {
  std::map<SettingsOptionContext*, CompactChoiceRow>       rows;
  std::map<SettingsChoiceDrawerWidget*, CompactChoiceView> views;
  std::map<GenericButtonWidget*, il2cpp::GcHandle>         literals;
  std::optional<CompactChoiceOpening>                      opening;
  NativeCallback<int>                                      get, query;
  NativeCallback<void, int>                                set;
  std::thread::id                                          thread;
  bool                                                     ready = false;
};
CompactChoiceState& CompactChoice()
{
  static auto* state = new CompactChoiceState;
  return *state;
}
struct CompactChoiceSelection {
  SettingsChoiceDrawerController* controller = nullptr;
  int                             index      = -1;
};
thread_local CompactChoiceSelection compact_choice_selecting;
bool                                ChoiceThread()
{ return CompactChoice().ready && CompactChoice().thread == std::this_thread::get_id(); }

CompactChoiceRow* OwnedDrawerRow(SettingsOptionContext* row)
{
  if (!ChoiceThread() || !row)
    return nullptr;
  auto& rows  = CompactChoice().rows;
  auto  found = rows.find(row);
  if (found == rows.end() || found->second.row.Get() != row)
    return nullptr;
  auto&       record  = found->second;
  const auto  query   = settings_pages_binding::Query(row);
  auto*       drawer  = SettingsChoiceDrawerRow::DataFor(row);
  const auto& opening = CompactChoice().opening;
  return query && query.value && query.value == record.query.Get() && drawer
                 && (drawer == record.dormant.Get()
                     || (opening && opening->row.Get() == row && drawer == opening->drawer.Get()))
             ? &record
             : nullptr;
}

int CompactChoiceQuery(Il2CppObject*, const MethodInfo*)
{ return 0; }
int CompactChoiceGet(Il2CppObject* receiver, const MethodInfo*)
{
  const auto& opening = CompactChoice().opening;
  return ChoiceThread() && opening && opening->receiver.Get() == receiver ? opening->snapshot.state.value.value_or(-1)
                                                                          : -1;
}
void CompactChoiceSet(Il2CppObject* receiver, int index, const MethodInfo*)
{
  auto& opening = CompactChoice().opening;
  if (!ChoiceThread())
    return;
  if (!opening || opening->receiver.Get() != receiver || !opening->snapshot.state.known()) {
    spdlog::warn("[NativeSettingsChoiceDrawer] Ignored a selection for an expired opening");
    return;
  }
  if (!compact_choice_selecting.controller || compact_choice_selecting.controller != opening->controller.Get()
      || compact_choice_selecting.index != index) {
    spdlog::warn("[NativeSettingsChoiceDrawer] Ignored a selection outside its button click");
    return;
  }
  auto       source = il2cpp::GcHandle::Strong(opening->row.Get());
  auto*      row    = source.Get<SettingsOptionContext>();
  auto*      choice = opening->choice;
  const auto visit  = opening->visit;
  auto*      owned  = OwnedDrawerRow(row);
  if (!owned || owned->choice != choice || !CanUseSettingsControlRow(row, visit) || !opening
      || opening->receiver.Get() != receiver || opening->row.Get() != row || opening->choice != choice
      || opening->visit != visit || !opening->snapshot.state.known() || !std::in_range<std::size_t>(index)
      || static_cast<std::size_t>(index) >= choice->labels().size()) {
    spdlog::warn("[NativeSettingsChoiceDrawer] Ignored a selection for a stale row or invalid option");
    return;
  }
  const auto request = std::exchange(opening->snapshot, {});
  const auto outcome = choice->state().SetFromUser(index, request).outcome;
  if (outcome == Outcome::AppliedVerified)
    choice->NotifySelection();
  else if (outcome != Outcome::Unchanged)
    spdlog::warn("[NativeSettingsChoiceDrawer] Could not apply {} (outcome {})", choice->state().id(),
                 static_cast<int>(outcome));
  RequestPageRefresh();
}

il2cpp::GcHandle NewCompactChoiceData(ChoiceButtons* items, DrawerCallbackToken* receiver)
{
  const auto ctor = SettingsChoiceDrawerData::Constructor();
  if (!ctor || !items || !receiver)
    return {};
  auto& state        = CompactChoice();
  auto  on_select    = il2cpp::GcHandle::Strong(il2cpp::NewClosedDelegate(
      il2cpp_class_from_type(ctor.Info()->parameters[1]), receiver, il2cpp::Method(state.set.method())));
  auto  get_selected = il2cpp::GcHandle::Strong(il2cpp::NewClosedDelegate(
      il2cpp_class_from_type(ctor.Info()->parameters[2]), receiver, il2cpp::Method(state.get.method())));
  if (!on_select || !get_selected)
    return {};
  auto drawer = il2cpp::GcHandle::Strong(il2cpp::Allocate<SettingsChoiceDrawerData>());
  return drawer
                 && il2cpp::detail::TryInvoke<void>(ctor.Info(), drawer.Get(), items, on_select.Get(),
                                                    get_selected.Get())
             ? std::move(drawer)
             : il2cpp::GcHandle{};
}

il2cpp::GcHandle NewCompactChoiceButtons(const ChoiceSetting& choice)
{
  const auto ctor = SettingsChoiceDrawerData::Constructor();
  if (!ctor)
    return {};
  auto  list  = il2cpp::GcHandle::Strong(il2cpp_object_new(il2cpp_class_from_type(ctor.Info()->parameters[0])));
  auto* items = list.Get<ChoiceButtons>();
  if (!items || !items->TryCall<".ctor", void>())
    return {};
  for (const auto& label : choice.labels()) {
    auto text = il2cpp::GcHandle::Strong(
        il2cpp::New<LocaleTextContext>(il2cpp::NewString(label), il2cpp::NewString(kDrawerLiteral)));
    auto  button  = il2cpp::GcHandle::Strong(il2cpp::New<GenericButtonContext>());
    auto* context = button.Get<GenericButtonContext>();
    if (!context || !context->TrySetMainText(text.Get<LocaleTextContext>())
        || !context->TryCall<"set_Interactable", void(bool)>(true)
        || !items->TryCall<"Add", void(GenericButtonContext*)>(context))
      return {};
  }
  return list;
}

void RestoreCompactChoiceDrawer(CompactChoiceOpening& opening)
{
  auto*      row     = opening.row.Get<SettingsChoiceDrawerRow>();
  auto*      owned   = OwnedDrawerRow(row);
  if (owned && opening.dormant && opening.drawer && SettingsChoiceDrawerRow::DataFor(row) == opening.drawer.Get())
    (void)row->TryCall<"set_DropdownContext", void(SettingsChoiceDrawerData*)>(
        opening.dormant.Get<SettingsChoiceDrawerData>());
}

void OpenCompactChoice(auto original, const il2cpp::GcHandle& widget, const il2cpp::GcHandle& row, PageVisitToken visit)
{
  auto* bound      = widget.Get<SettingsChoiceDrawerWidget>();
  auto* native_row = row.Get<SettingsChoiceDrawerRow>();
  auto* owned      = OwnedDrawerRow(native_row);
  auto& active     = CompactChoice().opening;
  if (!owned || !unity::ActiveAndEnabled(bound) || bound->Context() != native_row || active
      || !CanUseSettingsControlRow(native_row, visit))
    return;
  auto* choice   = owned->choice;
  auto  snapshot = choice->state().Observe();
  if (!snapshot.state.known())
    return;
  owned        = OwnedDrawerRow(native_row);
  auto dormant = il2cpp::GcHandle::Strong(owned && owned->choice == choice ? owned->dormant.Get() : nullptr);
  if (!dormant)
    return;
  auto items    = il2cpp::GcHandle::Strong(dormant.Get<SettingsChoiceDrawerData>()->Get<"Items", ChoiceButtons*>());
  auto receiver = il2cpp::GcHandle::Strong(il2cpp::New<DrawerCallbackToken>());
  auto drawer   = NewCompactChoiceData(items.Get<ChoiceButtons>(), receiver.Get<DrawerCallbackToken>());
  auto row_root = il2cpp::GcHandle::Strong(native_row);
  if (!drawer || !row_root || !CanUseSettingsControlRow(native_row, visit) || bound->Context() != native_row || active)
    return;
  active.emplace(CompactChoiceOpening{std::move(row_root),
                                      std::move(receiver),
                                      std::move(drawer),
                                      std::move(dormant),
                                      {},
                                      choice,
                                      visit,
                                      snapshot,
                                      std::chrono::steady_clock::now() + std::chrono::seconds(5)});
  auto* data = active->drawer.Get<SettingsChoiceDrawerData>();
  // Stock reads DropdownContext from the currently bound row before opening its own drawer. It retains
  // that data independently, so the pooled settings row can return to its original context immediately.
  const bool installed = native_row->TryCall<"set_DropdownContext", void(SettingsChoiceDrawerData*)>(data)
                         && SettingsChoiceDrawerRow::DataFor(native_row) == data;
  if (installed) {
    try {
      original(bound);
    } catch (...) {
      if (active && active->drawer.Get() == data) {
        RestoreCompactChoiceDrawer(*active);
        active.reset();
      }
      throw;
    }
  }
  if (active && active->drawer.Get() == data) {
    RestoreCompactChoiceDrawer(*active);
    if (!installed)
      active.reset();
  }
}

void CompactChoiceClick(auto original, SettingsChoiceDrawerWidget* widget)
{
  auto* row = ChoiceThread() ? widget->Context() : nullptr;
  if (!OwnedDrawerRow(row))
    return original(widget);
  auto source  = il2cpp::GcHandle::Strong(widget);
  auto context = il2cpp::GcHandle::Strong(row);
  if (!source || !context)
    return;
  const auto visit = CurrentPageVisit();
  // The deferred search callback needs callable copy semantics and its own GC roots.
  auto saved = std::make_shared<std::pair<il2cpp::GcHandle, il2cpp::GcHandle>>(std::move(source), std::move(context));
  RunAfterSettingsSearchInput(
      row, visit, [original, saved, visit] { OpenCompactChoice(original, saved->first, saved->second, visit); });
}

void CompactChoiceDrawerRelease(auto original, SettingsChoiceDrawerController* controller)
{
  auto& active = CompactChoice().opening;
  if (ChoiceThread() && active && (!active->bound || active->controller.Get() == controller)
      && controller->Get<"CanvasContext", SettingsChoiceDrawerData*>() == active->drawer.Get()) {
    RestoreCompactChoiceDrawer(*active);
    active.reset();
  }
  original(controller);
}

void CompactChoiceDrawerBind(auto original, SettingsChoiceDrawerController* controller)
{
  original(controller);
  auto& active = CompactChoice().opening;
  if (ChoiceThread() && active
      && controller->Get<"CanvasContext", SettingsChoiceDrawerData*>() == active->drawer.Get()) {
    active->controller = il2cpp::GcHandle::Weak(controller);
    active->bound      = true;
  }
}

void CompactChoiceDrawerSelect(auto original, SettingsChoiceDrawerController* controller, int index, int secondary)
{
  // The game has already routed this click to the drawer. A passive canvas above it can still
  // be first in the global screen stack, so check this opening's visible controller instead.
  auto&                  active = CompactChoice().opening;
  CompactChoiceSelection selection;
  if (ChoiceThread() && active && active->bound && controller && active->controller.Get() == controller) {
    const auto data = controller->TryCall<"get_CanvasContext", SettingsChoiceDrawerData*>();
    if (data && data.value == active->drawer.Get() && unity::ActiveAndEnabled(controller)
        && CanvasController::Shows(controller))
      selection = {controller, index};
    else
      spdlog::warn("[NativeSettingsChoiceDrawer] Ignored a selection from a hidden or rebound drawer");
  }
  struct RestoreSelection {
    CompactChoiceSelection previous;
    ~RestoreSelection()
    { compact_choice_selecting = previous; }
  } restore{std::exchange(compact_choice_selecting, selection)};
  original(controller, index, secondary);
}

void CompactChoiceLiteral(auto original, GenericButtonWidget* widget)
{
  if (!ChoiceThread())
    return original(widget);
  auto& literals = CompactChoice().literals;
  if (auto old = literals.extract(widget); !old.empty())
    if (auto* label = old.mapped().template Get<TextLocalizer>(); unity::Alive(label))
      label->ClearTextOverride();
  original(widget);
  auto* context = widget->Context();
  auto* text    = context ? context->Get<"MainTextContext", LocaleTextContext*>() : nullptr;
  if (!text || text->Category() != kDrawerLiteral)
    return;
  auto* label = widget->mainText();
  auto  root  = il2cpp::GcHandle::Weak(label);
  if (root && label->TryCall<"OverrideLocalizedText", void(Il2CppString*)>(il2cpp::NewString(text->Identifier())))
    literals.insert_or_assign(widget, std::move(root));
}

void ClearCompactChoiceView(SettingsChoiceDrawerWidget* widget)
{
  auto view = CompactChoice().views.extract(widget);
  if (view.empty() || view.mapped().widget.Get() != widget)
    return;
  if (auto* value = view.mapped().value.Get<unity::TMP_Text>(); unity::Alive(value))
    value->gameObject()->SetActive(false);
  if (auto* label = widget->Label(); unity::Alive(label) && il2cpp::Equals(label->CurrentText(), view.mapped().title))
    label->ClearTextOverride();
}

unity::TMP_Text* CompactChoiceReadout(SettingsChoiceDrawerWidget* widget)
{
  auto* label     = widget->Label();
  auto* target    = label ? label->Target() : nullptr;
  auto* source    = target ? target->As<unity::TMP_Text>() : nullptr;
  auto* component = widget->As<unity::Component>();
  auto* object    = component ? component->gameObject() : nullptr;
  auto* row       = object ? object->GetComponent<unity::RectTransform>() : nullptr;
  if (!row || !source || !source->font())
    return nullptr;
  constexpr std::string_view name = "CommunityMod_ChoiceValue";
  if (auto* existing = row->Find(name)) {
    auto* readout = existing->gameObject();
    auto* text    = readout ? readout->GetComponent<unity::TMP_Text>() : nullptr;
    if (text)
      readout->SetActive(true);
    return text;
  }
  il2cpp::GcHandle root;
  auto*            rect    = unity::CreateUiObject(name, row, root);
  auto*            readout = rect ? rect->gameObject() : nullptr;
  auto*            text    = readout ? readout->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return nullptr;
  text->SetFont(source->font());
  text->SetFontSize(source->fontSize());
  text->SetAlignment(unity::TMP_Text::Alignment::Right);
  text->SetRaycastTarget(false);
  text->SetEnableWordWrapping(false);
  text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  text->SetRichText(false);
  if (auto* layout = readout->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  rect->SetAnchorMin({.5f, 0.0f});
  rect->SetAnchorMax({1.0f, 1.0f});
  rect->SetOffsetMin({0.0f, 0.0f});
  rect->SetOffsetMax({-.65f * row->rect().height, 0.0f});
  readout->SetActive(true);
  return text;
}

void RefreshCompactChoiceView(SettingsChoiceDrawerWidget* widget, CompactChoiceView& view, ChoiceSetting& choice)
{
  const auto snapshot = choice.state().Observe();
  auto       text = snapshot.state.known() ? choice.SelectionLabel(*snapshot.state.value) : std::string("Unavailable");
  if (auto status = choice.StatusText(snapshot.state.value, SaveStatusTextStyle::Compact); !status.empty())
    text += " · " + status;
  if (auto* value = view.value.Get<unity::TMP_Text>(); unity::Alive(value)) {
    if (!il2cpp::Equals(value->Get<"text", Il2CppString*>(), text))
      value->SetText(text);
    auto* component = widget->As<unity::Component>();
    auto* row       = component ? component->gameObject()->GetComponent<unity::RectTransform>() : nullptr;
    auto* rect      = value->gameObject()->GetComponent<unity::RectTransform>();
    if (row && rect) {
      const float height = row->rect().height;
      if (height != view.height) {
        rect->SetOffsetMax({-.65f * height, 0.0f});
        view.height = height;
      }
    }
  }
}

void CompactChoiceBind(auto original, SettingsChoiceDrawerWidget* widget)
{
  if (!ChoiceThread())
    return original(widget);
  ClearCompactChoiceView(widget);
  original(widget);
  auto*      row   = widget->Context();
  auto*      owned = OwnedDrawerRow(row);
  const auto visit = CurrentPageVisit();
  if (!owned || !CanUseSettingsControlRow(row, visit))
    return;
  auto title = owned->choice->state().label();
  PrefixSettingsSearchLocation(title, row, visit);
  auto* value = CompactChoiceReadout(widget);
  auto  view  = CompactChoiceView{il2cpp::GcHandle::Weak(widget), il2cpp::GcHandle::Weak(row),
                                  il2cpp::GcHandle::Weak(value), visit, std::move(title)};
  if (auto* label = widget->Label(); label && view.widget && view.row) {
    label->OverrideLocalizedText(il2cpp::NewString(view.title));
    ShowInlineSettingHelp(widget, row, label);
    RefreshCompactChoiceView(widget, view, *owned->choice);
    CompactChoice().views.insert_or_assign(widget, std::move(view));
  }
}

void CompactChoiceRelease(auto original, SettingsChoiceDrawerWidget* widget)
{
  if (ChoiceThread())
    ClearCompactChoiceView(widget);
  original(widget);
}

void CompactChoiceFrame()
{
  using Clock = std::chrono::steady_clock;
  static Clock::time_point next;
  const auto               now = Clock::now();
  if (!ChoiceThread() || now < next)
    return;
  next         = now + std::chrono::milliseconds(250);
  auto& state  = CompactChoice();
  auto& active = state.opening;
  if (active && active->bound) {
    auto       root       = il2cpp::GcHandle::Strong(active->controller.Get());
    auto*      controller = root.Get<SettingsChoiceDrawerController>();
    const auto data = unity::Alive(controller) ? controller->TryCall<"get_CanvasContext", SettingsChoiceDrawerData*>()
                                               : il2cpp::CallResult<SettingsChoiceDrawerData*>{};
    if (!data || data.value != active->drawer.Get()
        || ((now >= active->bind_deadline || !IsPageVisitCurrent(active->visit))
            && !CanvasController::Shows(controller)))
      active.reset();
  } else if (active && now >= active->bind_deadline) {
    active.reset();
  }
  std::erase_if(state.rows, [](const auto& item) { return !item.second.row.Get(); });
  std::erase_if(state.literals, [](const auto& item) { return !item.second.Get(); });
  std::erase_if(state.views, [](const auto& item) { return !item.second.widget.Get(); });
  for (auto it = state.views.begin(); it != state.views.end();) {
    auto& view   = (it++)->second;
    auto  widget = il2cpp::GcHandle::Strong(view.widget.Get());
    auto  row    = il2cpp::GcHandle::Strong(view.row.Get());
    auto* bound  = widget.Get<SettingsChoiceDrawerWidget>();
    auto* owned  = OwnedDrawerRow(row.Get<SettingsOptionContext>());
    if (owned && unity::ActiveAndEnabled(bound) && bound->Context() == row.Get()
        && CanUseSettingsControlRow(row.Get<SettingsOptionContext>(), view.visit))
      RefreshCompactChoiceView(bound, view, *owned->choice);
  }
}

bool InstallCompactChoiceDrawer()
{
  auto& state = CompactChoice();
  using Token = DrawerCallbackToken::Class;
  using Row   = SettingsChoiceDrawerRow::Class;
  if (!SettingsSectionDirector::QualifiedQueryState() || !AddSettingsChoiceDrawerMethod()
      || !SettingsChoiceDrawerData::Constructor()
      || !Row::Method<SettingsChoiceDrawerData*()>("get_DropdownContext")
      || !Row::Method<void(SettingsChoiceDrawerData*)>("set_DropdownContext")
      || !SettingsChoiceDrawerWidget::Class::HasField<"_label", TextLocalizer*>()
      || !GenericButtonWidget::Class::HasField<"_mainText", TextLocalizer*>()
      || !state.get.Initialize(Token::Method<int()>("get_Length").Info(), CompactChoiceGet)
      || !state.set.Initialize(Token::Method<void(int)>("set_Length").Info(), CompactChoiceSet)
      || !state.query.Initialize(
          SettingsSectionDirector::Class::Method<int()>("QueryShouldShowGenericPcSetting").Info(), CompactChoiceQuery))
    return false;
  using Widget     = SettingsChoiceDrawerWidget::Class;
  using Controller = SettingsChoiceDrawerController::Class;
  il2cpp::HookSet hooks("NativeSettingsChoiceDrawer");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Widget::Method<void()>("OnDidBindContext")), CompactChoiceBind);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Widget::Method<void()>("OnAboutToReleaseContext")), CompactChoiceRelease);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Widget::Method<void()>("OnDropdownDrawerOptionSelected")),
                  CompactChoiceClick);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Controller::Method<void()>("OnDidBindCanvasContext")),
                  CompactChoiceDrawerBind);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Controller::Method<void()>("OnAboutToReleaseCanvasContext")),
                  CompactChoiceDrawerRelease);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Controller::Method<void(int32_t, int32_t)>("OnDrawerOptionSelected")),
                  CompactChoiceDrawerSelect);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(GenericButtonWidget::Class::Method<void()>("SetWidgetData")),
                  CompactChoiceLiteral);
  if (!hooks.Commit())
    return false;
  state.thread = std::this_thread::get_id();
  state.ready  = true;
  return true;
}
void ResetCompactChoiceDrawer()
{
  CompactChoice().opening.reset();
  CompactChoice().views.clear();
  CompactChoice().literals.clear();
  CompactChoice().rows.clear();
}
} // namespace

ChoiceDrawerAppend mod_settings::native::AppendChoiceDrawer(SettingsSectionDirector* director,
                                                            SettingsContext* settings, SettingsContainerContext* parent,
                                                            ChoiceSetting& choice)
{
  if (!ChoiceThread() || choice.multiple())
    return ChoiceDrawerAppend::Unavailable;
  const auto add      = AddSettingsChoiceDrawerMethod();
  auto       buttons  = NewCompactChoiceButtons(choice);
  auto       receiver = il2cpp::GcHandle::Strong(il2cpp::New<DrawerCallbackToken>());
  auto       drawer   = NewCompactChoiceData(buttons.Get<ChoiceButtons>(), receiver.Get<DrawerCallbackToken>());
  auto       query =
      il2cpp::GcHandle::Strong(settings_values_binding::DelegateFor(add, 3, director, CompactChoice().query.method()));
  auto  before = settings_pages_binding::Children(parent);
  auto* id     = il2cpp::NewString(choice.state().id());
  if (!drawer || !query || !before || !id)
    return ChoiceDrawerAppend::Unavailable;
  const auto added = il2cpp::detail::TryInvoke<void>(add.Info(), settings, parent, id, drawer.Get(), query.Get());
  auto       after = settings_pages_binding::Children(parent);
  if (!after || after->size() < before->size())
    return ChoiceDrawerAppend::Failed;
  for (std::size_t index = 0; index < before->size(); ++index)
    if ((*before)[index].Get() != (*after)[index].Get())
      return ChoiceDrawerAppend::Failed;
  if (after->size() == before->size())
    return ChoiceDrawerAppend::Unavailable;
  if (!added || after->size() != before->size() + 1)
    return ChoiceDrawerAppend::Failed;
  auto* row = after->back().Get<SettingsOptionContext>();
  if (!row || SettingsChoiceDrawerRow::DataFor(row) != drawer.Get() || !row->HasLabel(choice.state().id()))
    return ChoiceDrawerAppend::Failed;
  const auto owner = settings_pages_binding::Parent(row);
  const auto state = settings_pages_binding::Query(row);
  if (!owner || owner.value != parent || !state || state.value != query.Get())
    return ChoiceDrawerAppend::Failed;
  auto record = CompactChoiceRow{il2cpp::GcHandle::Weak(row), il2cpp::GcHandle::Weak(query.Get()),
                                 il2cpp::GcHandle::Weak(drawer.Get()), &choice};
  if (!record.row || !record.query || !record.dormant)
    return ChoiceDrawerAppend::Failed;
  CompactChoice().rows.insert_or_assign(row, std::move(record));
  return ChoiceDrawerAppend::Added;
}

std::optional<PageItemIdentity> mod_settings::native::ChoiceDrawerIdentity(SettingsOptionContext* row)
{
  auto* owned = OwnedDrawerRow(row);
  return owned ? std::optional(PageItemIdentity{owned->choice->state().id()}) : std::nullopt;
}

const Feature kNativeSettingsChoiceDrawer{"NativeSettingsChoiceDrawer",  &Config::Patches::nativesettingshooks,
                                          InstallCompactChoiceDrawer,    CompactChoiceFrame,
                                          InstallRequirement::kOptional, ResetCompactChoiceDrawer};
