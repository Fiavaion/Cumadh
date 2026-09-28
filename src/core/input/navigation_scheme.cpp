#include "core/input/navigation_scheme.h"

#include <array>
#include <cstdlib>

namespace cre::input {
namespace {

constexpr std::string_view kFormat = "cre-navigation-scheme";
constexpr int kVersion = 1;

// §2 / PRD D8: the Maya scheme, Cré's default. Alt+MMB click sets the pivot when
// "Tumble on object" is on (§2).
constexpr std::string_view kMaya = R"({
  "format": "cre-navigation-scheme", "version": 1,
  "id": "maya", "name": "Maya",
  "bindings": [
    { "action": "tumble", "input": "left-drag", "modifiers": ["alt"] },
    { "action": "track", "input": "middle-drag", "modifiers": ["alt"] },
    { "action": "dolly", "input": "right-drag", "modifiers": ["alt"] },
    { "action": "pivot", "input": "middle-click", "modifiers": ["alt"] },
    { "action": "zoom", "input": "wheel", "modifiers": [] }
  ]
})";

// §2 "ZBrush" preset: right button without Alt tumbles, as with ZBrush's right-drag
// navigation; Alt pans and Ctrl zooms on the same button.
constexpr std::string_view kZBrush = R"({
  "format": "cre-navigation-scheme", "version": 1,
  "id": "zbrush", "name": "ZBrush",
  "bindings": [
    { "action": "tumble", "input": "right-drag", "modifiers": [] },
    { "action": "track", "input": "right-drag", "modifiers": ["alt"] },
    { "action": "dolly", "input": "right-drag", "modifiers": ["ctrl"] },
    { "action": "pivot", "input": "right-click", "modifiers": ["alt"] },
    { "action": "zoom", "input": "wheel", "modifiers": [] }
  ]
})";

// §2 "Blender" preset: middle button orbits, Shift pans, Ctrl zooms, Alt+MMB click
// centres on the point under the cursor.
constexpr std::string_view kBlender = R"({
  "format": "cre-navigation-scheme", "version": 1,
  "id": "blender", "name": "Blender",
  "bindings": [
    { "action": "tumble", "input": "middle-drag", "modifiers": [] },
    { "action": "track", "input": "middle-drag", "modifiers": ["shift"] },
    { "action": "dolly", "input": "middle-drag", "modifiers": ["ctrl"] },
    { "action": "pivot", "input": "middle-click", "modifiers": ["alt"] },
    { "action": "zoom", "input": "wheel", "modifiers": [] }
  ]
})";

struct ActionWord {
    NavAction action;
    std::string_view word;
    InputKind kind; // the input kind the action needs
};
constexpr std::array<ActionWord, 5> kActions = {{
    {NavAction::Tumble, "tumble", InputKind::Drag},
    {NavAction::Track, "track", InputKind::Drag},
    {NavAction::Dolly, "dolly", InputKind::Drag},
    {NavAction::Pivot, "pivot", InputKind::Click},
    {NavAction::Zoom, "zoom", InputKind::Wheel},
}};

struct InputWord {
    InputKind kind;
    MouseButton button;
    std::string_view word;
};
constexpr std::array<InputWord, 7> kInputs = {{
    {InputKind::Drag, MouseButton::Left, "left-drag"},
    {InputKind::Drag, MouseButton::Middle, "middle-drag"},
    {InputKind::Drag, MouseButton::Right, "right-drag"},
    {InputKind::Click, MouseButton::Left, "left-click"},
    {InputKind::Click, MouseButton::Middle, "middle-click"},
    {InputKind::Click, MouseButton::Right, "right-click"},
    {InputKind::Wheel, MouseButton::None, "wheel"},
}};

struct ModifierWord {
    Modifier flag;
    std::string_view word;
};
constexpr std::array<ModifierWord, 4> kModifiers = {{
    {Shift, "shift"},
    {Ctrl, "ctrl"},
    {Alt, "alt"},
    {Meta, "meta"},
}};

const std::string* stringMember(const json::Value& object, std::string_view key) {
    const json::Value* value = object.find(key);
    return value != nullptr && value->isString() ? &value->asString() : nullptr;
}

std::optional<NavBinding> parseBinding(const json::Value& value, std::size_t index, std::string& error) {
    const std::string where = "binding " + std::to_string(index + 1) + ": ";
    if (!value.isObject()) {
        error = where + "expected an object";
        return std::nullopt;
    }
    const std::string* actionText = stringMember(value, "action");
    const std::string* inputText = stringMember(value, "input");
    if (actionText == nullptr || inputText == nullptr) {
        error = where + "needs \"action\" and \"input\" strings";
        return std::nullopt;
    }
    NavBinding binding;
    const ActionWord* action = nullptr;
    for (const ActionWord& candidate : kActions) {
        if (candidate.word == *actionText) {
            action = &candidate;
        }
    }
    if (action == nullptr) {
        error = where + "unknown action \"" + *actionText + "\"";
        return std::nullopt;
    }
    const InputWord* input = nullptr;
    for (const InputWord& candidate : kInputs) {
        if (candidate.word == *inputText) {
            input = &candidate;
        }
    }
    if (input == nullptr) {
        error = where + "unknown input \"" + *inputText + "\"";
        return std::nullopt;
    }
    if (input->kind != action->kind) {
        error = where + "\"" + *actionText + "\" cannot be bound to \"" + *inputText + "\"";
        return std::nullopt;
    }
    binding.action = action->action;
    binding.kind = input->kind;
    binding.button = input->button;

    if (const json::Value* modifiers = value.find("modifiers"); modifiers != nullptr) {
        if (!modifiers->isArray()) {
            error = where + "\"modifiers\" must be an array";
            return std::nullopt;
        }
        for (const json::Value& modifier : modifiers->asArray()) {
            const ModifierWord* found = nullptr;
            for (const ModifierWord& candidate : kModifiers) {
                if (modifier.isString() && candidate.word == modifier.asString()) {
                    found = &candidate;
                }
            }
            if (found == nullptr) {
                error = where + "unknown modifier (expected shift, ctrl, alt or meta)";
                return std::nullopt;
            }
            binding.modifiers |= found->flag;
        }
    }
    return binding;
}

