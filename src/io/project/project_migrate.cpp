// Upgrading older .cumadh manifests (project_migrate.h, ADR-028).

#include "io/project/project_migrate.h"

#include "io/project/project.h"

#include <algorithm>
#include <array>

namespace cumadh::io::project {

namespace {

void eraseKey(json::Value& object, std::string_view key) {
    json::Object& members = object.asObject();
    members.erase(std::remove_if(members.begin(), members.end(),
                                 [&](const json::Member& member) { return member.first == key; }),
                  members.end());
}

// Format 2 (M5, ADR-025) added each object's optional "uvControls".
bool upgrade1To2(json::Value& manifest, std::string& error) {
    json::Value* objects = nullptr;
    for (json::Member& member : manifest.asObject()) {
        if (member.first == "objects") {
            objects = &member.second;
        }
    }
    if (objects == nullptr) {
        return true; // the reader reports the missing list, naming it
    }
    if (!objects->isArray()) {
        error = "\"objects\" must be a list";
        return false;
    }
    for (json::Value& object : objects->asArray()) {
        if (object.isObject()) {
            eraseKey(object, "uvControls");
        }
    }
    return true;
}

constexpr std::array<MigrationStep, 1> kSteps = {
    MigrationStep{1, "format 1 to 2: drop \"uvControls\", which format 1 did not define", &upgrade1To2},
};
static_assert(kSteps.size() == static_cast<std::size_t>(kProjectFormatVersion - 1),
              "every format version needs its upgrade step (project_migrate.h)");

} // namespace

std::span<const MigrationStep> migrationSteps() { return kSteps; }

bool migrateManifest(json::Value& manifest, int version, std::string& error) {
    return migrateManifest(manifest, version, kProjectFormatVersion, kSteps, error);
}

bool migrateManifest(json::Value& manifest, int version, int target, std::span<const MigrationStep> steps,
                     std::string& error) {
    if (!manifest.isObject()) {
        error = "the manifest must be an object";
        return false;
    }
    for (int from = version; from < target; ++from) {
        const auto step = std::find_if(steps.begin(), steps.end(),
                                       [from](const MigrationStep& s) { return s.from == from; });
        if (step == steps.end() || step->apply == nullptr) {
            error = "there is no upgrade from project format " + std::to_string(from);
            return false;
        }
        std::string why;
        if (!step->apply(manifest, why)) {
            error = "it cannot be upgraded from project format " + std::to_string(from) + ": " + why;
            return false;
        }
    }
    if (version < target) {
        for (json::Member& member : manifest.asObject()) {
            if (member.first == "version") {
                member.second = json::Value(target);
            }
        }
    }
    return true;
}

} // namespace cumadh::io::project
