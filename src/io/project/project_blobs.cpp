#include "io/project/project_blobs.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace cumadh::io {

namespace {

constexpr std::array<char, 4> kMagic = {'C', 'M', 'D', 'B'};
// Written before the rename from Cré (ADR-033); still read (PRD D11).
constexpr std::array<char, 4> kLegacyMagic = {'C', 'R', 'E', 'B'};
constexpr std::array<char, 4> kMesh = {'M', 'E', 'S', 'H'};
constexpr std::array<char, 4> kOffsets = {'O', 'F', 'F', 'S'};
constexpr std::array<char, 4> kMask = {'M', 'A', 'S', 'K'};
constexpr std::array<char, 4> kGuides = {'G', 'U', 'I', 'D'};
constexpr uint32_t kVersion = 1;
constexpr std::size_t kHeaderBytes = 16;
constexpr uint32_t kBlock = SparseOffsets::kBlockSize;

// Appends little-endian numbers.
class ByteWriter {
  public:
    explicit ByteWriter(std::size_t reserve) { m_bytes.reserve(reserve); }

    void header(const std::array<char, 4>& kind) {
        for (char c : kMagic) {
            m_bytes.push_back(static_cast<uint8_t>(c));
        }
        for (char c : kind) {
            m_bytes.push_back(static_cast<uint8_t>(c));
        }
        u32(kVersion);
        u32(0);
    }
    void u32(uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            m_bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
        }
    }
    void f32(float value) { u32(std::bit_cast<uint32_t>(value)); }
    void vec3(Vec3 v) {
        f32(v.x);
        f32(v.y);
        f32(v.z);
    }
    std::vector<uint8_t> take() { return std::move(m_bytes); }

  private:
    std::vector<uint8_t> m_bytes;
};

// Reads little-endian numbers, refusing to run past the end.
class ByteReader {
  public:
    explicit ByteReader(std::span<const uint8_t> bytes) : m_bytes(bytes) {}

    bool header(const std::array<char, 4>& kind, std::string& error) {
        if (m_bytes.size() < kHeaderBytes ||
            (std::memcmp(m_bytes.data(), kMagic.data(), 4) != 0 &&
             std::memcmp(m_bytes.data(), kLegacyMagic.data(), 4) != 0) ||
            std::memcmp(m_bytes.data() + 4, kind.data(), 4) != 0) {
            error = "it is not a " + std::string(kind.begin(), kind.end()) + " entry";
            return false;
        }
        m_offset = 8;
        uint32_t version = 0;
        uint32_t reserved = 0;
        u32(version);
        u32(reserved);
        if (version != kVersion) {
            error = "its " + std::string(kind.begin(), kind.end()) + " version " + std::to_string(version) +
                    " is newer than this Cumadh reads (1)";
            return false;
        }
        return true;
    }
    bool u32(uint32_t& value) {
        if (remaining() < 4) {
            return false;
        }
        value = 0;
        for (int i = 0; i < 4; ++i) {
            value |= static_cast<uint32_t>(m_bytes[m_offset + static_cast<std::size_t>(i)]) << (8 * i);
        }
        m_offset += 4;
        return true;
    }
    bool f32(float& value) {
        uint32_t bits = 0;
        if (!u32(bits)) {
            return false;
        }
        value = std::bit_cast<float>(bits);
        return true;
    }
    bool vec3(Vec3& v) { return f32(v.x) && f32(v.y) && f32(v.z); }
    std::size_t remaining() const { return m_bytes.size() - m_offset; }

  private:
    std::span<const uint8_t> m_bytes;
    std::size_t m_offset = 0;
};

bool hasBits(Vec3 v) {
    return (std::bit_cast<uint32_t>(v.x) | std::bit_cast<uint32_t>(v.y) | std::bit_cast<uint32_t>(v.z)) != 0;
}

uint32_t blockCountFor(std::size_t vertexCount) {
    return static_cast<uint32_t>((vertexCount + kBlock - 1) / kBlock);
}

