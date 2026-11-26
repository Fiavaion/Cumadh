#pragma once

// Topological symmetry on subdivision levels (ADR-012; core/mesh/topological_mirror.h
// builds the base's map).
//
// A Catmull-Clark child of mirrored parents is mirrored, so a level's map follows from
// the one below without another flood. subdivision.h numbers the children of face f
// consecutively, one quad per corner (from f.firstCorner, corners being stored in face
// order), and OpenSubdiv lays out the child of corner j (LESSON-API-004) as
//     position p + r (mod 4), role r:  0 the child of vertex j, 1 the child of edge j
//     (j -> j + 1), 2 the child of the face, 3 the child of edge j - 1,
// where p = j for a quad parent and 0 for any other polygon. With f mirrored to f' and
// corner j to corner s = (k - j) mod n, the child of corner j mirrors the child of
// corner s of f', and the reflection reverses the roles' order: role r maps to role -r
// (edge j maps to edge s - 1 of f'). So child corner q = p + r maps to p' - r, which is
// again a reversed rotation, with key (p + p') mod 4. The vertex map is read off the
// paired child quads; a vertex reached twice must be given the same partner both times,
// which also checks the layout assumed above.
//
// Cost: one pass over the level's faces, and the maps (a vertex and a face index, and a
// byte, per element) for every level from the base to the highest one asked for.

#include "core/mesh/topological_mirror.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace cumadh {

class MultiresMesh;

// The map of the level above `coarse`, whose mesh is `fine` (built from `coarse` by
// subdivide()). Fails, with `error` set, if `fine` is not that level.
MirrorResult subdivideMirror(const Mesh& coarse, const MirrorMap& coarseMap, const Mesh& fine);

// A base map and the maps of the levels above it, extended on demand. The base map is
// kept with a copy of the base's faces, so a mesh whose base topology changed (a new
// base after deleting lower levels, another object) is refused rather than mirrored
// wrongly.
//
// Threads: forLevel() adds levels, so one thread at a time; in the app the stroke
// worker is its only caller while a stroke is in progress (ADR-011). baseMap() and
// matches() read only what the constructor wrote, which nothing changes afterwards, so
// any thread may call them while forLevel() runs on another (the Sculpt Tools panel
// describes the base map while the worker extends the levels).
class LevelMirrors {
  public:
    LevelMirrors(const Mesh& base, MirrorMap baseMap);

    const MirrorMap& baseMap() const { return m_base; }
    // True if `base` has the faces the map was built for.
    bool matches(const Mesh& base) const;

    // The map of level `index` of `mesh` (current levels up to `index` must exist), or
    // null, with `error` set, if the base does not match or a level cannot be mapped.
    const MirrorMap* forLevel(const MultiresMesh& mesh, std::size_t index, std::string* error = nullptr);

  private:
    // Written by the constructor only.
    std::vector<Face> m_faces;
    std::vector<uint32_t> m_corners;
    uint32_t m_vertexCount = 0;
    MirrorMap m_base;
    // Levels 1, 2, ... as forLevel() derives them; a deque, so a map handed out stays
    // where it is when a higher level is added.
    std::deque<MirrorMap> m_above;
};

} // namespace cumadh
