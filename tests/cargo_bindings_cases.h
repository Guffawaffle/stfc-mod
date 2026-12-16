#pragma once

// Production cargo hooks against the existing controlled runtime. Formatting and
// original rendering bodies are supplied by this fixture; no game UI is run.
#include "../src/mod/features/cargo.cc"

namespace
{
struct CargoNativeText {
  Il2CppObject  header;
  Il2CppString* identifier   = nullptr;
  int32_t       decimals     = 3;
  bool          overridden   = false;
  Il2CppString* rendered     = nullptr;
  int           target_reads = 0;
  unity::Color  color{};
  int           color_writes = 0;
  bool          fail_color   = false;
};
struct CargoNativeData {
  Il2CppObject header;
  double       used      = 0;
  double       maximum   = 3170000;
  bool         projected = false;
  bool         fail_used = false;
};
struct CargoNativeBar {
  Il2CppObject     header;
  CargoNativeText* label   = nullptr;
  Il2CppObject*    context = nullptr;
  bool             snap    = false;
};
struct CargoNativeHold {
  Il2CppObject     header;
  CargoNativeData* current;
};
struct CargoNativeFleet {
  Il2CppObject     header;
  CargoNativeHold* hold;
  FleetState       state = FleetState::IdleInSpace;
};
void CargoNativeFormat(ColourTextLocalizer*, bool, il2cpp::ArrayObject*, const MethodInfo*) {}
void CargoNativeSetWidget(LegacyComparableProgressBar*, const MethodInfo*) {}

void CargoDiagnosticsStartup(FakeClass& manager)
{
  struct Manager {
    Il2CppObject                 header;
    FleetsManager::CachedService service{};
    int                          selections = 0;
  } instance{{&manager.klass}};
  auto* singleton             = &instance;
  manager.klass.instance_size = sizeof(Manager);
  manager.klass.static_fields = &singleton;
  AddField(manager, "s_instance", manager, 0, true);
  auto& cache = Define("Game", "CachedService", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(instance.service));
  AddField(manager, "_fleetServiceCache", cache, offsetof(Manager, service));
  AddMethod(cache, "get_HasService", reinterpret_cast<void*>(&Never), T(bool_class), {});
  AddMethod(manager, "GetSelectedFleetData",
            reinterpret_cast<void*>(+[](Manager* self, const MethodInfo*) -> FleetPlayerData* {
              ++self->selections;
              return nullptr;
            }),
            T(fleet_data_class), {});

  // CallOnField invokes the cache's getter through the runtime and unboxes its boolean result.
  bool         ready = false;
  Il2CppObject box{&bool_class.klass};
  const auto   previous_box     = std::exchange(extra_value_box, &box);
  const auto   previous_payload = std::exchange(extra_value_payload, &ready);
  const auto   previous_invoke  = tow_runtime_invoke_override;
  tow_runtime_invoke_override   = [](const MethodInfo* method, void*, void**, Il2CppException**, bool& handled) {
    handled = std::string_view(method->name) == "get_HasService";
    return handled ? extra_value_box : nullptr;
  };
  ResetCargoDiagnostics();
  Config::Get().diagnostics.cargo = true;
  TraceSelectedCargo();
  Require(instance.selections == 0, "diagnostics wait for the fleet service before reading selection");
  ready            = true;
  next_hold_sample = {};
  TraceSelectedCargo();
  Require(instance.selections == 1, "diagnostics resume once the fleet service is ready");
  Config::Get().diagnostics.cargo = false;
  ResetCargoDiagnostics();
  tow_runtime_invoke_override = previous_invoke;
  extra_value_payload         = previous_payload;
  extra_value_box             = previous_box;
  manager.klass.static_fields = nullptr;
}

void CargoNativePanelCases(FakeClass& hold_class, FakeClass& colour, FakeClass& cargo, Il2CppString* amount)
{
  struct Animator {
    Il2CppObject header;
    int          writes = 0;
    bool         accept = true;
    int32_t      last   = -1;
  };
  struct Panel {
    Il2CppObject                   header;
    CargoNativeHold*               context;
    int32_t                        state;
    Animator*                      animator;
    CargoAnimatorParameter         parameter;
    CargoNativeText*               label;
    FleetSaArray<unity::Color, 3>* palette;
  };
  auto& widget     = Define("Digit.Prime.FleetManagement", "CargoHoldWidget", IL2CPP_TYPE_CLASS, &object_class);
  auto& state      = Define("", "CargoState", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(int32_t));
  auto& animator   = Define("UnityEngine", "Animator", IL2CPP_TYPE_CLASS, &object_class);
  auto& extensions = Define("UnityEngine", "AnimatorExtensions", IL2CPP_TYPE_CLASS, &object_class);
  auto& parameter  = Define("Digit.Client.Animation", "AnimatorParameterInfo", IL2CPP_TYPE_VALUETYPE, nullptr,
                            sizeof(CargoAnimatorParameter));
  auto& color      = Define("UnityEngine", "Color", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(unity::Color));
  auto& colors     = Define("UnityEngine", "Color[]", IL2CPP_TYPE_SZARRAY, &array_class);
  colors.klass.byval_arg.data.type = T(color);
  colors.klass.element_class       = &color.klass;
  state.is_enum                    = true;
  state.klass.declaringType        = &widget.klass;
  widget.nested.push_back(&state.klass);
  widget.klass.instance_size = sizeof(Panel);
  AddField(widget, "m_context", hold_class, offsetof(Panel, context));
  AddField(widget, "_cargoState", state, offsetof(Panel, state));
  AddField(widget, "_animator", animator, offsetof(Panel, animator));
  AddField(widget, "_protectedCargoStateParam", parameter, offsetof(Panel, parameter));
  AddField(widget, "_colouredAmountLocalizer", colour, offsetof(Panel, label));
  AddField(widget, "_protectedCargoStateTextColours", colors, offsetof(Panel, palette));
  AddMethod(extensions, "SetParameter",
            reinterpret_cast<void*>(+[](Animator* self, CargoAnimatorParameter info, int32_t value, const MethodInfo*) {
              ++self->writes;
              self->last = value;
              return self->accept && info.hash == 123 && info.parameter == &self->header;
            }),
            T(bool_class), {T(animator), T(parameter), T(int_class)},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(colour, "SetColor",
            reinterpret_cast<void*>(+[](CargoNativeText* self, unity::Color value, const MethodInfo*) {
              if (self->fail_color)
                throw std::runtime_error("controlled color setter failure");
              ++self->color_writes;
              self->color = value;
            }),
            T(void_class), {T(color)});

  CargoNativeData               data{{&cargo.klass}, 3835149, 3835150};
  CargoNativeData               ship_b{{&cargo.klass}, 549101, 549100};
  CargoNativeHold               hold{{&hold_class.klass}, &data};
  CargoNativeHold               full_hold{{&hold_class.klass}, &ship_b};
  Animator                      target{{&animator.klass}};
  FleetSaArray<unity::Color, 3> palette{{&colors.klass}};
  palette.items[2] = {0.25f, 0.75f, 0.5f, 1};
  CargoNativeText label{{&colour.klass}};
  label.rendered = amount;
  Panel      panel{{&widget.klass}, &hold, -1, &target, {123, &target.header}, &label, &palette};
  auto*      native = reinterpret_cast<CargoHoldWidget*>(&panel);
  const auto check  = [&](CargoNativeHold& selected, int32_t native_state, int attempts,
                          CargoNativeHold* rebound = nullptr) {
    const auto before  = *selected.current;
    panel.context      = &selected;
    int calls          = 0;
    label.color_writes = target.writes = 0;
    CargoHoldWidget_SetProtectedCargoState_Hook(
        [&](auto* receiver) {
          Require(receiver == native && !target.writes && !label.color_writes, "the native cargo panel renders first");
          ++calls;
          panel.state = native_state;
          if (rebound)
            panel.context = rebound;
        },
        native);
    const bool applied = attempts == 1 && target.accept;
    Require(calls == 1 && target.writes == attempts && (!attempts || target.last == (attempts == 2 ? 1 : 2))
                && panel.state == (applied ? 2 : native_state) && label.color_writes == (applied ? 1 : 0)
                && (!applied || label.color.g == palette.items[2].g),
            "only a successful panel correction applies the native full state and palette color");
    Require(label.rendered == amount && !label.target_reads && selected.current->used == before.used
                && selected.current->maximum == before.maximum && selected.current->projected == before.projected,
            "the panel keeps the native amount and hold data unchanged");
  };
  check(hold, 1, 1);
  check(full_hold, 2, 0); // Ship B is already full in the native panel.
  check(hold, 1, 0, &full_hold);
  check(hold, 0, 0);
  data.used = 3835148;
  check(hold, 1, 0);
  data.used      = 3835149;
  data.projected = true;
  check(hold, 1, 0);
  data.projected = false;
  data.fail_used = true;
  check(hold, 1, 0);
  data.fail_used                   = false;
  Config::Get().ui.show_cargo_full = false;
  check(hold, 1, 0);
  Config::Get().ui.show_cargo_full = true;
  palette.size                     = 2;
  check(hold, 1, 0);
  palette.size  = 3;
  target.accept = false;
  check(hold, 1, 1);
  target.accept    = true;
  label.fail_color = true;
  check(hold, 1, 2); // Roll the animator back to over-protected if the label rejects its color.
}

void CargoNativeCases(std::string_view mode)
{
  auto& text               = Define("Digit.Client.UI", "TextLocalizer", IL2CPP_TYPE_CLASS, &object_class);
  auto& colour             = Define("Digit.Client.UI", "ColourTextLocalizer", IL2CPP_TYPE_CLASS, &text);
  auto& progress           = Define("Digit.PrimeServer.Models", "IProgressData", IL2CPP_TYPE_CLASS, &object_class);
  auto& cargo              = Define("Digit.PrimeServer.Models", "CargoProgressData", IL2CPP_TYPE_CLASS, &progress);
  auto& base               = Define("Digit.Prime.Stats", "LegacyProgressBar", IL2CPP_TYPE_CLASS, &object_class);
  auto& bar_class          = Define("Digit.Prime.Stats", "LegacyComparableProgressBar", IL2CPP_TYPE_CLASS, &base);
  text.klass.instance_size = colour.klass.instance_size = sizeof(CargoNativeText);
  base.klass.instance_size = bar_class.klass.instance_size = sizeof(CargoNativeBar);
  AddField(text, "m_identifier", string_class, offsetof(CargoNativeText, identifier));
  AddField(text, "m_significantDecimals", int_class, offsetof(CargoNativeText, decimals));
  if (mode != "cargo-override-missing")
    AddField(text, "_textOverride", bool_class, offsetof(CargoNativeText, overridden));
  cargo.klass.instance_size = sizeof(CargoNativeData);
  AddField(cargo, "_projectedCargo", bool_class, offsetof(CargoNativeData, projected));
  auto& number  = Define("System", "Double", IL2CPP_TYPE_R8, nullptr, sizeof(double));
  auto& current = AddMethod(
      cargo, "get_CurrentValue",
      reinterpret_cast<void*>(+[](CargoNativeData* self, const MethodInfo*) {
        if (self->fail_used)
          throw std::runtime_error("controlled cargo getter failure");
        return self->used;
      }), T(number), {});
  auto& maximum = AddMethod(
      cargo, "get_MaxValue",
      reinterpret_cast<void*>(+[](CargoNativeData* self, const MethodInfo*) { return self->maximum; }), T(number), {});
  AddProperty(cargo, "CurrentValue", &current);
  AddProperty(cargo, "MaxValue", &maximum);
  auto& target = AddMethod(text, "get_Target", reinterpret_cast<void*>(+[](CargoNativeText* self, const MethodInfo*) {
                             ++self->target_reads;
                             return &self->header;
                           }),
                           mode == "cargo-target-pointer" ? T(intptr_class) : T(object_class), {});
  auto& get_text =
      AddMethod(text, "get_text",
                reinterpret_cast<void*>(+[](CargoNativeText* self, const MethodInfo*) { return self->rendered; }),
                T(string_class), {});
  auto& set_text = AddMethod(text, "set_text",
                             reinterpret_cast<void*>(+[](CargoNativeText* self, Il2CppString* value,
                                                         const MethodInfo*) { self->rendered = value; }),
                             T(void_class), {T(string_class)});
  AddProperty(text, "Target", &target);
  AddProperty(text, "text", &get_text, &set_text);
  AddField(base, "_currentValue_X_of_Y", text, offsetof(CargoNativeBar, label));
  AddField(base, "m_context", mode == "cargo-context-pointer" ? intptr_class : progress,
           offsetof(CargoNativeBar, context));
  AddField(base, "_snapToValue", mode == "cargo-snap-invalid" ? int_class : bool_class, offsetof(CargoNativeBar, snap));
  auto& set_owner = mode == "cargo-inherited-hook" ? base : bar_class;
  AddMethod(set_owner, "SetWidgetData", reinterpret_cast<void*>(&CargoNativeSetWidget), T(void_class), {});
  AddMethod(colour, "SetLocalTextParameters", reinterpret_cast<void*>(&CargoNativeFormat), T(void_class),
            {mode == "cargo-format-signature" ? T(int_class) : T(bool_class), T(object_array_class)});

  const auto make_string = [](std::u16string_view value) {
    auto* result = static_cast<Il2CppString*>(std::calloc(1, sizeof(Il2CppString) + value.size() * sizeof(Il2CppChar)));
    result->object.klass = &string_class.klass;
    result->length       = static_cast<int32_t>(value.size());
    std::copy(value.begin(), value.end(), result->chars);
    return std::unique_ptr<Il2CppString, decltype(&std::free)>(result, &std::free);
  };
  auto            identifier = make_string(u"shared_x_of_y_x_coloured");
  auto            unrelated  = make_string(u"shared_x_of_y_x_colourEd");
  auto            lookalike  = make_string(u"\u0173hared_x_of_y_x_coloured");
  CargoNativeText label{{&colour.klass}, identifier.get(), 3};
  CargoNativeData data{{&cargo.klass}};
  auto&           cargo_context = data.header;
  Il2CppObject    other_context{&object_class.klass};
  CargoNativeBar  bar{{&bar_class.klass}, &label, &cargo_context, false};
  auto*           native_bar  = reinterpret_cast<LegacyComparableProgressBar*>(&bar);
  auto*           native_text = reinterpret_cast<ColourTextLocalizer*>(&label);
  auto&           ui          = Config::Get().ui;
  ui.format_cargo_values = ui.instant_cargo_counter = true;

  if (mode == "cargo-context-pointer" || mode == "cargo-snap-invalid") {
    bar.context = reinterpret_cast<Il2CppObject*>(uintptr_t{1});
    Require(!LegacyComparableProgressBar::CargoFieldsAvailable() && !CargoForBar(native_bar) && !InstallInstantCargo(),
            "missing snap or native-pointer context metadata declines before reading an unsafe cargo object");
    int originals = 0;
    LegacyComparableProgressBar_SetWidgetData_Hook([&](auto*) { ++originals; }, native_bar);
    Require(originals == 1 && !bar.snap, "unavailable cargo contract retains the native renderer exactly once");
    return;
  }
  if (mode == "cargo-inherited-hook") {
    Require(!InstallInstantCargo(), "inherited common Widget/ProgressBar entry is not detoured for cargo");
    return;
  }
  if (mode == "cargo-format-signature") {
    Require(!InstallCargoFormat(), "changed parse-ID parameter type rejects the cargo format hook");
    return;
  }

  Require(TextLocalizer::CargoFormatFieldsAvailable() && LegacyComparableProgressBar::CargoFieldsAvailable(),
          "canonical cargo field contracts qualify complete metadata");
  if (mode == "cargo-override-missing" || mode == "cargo-target-pointer") {
    auto original  = make_string(u"100/100");
    label.rendered = original.get();
    data.used      = data.maximum;
    int calls      = 0;
    LegacyComparableProgressBar_SetWidgetData_Hook([&](auto*) { ++calls; }, native_bar);
    Require(calls == 1 && !bar.snap && !label.target_reads && label.rendered == original.get(),
            "unknown override or unmanaged target retains the native label without invoking its getter");
    return;
  }
  if (mode == "cargo-custody") {
    const auto roots_before = warp_roots.size();
    int        originals    = 0;
    const auto rooted       = [&] {
      Require(std::ranges::any_of(warp_roots, [&](const auto& root) { return root.second == &bar.header; }),
              "instant cargo must retain managed bar custody through the native render");
    };
    for (const bool previous : {false, true}) {
      bar.snap = previous;
      LegacyComparableProgressBar_SetWidgetData_Hook(
          [&](auto* receiver) {
            Require(receiver == native_bar && bar.snap, "qualified native render sees the existing snap policy");
            rooted();
            ++originals;
          },
          native_bar);
      Require(bar.snap == previous && warp_roots.size() == roots_before,
              "snap state and managed custody restore after rendering");
    }
    bar.snap = false;
    try {
      LegacyComparableProgressBar_SetWidgetData_Hook(
          [&](auto*) {
            rooted();
            ++originals;
            throw std::runtime_error("controlled cargo unwind");
          },
          native_bar);
    } catch (const std::runtime_error& error) {
      Require(std::string_view(error.what()) == "controlled cargo unwind", "original failure propagates unchanged");
    }
    Require(!bar.snap && warp_roots.size() == roots_before && originals == 3,
            "unwinding restores snap and releases custody after one native invocation");
    warp_root_failure = true;
    LegacyComparableProgressBar_SetWidgetData_Hook(
        [&](auto* receiver) {
          Require(receiver == native_bar && !bar.snap, "unavailable custody leaves the cargo counter native");
          ++originals;
        },
        native_bar);
    warp_root_failure = false;
    Require(originals == 4 && !bar.snap && warp_roots.size() == roots_before,
            "root failure preserves one original invocation without changing the prefab flag");
    std::cout << "Cargo custody: snap baselines, native render, unwind and unavailable roots passed\n";
    return;
  }
  ResetCargoDiagnostics();
  const auto          now = CargoLogFilter::Clock::time_point{};
  const CargoLogEntry pending{{}, true, "projected_or_unavailable"};
  const CargoLogEntry full{{100, 100}, true, "sampled"};
  Require(cargo_log.Accept(pending, now) && cargo_log.Accept(full, now),
          "a projection cannot suppress the actual reading in the same frame");
  Require(!cargo_log.Accept(pending, now) && !cargo_log.Accept(full, now + std::chrono::seconds(1)),
          "pooled bars and unchanged refreshes cannot flood the log");
  ResetCargoDiagnostics();
  Require(cargo_log.Accept(full, now), "a fresh diagnostic session accepts an unchanged baseline");
  ResetCargoDiagnostics();
  const CargoLogEntry nearly_full{{98, 100}, true, "sampled"};
  const CargoLogEntry last_unit{{99, 100}, true, "sampled"};
  Require(cargo_log.Accept(nearly_full, now) && cargo_log.Accept(last_unit, now + std::chrono::milliseconds(30)),
          "a single transition to FULL survives the label log cooldown");
  Require(!cargo_log.Accept(nearly_full, now + std::chrono::milliseconds(40))
              && !cargo_log.Accept(full, now + std::chrono::milliseconds(50)),
          "alternating pooled bars stay throttled after the first FULL reading");

  auto* progress_data = reinterpret_cast<CargoProgressData*>(&data);
  const auto label_sample = [&] {
    ResetCargoDiagnostics();
    Config::Get().diagnostics.cargo = true;
    LegacyComparableProgressBar_SetWidgetData_Hook([](auto*) {}, native_bar);
    Config::Get().diagnostics.cargo = false;
    Require(!cargo_log.last.marker.empty(), "the label path recorded a cargo sample");
    return cargo_log.last.reading;
  };
  Require(label_sample() == CargoReading{0, data.maximum} && ReadCurrentHold(progress_data).Available(),
          "a genuine zero is a readable empty hold in both diagnostics");
  data.fail_used = true;
  Require(!label_sample().Available() && !ReadCurrentHold(progress_data).Available(),
          "a failed getter with valid capacity must not be reported as zero cargo");
  data.fail_used = false;
  ResetCargoDiagnostics();
  Require(HoldSample{1, {}, true, true, false} != HoldSample{1, {}, true, false, false},
          "loss of the hold is a distinct diagnostic even if the previous progress was unavailable");
  data.used           = data.maximum - 1;
  Require(ReadCurrentHold(progress_data) == CargoReading{data.used, data.maximum},
          "the selected hold exposes unrounded values without rendering a label");
  data.used = data.maximum;
  Require(ReadCurrentHold(progress_data).Full(), "the selected hold can reach capacity without a label refresh");
  data.projected = true;
  Require(!ReadCurrentHold(progress_data).Available() && !ReadCurrentHold(nullptr).Available(),
          "a projected or missing hold is not an actual cargo sample");
  data.projected = false;
  data.used      = 0;

  int        format_originals = 0;
  const auto format           = [&](auto* receiver, bool parse, void* args) {
    Require(receiver == native_text && parse && args == nullptr, "format preserves original receiver and arguments");
    ++format_originals;
  };
  ui.cargo_significant_decimals = 2;
  ColourTextLocalizer_SetLocalTextParameters_Hook(format, native_text, true, nullptr);
  Require(label.decimals == 2 && format_originals == 1, "cargo precision is set before the native format call");
  ui.cargo_significant_decimals = -8;
  ColourTextLocalizer_SetLocalTextParameters_Hook(format, native_text, true, nullptr);
  Require(label.decimals == 0, "negative cargo precision clamps to zero without changing configuration");
  ui.cargo_significant_decimals = 42;
  ColourTextLocalizer_SetLocalTextParameters_Hook(format, native_text, true, nullptr);
  Require(label.decimals == 6 && ui.cargo_significant_decimals == 42, "large cargo precision clamps only presentation");
  ui.format_cargo_values        = false;
  ui.cargo_significant_decimals = 1;
  ColourTextLocalizer_SetLocalTextParameters_Hook(format, native_text, true, nullptr);
  Require(label.decimals == 6, "disabled formatting does not mutate already-bound native fields");
  ui.format_cargo_values = true;
  for (auto* value : {unrelated.get(), lookalike.get(), static_cast<Il2CppString*>(nullptr)}) {
    label.identifier = value;
    ColourTextLocalizer_SetLocalTextParameters_Hook(format, native_text, true, nullptr);
    Require(label.decimals == 6, "noncargo, Unicode lookalike and absent identifiers keep native precision");
  }
  label.identifier            = identifier.get();
  int        render_originals = 0;
  const auto render           = [&](auto* receiver) {
    Require(receiver == native_bar && bar.snap, "native cargo render observes snap while retaining exact receiver");
    ++render_originals;
  };
  for (const bool previous : {false, true}) {
    bar.snap = previous;
    LegacyComparableProgressBar_SetWidgetData_Hook(render, native_bar);
    Require(bar.snap == previous, "cargo snap restores both original prefab flag states");
  }
  bar.snap = false;
  try {
    LegacyComparableProgressBar_SetWidgetData_Hook([](auto*) { throw std::runtime_error("native render failure"); },
                                                   native_bar);
    Require(false, "the controlled original should throw");
  } catch (const std::runtime_error&) {
    Require(!bar.snap, "snap restoration survives an unwinding original rather than contaminating the pooled bar");
  }
  const auto native = [&](auto*) {
    ++render_originals;
    Require(!bar.snap, "ordinary bar retains snap=false");
  };
  ui.instant_cargo_counter = false;
  const auto next_root     = warp_next_root;
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
  Require(warp_next_root == next_root, "the idle cargo counter renders without allocating a managed handle");
  ui.instant_cargo_counter = true;
  bar.context              = &other_context;
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
  bar.context = nullptr;
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
  bar.context      = &cargo_context;
  label.identifier = unrelated.get();
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
  Require(render_originals == 6 && format_originals == 7, "all guarded paths preserve one original invocation");

  label.identifier         = identifier.get();
  ui.instant_cargo_counter = false;
  auto rounded             = make_string(u"<color=red>3.83M</color>/3.83M");
  label.rendered           = rounded.get();
  auto&           derived  = Define("Digit.PrimeServer.Models", "DerivedCargo", IL2CPP_TYPE_CLASS, &cargo);
  CargoNativeData child{{&derived.klass}, 10, 10};
  bar.context              = &child.header;
  ui.instant_cargo_counter = true;
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
  Require(render_originals == 7 && label.rendered == rounded.get(),
          "a derived context with the cargo label keeps the native animation and text");
  // Cargo pip decisions must never read or change the localized amount.
  bar.context              = &cargo_context;
  ui.instant_cargo_counter = false;
  ui.show_cargo_full       = true;
  data.used                = 3835149;
  data.maximum             = 3835150;
  for (const bool overridden : {false, true}) {
    label.overridden = overridden;
    LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
    Require(label_sample().Full(), "the native cargo label still provides an unrounded diagnostic sample");
  }
  label.overridden = false;
  data.used        = data.maximum;
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
  LegacyComparableProgressBar_SetWidgetData_Hook([&](auto*) { bar.context = &other_context; }, native_bar);
  Require(render_originals == 10 && !label.target_reads && label.rendered == rounded.get(),
          "full, overridden and rebound cargo labels retain the untouched native text");

  auto& hold_class = Define("Digit.PrimeServer.Models", "CargoHoldData", IL2CPP_TYPE_CLASS, &object_class);
  auto& state_class =
      Define("Digit.PrimeServer.Models", "FleetState", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(FleetState));
  auto& manager_class = Define("Digit.Prime.FleetManagement", "FleetsManager", IL2CPP_TYPE_CLASS, &object_class);
  CargoDiagnosticsStartup(manager_class);
  state_class.is_enum = true;
  hold_class.klass.instance_size       = sizeof(CargoNativeHold);
  fleet_data_class.klass.instance_size = sizeof(CargoNativeFleet);
  auto& get_cargo =
      AddMethod(hold_class, "get_CurrentCargo",
                reinterpret_cast<void*>(+[](CargoNativeHold* self, const MethodInfo*) { return self->current; }),
                T(progress), {});
  AddProperty(hold_class, "CurrentCargo", &get_cargo);
  AddMethod(fleet_data_class, "get_CargoHoldData",
            reinterpret_cast<void*>(+[](CargoNativeFleet* self, const MethodInfo*) { return self->hold; }),
            T(hold_class), {});
  auto& get_state =
      AddMethod(fleet_data_class, "get_CurrentState",
                reinterpret_cast<void*>(+[](CargoNativeFleet* self, const MethodInfo*) { return self->state; }),
                T(state_class), {});
  AddProperty(fleet_data_class, "CurrentState", &get_state);

  Il2CppObject     manager_object{&manager_class.klass};
  auto*            manager = reinterpret_cast<FleetsManager*>(&manager_object);
  CargoNativeHold  hold{{&hold_class.klass}, &data};
  CargoNativeFleet fleet{{&fleet_data_class.klass}, &hold};
  CargoNativeData  other_data{{&cargo.klass}, 3835148, 3835150};
  CargoNativeHold  other_hold{{&hold_class.klass}, &other_data};
  CargoNativeFleet other{{&fleet_data_class.klass}, &other_hold};
  using Pip            = FleetPipType;
  const auto check_pip = [&](CargoNativeFleet& ship, Pip original, Pip expected) {
    auto*      player = reinterpret_cast<FleetPlayerData*>(&ship);
    int        calls  = 0;
    const auto actual = FleetsManager_FleetPipTypeForFleet_Hook(
        [&](auto* receiver, auto* requested) {
          Require(receiver == manager && requested == player, "cargo pip preserves the manager and requested fleet");
          ++calls;
          return original;
        },
        manager, player);
    Require(calls == 1 && actual == expected, "cargo pip calls the native selector once and preserves icon priority");
  };
  const auto check_capacity = [&](double used, double capacity, Pip expected) {
    data.used    = used;
    data.maximum = capacity;
    check_pip(fleet, Pip::HasCargo, expected);
  };
  check_capacity(3170000, 3170000, Pip::CargoFull);
  check_capacity(3170001, 3170000, Pip::CargoFull);
  check_capacity(16777219, 16777220, Pip::CargoFull);
  check_capacity(33554432, 33554434, Pip::HasCargo); // Both round to the same float despite the two-unit gap.
  check_capacity(0, 1, Pip::HasCargo);
  check_capacity(10, 0, Pip::HasCargo);
  check_capacity(0, 0, Pip::HasCargo);
  check_capacity(std::numeric_limits<double>::infinity(), 10, Pip::HasCargo);
  // Client 282 stopped collecting loot one unit short. The neighboring fleet still has room.
  check_capacity(3835149, 3835150, Pip::CargoFull);
  check_pip(fleet, Pip::IdleInSpace, Pip::CargoFull);
  check_pip(other, Pip::HasCargo, Pip::HasCargo);
  check_pip(other, Pip::IdleInSpace, Pip::IdleInSpace);
  check_pip(other, Pip::CargoFull, Pip::CargoFull);
  check_pip(fleet, Pip::HasCargo, Pip::CargoFull);
  for (const auto pip : {Pip::None, Pip::Warping, Pip::Targeting, Pip::InArmadaEligible})
    check_pip(fleet, pip, pip);
  fleet.state = FleetState::Mining;
  check_pip(fleet, Pip::IdleInSpace, Pip::IdleInSpace);
  fleet.state        = FleetState::IdleInSpace;
  ui.show_cargo_full = false;
  check_pip(fleet, Pip::HasCargo, Pip::HasCargo);
  check_pip(fleet, Pip::IdleInSpace, Pip::IdleInSpace);
  check_pip(fleet, Pip::CargoFull, Pip::CargoFull);
  ui.show_cargo_full = true;
  data.projected     = true;
  check_pip(fleet, Pip::HasCargo, Pip::HasCargo);
  data.projected = false;
  data.fail_used = true;
  check_pip(fleet, Pip::HasCargo, Pip::HasCargo);
  data.fail_used = false;
  hold.current   = nullptr;
  check_pip(fleet, Pip::HasCargo, Pip::HasCargo);
  fleet.hold = nullptr;
  check_pip(fleet, Pip::IdleInSpace, Pip::IdleInSpace);
  auto amount = make_string(u"3.83M");
  CargoNativePanelCases(hold_class, colour, cargo, amount.get());
  std::cout << "Cargo production adapters: native fleet icons and panel, unchanged amounts, precision and snap "
               "restoration passed\n";
}
} // namespace
