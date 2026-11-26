#include "paint/ops/paint_op.h"

#include "paint/ops/airbrush_op.h"
#include "paint/ops/clone_op.h"
#include "paint/ops/dry_brush_op.h"
#include "paint/ops/eraser_op.h"
#include "paint/ops/paint_brush_op.h"
#include "paint/ops/projection_op.h"

namespace cumadh::paint {

std::unique_ptr<PaintOp> makePaintOp(const PaintSettings& settings, const Camera& camera, int side) {
    switch (settings.brush) {
    case PaintBrushKind::Paint: return std::make_unique<PaintBrushOp>(settings.colour);
    case PaintBrushKind::Airbrush: return std::make_unique<AirbrushOp>(settings.colour);
    case PaintBrushKind::DryBrush: return std::make_unique<DryBrushOp>(settings.colour, settings.dryDepth);
    case PaintBrushKind::Clone: return std::make_unique<CloneOp>(settings.cloneOffset, side);
    case PaintBrushKind::Projection:
        return std::make_unique<ProjectionOp>(settings.projection, settings.projectionPlacement, camera);
    case PaintBrushKind::Eraser: return std::make_unique<EraserOp>();
    }
    return std::make_unique<PaintBrushOp>(settings.colour);
}

} // namespace cumadh::paint
