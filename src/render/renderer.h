#pragma once

// The viewport renderer (ARCHITECTURE §6): draws the scene into a frame target.
//
// Passes, in order, inside one dynamic-rendering scope:
//   1. ground plane and grid on y = 0, each optional     (§10). A backdrop: drawn
//      first and writing no depth, so the meshes always cover it, even where they
//      reach below y = 0 (no translucent plane fogging the lower half of a model)
//   2. mesh surfaces, one draw per object (MUDBOX_PARITY §10, §11), matcap shaded (one of
//      the library, render/matcap.h), flat shaded or lit (PBR: materials, three lights and
//      the environment, render/pbr_pass.h, ADR-018), with the freeze overlay: blue tint and
//      stripes where frozen (§7, ADR-014)
//   2a. the viewport filters, optional (§10 "Ambient Occlusion (SSAO)", "Cavity";
//      render/viewport_filters.h, ADR-035): when one is on, passes 1 and 2 also write the
//      view-space normals to a second attachment, the rendering scope ends here, a compute
//      pass reads depth and normals and a second scope begins by multiplying the surfaces
//      by its result; the overlays below are drawn after, unaffected
//   3. wireframe overlay of the polygon edges, optional  (§10, hotkey W in §8)
//      then the guide curves, depth tested over the surface (Cumadh extension, PRD M5;
//      ADR-026: the remesher's guides, an object's curves as a line list)
//   4. the stencil, semi-transparent in screen space, optional (§5; stencil_overlay.h)
//   5. the brush cursor, a ring over everything, optional (§3 Size; BrushCursor)
// Rendering is multisampled (4x where supported) into the renderer's own colour and
// depth targets and resolved into the frame target, typically a swapchain image.
//
// The renderer does not know about windows or Qt. The caller owns the camera and the
// display options and passes them to record() every frame.

#include "core/material/light_rig.h"
#include "core/math/bounds.h"
#include "gpu/pipeline.h"
#include "gpu/resources.h"
#include "render/gpu_mesh.h"
#include "render/ibl.h"
#include "render/matcap.h"
#include "render/pbr_pass.h"
#include "render/stencil_overlay.h"
#include "render/viewport_filters.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cumadh {
struct Camera;
struct Mesh;
class LevelBvh;
struct VertexPatch;
} // namespace cumadh

namespace cumadh::gpu {
class Device;
}

namespace cumadh::render {

// An 8-bit display (sRGB-encoded) colour.
struct Rgb8 {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    friend bool operator==(const Rgb8&, const Rgb8&) = default;
};

// The viewport background. Whatever the target's format (UNORM or sRGB), presented
// pixels hold exactly these bytes where nothing is drawn.
inline constexpr Rgb8 kBackgroundColor{38, 44, 56}; // dark slate

// How surfaces are shaded (MUDBOX_PARITY §10 "Shading: Matcap (with library), Lit (PBR),
// Flat"). Flat shows each triangle as one facet, in the clay matcap's colour and light.
enum class ShadingMode { Matcap, Lit, Flat };

// The screen-space viewport filters (MUDBOX_PARITY §10 "Viewport filters: Ambient
// Occlusion (SSAO) ... Cavity (should)"; ADR-035), off by default. Lengths are fractions of
// the scene's bounding radius, so a filter looks the same on a small or a large model.
struct ViewportFilters {
    bool ambientOcclusion = false;
    float aoStrength = 1.0f; // 0..1: how far occluded surface darkens
    float aoRadius = 0.10f;  // the sampled hemisphere's radius, x the scene radius
    bool cavity = false;
    float cavityStrength = 0.5f; // 0..1: crevices darker, ridges lighter

