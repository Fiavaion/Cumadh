#pragma once

// How the freeze mask holds brushes back (PRD M3 "freeze affects all brushes", must
// "Frozen vertices move 0.0 under any brush"; ARCHITECTURE §2.3 "brushes multiply weight
// by 1 − freeze"; MUDBOX_PARITY §7 "Freeze"; ADR-014). Two rules, both applied by the
// stroke engine (stroke_engine.cpp) and by symmetric dabs (symmetric_dabs.cpp):
//
//   weight   every vertex's brush weight is multiplied by unfrozen(): a half-frozen
//            vertex moves half as far, a free one exactly as before (x * 1 is exact);
//   write    the vertices whose mask is 1 are left out of the write (FrozenFilter): a
//            zero weight already asks them not to move, but an operator's arithmetic and
//            setPositions' re-derivation of offsets (ADR-010) could still change their
//            last bit; left out, they are not written, recorded or re-smoothed at all.
//
// Together they hold for every brush, latching ones (a latched vertex's weight is taken
// at the latch), symmetric copies (each copy's vertices are weighed by their own mask; a
// topological partner moves by its source's displacement times its own unfrozen() over
// the source's, so by its own mask; a partner whose source is fully frozen does not move)
// and layer writes (the filter runs before setPositions, whatever offsets it writes).

#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <cstdint>
#include <span>
#include <vector>

namespace cre::sculpt {

// The factor on vertex v's brush weight.
inline float unfrozen(const Mesh& level, uint32_t v) { return 1.0f - freezeAt(level, v); }

// The part of a dab's write that may move: every vertex whose mask is below 1, with its
// position. Without a mask on the level the input spans are passed through uncopied.
class FrozenFilter {
  public:
    void keepUnfrozen(const Mesh& level, std::span<const uint32_t> vertices, std::span<const Vec3> positions);

    std::span<const uint32_t> vertices() const { return m_vertexSpan; }
    std::span<const Vec3> positions() const { return m_positionSpan; }

  private:
    std::vector<uint32_t> m_vertices;
    std::vector<Vec3> m_positions;
    std::span<const uint32_t> m_vertexSpan;
    std::span<const Vec3> m_positionSpan;
};

} // namespace cre::sculpt
