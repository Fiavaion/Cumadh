// cumadh_remesh_quality: the remesh rework's measuring tool (docs/design/remesh-rework.md
// R1). Remeshes the §3 starters as a user would (each given subdivision levels until it has
// at least --min-faces faces, then remeshed at the Remesh dialog's defaults: 20 000 quads,
// automatic levels, adaptive density), plus Head and Skull plain, with uniform density
// (adaptive density off, as before rework R4), with symmetry (world X) and with a fixed set
// of guide curves, and a Head at four levels (pre-coarsening, F5).
// Prints §2's measures per case (tests/remesh/remesh_quality.h defines each), writes a CSV and
// pictures, and exits 2 if any case misses a §2 target (0 with --no-fail), 1 on a usage or
// load error.
//
//   cumadh_remesh_quality [--all | --case <name>[,<name>...]] [--list] [--target <quads>]
//                         [--min-faces <faces>] [--quick] [--output <dir>] [--csv <file>]
//                         [--no-pictures] [--obj] [--no-fail]
//
// --quick: a 4 000-quad target on sources of at least 20 000 faces. --output: pictures
// (<case>_<stage>_<view>.png; stages source, top, base, basewire; views front, side45 and
// the starter's close-ups, each with the same camera for every stage and run), the CSV
// (remesh_quality.csv) and, with --obj, the base and top level as OBJ. The source's own F5
// measure: how far the surface QuadriFlow is given (the source smoothed when coarser than the
// target, decimated when denser than pre-coarsening allows; remesh.cpp step 2, as for one
// piece without symmetry) is from the source.
//
// A source coarser than the target (the plain cases) is measured against its smoothed copy,
// the surface the remesh deliberately reprojects from (fix request C-002; remesh_quality.h):
// there the F5 column is the smoothing's own distance from the user's level, reported apart
// and not counted against §2. The srcFld column is the source's own folded edges, which the
// fold target allows per level; guard and regFb the offsets reprojection's spike guard
// replaced and the level vertices found by their region's nearest point (reproject.h).
//
// Never writes outside --output and --csv.

#include "remesh_quality.h"
#include "core/multires/subdivision.h"
#include "io/obj.h"
#include "remesh/decimate.h"
#include "remesh/remesh.h"
#include "remesh/reproject.h"
#include "remesh_render.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::remesh_test;

