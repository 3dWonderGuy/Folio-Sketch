/**
 * =========================================================================================
 * @file inspectorV2.0/ui/tabs/tab_fun_brushes.cpp
 * @brief Workspace 6: Universal Multi-Coat Brush Studio & Cahier Presets
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include "engine/ink_engine.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include <string>

namespace Folio::V2 {

void RenderTabFunBrushes(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw) {
    if (gui.currentWorkspaceTab == 5) {
        static std::vector<Folio::Brush> s_presets = Folio::InkEngine::GetBuiltInBrushPresets();
        auto& activeRecipe = layerManager.GetPen();
        int activeIdx = layerManager.GetActivePresetIndex();

        if (activeRecipe.coats.empty() && !s_presets.empty()) {
            activeRecipe = s_presets[0];
            layerManager.SetPen(activeRecipe);
        }

        auto& style = layerManager.GetPen();
        bool recipeModified = false;

        ImGui::TextColored(ImVec4(0.2f, 0.85f, 1.0f, 1.0f), "UNIVERSAL MULTI-COAT BRUSH COMPOSER");
        ImGui::TextDisabled("Procedural multi-coat & signal modulators compiled to 240Hz GPU instances.");

        // Quick action toolbar
        if (ImGui::Button("Inject Scribble")) {
            layerManager.InjectTestScribble();
            needsRedraw = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Canvas (C)")) {
            layerManager.ClearDocument();
            needsRedraw = true;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Multi-Stroke Mode", &gui.funBrushMultiStroke)) {
            layerManager.SetTestbedMode(!gui.funBrushMultiStroke);
            needsRedraw = true;
        }
        const bool live = layerManager.IsPlayingLive();
        if (live) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.55f, 0.32f, 1.0f));
        if (ImGui::Button(live ? "Live strokes: playing (tap to pause)" : "Play live strokes", ImVec2(-1.0f, 30.0f))) {
            layerManager.SetPlayLive(!live);
            needsRedraw = true;
        }
        if (live) ImGui::PopStyleColor();

        ImGui::SeparatorText("Cahier Preset Gallery");

        // 3-column grid of preset buttons
        ImGui::Columns(3, "PresetGrid", false);
        for (int i = 0; i < static_cast<int>(s_presets.size()); ++i) {
            bool isSelected = (activeIdx == i);
            if (isSelected) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.45f, 0.85f, 1.0f));
            }

            if (ImGui::Button(s_presets[i].name.c_str(), ImVec2(-1.0f, 28.0f))) {
                layerManager.SetActivePresetIndex(i);
                layerManager.SetPen(s_presets[i]);
                recipeModified = true;
                if (s_presets[i].emitsSnow) { // snow needs the other strokes kept, and the clock running
                    gui.funBrushMultiStroke = true;
                    layerManager.SetTestbedMode(false);
                    layerManager.SetPlayLive(true);
                }
            }

            if (isSelected) {
                ImGui::PopStyleColor();
            }
            ImGui::NextColumn();
        }
        ImGui::Columns(1);

        // Active Preset Description Banner
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.13f, 0.17f, 1.0f));
        ImGui::BeginChild("PresetDesc", ImVec2(0.0f, 54.0f), true, ImGuiWindowFlags_None);
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.2f, 1.0f), "%s (%zu coats)",
                           activeRecipe.name.c_str(), activeRecipe.coats.size());
        ImGui::TextWrapped("%s", activeRecipe.description.c_str());
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::SeparatorText("Quick Macro Controls");
        recipeModified |= ImGui::SliderFloat("Stroke Base Width", &style.widthMm, 0.2f, 16.0f, "%.2f mm");

        float col[3] = {
            static_cast<float>(style.color.r) / 255.0f,
            static_cast<float>(style.color.g) / 255.0f,
            static_cast<float>(style.color.b) / 255.0f
        };
        if (ImGui::ColorEdit3("Base Pigment Color", col)) {
            style.color = Folio::ColorRgba(
                static_cast<uint8_t>(col[0] * 255.0f),
                static_cast<uint8_t>(col[1] * 255.0f),
                static_cast<uint8_t>(col[2] * 255.0f),
                255
            );
            recipeModified = true;
        }

        static float s_spreadMultiplier = 1.0f;
        if (ImGui::SliderFloat("Effect Spread / Amplitude", &s_spreadMultiplier, 0.2f, 3.0f, "%.2fx")) {
            // Scale all lateral offsets & amplitudes in the active recipe
            for (auto& coat : activeRecipe.coats) {
                coat.lateralOffsetMm *= s_spreadMultiplier;
                for (auto& mod : coat.modulators) {
                    if (mod.target == Folio::ModulatorTarget::LateralOffset ||
                        mod.target == Folio::ModulatorTarget::WorldOffsetX ||
                        mod.target == Folio::ModulatorTarget::WorldOffsetY) {
                        mod.amplitude *= s_spreadMultiplier;
                    }
                }
            }
            recipeModified = true;
            s_spreadMultiplier = 1.0f; // reset slider to 1.0 anchor
        }

        static float s_freqMultiplier = 1.0f;
        if (ImGui::SliderFloat("Pattern Spacing / Wavelength", &s_freqMultiplier, 0.25f, 4.0f, "%.2fx")) {
            for (auto& coat : activeRecipe.coats) {
                coat.stampGapMm *= s_freqMultiplier;
                for (auto& mod : coat.modulators) {
                    if (s_freqMultiplier > 0.01f) {
                        mod.frequency /= s_freqMultiplier;
                    }
                }
            }
            recipeModified = true;
            s_freqMultiplier = 1.0f;
        }

        if (activeRecipe.emitsSnow) {
            auto& snow = layerManager.GetSnowSettings();
            ImGui::SliderFloat("Snowfall", &snow.flakesPerSecPer100Mm, 5.0f, 120.0f, "%.0f flakes/s per 100 mm");
            ImGui::SliderFloat("Fall Speed", &snow.fallSpeedMmPerSec, 4.0f, 40.0f, "%.0f mm/s");
            ImGui::SliderFloat("Deepest Pile", &snow.maxPileMm, 1.0f, 15.0f, "%.1f mm");
        }

        ImGui::SeparatorText("Pen Behavior (applies to every brush)");
        recipeModified |= ImGui::Checkbox("Pressure", &activeRecipe.usePressure);
        ImGui::SameLine();
        recipeModified |= ImGui::Checkbox("Velocity", &activeRecipe.useVelocity);
        ImGui::SameLine();
        recipeModified |= ImGui::Checkbox("Tilt", &activeRecipe.useTilt);
        recipeModified |= ImGui::SliderFloat("Stroke Opacity", &activeRecipe.opacity, 0.05f, 1.0f, "%.2f");
        recipeModified |= ImGui::SliderFloat("Paper Grain", &activeRecipe.grain, 0.0f, 1.0f, "%.2f");
        recipeModified |= ImGui::Checkbox("No Overlap Darkening (union)", &activeRecipe.unionOverlap);

        // =====================================================================
        // Interactive Multi-Coat & Modulator Inspector
        // =====================================================================
        if (ImGui::CollapsingHeader("Live Multi-Coat & Modulator Editor")) {
            ImGui::Indent(8.0f);

            if (ImGui::Button("+ Add New Coat Layer")) {
                Folio::BrushCoatSpec newCoat;
                newCoat.name = "Custom Coat " + std::to_string(activeRecipe.coats.size() + 1);
                activeRecipe.coats.push_back(newCoat);
                recipeModified = true;
            }

            int coatToDelete = -1;
            for (int cIdx = 0; cIdx < static_cast<int>(activeRecipe.coats.size()); ++cIdx) {
                auto& coat = activeRecipe.coats[cIdx];
                ImGui::PushID(cIdx);

                char headerTitle[128];
                snprintf(headerTitle, sizeof(headerTitle), "[Coat %d] %s (%s)###CoatHeader",
                         cIdx + 1, coat.name.c_str(),
                         (coat.paintMethod == Folio::PaintMethod::Line) ? "Line" : "Stamps");

                if (ImGui::TreeNode(headerTitle)) {
                    // Coat Name
                    char nameBuf[64];
                    strncpy(nameBuf, coat.name.c_str(), sizeof(nameBuf) - 1);
                    nameBuf[sizeof(nameBuf) - 1] = '\0';
                    if (ImGui::InputText("Coat Name", nameBuf, sizeof(nameBuf))) {
                        coat.name = nameBuf;
                        recipeModified = true;
                    }

                    // Paint Method
                    const char* modes[] = { "Line", "Stamps" };
                    int curMode = static_cast<int>(coat.paintMethod);
                    if (ImGui::Combo("Paint Method", &curMode, modes, IM_ARRAYSIZE(modes))) {
                        coat.paintMethod = static_cast<Folio::PaintMethod>(curMode);
                        recipeModified = true;
                    }

                    const char* blends[] = { "Normal", "Multiply", "Add (glow)", "Max union (no self-darkening)" };
                    int blend = static_cast<int>(coat.blendMode);
                    if (ImGui::Combo("Blend Mode", &blend, blends, IM_ARRAYSIZE(blends))) {
                        coat.blendMode = static_cast<Folio::CoatBlendMode>(blend);
                        recipeModified = true;
                    }

                    if (coat.paintMethod == Folio::PaintMethod::Line) {
                        const char* nibs[] = { "Round", "Oval", "Square", "Chisel" };
                        int nib = static_cast<int>(coat.nib.shape);
                        if (ImGui::Combo("Nib Shape", &nib, nibs, IM_ARRAYSIZE(nibs))) {
                            coat.nib.shape = static_cast<Folio::NibShape>(nib);
                            if (coat.nib.shape != Folio::NibShape::Round && coat.nib.aspectRatio < 1.01f) {
                                coat.nib.aspectRatio = 3.0f; // a 1:1 nib hides the difference
                                coat.nib.angleRad = -0.785398f;
                            }
                            recipeModified = true;
                        }
                        if (coat.nib.shape != Folio::NibShape::Round) {
                            recipeModified |= ImGui::SliderFloat("Nib Width : Thickness", &coat.nib.aspectRatio, 1.0f, 10.0f, "%.1f : 1");
                            recipeModified |= ImGui::SliderAngle("Nib Angle", &coat.nib.angleRad, -90.0f, 90.0f);
                            recipeModified |= ImGui::Checkbox("Nib Turns With The Stroke", &coat.nib.followPath);
                        }
                        if (coat.nib.shape == Folio::NibShape::Square) {
                            recipeModified |= ImGui::SliderFloat("Corner Roundness", &coat.nib.roundness, 0.0f, 1.0f, "%.2f");
                        }
                    }

                    recipeModified |= ImGui::SliderFloat("Width Scale", &coat.widthScale, 0.05f, 4.0f, "%.2fx");
                    recipeModified |= ImGui::SliderFloat("Lateral Offset (Normal)", &coat.lateralOffsetMm, -20.0f, 20.0f, "%.2f mm");
                    recipeModified |= ImGui::SliderFloat("World Offset X", &coat.worldOffsetX, -20.0f, 20.0f, "%.2f mm");
                    recipeModified |= ImGui::SliderFloat("World Offset Y", &coat.worldOffsetY, -20.0f, 20.0f, "%.2f mm");

                    if (coat.paintMethod == Folio::PaintMethod::Stamps) {
                        const std::string current = coat.stamps.empty() ? "Short line"
                            : std::to_string(coat.stamps.size()) + (coat.stamps.size() == 1 ? " shape" : " shapes in turn");
                        if (ImGui::BeginCombo("Stamp Shape", current.c_str())) {
                            if (ImGui::Selectable("Short line")) { coat.stamps.clear(); recipeModified = true; }
                            if (ImGui::Selectable("Triangle")) {
                                coat.stamps = { Folio::StampShape::Triangle(0.95f, 1.25f) };
                                recipeModified = true;
                            }
                            if (ImGui::Selectable("Snowflake")) { // a shape the library knows nothing about
                                Folio::StampShape flake;
                                for (int arm = 0; arm < 3; ++arm) {
                                    const float x = 0.5f * std::cos(arm * 1.0472f), y = 0.5f * std::sin(arm * 1.0472f);
                                    flake.paths.push_back({ { { -x, -y, 0.05f }, { x, y, 0.05f } } });
                                }
                                coat.stamps = { flake };
                                recipeModified = true;
                            }
                            ImGui::EndCombo();
                        }
                        if (coat.stamps.size() > 1) {
                            recipeModified |= ImGui::SliderInt("Repeat From Shape", &coat.stampRepeatFrom, 0, static_cast<int>(coat.stamps.size()) - 1);
                        }
                        recipeModified |= ImGui::Checkbox("Weave With Next Coat", &coat.weaveWithNext);
                        recipeModified |= ImGui::SliderFloat("Stamp Spacing", &coat.stampGapMm, 0.5f, 30.0f, "%.1f mm");
                        recipeModified |= ImGui::SliderFloat("Stamp Length", &coat.stampLengthMm, 0.5f, 30.0f, "%.1f mm");
                        recipeModified |= ImGui::SliderFloat("Tip/Base Radius Ratio", &coat.radiusEndRatio, 0.01f, 3.0f, "%.2f");

                        const char* orients[] = { "Follow Tangent", "Perpendicular Alternate", "Gravity Down (+Y)", "Fixed Angle (45°)", "Hang Down From Stroke (flat base)" };
                        int curOrient = static_cast<int>(coat.stampDirection);
                        if (ImGui::Combo("Orientation", &curOrient, orients, IM_ARRAYSIZE(orients))) {
                            coat.stampDirection = static_cast<Folio::StampDirection>(curOrient);
                            recipeModified = true;
                        }
                    }

                    // Color Mode
                    const char* colModes[] = { "Inherit Base", "Fixed Color", "Invert Base Hue" };
                    int curColMode = static_cast<int>(coat.colorMode);
                    if (ImGui::Combo("Color Mode", &curColMode, colModes, IM_ARRAYSIZE(colModes))) {
                        coat.colorMode = static_cast<Folio::CoatColorMode>(curColMode);
                        recipeModified = true;
                    }
                    if (coat.colorMode == Folio::CoatColorMode::FixedColor) {
                        float fc[4] = {
                            coat.fixedColor.r / 255.0f, coat.fixedColor.g / 255.0f,
                            coat.fixedColor.b / 255.0f, coat.fixedColor.a / 255.0f
                        };
                        if (ImGui::ColorEdit4("Fixed Coat Color", fc)) {
                            coat.fixedColor = Folio::ColorRgba(
                                static_cast<uint8_t>(fc[0] * 255.0f), static_cast<uint8_t>(fc[1] * 255.0f),
                                static_cast<uint8_t>(fc[2] * 255.0f), static_cast<uint8_t>(fc[3] * 255.0f)
                            );
                            recipeModified = true;
                        }
                    }

                    recipeModified |= ImGui::SliderFloat("Hue Offset", &coat.hueOffsetDeg, -180.0f, 180.0f, "%.1f°");
                    recipeModified |= ImGui::SliderFloat("Lightness Offset", &coat.lightnessOffset, -1.0f, 1.0f, "%.2f");
                    recipeModified |= ImGui::SliderFloat("Opacity Scale", &coat.opacityScale, 0.0f, 1.0f, "%.2f");

                    // Modulators list
                    ImGui::SeparatorText("Signal Modulators");
                    if (ImGui::Button("+ Add Modulator")) {
                        Folio::BrushModulator m;
                        coat.modulators.push_back(m);
                        recipeModified = true;
                    }

                    int modToDelete = -1;
                    for (int mIdx = 0; mIdx < static_cast<int>(coat.modulators.size()); ++mIdx) {
                        auto& mod = coat.modulators[mIdx];
                        ImGui::PushID(mIdx);

                        ImGui::Text("Modulator #%d", mIdx + 1);
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Delete##Mod")) {
                            modToDelete = mIdx;
                        }

                        const char* sources[] = {
                            "Arc Length", "Pressure", "Velocity",
                            "Tilt", "Travel Angle", "Stroke Progress", "Stamp Index", "Time (Seconds)",
                            "Time Since Input", "Time Since Stroke End", "Distance Remaining", "Ink Flow"
                        };
                        int curSrc = static_cast<int>(mod.source);
                        if (ImGui::Combo("Source", &curSrc, sources, IM_ARRAYSIZE(sources))) {
                            mod.source = static_cast<Folio::ModulatorSource>(curSrc);
                            recipeModified = true;
                        }

                        const char* waveforms[] = {
                            "Linear", "Sine Wave", "Triangle Zigzag", "Mirror Cycle",
                            "Alternate Swap (+/-1)", "1D Value Noise", "Hash Random",
                            "Ease Out Clamped", "Blink Pulse", "Traveling Wave (Jelly)",
                            "Spring Settle"
                        };
                        int curWf = static_cast<int>(mod.waveform);
                        if (ImGui::Combo("Waveform", &curWf, waveforms, IM_ARRAYSIZE(waveforms))) {
                            mod.waveform = static_cast<Folio::ModulatorWaveform>(curWf);
                            recipeModified = true;
                        }

                        const char* targets[] = {
                            "Radius Scale", "Lateral Offset (Normal)", "World Offset X", "World Offset Y",
                            "Stamp Length", "Hue Shift (Deg)", "Lightness Shift", "Opacity Scale", "Depth (woven coats)"
                        };
                        int curTgt = static_cast<int>(mod.target);
                        if (ImGui::Combo("Target", &curTgt, targets, IM_ARRAYSIZE(targets))) {
                            mod.target = static_cast<Folio::ModulatorTarget>(curTgt);
                            recipeModified = true;
                        }

                        recipeModified |= ImGui::SliderFloat("Frequency", &mod.frequency, 0.001f, 10.0f, "%.4f");
                        recipeModified |= ImGui::SliderFloat("Amplitude", &mod.amplitude, -20.0f, 20.0f, "%.2f");
                        recipeModified |= ImGui::SliderFloat("Phase", &mod.phase, -3.1415f, 3.1415f, "%.2f rad");
                        recipeModified |= ImGui::SliderFloat("Bias", &mod.bias, -10.0f, 10.0f, "%.2f");

                        ImGui::Separator();
                        ImGui::PopID();
                    }

                    if (modToDelete >= 0 && modToDelete < static_cast<int>(coat.modulators.size())) {
                        coat.modulators.erase(coat.modulators.begin() + modToDelete);
                        recipeModified = true;
                    }

                    if (ImGui::Button("Delete This Coat Layer")) {
                        coatToDelete = cIdx;
                    }

                    ImGui::TreePop();
                }
                ImGui::PopID();
            }

            if (coatToDelete >= 0 && coatToDelete < static_cast<int>(activeRecipe.coats.size())) {
                activeRecipe.coats.erase(activeRecipe.coats.begin() + coatToDelete);
                recipeModified = true;
            }

            ImGui::Unindent(8.0f);
        }

        if (recipeModified) {
            layerManager.ApplyRecipeBrushSettings();
            layerManager.RebuildDocumentCustomInstances();
            needsRedraw = true;
        }

    }
}

} // namespace Folio::V2
