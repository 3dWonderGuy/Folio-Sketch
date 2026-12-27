// The few controls that all panels are made of, so that they look the same everywhere.

#ifndef FOLIO_INSPECTOR_WIDGETS_HPP_
#define FOLIO_INSPECTOR_WIDGETS_HPP_

#include <imgui.h>

#include <cstddef>

#include "folio_sketch.hpp"

namespace Inspector {

// Round corners and large controls. `scale` is 1 on an ordinary screen.
void SetStyle(float scale, bool isDark);

void Label(const char* text);

// These return true when the value changed. `help` shows when the pointer rests on it.
bool Slider(const char* label, float& value, float least, float most, const char* format,
            const char* help = nullptr, int flags = 0);
bool Slider(const char* label, int& value, int least, int most, const char* help = nullptr);
// In degrees, for a value in radians
bool DegreeSlider(const char* label, float& radians, float least, float most, const char* format,
                  const char* help = nullptr);
bool Toggle(const char* label, bool& value, const char* help = nullptr);

// Chooses one name of a list. Returns true if that changed `value`.
template <typename Enum, size_t kCount>
bool Choice(const char* label, Enum& value, const char* const (&names)[kCount]) {
  Label(label);
  int chosen = static_cast<int>(value);
  ImGui::PushID(label);
  const bool changed = ImGui::Combo("##choice", &chosen, names, static_cast<int>(kCount));
  ImGui::PopID();
  if (changed) value = static_cast<Enum>(chosen);
  return changed;
}

// A row of ready colors, then a button to mix your own
bool ColorPicker(const char* id, Folio::ColorRgba& color);

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_WIDGETS_HPP_
