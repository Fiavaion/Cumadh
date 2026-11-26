#pragma once

// What the GPU is asked to do for paint (PRD M4 "8 k paint stroke latency <= 32 ms";
// ARCHITECTURE ADR-023): plain data, made by the paint side on the thread that writes a
// channel (the stroke worker, or the level worker after a command) and carried out by the
// render thread's paint engine (render/paint_engine.h). Qt- and Vulkan-free, like the rest
// of cumadh_paint.
//
// The GPU keeps, per painted channel, a *pool* of 64 x 64 tile slots (one storage buffer,
// each slot exactly the bytes of a paint::Tile in the stack's format) and a pool of stroke
// masks (a float per texel). The paint side decides every slot (gpu_tile_cache.h); a
// GpuWork then says, in this order:
//   1. the pools' sizes it needs (grown by the engine, contents kept);
//   2. uploads (CPU tile bytes into slots), slots and masks to clear to zero, and copies
//      from slot to slot (a stroke's start copies);
//   3. paint passes (one per batch or per dab: gpu_paint_pass.h packs them), in order;
//   4. composite tiles: per key, the visible layers' slots bottom first, into a slot;
//   5. display tiles: composite slots shown in UDIM tiles' textures (blocks and mips);
//   6. a readback of some slots, delivered through a GpuReadback.
// Nothing in a GpuWork refers to the CPU document: the render thread never reads it.

#include "paint/blend_mode.h"
#include "paint/texture_format.h"
#include "paint/tile.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace cumadh::paint {

inline constexpr uint32_t kGpuNone = 0xFFFFFFFFu;

// The word layout of the engine's job buffer, shared with shaders/paint_common.glsl (which
// repeats every number here; change both together). The buffer starts with constant tables
// the CPU computed, so the shaders decode and encode with the CPU's own values:
namespace gpu_layout {
inline constexpr uint32_t kSrgbPaint = 0;            // 256: paint's sRGB decode (texture_format.h)
inline constexpr uint32_t kUnorm8 = 256;             // 256: code / 255
inline constexpr uint32_t kThresholdsPaint = 512;    // 255 (+1): paint's sRGB encode thresholds
inline constexpr uint32_t kSrgbDisplay = 768;        // 256: the display's sRGB decode (texture_data.h)
inline constexpr uint32_t kThresholdsDisplay = 1024; // 255 (+1): the display's sRGB thresholds
inline constexpr uint32_t kUnorm16 = 1280;           // 65536: code / 65535
inline constexpr uint32_t kTableWords = kUnorm16 + 65536;

inline constexpr uint32_t kPassHeaderWords = 64;
inline constexpr uint32_t kDabWords = 32;
inline constexpr uint32_t kTileWords = 12;
inline constexpr uint32_t kTriangleWords = 20;
inline constexpr uint32_t kCoverageWords = 128; // 64 rows of 64 bits, low word first
inline constexpr uint32_t kCloneEntryWords = 3;
} // namespace gpu_layout

// The shaders' codes for a format: 0 8-bit, 1 16-bit, 2 float; 2 or 4 channels; sRGB.
uint32_t gpuTypeCode(PixelType type);
// Bytes of one tile of `format` (kTileTexels x channels x sample size).
std::size_t tileByteSize(const TextureFormat& format);

enum class GpuOp : uint32_t { Paint, Airbrush, DryBrush, Clone, Projection, Erase };

// An image a pass samples, as floats: a stamp or a stencil (one channel, AlphaImage's
// samples) or the Projection brush's colour image (RGBA, ProjectionImage's texels).
struct GpuImage {
    int width = 0;
    int height = 0;
    int channels = 1;
    std::vector<float> texels;
};

// One paint pass: `words` is its header and data (gpu_paint_pass.h), with offsets relative
// to its first word; the engine places it in the job buffer.
struct GpuPaintPass {
    GpuOp op = GpuOp::Paint;
    bool batch = false;   // the largest weight of all its dabs (ADR-019 "Batches")
    bool stamp = false;   // the stamp multiplies the weight
    bool stencil = false; // the stencil multiplies the weight
    uint32_t tileCount = 0;
    uint32_t dabCount = 0;
    std::vector<uint32_t> words;
};