    bool any() const { return ambientOcclusion || cavity; }
    friend bool operator==(const ViewportFilters&, const ViewportFilters&) = default;
};

struct DisplayOptions {
    ShadingMode shading = ShadingMode::Matcap;
    MatcapStyle matcap = MatcapStyle::Clay; // the matcap shading's look
    ViewportFilters filters;
    // The lights of the lit mode (§10 "Lighting: 3-point default, IBL from EXR"): directions,
    // colours, the environment's rotation and intensity, exposure and tone mapping. The
    // environment's maps and the materials are set apart (Renderer::setEnvironment,
    // setMaterials): they are large and change rarely.
    LightRig lights = defaultLightRig();
    bool wireframe = false;
    bool grid = true;
    bool groundPlane = true;
    // MUDBOX_PARITY §7 "frozen shown as blue overlay with adjustable opacity" (ADR-014).
    bool showFreeze = true;
    float freezeOpacity = 0.6f;       // 0..1
    float freezeStripePixels = 12.0f; // the stripes' period in framebuffer pixels
};

// The brush cursor: a screen-space ring around the pointer whose radius is the brush
// Size (MUDBOX_PARITY §3 "Size is in screen pixels"), drawn over the scene without a
// depth test. A dark ring under a light one keeps it visible on the light matcap and on
// the dark background alike. §3 and §4 describe no inner (falloff or strength) ring.
struct BrushCursor {
    bool visible = false;
    float x = 0.0f; // centre in framebuffer pixels, y down
    float y = 0.0f;
    float radius = 0.0f; // framebuffer pixels
    float scale = 1.0f;  // framebuffer pixels per logical pixel: the rings' widths

    friend bool operator==(const BrushCursor&, const BrushCursor&) = default;
};

// The image a frame ends up in. The renderer transitions it from UNDEFINED (its old
// contents are discarded) to `finalLayout`.
// A mesh to display and, if it has one, its BVH, whose slot order the GPU buffers take
// (render/gpu_mesh.h). Both must stay alive for the call that uploads them.
struct MeshSource {
    const Mesh* mesh = nullptr;
    const LevelBvh* order = nullptr;
};

struct FrameTarget {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VkImageLayout finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
};

class Renderer {
  public:
    // `targetFormat` is the format of every FrameTarget this renderer will draw into.
    static std::unique_ptr<Renderer> create(gpu::Device& device, VkFormat targetFormat, std::string& error);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // (Re)creates the multisample colour and depth targets for a new frame size.
    bool resize(VkExtent2D extent);
    // Frees them (e.g. while the window is hidden), the viewport filters' images too.
    void releaseTargets();

    // Makes the viewport filters' images (ViewportFiltersPass::prepare) when `options` asks
    // for a filter and they are missing, and frees them (after waiting for the GPU) when it
    // asks for none; call before recording a frame, after resize(). A frame whose filters
    // are not prepared is drawn without them. False with `error` the first time a filter is
    // wanted and its images cannot be had (no memory); not tried again until the next
    // resize(). An unsupported device is logged once at creation.
    bool prepareFilters(const DisplayOptions& options, std::string& error);
    // Whether this device can draw the viewport filters (ADR-035).
    bool filtersSupported() const { return m_filters->supported(); }

    // Replaces the displayed meshes, one GpuMesh (buffer set) per scene object, in
    // order. Frees the old ones first, after waiting for the GPU to finish with them.
    // On failure nothing is displayed and `error` says why. If `stop` is given, it is
    // asked before each object; when it returns true the upload ends there, as a
    // failure ("stopped").
    bool setMeshes(std::span<const MeshSource> meshes, std::string& error,
                   const std::function<bool()>& stop = nullptr);
    // Replaces mesh `index` alone (an object stepping to another subdivision level).
    // The new buffers are uploaded before the old ones are freed, so on failure the
    // old mesh is still drawn; both are on the GPU for a moment.
    bool replaceMesh(std::size_t index, const MeshSource& mesh, std::string& error);
    // Appends the buffer writes of a partial update of mesh `index`'s vertices
    // (GpuMesh::patchWrites), for gpu::Device::recordRegionCopies into the frame that
    // shows it. False, with nothing appended, if there is no such mesh or the patch is
    // in another vertex order.
    bool vertexPatchWrites(std::size_t index, const VertexPatch& patch, std::vector<gpu::BufferWrite>& writes,
                           std::deque<ExtraPatch>& extras) const;
    void clearMeshes();
    const std::vector<std::unique_ptr<GpuMesh>>& meshes() const { return m_meshes; }

    // Bounds of every mesh, shown or hidden (the grid keeps its size when objects are
    // hidden); a unit box at the origin when there are none.
    Aabb sceneBounds() const;

    // Records one frame into `commands` (which must be recording). resize() must have
    // been called with target.extent. `visible[i]` false hides mesh i; meshes past the
    // end of `visible` are shown.
    void record(VkCommandBuffer commands, const FrameTarget& target, const Camera& camera,
                const DisplayOptions& options, const std::vector<bool>& visible,
                const BrushCursor& cursor = {}, const StencilOverlay& stencil = {}) const;

