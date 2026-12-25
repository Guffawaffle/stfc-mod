#pragma once

#include <string_view>
#include <unity/ui.h>

// The shared mod checkbox. Its native parent owns it. Callers place it and observe the toggle.
unity::Toggle* CreateModCheckbox(unity::RectTransform* parent, std::string_view name, std::string_view label_text,
                                 il2cpp::Object* font, float height, bool on, const char*& failure, float box_y = 0.0f,
                                 float label_gap = 12.0f);