struct GpuLayerRef {
    uint32_t slot = kGpuNone;
    BlendMode blend = BlendMode::Normal;
    float opacity = 1.0f;
};

// The composite of `layerCount` layers (compositeLayers[firstLayer...]) into `outSlot`; with
// no layers, an all-zero tile.
struct GpuCompositeTile {
    uint32_t outSlot = kGpuNone;
    uint32_t firstLayer = 0;
    uint32_t layerCount = 0;
};

// Composite slot `slot` (kGpuNone: an empty, all-zero tile) shown as block (bx, by) of UDIM
// tile `udim`'s texture.
struct GpuDisplayTile {
    int udim = 0;
    int bx = 0;
    int by = 0;
    uint32_t slot = kGpuNone;
};

// The bytes of the slots a GpuWork read back, delivered by the render thread. A reader
// waits with a timeout; a work that is dropped (no renderer, a pool the engine does not
// know) or fails reports so at once.
class GpuReadback {
  public:
    enum class State { Pending, Done, Failed };
    // Why it failed: the paint budget was full (the GPU did nothing wrong), or the job was
    // lost (refused for another reason, dropped, timed out).
    enum class Failure { Lost, Budget };

    void complete(std::vector<std::byte> bytes);
    void fail(std::string why, Failure kind = Failure::Lost); // nothing if already done or failed
    Failure failure() const;
    State wait(std::chrono::milliseconds timeout);
    State state() const;
    // Valid once Done.
    const std::vector<std::byte>& bytes() const { return m_bytes; }
    std::string error() const;
    // Milliseconds of GPU time the work took (timestamps), once Done; negative if unknown.
    double gpuMs() const { return m_gpuMs; }
    void setGpuMs(double ms) { m_gpuMs = ms; }

  private:
    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    State m_state = State::Pending;
    std::vector<std::byte> m_bytes;
    std::string m_error;
    Failure m_failure = Failure::Lost;
    double m_gpuMs = -1.0;
};

// A channel's identity on the GPU: the engine keeps its pools per GpuChannel object (and lets
// them go when it is gone). `serial` names it in logs.
struct GpuChannel {
    TextureFormat format;
    uint64_t serial = 0;
};

struct GpuWork {
    std::shared_ptr<const GpuChannel> channel;
    // True: the paint side forgot what it had put in the pools (gpu_tile_cache.h), so this
    // work makes no use of earlier contents and may start a pool the engine does not have.
    // False: the work relies on earlier works' slots; an engine without this channel's pools
    // (a render thread that started again) refuses it.
    bool fresh = false;
    uint32_t poolSlots = 0; // the pools' sizes this work needs
    uint32_t maskSlots = 0;

    std::vector<uint32_t> uploadSlots; // with tileByteSize bytes each in uploadBytes, in order
    std::vector<std::byte> uploadBytes;
    std::vector<uint32_t> zeroSlots;
    std::vector<uint32_t> zeroMasks;
    std::vector<std::pair<uint32_t, uint32_t>> copies; // (from, to), after the uploads

    std::vector<GpuPaintPass> passes;
    std::vector<GpuCompositeTile> composites;
    std::vector<GpuLayerRef> compositeLayers;
    std::vector<GpuDisplayTile> displays;

    std::vector<uint32_t> readbackSlots; // their bytes, in this order, into `readback`
    std::shared_ptr<GpuReadback> readback;
    // False: the render thread waits for the readback right after submitting the work (pen-up,
    // a flush). True: it completes it once the GPU is done, when it next looks (a stroke's
    // tiles read back while it goes on, so pen-up waits only for its last ones).
    bool readbackAsync = false;

    std::shared_ptr<const GpuImage> stampImage;
    std::shared_ptr<const GpuImage> stencilImage;
    std::shared_ptr<const GpuImage> projectionImage;

    uint64_t sourceNs = 0; // the earliest pen sample behind it (latency), 0 if none
    uint32_t dabs = 0;     // dabs painted (statistics)

    bool empty() const {
        return uploadSlots.empty() && zeroSlots.empty() && zeroMasks.empty() && copies.empty() &&
               passes.empty() && composites.empty() && displays.empty() && readbackSlots.empty();
    }
};

} // namespace cumadh::paint