// Offsets as blocks, from any per-vertex lookup.
template <typename Lookup>
std::vector<uint8_t> encodeOffsets(std::size_t vertexCount, Lookup&& at) {
    const uint32_t blocks = blockCountFor(vertexCount);
    std::vector<uint32_t> stored;
    for (uint32_t b = 0; b < blocks; ++b) {
        const std::size_t end = std::min<std::size_t>(vertexCount, std::size_t{b + 1} * kBlock);
        for (std::size_t v = std::size_t{b} * kBlock; v < end; ++v) {
            if (hasBits(at(v))) {
                stored.push_back(b);
                break;
            }
        }
    }
    ByteWriter out(kHeaderBytes + 8 + stored.size() * (4 + kBlock * 12));
    out.header(kOffsets);
    out.u32(static_cast<uint32_t>(vertexCount));
    out.u32(static_cast<uint32_t>(stored.size()));
    for (uint32_t b : stored) {
        out.u32(b);
        for (std::size_t i = 0; i < kBlock; ++i) {
            const std::size_t v = std::size_t{b} * kBlock + i;
            out.vec3(v < vertexCount ? at(v) : Vec3{});
        }
    }
    return out.take();
}

// Calls `store(v, value)` for every vertex of every stored block.
template <typename Store>
bool decodeOffsets(std::span<const uint8_t> blob, std::size_t vertexCount, std::string& error,
                   Store&& store) {
    ByteReader in(blob);
    if (!in.header(kOffsets, error)) {
        return false;
    }
    uint32_t count = 0;
    uint32_t stored = 0;
    if (!in.u32(count) || !in.u32(stored)) {
        error = "its offsets end early";
        return false;
    }
    if (count != vertexCount) {
        error = "it holds offsets for " + std::to_string(count) + " vertices where the level has " +
                std::to_string(vertexCount);
        return false;
    }
    const uint32_t blocks = blockCountFor(vertexCount);
    if (stored > blocks || in.remaining() != std::size_t{stored} * (4 + kBlock * 12)) {
        error = "its offset blocks do not match its size";
        return false;
    }
    int64_t previous = -1;
    for (uint32_t s = 0; s < stored; ++s) {
        uint32_t b = 0;
        in.u32(b);
        if (b >= blocks || static_cast<int64_t>(b) <= previous) {
            error = "its offset blocks are out of order";
            return false;
        }
        previous = b;
        for (std::size_t i = 0; i < kBlock; ++i) {
            Vec3 value;
            in.vec3(value);
            if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z)) {
                error = "an offset is not a finite number";
                return false;
            }
            const std::size_t v = std::size_t{b} * kBlock + i;
            if (v < vertexCount) {
                store(v, value);
            }
        }
    }
    return true;
}

} // namespace

std::vector<uint8_t> encodeMeshBlob(const Mesh& mesh) {
    const bool uvs = !mesh.uvs.empty();
    ByteWriter out(kHeaderBytes + 16 + mesh.positions.size() * 12 + mesh.faces.size() * 8 +
                   mesh.corners.size() * 4 + mesh.uvs.size() * 8);
    out.header(kMesh);
    out.u32(static_cast<uint32_t>(mesh.positions.size()));
    out.u32(static_cast<uint32_t>(mesh.faces.size()));
    out.u32(static_cast<uint32_t>(mesh.corners.size()));
    out.u32(uvs ? 1u : 0u);
    for (const Vec3& p : mesh.positions) {
        out.vec3(p);
    }
    for (const Face& f : mesh.faces) {
        out.u32(f.firstCorner);
        out.u32(f.cornerCount);
    }
    for (uint32_t c : mesh.corners) {
        out.u32(c);
    }
    for (const Vec2& uv : mesh.uvs) {
        out.f32(uv.x);
        out.f32(uv.y);
    }
    return out.take();
}

std::optional<uint64_t> meshBlobBytes(std::span<const uint8_t> head, std::string& error) {
    ByteReader in(head);
    if (!in.header(kMesh, error)) {
        return std::nullopt;
    }
    uint32_t vertices = 0;
    uint32_t faces = 0;
    uint32_t corners = 0;
    uint32_t flags = 0;
    if (!in.u32(vertices) || !in.u32(faces) || !in.u32(corners) || !in.u32(flags)) {
        error = "its mesh header ends early";
        return std::nullopt;
    }
    return kMeshHeadBytes + uint64_t{vertices} * 12 + uint64_t{faces} * 8 + uint64_t{corners} * 4 +
           ((flags & 1u) != 0 ? uint64_t{corners} * 8 : 0);
}

