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
void CargoNativeFormat(ColourTextLocalizer*, bool, il2cpp::ArrayObject*, const MethodInfo*) {}
void CargoNativeSetWidget(LegacyComparableProgressBar*, const MethodInfo*) {}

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
  const CargoLogEntry full{{100, 100}, true, "kept"};
  Require(cargo_log.Accept(pending, now) && cargo_log.Accept(full, now),
          "a projection cannot suppress the actual reading in the same frame");
  Require(!cargo_log.Accept(pending, now) && !cargo_log.Accept(full, now + std::chrono::seconds(1)),
          "pooled bars and unchanged refreshes cannot flood the log");
  ResetCargoDiagnostics();
  Require(cargo_log.Accept(full, now), "a fresh diagnostic session accepts an unchanged baseline");
  ResetCargoDiagnostics();
  const CargoLogEntry nearly_full{{99, 100}, true, "absent"};
  Require(cargo_log.Accept(nearly_full, now) && cargo_log.Accept(full, now + std::chrono::milliseconds(30)),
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
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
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
  auto rounded             = make_string(u"<color=red>3.17M</color>/3.17M");
  label.rendered           = rounded.get();
  auto&           derived  = Define("Digit.PrimeServer.Models", "DerivedCargo", IL2CPP_TYPE_CLASS, &cargo);
  CargoNativeData child{{&derived.klass}, 10, 10};
  bar.context              = &child.header;
  ui.instant_cargo_counter = true;
  LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
  Require(render_originals == 7 && label.rendered == rounded.get(),
          "a derived context with the cargo label keeps the native animation and text");
  bar.context              = &cargo_context;
  ui.instant_cargo_counter = false;
  const auto check_full    = [&](double used, double capacity, bool full) {
    data.used        = used;
    data.maximum     = capacity;
    const int before = render_originals;
    LegacyComparableProgressBar_SetWidgetData_Hook(native, native_bar);
    Require(render_originals == before + 1
                && il2cpp::Equals(label.rendered,
                                  full ? "<color=red>3.17M</color>/3.17M  FULL" : "<color=red>3.17M</color>/3.17M"),
            "cargo state follows raw values even if the localized text stays unchanged");
  };
  check_full(3169999, 3170000, false);
  check_full(3170000, 3170000, true);
  check_full(3170001, 3170000, true);
  check_full(16777219, 16777220, false);
  check_full(0, 0, false);
  check_full(std::numeric_limits<double>::infinity(), 10, false);
  data.projected = true;
  check_full(10, 10, false);
  data.projected = false;
  check_full(10, 10, true);
  ui.show_cargo_full = false;
  check_full(10, 10, false);
  ui.show_cargo_full = true;
  label.overridden   = true;
  check_full(10, 10, false);
  label.overridden = false;
  LegacyComparableProgressBar_SetWidgetData_Hook([&](auto*) { bar.context = &other_context; }, native_bar);
  Require(label.rendered && il2cpp::Equals(label.rendered, "<color=red>3.17M</color>/3.17M"),
          "native rebind leaves another context's label untouched");
  std::cout << "Cargo production adapters: precision, live/disabled/reused labels, exact context and snap restoration "
               "passed\n";
}
} // namespace
