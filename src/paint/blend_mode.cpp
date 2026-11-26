#include "paint/blend_mode.h"

#include <array>

namespace cumadh::paint {
namespace {

struct ModeInfo {
    BlendMode mode;
    std::string_view id;
    std::string_view name;
};

constexpr std::array<ModeInfo, 11> kModes{{
    {BlendMode::Normal, "normal", "Normal"},
    {BlendMode::Multiply, "multiply", "Multiply"},
    {BlendMode::Screen, "screen", "Screen"},
    {BlendMode::Overlay, "overlay", "Overlay"},
    {BlendMode::Add, "add", "Add"},
    {BlendMode::Subtract, "subtract", "Subtract"},
    {BlendMode::Darken, "darken", "Darken"},
    {BlendMode::Lighten, "lighten", "Lighten"},
    {BlendMode::HardLight, "hardLight", "Hard Light"},
    {BlendMode::SoftLight, "softLight", "Soft Light"},
    {BlendMode::Difference, "difference", "Difference"},
}};

constexpr std::array<BlendMode, 11> kModeList{
    BlendMode::Normal,    BlendMode::Multiply,  BlendMode::Screen,     BlendMode::Overlay,
    BlendMode::Add,       BlendMode::Subtract,  BlendMode::Darken,     BlendMode::Lighten,
    BlendMode::HardLight, BlendMode::SoftLight, BlendMode::Difference,
};

} // namespace

std::span<const BlendMode> allBlendModes() { return kModeList; }

std::string_view blendModeId(BlendMode mode) { return kModes[static_cast<std::size_t>(mode)].id; }

std::string_view blendModeName(BlendMode mode) { return kModes[static_cast<std::size_t>(mode)].name; }

std::optional<BlendMode> blendModeFromId(std::string_view id) {
    for (const ModeInfo& info : kModes) {
        if (info.id == id) {
            return info.mode;
        }
    }
    return std::nullopt;
}

} // namespace cumadh::paint