std::optional<uint64_t> offsetsBlobBytes(std::span<const uint8_t> head, std::size_t vertexCount,
                                         std::string& error) {
    ByteReader in(head);
    if (!in.header(kOffsets, error)) {
        return std::nullopt;
    }
    uint32_t count = 0;
    uint32_t stored = 0;
    if (!in.u32(count) || !in.u32(stored)) {
        error = "its offsets end early";
        return std::nullopt;
    }
    if (count != vertexCount || stored > blockCountFor(vertexCount)) {
        error = "it holds offsets for " + std::to_string(count) + " vertices in " + std::to_string(stored) +
                " blocks where the level has " + std::to_string(vertexCount) + " vertices";
        return std::nullopt;
    }
    return kOffsetsHeadBytes + uint64_t{stored} * (4 + kBlock * 12);
}

uint64_t maskBlobBytes(std::size_t count) { return kHeaderBytes + 4 + uint64_t{count} * 4; }

std::optional<Mesh> decodeMeshBlob(std::span<const uint8_t> blob, std::string& error) {
    ByteReader in(blob);
    if (!in.header(kMesh, error)) {
        return std::nullopt;
    }
    uint32_t vertices = 0;
    uint32_t faces = 0;
    uint32_t corners = 0;
    uint32_t flags = 0;
    if (!in.u32(vertices) || !in.u32(faces) || !in.u32(corners) || !in.u32(flags)) {
        error = "its mesh header ends early";
        return std::nullopt;
    }
    if ((flags & ~1u) != 0) {
        error = "its mesh has flags this Cumadh does not know";
        return std::nullopt;
    }
    const bool uvs = (flags & 1u) != 0;
    const uint64_t expected = uint64_t{vertices} * 12 + uint64_t{faces} * 8 + uint64_t{corners} * 4 +
                              (uvs ? uint64_t{corners} * 8 : 0);
    if (in.remaining() != expected) {
        error = "its mesh size does not match its counts";
        return std::nullopt;
    }
    Mesh mesh;
    mesh.positions.resize(vertices);
    for (Vec3& p : mesh.positions) {
        in.vec3(p);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            error = "a vertex position is not a finite number";
            return std::nullopt;
        }
    }
    mesh.faces.resize(faces);
    for (Face& f : mesh.faces) {
        in.u32(f.firstCorner);
        in.u32(f.cornerCount);
        if (f.cornerCount < 3 || uint64_t{f.firstCorner} + f.cornerCount > corners) {
            error = "a face lies outside the mesh's corners or has fewer than three";
            return std::nullopt;
        }
    }
    mesh.corners.resize(corners);
    for (uint32_t& c : mesh.corners) {
        in.u32(c);
        if (c >= vertices) {
            error = "a face corner names a vertex the mesh does not have";
            return std::nullopt;
        }
    }
    if (uvs) {
        mesh.uvs.resize(corners);
        for (Vec2& uv : mesh.uvs) {
            in.f32(uv.x);
            in.f32(uv.y);
        }
    }
    return mesh;
}

std::vector<uint8_t> encodeOffsetsBlob(std::span<const Vec3> offsets) {
    return encodeOffsets(offsets.size(), [&](std::size_t v) { return offsets[v]; });
}

std::vector<uint8_t> encodeOffsetsBlob(const SparseOffsets& offsets) {
    return encodeOffsets(offsets.vertexCount(),
                         [&](std::size_t v) { return offsets.at(static_cast<uint32_t>(v)); });
}

std::optional<std::vector<Vec3>> decodeOffsetsDense(std::span<const uint8_t> blob, std::size_t vertexCount,
                                                    std::string& error) {
    std::vector<Vec3> offsets(vertexCount);
    if (!decodeOffsets(blob, vertexCount, error, [&](std::size_t v, Vec3 value) { offsets[v] = value; })) {
        return std::nullopt;
    }
    return offsets;
}

std::optional<SparseOffsets> decodeOffsetsSparse(std::span<const uint8_t> blob, std::size_t vertexCount,
                                                 std::string& error) {
    SparseOffsets offsets(vertexCount);
    if (!decodeOffsets(blob, vertexCount, error,
                       [&](std::size_t v, Vec3 value) { offsets.write(static_cast<uint32_t>(v)) = value; })) {
        return std::nullopt;
    }
    return offsets;
}

std::vector<uint8_t> encodeMaskBlob(std::span<const float> mask) {
    ByteWriter out(kHeaderBytes + 4 + mask.size() * 4);
    out.header(kMask);
    out.u32(static_cast<uint32_t>(mask.size()));
    for (float f : mask) {
        out.f32(f);
    }
    return out.take();
}

