#pragma once

// MUDBOX_PARITY §9 "Paint Erase": removes the layer's paint where it goes, down to
// transparent at full strength, so the layers below show through. Capped like the Paint
// Brush (paint_op.h): alpha becomes a0 x (1 - m), the colour is kept (the colour under
// alpha 0 is never shown, and keeping it makes an erase a pure alpha change).

#include "paint/ops/paint_op.h"

namespace cumadh::paint {

class EraserOp final : public PaintOp {
  public:
    PaintBrushKind kind() const override { return PaintBrushKind::Eraser; }
    bool erases() const override { return true; }
    bool resolvesPerBatch() const override { return true; }
    Rgba source(const TexelPoint& /*texel*/) const override { return {}; }
};

} // namespace cumadh::paint
