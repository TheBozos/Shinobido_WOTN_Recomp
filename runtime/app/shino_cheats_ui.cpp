// The window's Cheats tab (F2, beside Controls and Video): ImGui widgets for shino_cheats.h. Only in the window build.
#include "shino_cheats.h"
#include "shino_garden.h"
#include "shino_play_as.h"

#include "bozo/app/settings_tabs.h"
#include "imgui.h"

#include <string>

namespace shino::cheats
{
    void registerMenu()
    {
        bozo::app::ui::registerTab("Cheats", [] {
            bool health = enabled(Cheat::InfiniteHealth);
            if (ImGui::Checkbox("Infinite health", &health))
                setEnabled(Cheat::InfiniteHealth, health);
            ImGui::TextDisabled("Keeps the ninja's health at its maximum.");
            bool kills = enabled(Cheat::OneHitKills);
            if (ImGui::Checkbox("One-hit kills", &kills))
                setEnabled(Cheat::OneHitKills, kills);
            ImGui::TextDisabled("Every guard's health is kept at 1: the next hit kills him (the game's own death).");
            bool unseen = enabled(Cheat::Unseen);
            if (ImGui::Checkbox("Guards never spot the ninja", &unseen))
                setEnabled(Cheat::Unseen, unseen);
            ImGui::TextDisabled("Nothing of his reaches a guard as a target. They still hear his noises and go to look.");

            ImGui::SetNextItemWidth(300);
            if (int who = int(garden::invasions()); ImGui::Combo("Garden invasions", &who, garden::kInvasionNames, garden::kInvasions))
                garden::setInvasions(garden::Invasions(who));
            ImGui::TextDisabled("Who breaks into the Hideout's garden between missions.");
            ImGui::SetNextItemWidth(300);
            if (int where = int(garden::itemsLost()); ImGui::Combo("Items lost", &where, garden::kItemsLostNames, garden::kItemsLost))
                garden::setItemsLost(garden::ItemsLost(where));
            ImGui::TextDisabled("To the barbarians in the garden, and from what the ninja carries when a mission is failed.");

            ImGui::SeparatorText("Play as");
            play_as::Choice who = play_as::choice();
            const auto list = play_as::characters();
            const int at = play_as::indexOf(who.character);
            ImGui::SetNextItemWidth(300);
            if (ImGui::BeginCombo("##character", list[size_t(at)].name, ImGuiComboFlags_HeightLarge))
            {
                for (int i = 0; i < int(list.size()); ++i)
                    if (ImGui::Selectable(list[size_t(i)].name, i == at))
                    {
                        who.character = list[size_t(i)].number;
                        play_as::choose(who);
                    }
                ImGui::EndCombo();
            }
            ImGui::TextDisabled("In every mission, from the next one loaded on. The guards take a disguised Goh for someone else.");
            ImGui::TextDisabled("To see them all: the Character page of the pause menu and of the title (R1).");
            ImGui::BeginDisabled(who.character <= 0);
            if (ImGui::Checkbox("With their own moves (experimental)", &who.theirMoves))
                play_as::choose(who);
            ImGui::EndDisabled();
            ImGui::TextDisabled("Without it, only the looks change. With it, some have no moves for a wall, a ledge or a finish.");

            ImGui::SeparatorText("Teleport");
            const Player p = player();
            if (p.valid)
                ImGui::Text("Now: %.1f, %.1f, %.1f (health %d / %d); guards %d, %d alive", p.x, p.y, p.z, p.health,
                            p.maxHealth, p.enemies, p.enemiesAlive);
            else
                ImGui::TextDisabled("The ninja is not in play (a menu, a movie, a load).");
            static float target[3] = {0, 0, 0};
            if (ImGui::Button("Here") && p.valid)
            {
                target[0] = p.x;
                target[1] = p.y;
                target[2] = p.z;
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(300);
            ImGui::InputFloat3("##target", target, "%.1f");
            ImGui::SameLine();
            if (ImGui::Button("Go"))
                teleportTo(target[0], target[1], target[2]);
            static float step = 50.0f;
            ImGui::SetNextItemWidth(120);
            ImGui::InputFloat("##step", &step, 10.0f, 50.0f, "%.0f");
            ImGui::SameLine();
            if (ImGui::Button("Forward"))
                teleportBy(step, 0.0f);
            ImGui::SameLine();
            if (ImGui::Button("Back"))
                teleportBy(-step, 0.0f);
            ImGui::SameLine();
            if (ImGui::Button("Up"))
                teleportBy(0.0f, step);
            ImGui::TextDisabled("Forward and back go the way the ninja faces; up lifts him (he falls back, onto a roof if one is under him).");
            ImGui::SeparatorText("The mission");
            auto placeRow = [](const char *label, const Place &place, void (*go)(), const char *none) {
                ImGui::BeginDisabled(!place.valid);
                if (ImGui::Button(label))
                    go();
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (place.valid)
                    ImGui::Text("%.1f, %.1f, %.1f", place.x, place.y, place.z);
                else
                    ImGui::TextDisabled("%s", none);
            };
            placeRow("To the goal", goal(), teleportToGoal, "No goal markers in this mission (yet).");
            placeRow("To the item to take", item(), teleportToItem, "No item to take (or he carries it).");
            placeRow("To the nearest enemy", enemy(), teleportToEnemy, "No enemy left alive.");
            ImGui::TextDisabled("The goal: a carry mission's room, or the nearest way out. The enemy: just behind him.");
            if (ImGui::Button("Complete the mission"))
                completeMission();
            ImGui::SameLine();
            ImGui::TextDisabled("Its objective counted as met (for missions whose trigger is not known yet).");

            ImGui::SeparatorText("Saved positions");
            for (int slot = 0; slot < kSlots; ++slot)
            {
                ImGui::PushID(slot);
                if (ImGui::Button("Save"))
                    savePosition(slot);
                ImGui::SameLine();
                ImGui::BeginDisabled(!hasSavedPosition(slot));
                if (ImGui::Button("Go back"))
                    loadPosition(slot);
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::Text("Slot %d", slot + 1);
                ImGui::PopID();
            }
            ImGui::TextDisabled("A teleport is made at the next frame in play; the camera follows a moment later.");
            const std::string s = status();
            if (!s.empty())
                ImGui::TextWrapped("%s", s.c_str());
        });
    }
} // namespace shino::cheats
