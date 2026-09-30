#include "sculpt/ops/brush_op.h"

#include "sculpt/ops/grab_op.h"
#include "sculpt/ops/sculpt_op.h"
#include "sculpt/ops/smooth_op.h"

namespace cre::sculpt {

std::string_view brushId(BrushKind kind) {
    switch (kind) {
    case BrushKind::Sculpt: return "sculpt";
    case BrushKind::Smooth: return "smooth";
    case BrushKind::Grab: return "grab";
    }
    return "sculpt";
}

BrushPreset defaultBrushPreset(BrushKind kind) {
    BrushPreset preset; // Size 15, Strength 25, the smooth falloff, spacing 0.1 (brush_preset.h)
    switch (kind) {
    case BrushKind::Sculpt:
        // §3 table: "Sculpt ... Default Size 15, Strength 25".
        preset.name = "Sculpt";
        break;
    case BrushKind::Smooth:
        // §3 lists no Smooth defaults; Cré uses the Sculpt tool's (Size 15, Strength 25).
        preset.name = "Smooth";
        break;
    case BrushKind::Grab:
        // §3 lists no Grab defaults. Strength 100 makes the grabbed centre follow the
        // cursor exactly; a larger Size suits pulling out forms.
        preset.name = "Grab";
        preset.size = 30.0f;
        preset.strength = 100.0f;
        break;
    }
    return preset;
}

std::unique_ptr<BrushOp> makeBrushOp(BrushKind kind) {
    switch (kind) {
    case BrushKind::Sculpt: return std::make_unique<SculptOp>();
    case BrushKind::Smooth: return std::make_unique<SmoothOp>();
    case BrushKind::Grab: return std::make_unique<GrabOp>();
    }
    return std::make_unique<SculptOp>();
}

} // namespace cre::sculpt
