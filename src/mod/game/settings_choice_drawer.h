#pragma once

#include "settings_values.h"

using SettingsDrawerDelegate = settings_binding::ReferenceDelegate;

struct SettingsChoiceDrawerData : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "DropdownDrawerDataContext">;
  static il2cpp::Method Constructor()
  {
    using List   = il2cpp::Class<"mscorlib", "System.Collections.Generic", "List`1">;
    using Action = il2cpp::Class<"mscorlib", "System", "Action`1">;
    using Func   = il2cpp::Class<"mscorlib", "System", "Func`1">;
    const auto method =
        Class::Method<void(settings_binding::ReferenceObject*, SettingsDrawerDelegate*, SettingsDrawerDelegate*)>(
            ".ctor");
    if (!method || method.Info()->klass != Class::Raw() || !method.Info()->parameters)
      return {};
    const auto* types = method.Info()->parameters;
    auto*       i32   = il2cpp::PrimitiveClass<int32_t>();
    return settings_values_binding::ClosedValue(types[0], List::Raw(), GenericButtonContext::Class::Raw())
                   && settings_values_binding::ClosedValue(types[1], Action::Raw(), i32)
                   && settings_values_binding::ClosedValue(types[2], Func::Raw(), i32)
               ? method
               : il2cpp::Method{};
  }
};

struct SettingsChoiceDrawerRow : SettingsOptionContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "DropdownDrawerOptionContext">;

  // The settings tree hands out OptionContext pointers. Only the derived row declares this getter.
  static SettingsChoiceDrawerData* DataFor(SettingsOptionContext* row)
  {
    if (!row || !row->klass || row->klass != Class::Raw())
      return nullptr;
    return static_cast<SettingsChoiceDrawerRow*>(row)->Call<"get_DropdownContext", SettingsChoiceDrawerData*>();
  }
};

struct SettingsChoiceDrawerWidget : Widget<SettingsChoiceDrawerRow> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.GameSettings", "DropdownDrawerOptionWidget">;
  TextLocalizer* Label()
  { return Field<"_label", TextLocalizer*>(); }
};

struct SettingsChoiceDrawerController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "DropdownDrawerViewController">;
};

inline il2cpp::Method AddSettingsChoiceDrawerMethod()
{
  const auto method =
      SettingsContext::Class::Method<void(SettingsContainerContext*, Il2CppString*, SettingsChoiceDrawerData*,
                                          SettingsDrawerDelegate*)>("AddDropdownDrawer");
  const auto query = SettingsPageContext::AddCategoryMethod();
  return method && query && method.Info()->parameters
                 && il2cpp_class_from_type(method.Info()->parameters[2]) == SettingsChoiceDrawerData::Class::Raw()
                 && il2cpp_class_from_type(method.Info()->parameters[3])
                        == il2cpp_class_from_type(query.Info()->parameters[3])
             ? method
             : il2cpp::Method{};
}
