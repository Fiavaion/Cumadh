#include "paint/paint_settings.h"

#include <array>

namespace cumadh::paint {
namespace {

struct BrushInfo {
    PaintBrushKind kind;
    std::string_view id;
    std::string_view name;
};

constexpr std::array<BrushInfo, 6> kBrushes{{
    {PaintBrushKind::Paint, "paint", "Paint Brush"},
    {PaintBrushKind::Airbrush, "airbrush", "Airbrush"},
    {PaintBrushKind::DryBrush, "dryBrush", "Dry Brush"},
    {PaintBrushKind::Clone, "clone", "Clone"},
    {PaintBrushKind::Projection, "projection", "Projection"},
    {PaintBrushKind::Eraser, "eraser", "Paint Erase"},
}};

} // namespace

std::string_view paintBrushId(PaintBrushKind kind) { return kBrushes[static_cast<std::size_t>(kind)].id; }

std::string_view paintBrushName(PaintBrushKind kind) { return kBrushes[static_cast<std::size_t>(kind)].name; }

std::optional<PaintBrushKind> paintBrushFromId(std::string_view id) {
    for (const BrushInfo& info : kBrushes) {
        if (info.id == id) {
            return info.kind;
        }
    }
    return std::nullopt;
}

sculpt::BrushPreset defaultPaintPreset(PaintBrushKind kind) {
    sculpt::BrushPreset preset;
    preset.name = std::string(paintBrushName(kind));
    preset.size = 20.0f;
    preset.strength = kind == PaintBrushKind::Airbrush ? 25.0f : 100.0f;
    return preset;
}

} // namespace cumadh::paint
