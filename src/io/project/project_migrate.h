#pragma once

// Upgrading an older .cumadh manifest to the current format (PRD D11 "never break backward
// reads", PRD M6 "versioned schema and migration hook"; ADR-028).
//
// The reader reads the manifest (bounded by ADR-020's JSON cap), checks its version, then
// passes it through every step from that version to kProjectFormatVersion, oldest first,
// before reading anything else. A step rewrites the manifest in memory to the next
// version. Steps read no archive entries, so reading stays bounded: a format that changes a
// blob's layout bumps that blob kind's own version (project_blobs.h) and its decoder reads
// both, while the manifest step renames or adds keys.
//
// Steps:
//   1 -> 2  removes any object's "uvControls" (format 1 defined none, and a format 1 reader
//           ignored the key: a v1 file means what that reader read). "guideCurves" is kept:
//           the guides branch wrote it into version 1 files before it joined format 2, and it
//           carries its own checks (ADR-026).

#include "core/json/json.h"

#include <span>
#include <string>

namespace cumadh::io::project {

struct MigrationStep {
    int from = 0;             // the version this step upgrades; it leaves `from + 1`
    const char* summary = ""; // what it changes, for logs and tests
    // Rewrites `manifest` (an object of version `from`) in place. False, with `error`, if
    // the manifest cannot be upgraded.
    bool (*apply)(json::Value& manifest, std::string& error) = nullptr;
};

// The steps, ascending by `from`, one per version from 1 to kProjectFormatVersion - 1.
std::span<const MigrationStep> migrationSteps();

// Runs `steps` from `version` up to `target` on `manifest`, oldest first, and sets its
// "version" to `target`. False, with `error`, if a step refuses or one is missing. The
// default arguments are the format's own; tests pass their own chains.
bool migrateManifest(json::Value& manifest, int version, std::string& error);
bool migrateManifest(json::Value& manifest, int version, int target, std::span<const MigrationStep> steps,
                     std::string& error);

} // namespace cumadh::io::project
