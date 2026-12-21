#pragma once

// Pictures of controllers with lines to their buttons, drawn into the menu. The picture follows the controller that's
// plugged in, or is the one chosen under it.
namespace ControllerView {
// Artist Hub > HUD: the symbol the HUD shows for each button. While Button Symbols is Custom each one is a dropdown.
void DrawSymbols();
// Settings > Controls: what each button does, or the N64's controller with lines to the buttons its own are mapped to.
void DrawMappings(int port);
} // namespace ControllerView
