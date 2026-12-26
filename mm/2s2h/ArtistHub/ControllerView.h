#pragma once

// Pictures of controllers with lines to their buttons, drawn into the menu. The picture follows the controller that's
// plugged in and Button Symbols; under Settings > Controls another can be chosen below it.
namespace ControllerView {
// Artist Hub > HUD: the symbol the HUD shows for each button. While Button Symbols is Custom each one is a dropdown.
void DrawSymbols();
// Artist Hub > Other: what each button does with Modern Controls, faded while it's off.
void DrawModernControls();
// Settings > Controls: what each button does, or the N64's controller with lines to the buttons its own are mapped to.
void DrawMappings(int port);
} // namespace ControllerView