std::vector<NavigationScheme> parseBuiltins() {
    std::vector<NavigationScheme> schemes;
    for (const std::string_view source : builtinSchemeSources()) {
        std::string error;
        std::optional<NavigationScheme> scheme = parseNavigationScheme(source, error);
        if (!scheme) {
            std::abort(); // a builtin that does not parse is a build defect; the tests catch it
        }
        schemes.push_back(std::move(*scheme));
    }
    return schemes;
}

} // namespace

NavAction NavigationScheme::match(InputKind kind, MouseButton button, Modifiers modifiers) const {
    for (const NavBinding& binding : bindings) {
        if (binding.kind == kind && binding.button == button && binding.modifiers == modifiers) {
            return binding.action;
        }
    }
    return NavAction::None;
}

std::optional<NavigationScheme> parseNavigationScheme(std::string_view jsonText, std::string& error) {
    std::optional<json::Value> document = json::parse(jsonText, error);
    if (!document) {
        return std::nullopt;
    }
    if (!document->isObject()) {
        error = "a navigation scheme must be a JSON object";
        return std::nullopt;
    }
    const std::string* format = stringMember(*document, "format");
    if (format == nullptr || *format != kFormat) {
        error = "not a navigation scheme (\"format\" must be \"cre-navigation-scheme\")";
        return std::nullopt;
    }
    const json::Value* version = document->find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "unsupported navigation scheme version (this Cré reads version 1)";
        return std::nullopt;
    }
    NavigationScheme scheme;
    const std::string* id = stringMember(*document, "id");
    const std::string* name = stringMember(*document, "name");
    if (id == nullptr || id->empty() || name == nullptr || name->empty()) {
        error = "a navigation scheme needs non-empty \"id\" and \"name\" strings";
        return std::nullopt;
    }
    scheme.id = *id;
    scheme.name = *name;

    const json::Value* bindings = document->find("bindings");
    if (bindings == nullptr || !bindings->isArray()) {
        error = "a navigation scheme needs a \"bindings\" array";
        return std::nullopt;
    }
    for (std::size_t i = 0; i < bindings->asArray().size(); ++i) {
        std::optional<NavBinding> binding = parseBinding(bindings->asArray()[i], i, error);
        if (!binding) {
            return std::nullopt;
        }
        if (scheme.match(binding->kind, binding->button, binding->modifiers) != NavAction::None) {
            error = "binding " + std::to_string(i + 1) + ": the same input is bound twice";
            return std::nullopt;
        }
        scheme.bindings.push_back(*binding);
    }
    for (const NavAction required : {NavAction::Tumble, NavAction::Track, NavAction::Dolly}) {
        bool found = false;
        for (const NavBinding& binding : scheme.bindings) {
            found = found || binding.action == required;
        }
        if (!found) {
            error = "a navigation scheme must bind tumble, track and dolly (missing " +
                    std::string(actionName(required)) + ")";
            return std::nullopt;
        }
    }
    return scheme;
}

std::string writeNavigationScheme(const NavigationScheme& scheme) {
    json::Array bindings;
    for (const NavBinding& binding : scheme.bindings) {
        json::Array modifiers;
        for (const ModifierWord& modifier : kModifiers) {
            if ((binding.modifiers & modifier.flag) != 0) {
                modifiers.emplace_back(std::string(modifier.word));
            }
        }
        bindings.emplace_back(json::Object{
            {"action", std::string(actionName(binding.action))},
            {"input", std::string(inputName(binding))},
            {"modifiers", std::move(modifiers)},
        });
    }
    const json::Object document{
        {"format", std::string(kFormat)},  {"version", kVersion}, {"id", scheme.id}, {"name", scheme.name},
        {"bindings", std::move(bindings)},
    };
    return json::write(document);
}

const std::vector<std::string_view>& builtinSchemeSources() {
    static const std::vector<std::string_view> sources = {kMaya, kZBrush, kBlender};
    return sources;
}

const std::vector<NavigationScheme>& builtinSchemes() {
    static const std::vector<NavigationScheme> schemes = parseBuiltins();
    return schemes;
}

std::string_view actionName(NavAction action) {
    for (const ActionWord& candidate : kActions) {
        if (candidate.action == action) {
            return candidate.word;
        }
    }
    return "none";
}

std::string_view inputName(const NavBinding& binding) {
    for (const InputWord& candidate : kInputs) {
        if (candidate.kind == binding.kind && candidate.button == binding.button) {
            return candidate.word;
        }
    }
    return "none";
}

} // namespace cre::input
