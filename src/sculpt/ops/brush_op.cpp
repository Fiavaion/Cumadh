#include "sculpt/ops/brush_op.h"

#include "sculpt/ops/amplify_op.h"
#include "sculpt/ops/bulge_op.h"
#include "sculpt/ops/contrast_op.h"
#include "sculpt/ops/fill_op.h"
#include "sculpt/ops/flatten_op.h"
#include "sculpt/ops/foamy_op.h"
#include "sculpt/ops/freeze_op.h"
#include "sculpt/ops/grab_op.h"
#include "sculpt/ops/imprint_op.h"
#include "sculpt/ops/knife_op.h"
#include "sculpt/ops/pinch_op.h"
#include "sculpt/ops/repeat_op.h"
#include "sculpt/ops/scrape_op.h"
#include "sculpt/ops/sculpt_op.h"
#include "sculpt/ops/smear_op.h"
#include "sculpt/ops/smooth_op.h"
#include "sculpt/ops/spray_op.h"
#include "sculpt/ops/wax_op.h"

namespace cumadh::sculpt {

std::string_view brushId(BrushKind kind) {
    switch (kind) {
    case BrushKind::Sculpt: return "sculpt";
    case BrushKind::Smooth: return "smooth";
    case BrushKind::Grab: return "grab";
    case BrushKind::Pinch: return "pinch";
    case BrushKind::Flatten: return "flatten";
    case BrushKind::Foamy: return "foamy";
    case BrushKind::Spray: return "spray";
    case BrushKind::Repeat: return "repeat";
    case BrushKind::Imprint: return "imprint";
    case BrushKind::Wax: return "wax";
    case BrushKind::Scrape: return "scrape";
    case BrushKind::Fill: return "fill";
    case BrushKind::Knife: return "knife";
    case BrushKind::Smear: return "smear";
    case BrushKind::Bulge: return "bulge";
    case BrushKind::Amplify: return "amplify";
    case BrushKind::Contrast: return "contrast";
    case BrushKind::Freeze: return "freeze";
    }
    return "sculpt";
}

// MUDBOX_PARITY §3 gives numbers for the Sculpt tool only ("Default Size 15, Strength
// 25"). Every other brush starts from those, changed only where its behaviour needs it
// (the comments say why). All of them are to be compared with Mudbox 2025's defaults
// (docs/STATUS.md open questions).
BrushPreset defaultBrushPreset(BrushKind kind) {
    BrushPreset preset; // Size 15, Strength 25, the smooth falloff, spacing 0.1 (brush_preset.h)
    const auto falloff = [](std::string_view id) {
        const FalloffPreset* shape = findFalloffPreset(id);
        return shape != nullptr ? shape->curve : defaultFalloff();
    };
    switch (kind) {
    case BrushKind::Sculpt:
        // §3 table: "Sculpt ... Default Size 15, Strength 25".
        preset.name = "Sculpt";
        break;
    case BrushKind::Smooth: preset.name = "Smooth"; break;
    case BrushKind::Grab:
    case BrushKind::Smear:
        // Latching brushes: Strength 100 makes the grabbed centre follow the cursor
        // exactly; a larger Size suits pulling or sliding whole forms.
        preset.name = kind == BrushKind::Grab ? "Grab" : "Smear";
        preset.size = 30.0f;
        preset.strength = 100.0f;
        break;
    case BrushKind::Pinch: preset.name = "Pinch"; break;
    case BrushKind::Flatten: preset.name = "Flatten"; break;
    case BrushKind::Foamy:
        // Soft build-up: the soft falloff (a wide, gentle shoulder).
        preset.name = "Foamy";
        preset.falloff = falloff("soft");
        break;
    case BrushKind::Spray:
        // The scattered dabs are a quarter to a half of the brush; a larger brush and
        // wider spacing keep them apart.
        preset.name = "Spray";
        preset.size = 30.0f;
        preset.spacing = 0.5f;
        // Stamp-driven in Mudbox (§3 "Use Stamp", §5): each scattered dab presses a soft
        // round alpha, turned at random so repeated dabs do not line up.
        preset.stamp.enabled = true;
        preset.stamp.image = "Round Soft";
        preset.stamp.rotation = StampRotation::Random;
        break;
    case BrushKind::Repeat:
        // Impressions two radii apart: side by side, each distinct.
        preset.name = "Repeat";
        preset.spacing = 2.0f;
        // §3 "Re-applies stamp at spacing": a crater ring, turned with the stroke, so the
        // impressions read as a row of rivets. The plateau falloff leaves the stamp's own
        // edge (the alphas fade to black at their border) to shape each impression.
        preset.falloff = falloff("plateau");
        preset.stamp.enabled = true;
        preset.stamp.image = "Crater";
        preset.stamp.rotation = StampRotation::FollowStroke;
        break;
    case BrushKind::Imprint:
        // One impression, large enough to read as a stamp.
        preset.name = "Imprint";
        preset.size = 40.0f;
        // §3 "Single stamped impression on click": a patch of scales, upright on screen,
        // shaped by the stamp (plateau falloff, as Repeat).
        preset.falloff = falloff("plateau");
        preset.stamp.enabled = true;
        preset.stamp.image = "Scales";
        break;
    case BrushKind::Wax: preset.name = "Wax"; break;
    case BrushKind::Scrape: preset.name = "Scrape"; break;
    case BrushKind::Fill: preset.name = "Fill"; break;
    case BrushKind::Knife:
        // A narrow cut: small, with the weight concentrated at the centre.
        preset.name = "Knife";
        preset.size = 8.0f;
        preset.falloff = falloff("sharp");
        break;
    case BrushKind::Bulge: preset.name = "Bulge"; break;
    case BrushKind::Amplify: preset.name = "Amplify"; break;
    case BrushKind::Contrast: preset.name = "Contrast"; break;
    case BrushKind::Freeze:
        // §3 "Freeze: Paints mask": Strength 100 freezes fully under the brush's centre
        // in one pass, as painting a mask is expected to.
        preset.name = "Freeze";
        preset.strength = 100.0f;
        break;
    }
    preset.brush = std::string(brushId(kind));
    return preset;
}

std::unique_ptr<BrushOp> makeBrushOp(BrushKind kind) {
    switch (kind) {
    case BrushKind::Sculpt: return std::make_unique<SculptOp>();
    case BrushKind::Smooth: return std::make_unique<SmoothOp>();
    case BrushKind::Grab: return std::make_unique<GrabOp>();
    case BrushKind::Pinch: return std::make_unique<PinchOp>();
    case BrushKind::Flatten: return std::make_unique<FlattenOp>();
    case BrushKind::Foamy: return std::make_unique<FoamyOp>();
    case BrushKind::Spray: return std::make_unique<SprayOp>();
    case BrushKind::Repeat: return std::make_unique<RepeatOp>();
    case BrushKind::Imprint: return std::make_unique<ImprintOp>();
    case BrushKind::Wax: return std::make_unique<WaxOp>();
    case BrushKind::Scrape: return std::make_unique<ScrapeOp>();
    case BrushKind::Fill: return std::make_unique<FillOp>();
    case BrushKind::Knife: return std::make_unique<KnifeOp>();
    case BrushKind::Smear: return std::make_unique<SmearOp>();
    case BrushKind::Bulge: return std::make_unique<BulgeOp>();
    case BrushKind::Amplify: return std::make_unique<AmplifyOp>();
    case BrushKind::Contrast: return std::make_unique<ContrastOp>();
    case BrushKind::Freeze: return std::make_unique<FreezeOp>();
    }
    return std::make_unique<SculptOp>();
}

} // namespace cumadh::sculpt