std::optional<std::vector<float>> decodeMaskBlob(std::span<const uint8_t> blob, std::size_t count,
                                                 std::string& error) {
    ByteReader in(blob);
    if (!in.header(kMask, error)) {
        return std::nullopt;
    }
    uint32_t stored = 0;
    if (!in.u32(stored) || stored != count || in.remaining() != std::size_t{stored} * 4) {
        error = "its freeze mask does not match the level's vertices";
        return std::nullopt;
    }
    std::vector<float> mask(count);
    for (float& f : mask) {
        in.f32(f);
        if (!(f >= 0.0f && f <= 1.0f)) {
            error = "a freeze value is outside 0 to 1";
            return std::nullopt;
        }
    }
    return mask;
}

uint64_t guidesBlobBytes(uint64_t curves, uint64_t points) {
    return kGuidesHeadBytes + 4 * curves + 16 * points; // the header, hash and counts, then the data
}

std::vector<uint8_t> encodeGuidesBlob(const GuideCurves& guides) {
    ByteWriter out(static_cast<std::size_t>(guidesBlobBytes(guides.curves.size(), guides.pointCount())));
    out.header(kGuides);
    out.u32(static_cast<uint32_t>(guides.baseTopology));
    out.u32(static_cast<uint32_t>(guides.baseTopology >> 32));
    out.u32(static_cast<uint32_t>(guides.curves.size()));
    out.u32(static_cast<uint32_t>(guides.pointCount()));
    for (const GuideCurve& curve : guides.curves) {
        out.u32(static_cast<uint32_t>(curve.points.size()));
    }
    for (const GuideCurve& curve : guides.curves) {
        for (const SurfaceAnchor& point : curve.points) {
            out.u32(point.face);
            out.u32(point.corner);
            out.f32(point.s);
            out.f32(point.t);
        }
    }
    return out.take();
}

std::optional<GuideCurves> decodeGuidesBlob(std::span<const uint8_t> blob, uint64_t curves, uint64_t points,
                                            std::string& error) {
    ByteReader in(blob);
    if (!in.header(kGuides, error)) {
        return std::nullopt;
    }
    uint32_t low = 0;
    uint32_t high = 0;
    uint32_t storedCurves = 0;
    uint32_t storedPoints = 0;
    if (!in.u32(low) || !in.u32(high) || !in.u32(storedCurves) || !in.u32(storedPoints) ||
        storedCurves != curves || storedPoints != points || in.remaining() != 4 * curves + 16 * points) {
        error = "its guide curves do not match the counts the manifest gives";
        return std::nullopt;
    }
    GuideCurves guides;
    guides.baseTopology = (static_cast<uint64_t>(high) << 32) | low;
    guides.curves.resize(storedCurves);
    uint64_t total = 0;
    for (GuideCurve& curve : guides.curves) {
        uint32_t count = 0;
        in.u32(count);
        total += count;
        if (count < 2 || total > points) {
            error = "a guide curve has fewer than two points, or the curves more than the manifest gives";
            return std::nullopt;
        }
        curve.points.resize(count);
    }
    if (total != points) {
        error = "the guide curves hold fewer points than the manifest gives";
        return std::nullopt;
    }
    for (GuideCurve& curve : guides.curves) {
        for (SurfaceAnchor& point : curve.points) {
            in.u32(point.face);
            in.u32(point.corner);
            in.f32(point.s);
            in.f32(point.t);
            if (!(point.s >= 0.0f && point.s <= 1.0f && point.t >= 0.0f && point.t <= 1.0f)) {
                error = "a guide curve point lies outside its face";
                return std::nullopt;
            }
        }
    }
    return guides;
}

std::string positionsHash(std::span<const Vec3> positions) {
    uint64_t hash = 14695981039346656037ull;
    const auto mix = [&hash](float f) {
        const uint32_t bits = std::bit_cast<uint32_t>(f);
        for (int i = 0; i < 4; ++i) {
            hash ^= (bits >> (8 * i)) & 0xffu;
            hash *= 1099511628211ull;
        }
    };
    for (const Vec3& p : positions) {
        mix(p.x);
        mix(p.y);
        mix(p.z);
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int i = 15; i >= 0; --i) {
        text[static_cast<std::size_t>(i)] = kHex[hash & 0xfu];
        hash >>= 4;
    }
    return text;
}

} // namespace cumadh::io
