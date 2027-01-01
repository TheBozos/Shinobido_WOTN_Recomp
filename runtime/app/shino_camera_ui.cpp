// The window's Camera tab (F2, beside Controls, Video and Cheats): shino_camera.h's options, applied as they are moved
// and saved when let go. Only in the window build.
#include "shino_camera.h"

#include "bozo/app/settings_tabs.h"
#include "imgui.h"

#include <algorithm>
#include <cstdio>

namespace shino::camera
{
    void registerMenu()
    {
        namespace ui = bozo::app::ui;
        ui::registerTab("Camera", [] {
            static bool unsaved = false;
            Options o = options();
            bool changed = false;

            ui::heading("Field of view");
            const struct
            {
                const char *label, *description;
            } rows[kScenes] = {
                {"In missions", "Percent of the game's own (53 degrees from the bottom of the picture to its top)."},
                {"In the Hideout", "Percent of the game's own (32 degrees)."},
                {"In cutscenes", "Percent of each shot's own. Wider ones can show what the shot was framed to leave out."},
            };
            const float gap = ImGui::GetStyle().ItemSpacing.x, side = ImGui::GetFrameHeight();
            for (int i = 0; i < kScenes; ++i)
            {
                ImGui::PushID(i);
                ui::beginRow(rows[i].label, rows[i].description);
                // The slider (Ctrl + click: a value typed), then a tenth less or more at a time
                ImGui::SetNextItemWidth(ui::rowWidth() - 2.0f * (side + gap));
                changed |= ImGui::SliderFloat("##slider", &o.fov[i], kMinFov, kMaxFov, "%.1f%%", ImGuiSliderFlags_AlwaysClamp);
                bool focused = ImGui::IsItemFocused();
                char text[32];
                std::snprintf(text, sizeof(text), "%.1f%%", double(o.fov[i]));
                ui::reportFocus("slider", text);
                ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
                const auto step = [&](const char *name, const char *spoken, float by) {
                    ImGui::SameLine();
                    if (ImGui::Button(name, ImVec2(side, 0)))
                    {
                        o.fov[i] = std::clamp(o.fov[i] + by, kMinFov, kMaxFov);
                        changed = true;
                    }
                    focused |= ImGui::IsItemFocused();
                    ui::reportFocus("button", spoken);
                };
                step("-", "less", -0.1f);
                step("+", "more", 0.1f);
                ImGui::PopItemFlag();
                ui::endRow(focused);
                ImGui::PopID();
            }

            ui::heading("Movement");
            changed |= ui::toggleRow("Turns with the ninja", "The camera turns towards where he goes. Off: only the right stick and R1 turn it.", &o.follow);
            changed |= ui::toggleRow("Moves off when close to him", "Held close to him by a wall, the camera moves round to where it has room. Off: it stays there.", &o.close);
            changed |= ui::toggleRow("Tilts with the ground", "The camera tilts on roofs and slopes, and levels as he runs. Off: only the right stick tilts it.", &o.tilt);
            changed |= ui::toggleRow("Tilts when he hangs", "On a ledge, the camera rises and looks down on him. Off: it keeps your tilt.", &o.ledge);
            changed |= ui::toggleRow("Follows the locked-on enemy", "Locked on, the camera keeps the enemy in view, whatever the ones above. Off: it stays yours to turn.", &o.lock);
            changed |= ui::toggleRow("Stays tilted after a kill", "After a finishing move from above, locked on, the camera is still tilted down for a moment. Off: it comes back level.", &o.kill);

            ui::heading("Blur");
            changed |= ui::toggleRow("In the Hideout", "The game's soft glow: the picture blended over itself, a little to each side.", &o.blur);
            changed |= ui::toggleRow("In cutscenes", "Each frame leaves a trail on the next.", &o.blurCutscenes);

            ui::heading("What stays");
            static const char *const kStayNames[kStays] = {"As in the game", "A minute", "The whole mission"};
            const auto stay = [&](const char *label, const char *description, Stay &value) {
                int index = int(value);
                if (!ui::choiceRow(label, description, &index, kStayNames, kStays))
                    return;
                value = static_cast<Stay>(index);
                changed = true;
            };
            stay("Blood", "On the ground and the walls. The game keeps four marks of each kind, for 5 seconds. Its own Show Blood still turns all of it off.", o.blood);
            stay("Dropped torches", "The torches of the dead burn on where they fell. The game takes them away after 12 seconds.", o.torches);

            ui::heading("Distance");
            const auto distance = [&](const char *label, const char *description, const char *noLimit, float &value) {
                char names[kDistanceSteps][24];
                const char *list[kDistanceSteps];
                for (int i = 0; i < kDistanceSteps; ++i)
                {
                    std::snprintf(names[i], sizeof(names[i]), "%.0f%%", double(kDistances[i]));
                    list[i] = i == 0 ? "As in the game" : kDistances[i] == kNoLimit ? noLimit : names[i];
                }
                int index = distanceStep(value);
                if (!ui::choiceRow(label, description, &index, list, kDistanceSteps))
                    return;
                value = kDistances[index];
                changed = true;
            };
            distance("Draw distance", "How far walls, houses and the ground are drawn. Farther ones no longer appear as you come closer. More to draw: in the open, the frame rate can drop by up to half.", "Everything", o.drawDistance);
            distance("Fog distance", "How far the fog begins and hides everything. With less fog, draw farther too: the fog hides where the scenery ends.", "No fog", o.fog);

            if (changed)
            {
                setOptions(o, false);
                unsaved = true;
            }
            if (ui::button("Back to the game's own"))
            {
                setOptions(Options{}, false);
                unsaved = true;
            }
            if (unsaved && !ImGui::IsAnyItemActive()) // let go: one write a change, not one a frame
            {
                setOptions(options(), true);
                unsaved = false;
            }
        });
    }
} // namespace shino::camera
