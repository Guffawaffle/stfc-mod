#pragma once

#include "settings_values.h"

using SettingsDrawerDelegate = settings_binding::ReferenceDelegate;
using SettingsChoiceButtons  = il2cpp::List<GenericButtonContext*>;

struct DrawerCallbackToken : il2cpp::Object {
  // Only donor metadata is used. Each token is a distinct managed receiver of the two exact Int32 signatures.
  using Class = il2cpp::Class<"mscorlib", "System.Text", "StringBuilder">;
};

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
  static il2cpp::GcHandle Create(SettingsChoiceButtons* items, DrawerCallbackToken* receiver, il2cpp::Method set,
                                 il2cpp::Method get)
  {
    const auto ctor = SettingsChoiceDrawerData::Constructor();
    if (!ctor || !items || !receiver)
      return {};
    auto on_select = il2cpp::GcHandle::Strong(
        il2cpp::NewClosedDelegate(il2cpp_class_from_type(ctor.Info()->parameters[1]), receiver, set));
    auto get_selected = il2cpp::GcHandle::Strong(
        il2cpp::NewClosedDelegate(il2cpp_class_from_type(ctor.Info()->parameters[2]), receiver, get));
    if (!on_select || !get_selected)
      return {};
    auto drawer = il2cpp::GcHandle::Strong(il2cpp::Allocate<SettingsChoiceDrawerData>());
    return drawer
                   && il2cpp::detail::TryInvoke<void>(ctor.Info(), drawer.Get(), items, on_select.Get(),
                                                      get_selected.Get())
               ? std::move(drawer)
               : il2cpp::GcHandle{};
  }
  static il2cpp::GcHandle NewButtons()
  {
    const auto ctor = SettingsChoiceDrawerData::Constructor();
    if (!ctor)
      return {};
    auto  list  = il2cpp::GcHandle::Strong(il2cpp_object_new(il2cpp_class_from_type(ctor.Info()->parameters[0])));
    auto* items = list.Get<SettingsChoiceButtons>();
    if (!items || !items->TryCall<".ctor", void>())
      return {};
    return list;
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

inline bool TryAddSettingsChoiceDrawer(il2cpp::Method method, SettingsContext* settings,
                                       SettingsContainerContext* parent, Il2CppString* id, Il2CppObject* drawer,
                                       Il2CppObject* query)
{
  return method && settings && parent && id && drawer && query
         && il2cpp::detail::TryInvoke<void>(method.Info(), settings, parent, id, drawer, query);
}
