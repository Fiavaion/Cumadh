#pragma once

// Navigation schemes as data (PRD D8, MUDBOX_PARITY §2): which mouse input and
// modifier keys perform which camera gesture.
//
// A scheme is a JSON document, so presets are data rather than code and users can add
// their own. Maya is the default and is always available; ZBrush and Blender ship as
// presets (builtinSchemes()). Format:
//
//   {
//     "format": "cre-navigation-scheme", "version": 1,
//     "id": "maya", "name": "Maya",
//     "bindings": [
//       { "action": "tumble", "input": "left-drag",    "modifiers": ["alt"] },
//       { "action": "pivot",  "input": "middle-click", "modifiers": ["alt"] },
//       { "action": "zoom",   "input": "wheel",        "modifiers": [] }
//     ]
//   }
//
// Inputs: left-/middle-/right-drag, left-/middle-/right-click, wheel. Drags perform
// tumble, track or dolly; clicks perform pivot; the wheel performs zoom. Modifiers:
// shift, ctrl, alt, meta. A binding matches only its exact modifier set, so Alt+LMB
// does not also match Ctrl+Alt+LMB.

#include "core/json/json.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cre::input {

enum class MouseButton : uint8_t { None, Left, Middle, Right };

// Modifier keys as bit flags. On macOS Qt reports Command as Ctrl and Control as Meta,
// so schemes written with "ctrl" use Command there, as Mac users expect.
enum Modifier : uint8_t { NoModifier = 0, Shift = 1, Ctrl = 2, Alt = 4, Meta = 8 };
using Modifiers = uint8_t;

enum class NavAction : uint8_t {
    None,
    Tumble, // §2 orbit about the focus point
    Track,  // §2 pan in the view plane
    Dolly,  // §2 move toward / away from the focus
    Pivot,  // §2 click: set the focus to the surface under the cursor (tumble on object)
    Zoom,   // §2 wheel
};

enum class InputKind : uint8_t { Drag, Click, Wheel };

struct NavBinding {
    NavAction action = NavAction::None;
    InputKind kind = InputKind::Drag;
    MouseButton button = MouseButton::None; // None for the wheel
    Modifiers modifiers = NoModifier;

    friend bool operator==(const NavBinding&, const NavBinding&) = default;
};

struct NavigationScheme {
    std::string id;   // stable identifier stored in preferences, e.g. "maya"
    std::string name; // shown in the preferences dialog
    std::vector<NavBinding> bindings;

    // The action bound to this exact input, or NavAction::None.
    NavAction match(InputKind kind, MouseButton button, Modifiers modifiers) const;

    friend bool operator==(const NavigationScheme&, const NavigationScheme&) = default;
};

inline constexpr std::string_view kDefaultSchemeId = "maya";

// Parses and validates a scheme document. On failure returns nothing and sets `error`.
std::optional<NavigationScheme> parseNavigationScheme(std::string_view jsonText, std::string& error);
// Writes a scheme in the format above; parseNavigationScheme reads it back unchanged.
std::string writeNavigationScheme(const NavigationScheme& scheme);

// The presets shipped with Cré, Maya first. They are parsed from JSON text compiled
// into the library, through the same parser as user files.
const std::vector<NavigationScheme>& builtinSchemes();
// The JSON text of each builtin, in the same order, for exporting as examples.
const std::vector<std::string_view>& builtinSchemeSources();

// Words used in scheme files, also used by the UI to describe a binding.
std::string_view actionName(NavAction action);   // "tumble"
std::string_view inputName(const NavBinding& b); // "left-drag", "wheel"

} // namespace cre::input
