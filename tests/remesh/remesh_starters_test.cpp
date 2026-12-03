// The Head and Skull starters remeshed at a small target, against the remesh rework's §2
// targets (docs/design/remesh-rework.md; the measures are remesh_quality.h's, as the quality
// tool cumadh_remesh_quality reports them on the full set). Hidden ([.remeshquality]) until the
// rework's later slices make them pass: today's remesher misses them (R1's baseline).

#include "remesh/remesh.h"
#include "remesh_quality.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace cumadh;
using namespace cumadh::remesh_test;

namespace {

void checkStarter(const char* starter, uint32_t target) {
    uint32_t added = 0;
    std::string error;
    const std::optional<Mesh> source = loadStarter(starter, 0, added, error);
    INFO(error);
    REQUIRE(source.has_value());
    remesh::RemeshOptions options;
    options.targetFaces = target;
    // Measured against the surface the remesh reprojects from (remesh_quality.h).
    uint32_t smoothing = 0;
    const Mesh reference = referenceSurface(*source, target, options.preserveSharpEdges, smoothing);
    const QualitySource indexed(reference);
    remesh::RemeshSource remeshSource;
    remeshSource.surface = *source;
    const remesh::RemeshResult result = remesh::remeshSurface(remeshSource, options, {}, {});
    INFO(result.error);
    REQUIRE(result.ok);
    const RemeshQuality quality = measureRemesh(indexed, *result.mesh, {});
    for (const std::string& failure : targetFailures(quality, nullptr, false)) {
        UNSCOPED_INFO(failure);
    }
    CHECK(targetFailures(quality, nullptr, false).empty());
}

} // namespace

TEST_CASE("The Head starter remeshes within the rework's targets", "[remesh][.remeshquality]") {
    checkStarter("Head", 2000);
}

TEST_CASE("The Skull starter remeshes within the rework's targets", "[remesh][.remeshquality]") {
    checkStarter("Skull", 2000);
}
