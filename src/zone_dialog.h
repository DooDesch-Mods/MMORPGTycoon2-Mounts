// Adds the hunting ground checkbox to the zone dialog of the game.
#pragma once
#include <stdexcept>
#include <string>

namespace mounts {
constexpr const char* zone_dialog_file = "info_zone.win";
constexpr const char* zone_checkbox = "mounts_hunting_ground";

// The checkbox stands on the first tab, in the free space beside the buttons for focus and destroy.
inline std::string with_checkbox(std::string dialog) {
    const auto tab = dialog.find("{zoneinfo_tab_general}");
    const auto focus = tab == std::string::npos ? tab : dialog.find("MessageTo Window Focus", tab);
    const auto button = focus == std::string::npos ? focus : dialog.rfind("mmoButtonPane", focus);
    if (button == std::string::npos || button < tab) throw std::runtime_error("The zone dialog has an unknown layout");
    return dialog.insert(button, std::string("mmoCheckbox\n{\nid \"") + zone_checkbox +
                                     "\";\ndims 240 30;\nanchorType BottomLeft;\nanchorPos 10 41;\nlabel \"Hunting ground for mounts\";\nclickable true;\n}\n");
}
}