namespace {

struct QualityCase {
    std::string name;
    std::string starter;      // assets/starters/<starter>.obj
    bool subdivided = true;   // given levels up to --min-faces; false: as shipped
    uint32_t extraLevels = 0; // levels beyond that (the dense case)
    bool uniform = false;     // adaptive density off (the dialog's default is on)
    bool symmetry = false;
    bool guides = false;
    bool sharp = false;    // preserve sharp edges on
    bool noLevels = false; // levels 0: the new base alone, the dialog's default since 2026-12-04
    std::string unguided;  // for a guided case, the same case without guides
};

std::vector<QualityCase> allCases() {
    std::vector<QualityCase> cases;
    const auto plainCase = [&](const char* name, const char* starter) {
        QualityCase c;
        c.name = name;
        c.starter = starter;
        cases.push_back(c);
    };
    plainCase("head", "Head");
    plainCase("head-stylised", "Head (Stylised)");
    plainCase("skull", "Skull");
    plainCase("planar-head", "Planar Head");
    plainCase("hand", "Hand");
    plainCase("foot", "Foot");
    plainCase("female-body", "Female Body");
    plainCase("rabbit", "Rabbit");
    plainCase("bear", "Bear");
    for (const char* starter : {"Head", "Skull"}) {
        const std::string lower = std::string(starter) == "Head" ? "head" : "skull";
        QualityCase c;
        c.starter = starter;
        c.name = lower + "-plain";
        c.subdivided = false;
        cases.push_back(c);
        c.subdivided = true;
        c.name = lower + "-uniform";
        c.uniform = true;
        cases.push_back(c);
        c.uniform = false;
        c.name = lower + "-symmetry";
        c.symmetry = true;
        cases.push_back(c);
        c.symmetry = false;
        c.name = lower + "-guides";
        c.guides = true;
        c.unguided = lower;
        cases.push_back(c);
    }
    QualityCase base;
    base.name = "head-base";
    base.starter = "Head";
    base.noLevels = true;
    cases.push_back(base);
    base.name = "skull-base";
    base.starter = "Skull";
    cases.push_back(base);
    QualityCase sharp;
    sharp.name = "head-sharp";
    sharp.starter = "Head";
    sharp.sharp = true;
    cases.push_back(sharp);
    QualityCase dense;
    dense.name = "head-dense";
    dense.starter = "Head";
    dense.extraLevels = 1;
    cases.push_back(dense);
    return cases;
}

struct CloseUp {
    const char* name;
    Vec3 centre;
    float halfWidth;
    float yaw;
};

// The close-ups per starter, read off the OBJs (as remesh_quality.cpp's guide landmarks).
std::vector<CloseUp> closeUpsOf(const std::string& starter) {
    if (starter == "Head") {
        return {{"ear", {0.08f, 0.746f, 0.042f}, 0.03f, 90.0f},
                {"eye", {0.033f, 0.767f, 0.13f}, 0.022f, 0.0f},
                {"mouth", {0.0f, 0.69f, 0.15f}, 0.035f, 0.0f}};
    }
    if (starter == "Head (Stylised)") {
        return {{"ear", {0.121f, 0.718f, 0.0f}, 0.045f, 0.0f}, {"eye", {0.048f, 0.727f, 0.0f}, 0.035f, 0.0f}};
    }
    if (starter == "Skull") {
        return {{"nosemouth", {0.0f, 0.295f, 0.0f}, 0.045f, 0.0f},
                {"righteye", {-0.0244f, 0.342f, 0.0f}, 0.025f, 0.0f}};
    }
    if (starter == "Planar Head") {
        return {{"ear", {0.073f, 0.06f, 0.0f}, 0.035f, 0.0f}, {"eye", {0.029f, 0.068f, 0.0f}, 0.03f, 0.0f}};
    }
    if (starter == "Hand") {
        return {{"fingers", {0.0f, 0.185f, 0.0f}, 0.05f, 0.0f},
                {"thumb", {0.055f, 0.255f, 0.0f}, 0.03f, 0.0f}};
    }
    if (starter == "Foot") {
        return {{"toes", {0.0f, 0.245f, 0.17f}, 0.04f, 90.0f}};
    }
    if (starter == "Female Body") {
        return {{"face", {0.0f, 1.54f, 0.0f}, 0.11f, 0.0f}, {"hand", {-0.386f, 0.769f, 0.0f}, 0.07f, 0.0f}};
    }
    if (starter == "Rabbit") {
        return {{"ear", {0.04f, 0.36f, 0.0f}, 0.08f, 0.0f}, {"paws", {0.0f, 0.04f, 0.0f}, 0.07f, 0.0f}};
    }
    if (starter == "Bear") {
        return {{"ear", {0.124f, 1.12f, 0.0f}, 0.08f, 0.0f}, {"face", {0.0f, 1.0f, 0.0f}, 0.2f, 0.0f}};
    }
    return {};
}

struct Settings {
    uint32_t target = 20000;
    uint64_t minFaces = 75000;
    std::filesystem::path output;
    std::filesystem::path csv;
    bool pictures = true;
    bool obj = false;
    bool fail = true;
};

// F5: the surface QuadriFlow is given, measured against the source.
struct CoarseLoss {
    uint32_t smoothingSteps = 0;
    bool decimated = false;
    uint64_t triangles = 0;
    Distances distance; // zero when the source goes through unchanged
};

CoarseLoss coarseLoss(const QualitySource& source, const remesh::RemeshOptions& options) {
    CoarseLoss loss;
    Mesh surface = *source.mesh;
    if (!options.preserveSharpEdges) {
        while (loss.smoothingSteps < remesh::kMaxSmoothingSteps &&
               remesh::quadEquivalent(surface) < options.targetFaces) {
            SubdivisionResult finer = subdivide(surface, surface.positions);
            if (!finer.ok()) {
                break;
            }
            surface = std::move(finer.mesh);
            ++loss.smoothingSteps;
        }
    }
    const uint64_t coarse = static_cast<uint64_t>(options.coarseTrianglesPerQuad) * options.targetFaces;
    loss.triangles = remesh::triangleCount(surface);
    if (coarse > 0 && loss.triangles > coarse) {
        remesh::DecimateOptions decimation;
        decimation.targetTriangles = coarse;
        remesh::DecimateResult coarser = remesh::decimate(surface, decimation);
        if (coarser.ok) {
            surface = std::move(coarser.mesh);
            loss.decimated = true;
            loss.triangles = surface.faceCount();
        }
    }
    if (loss.smoothingSteps > 0 || loss.decimated) {
        loss.distance = measureDistances(source, surface);
    }
    return loss;
}

struct CaseResult {
    QualityCase spec;
    bool ok = false;
    std::string error;
    uint64_t sourceFaces = 0;
    uint32_t levelsAdded = 0;
    remesh::RemeshReport report;
    RemeshQuality quality;
    CoarseLoss coarse;
    double loadSeconds = 0.0, remeshSeconds = 0.0, measureSeconds = 0.0;
    std::vector<std::string> failures;
};

double since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void writePictures(const Settings& settings, const QualityCase& spec, const Mesh& source,
                   const MultiresMesh& mesh) {
    struct Named {
        std::string name;
        View view;
    };
    std::vector<Named> views = {{"front", fitView(source, 0.0f, 900)},
                                {"side45", fitView(source, 45.0f, 900)}};
    for (const CloseUp& c : closeUpsOf(spec.starter)) {
        views.push_back({c.name, closeUpView(c.centre, c.halfWidth, c.yaw, 800)});
    }
    const Mesh& top = mesh.level(mesh.highestLevel());
    for (const Named& v : views) {
        const auto save = [&](const char* stage, const Mesh& m, bool wire) {
            const std::filesystem::path path =
                settings.output / (spec.name + "_" + stage + "_" + v.name + ".png");
            const std::string error = savePicture(path, renderMesh(m, v.view, wire));
            if (!error.empty()) {
                std::fprintf(stderr, "%s: %s\n", path.string().c_str(), error.c_str());
            }
        };
        save("source", source, false);
        save("top", top, false);
        save("base", mesh.base(), false);
        save("basewire", mesh.base(), true);
    }
}

CaseResult runCase(const QualityCase& spec, const Settings& settings, const RemeshQuality* unguided) {
    CaseResult r;
    r.spec = spec;
    const auto loadStart = std::chrono::steady_clock::now();
    std::string error;
    const uint64_t minFaces = spec.subdivided ? settings.minFaces : 0;
    std::optional<Mesh> loaded = loadStarter(spec.starter, minFaces, r.levelsAdded, error);
    if (loaded && spec.extraLevels > 0) {
        uint32_t more = 0;
        loaded = loadStarter(
            spec.starter, loaded->faceCount() * (uint64_t{4} << (2 * (spec.extraLevels - 1))), more, error);
        r.levelsAdded = more;
    }
    if (!loaded) {
        r.error = "load: " + error;
        return r;
    }
    const Mesh source = std::move(*loaded);
    r.sourceFaces = source.faceCount();
    // Measured against the surface the remesh reprojects from (remesh_quality.h): a level
    // coarser than the target is smoothed first, so its smoothed copy.
    uint32_t smoothing = 0;
    const Mesh reference = referenceSurface(source, settings.target, false, smoothing);
    const QualitySource user(source);
    const std::optional<QualitySource> smoothed =
        smoothing > 0 ? std::optional<QualitySource>(std::in_place, reference) : std::nullopt;
    const QualitySource& indexed = smoothed ? *smoothed : user;
    const std::vector<std::vector<Vec3>> curves = starterGuideCurves(spec.starter, user);
    r.loadSeconds = since(loadStart);

    remesh::RemeshOptions options; // the Remesh dialog's defaults (remesh_dialog.cpp)
    options.targetFaces = settings.target;
    if (spec.uniform) {
        options.adaptiveDensity = false;
    }
    if (spec.symmetry) {
        options.symmetry = remesh::MirrorPlane{0, 0.0f};
    }
    if (spec.guides) {
        options.guideCurves = curves;
    }
    options.preserveSharpEdges = spec.sharp;
    if (spec.noLevels) {
        options.levels = 0;
    }
    remesh::RemeshSource remeshSource;
    remeshSource.surface = source;
    std::fprintf(stderr, "%s: %u faces (%u levels added), remeshing...\n", spec.name.c_str(),
                 source.faceCount(), r.levelsAdded);
    const auto remeshStart = std::chrono::steady_clock::now();
    remesh::RemeshResult result = remesh::remeshSurface(remeshSource, options, {}, {});
    r.remeshSeconds = since(remeshStart);
    r.report = result.report;
    if (!result.ok) {
        r.error = "remesh: " + result.error;
        r.failures.push_back(r.error);
        return r;
    }
    r.ok = true;
    const auto measureStart = std::chrono::steady_clock::now();
    r.quality = measureRemesh(indexed, *result.mesh, curves);
    r.coarse = coarseLoss(user, options);
    r.measureSeconds = since(measureStart);
    r.failures = targetFailures(r.quality, unguided, spec.guides);
    if (!settings.output.empty()) {
        if (settings.pictures) {
            writePictures(settings, spec, source, *result.mesh);
        }
        if (settings.obj) {
            std::string e;
            io::saveObjFile(settings.output / (spec.name + "_base.obj"), result.mesh->base(), e);
            io::saveObjFile(settings.output / (spec.name + "_top.obj"),
                            result.mesh->level(result.mesh->highestLevel()), e);
        }
    }
    return r;
}

const char* kCsvHeader =
    "case,starter,levels_added,source_faces,target,adaptive,symmetry,guides,ok,pieces_in,pieces_out,base_"
    "faces,"
    "quad_share,non_manifold,boundary_edges,singularities,levels,top_faces,top_out_max,top_out_mean,top_back_"
    "max,"
    "top_back_mean,top_volume,cage_out_max,cage_out_mean,cage_back_max,cage_back_mean,cage_volume,offset_"
    "spikes,"
    "crease_spikes,folded_all,folded_top,flipped_all,flipped_top,samples,nearest_fallbacks,untangled,"
    "smoothing_steps,coarsened_triangles,f5_smoothing,f5_decimated,f5_triangles,f5_out_max,f5_out_mean,"
    "f5_back_max,f5_back_mean,guide_edges,guide_mean_deg,guide_aligned_share,singular_near,singular_far,"
    "singular_vs_unguided,load_s,coarsen_s,quad_s,reproject_s,remesh_s,measure_s,source_folded,"
    "folded_beyond_source,region_fallbacks,guarded_spikes,unwelded_seam,untangle_folds_left,seed_retries,"
    "density_s,failures";

std::string csvRow(const CaseResult& r, const Settings& s, const RemeshQuality* unguided) {
    const RemeshQuality& q = r.quality;
    const remesh::RemeshReport& p = r.report;
    std::string failures;
    for (const std::string& f : r.failures) {
        failures += (failures.empty() ? "" : "; ") + f;
    }
    const double ratio =
        unguided != nullptr && unguided->singularities > 0
            ? static_cast<double>(q.singularities) / static_cast<double>(unguided->singularities)
            : 0.0;
    char line[4096];
    std::snprintf(
        line, sizeof line,
        "%s,\"%s\",%u,%llu,%u,%d,%d,%d,%d,%u,%u,%llu,%.5f,%llu,%llu,%llu,%u,%llu,%.4f,%.5f,%.4f,%.5f,%.4f,%."
        "4f,"
        "%.5f,%.4f,%.5f,%.4f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%u,%llu,%u,%d,%llu,%.4f,%.5f,%.4f,%"
        ".5f,"
        "%zu,%.3f,%.4f,%llu,%llu,%.3f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%llu,%llu,%llu,%llu,%llu,%llu,%u,%.2f,\"%"
        "s\"",
        r.spec.name.c_str(), r.spec.starter.c_str(), r.levelsAdded,
        static_cast<unsigned long long>(r.sourceFaces), s.target, !r.spec.uniform, r.spec.symmetry,
        r.spec.guides, r.ok, q.piecesIn, q.piecesOut, static_cast<unsigned long long>(q.baseFaces),
        q.quadShare, static_cast<unsigned long long>(q.nonManifoldEdges),
        static_cast<unsigned long long>(q.boundaryEdges), static_cast<unsigned long long>(q.singularities),
        q.levels, static_cast<unsigned long long>(q.top.faces), q.top.distance.outMax, q.top.distance.outMean,
        q.top.distance.backMax, q.top.distance.backMean, q.top.volumePercent, q.cage.distance.outMax,
        q.cage.distance.outMean, q.cage.distance.backMax, q.cage.distance.backMean, q.cage.volumePercent,
        static_cast<unsigned long long>(q.offsetSpikes), static_cast<unsigned long long>(q.creaseSpikes),
        static_cast<unsigned long long>(q.foldedAll), static_cast<unsigned long long>(q.foldedTop),
        static_cast<unsigned long long>(q.flippedAll), static_cast<unsigned long long>(q.flippedTop),
        static_cast<unsigned long long>(p.samples), static_cast<unsigned long long>(p.nearestFallbacks),
        static_cast<unsigned long long>(p.untangledVertices), p.smoothingSteps,
        static_cast<unsigned long long>(p.coarsenedTriangles), r.coarse.smoothingSteps, r.coarse.decimated,
        static_cast<unsigned long long>(r.coarse.triangles), r.coarse.distance.outMax,
        r.coarse.distance.outMean, r.coarse.distance.backMax, r.coarse.distance.backMean,
        q.guides.alignment.edges, q.guides.alignment.meanDegrees, q.guides.alignment.alignedShare,
        static_cast<unsigned long long>(q.guides.singularitiesNear),
        static_cast<unsigned long long>(q.guides.singularitiesFar), ratio, r.loadSeconds, p.coarsenSeconds,
        p.quadSeconds, p.reprojectSeconds, r.remeshSeconds, r.measureSeconds,
        static_cast<unsigned long long>(q.sourceFolded),
        static_cast<unsigned long long>(q.foldedBeyondSource),
        static_cast<unsigned long long>(p.regionFallbacks),
        static_cast<unsigned long long>(p.reprojectSpikes), static_cast<unsigned long long>(p.unweldedSeam),
        static_cast<unsigned long long>(p.untangleFoldsLeft), p.seedRetries, p.densitySeconds,
        failures.c_str());
    return line;
}

void printHeader() {
    std::printf("%-16s %7s %6s %5s %5s %2s | %6s %6s %7s | %6s %7s | %5s %5s %6s %6s | %6s | %6s %6s | %5s "
                "%5s %5s | %s | %6s %6s %6s\n",
                "case", "source", "base", "quad%", "sing", "lv", "outMax", "bckMax", "vol%", "cageMx",
                "cageVol", "spkO", "spkC", "fold", "flip", "F5max", "guideD", "sing/u", "quadS", "reprS",
                "measS", "fails", "srcFld", "guard", "regFb");
}

void printRow(const CaseResult& r, const RemeshQuality* unguided) {
    if (!r.ok) {
        std::printf("%-16s %7llu  FAILED: %s\n", r.spec.name.c_str(),
                    static_cast<unsigned long long>(r.sourceFaces), r.error.c_str());
        return;
    }
    const RemeshQuality& q = r.quality;
    const double ratio =
        unguided != nullptr && unguided->singularities > 0
            ? static_cast<double>(q.singularities) / static_cast<double>(unguided->singularities)
            : 0.0;
    std::printf(
        "%-16s %7llu %6llu %5.1f %5llu %2u | %6.3f %6.3f %7.3f | %6.3f %7.3f | %5llu %5llu %6llu %6llu | "
        "%6.3f | %6.2f %6.2f | %5.1f %5.1f %5.1f | %zu | %6llu %6llu %6llu\n",
        r.spec.name.c_str(), static_cast<unsigned long long>(r.sourceFaces),
        static_cast<unsigned long long>(q.baseFaces), 100.0 * q.quadShare,
        static_cast<unsigned long long>(q.singularities), q.levels, q.top.distance.outMax,
        q.top.distance.backMax, q.top.volumePercent, q.cage.distance.max(), q.cage.volumePercent,
        static_cast<unsigned long long>(q.offsetSpikes), static_cast<unsigned long long>(q.creaseSpikes),
        static_cast<unsigned long long>(q.foldedAll), static_cast<unsigned long long>(q.flippedAll),
        r.coarse.distance.max(), q.guides.measured ? q.guides.alignment.meanDegrees : 0.0, ratio,
        r.report.quadSeconds, r.report.reprojectSeconds, r.measureSeconds, r.failures.size(),
        static_cast<unsigned long long>(q.sourceFolded),
        static_cast<unsigned long long>(r.report.reprojectSpikes),
        static_cast<unsigned long long>(r.report.regionFallbacks));
    std::fflush(stdout);
}

int usage() {
    std::fprintf(
        stderr,
        "usage: cumadh_remesh_quality [--all | --case <name>[,<name>...]] [--list] [--target <quads>] "
        "[--min-faces <faces>] [--quick] [--output <dir>] [--csv <file>] [--no-pictures] [--obj] "
        "[--no-fail]\n");
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    Settings settings;
    std::vector<std::string> wanted;
    bool all = false;
    for (int i = 1; i < argc; ++i) {
        const bool more = i + 1 < argc;
        const std::string a = argv[i];
        if (a == "--all") {
            all = true;
        } else if (a == "--case" && more) {
            std::stringstream list(argv[++i]);
            for (std::string name; std::getline(list, name, ',');) {
                wanted.push_back(name);
            }
        } else if (a == "--list") {
            for (const QualityCase& c : allCases()) {
                std::printf("%s\n", c.name.c_str());
            }
            return 0;
        } else if (a == "--target" && more) {
            settings.target = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (a == "--min-faces" && more) {
            settings.minFaces = std::strtoull(argv[++i], nullptr, 10);
        } else if (a == "--quick") {
            settings.target = 4000;
            settings.minFaces = 20000;
        } else if (a == "--output" && more) {
            settings.output = argv[++i];
        } else if (a == "--csv" && more) {
            settings.csv = argv[++i];
        } else if (a == "--no-pictures") {
            settings.pictures = false;
        } else if (a == "--obj") {
            settings.obj = true;
        } else if (a == "--no-fail") {
            settings.fail = false;
        } else {
            return usage();
        }
    }
    const std::vector<QualityCase> cases = allCases();
    std::vector<QualityCase> chosen;
    for (const QualityCase& c : cases) {
        if (all || std::find(wanted.begin(), wanted.end(), c.name) != wanted.end()) {
            chosen.push_back(c);
        }
    }
    if (chosen.size() != (all ? cases.size() : wanted.size())) {
        std::fprintf(stderr, "unknown case name (--list lists them)\n");
        return 1;
    }
    if (!settings.output.empty()) {
        std::filesystem::create_directories(settings.output);
        if (settings.csv.empty()) {
            settings.csv = settings.output / "remesh_quality.csv";
        }
    }
    std::unique_ptr<std::ofstream> csv;
    if (!settings.csv.empty()) {
        csv = std::make_unique<std::ofstream>(settings.csv);
        *csv << kCsvHeader << "\n";
    }

    std::map<std::string, CaseResult> done;
    bool anyFailed = false;
    printHeader();
    const auto run = [&](const QualityCase& spec, auto& self) -> const CaseResult& {
        if (const auto it = done.find(spec.name); it != done.end()) {
            return it->second;
        }
        const RemeshQuality* unguided = nullptr;
        if (!spec.unguided.empty()) {
            for (const QualityCase& c : cases) {
                if (c.name == spec.unguided) {
                    const CaseResult& base = self(c, self);
                    unguided = base.ok ? &base.quality : nullptr;
                }
            }
        }
        CaseResult r = runCase(spec, settings, unguided);
        printRow(r, unguided);
        for (const std::string& f : r.failures) {
            std::printf("    %s\n", f.c_str());
        }
        std::fflush(stdout);
        if (csv) {
            *csv << csvRow(r, settings, unguided) << "\n";
            csv->flush();
        }
        anyFailed = anyFailed || !r.failures.empty() || !r.ok;
        return done.emplace(spec.name, std::move(r)).first->second;
    };
    for (const QualityCase& c : chosen) {
        run(c, run);
    }
    return anyFailed && settings.fail ? 2 : 0;
}