    // The stencil overlay's image (StencilOverlayPass::setImage): call before recording
    // a frame that shows it; the same pointer again does nothing.
    bool setStencilImage(const std::shared_ptr<const OverlayImage>& image, std::string& error);
    // The guide curves' lines (a line list in world space; null or empty: none), drawn by
    // record(): call before recording a frame; the same pointer again does nothing. A new
    // list waits for the GPU to finish with the old one.
    bool setGuideLines(const std::shared_ptr<const std::vector<Vec3>>& lines, std::string& error);
    // The lit mode's environment maps and per-mesh materials (PbrPass::setEnvironment,
    // setMaterials): call before recording a frame; the same pointers again do nothing.
    bool setEnvironment(const std::shared_ptr<const EnvironmentMaps>& maps, std::string& error);
    bool setMaterials(std::span<const std::shared_ptr<const MaterialBinding>> materials, std::string& error);
    // Whether lit meshes with UVs can show textures (PbrPass::texturesSupported).
    bool materialTexturesSupported() const { return m_pbr->texturesSupported(); }
    // The paint textures' images (PbrPass::liveTextures).
    LiveTextureStore& liveTextures() { return m_pbr->liveTextures(); }

    VkSampleCountFlagBits sampleCount() const { return m_samples; }
    VkFormat targetFormat() const { return m_targetFormat; }
    VkExtent2D extent() const { return m_extent; } // of the last resize()

  private:
    explicit Renderer(gpu::Device& device) : m_device(device) {}
    bool createMatcap(std::string& error);
    bool createPipelines(std::string& error);
    // `normals`: a filtered frame's first scope, with the normals attachment (ADR-035).
    void recordMeshes(VkCommandBuffer commands, const Camera& camera, float aspect,
                      const DisplayOptions& options, const std::vector<bool>& visible, bool normals) const;
    void recordMatcapMeshes(VkCommandBuffer commands, const Camera& camera, float aspect,
                            const DisplayOptions& options, float freezeOpacity,
                            const std::vector<bool>& visible, bool normals) const;
    void recordWireframe(VkCommandBuffer commands, const Camera& camera, float aspect,
                         const std::vector<bool>& visible) const;
    // The attachments of one rendering scope: the first clears, a second (after the
    // viewport filters' compute pass) loads; `last` resolves into the frame target;
    // `normals` adds the filters' normals attachment.
    void beginScope(VkCommandBuffer commands, const FrameTarget& target, bool first, bool last,
                    bool resolveDepth, bool normals) const;
    void recordGrid(VkCommandBuffer commands, const Camera& camera, float aspect,
                    const DisplayOptions& options, bool normals) const;
    void recordCursor(VkCommandBuffer commands, VkExtent2D extent, const BrushCursor& cursor) const;
    void recordGuides(VkCommandBuffer commands, const Camera& camera, float aspect) const;

    gpu::Device& m_device;
    VkFormat m_targetFormat = VK_FORMAT_UNDEFINED;
    bool m_targetIsSrgb = false;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits m_samples = VK_SAMPLE_COUNT_1_BIT;

    gpu::Image m_colorTarget; // multisampled; absent when m_samples == 1
    gpu::Image m_depthTarget;
    VkExtent2D m_extent{};

    // The matcap library (render/matcap.h), one image and descriptor set per style, in
    // kMatcapStyles order.
    std::array<gpu::Image, kMatcapStyles.size()> m_matcaps;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kMatcapStyles.size()> m_matcapSets{};

    gpu::Pipeline m_meshPipeline;
    gpu::Pipeline m_wireframePipeline;
    gpu::Pipeline m_gridPipeline;
    // A filtered frame's first scope (ADR-035); empty where the filters are unsupported.
    gpu::Pipeline m_meshNormalsPipeline;
    gpu::Pipeline m_gridNormalsPipeline;
    gpu::Pipeline m_cursorPipeline;
    std::unique_ptr<StencilOverlayPass> m_stencil;
    std::unique_ptr<PbrPass> m_pbr;
    std::unique_ptr<ViewportFiltersPass> m_filters;
    bool m_filtersFailed = false; // prepare failed at this size: not tried every frame
    std::shared_ptr<const std::vector<Vec3>> m_guideLines; // what m_guideBuffer holds
    gpu::Buffer m_guideBuffer;
    uint32_t m_guideVertices = 0;

    std::vector<std::unique_ptr<GpuMesh>> m_meshes;
};

} // namespace cumadh::render
