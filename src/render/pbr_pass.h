#pragma once

// The lit surface pass (MUDBOX_PARITY §10 "Shading: ... Lit (PBR)"; PRD M4 "PBR lit
// viewport mode; lights (3 point + IBL)"; ARCHITECTURE §6 "opaque (matcap | PBR)",
// "descriptor indexing for materials"; ADR-018). shaders/pbr.{vert,frag} say what it
// computes; this class owns the GPU side.
//
// Resources, one descriptor set per material (set 0):
//   0  lighting uniforms: the three lights in world space, the environment's irradiance
//      (nine SH coefficients), its rotation and intensity, exposure and tone mapping.
//      Shared by every material; rewritten every frame with vkCmdUpdateBuffer before the
//      frame's rendering begins, so frames in flight never see a half-written buffer.
//   1  the environment's prefiltered specular mip chain (RGBA16F equirect, render/ibl.h)
//   2  the BRDF table (RG16F, 64 x 64, computed once when the pass is created)
//   3  the material's uniforms: its channel constants and, per channel, which texture each
//      UDIM tile 1001..1100 uses (-1: none, the constant applies), rewritten every frame
//      the same way
//   4  one sampler for every material texture (trilinear, repeat)
//   5  an array of kMaxTextures sampled images: the material's textures, every tile of
//      every channel; unused entries hold a 1 x 1 white image (so no "partially bound"
//      feature is needed). The shader indexes it per pixel (nonuniformEXT), which needs
//      Vulkan 1.2's shaderSampledImageArrayNonUniformIndexing: where a GPU lacks it,
//      meshes are drawn untextured (constants only) and the log says so.
// kMaxTextures: 32, or less where the GPU allows fewer sampled images per shader stage
// (Vulkan guarantees 16; MoltenVK reports 128 on Apple GPUs; the pass takes two for the
// environment and the BRDF table).
//
// Textures are uploaded when a material that uses them is set, with full mip chains
// (render/texture_data.h), and shared between materials that use the same image (by
// pointer). Images are 2D with one layer, so tiles of different sizes are fine.
//
// Meshes with UVs draw with the UV variant of the shaders (their UV and tangent streams);
// meshes without, with the plain one.

#include "core/image/udim.h"
#include "core/material/light_rig.h"
#include "core/material/material.h"
#include "gpu/pipeline.h"
#include "gpu/resources.h"
#include "render/ibl.h"
#include "render/live_texture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cumadh {
class Image;
struct Camera;
} // namespace cumadh

namespace cumadh::gpu {
class Device;
}

namespace cumadh::render {

struct GpuMesh;

// One image of a channel: the UDIM tile it covers (1001 + u + 10 v) and its texels, a
// file's (`image`) or a paint channel's composite, changed in place (`live`,
// render/live_texture.h). One of the two is set.
struct MaterialTextureTile {
    int tile = kFirstUdim;
    std::shared_ptr<const Image> image;
    std::shared_ptr<const LiveTexture> live = nullptr;
};

// A material as the renderer takes it: its settings and, per channel, the images of its
// tiles (empty: the channel's constant). Built by the app from Material::channels[].texture
// (io/image) and, for painted channels, the paint channel's live textures (ADR-019).
struct MaterialBinding {
    Material material = defaultMaterial();
    std::array<std::vector<MaterialTextureTile>, kMaterialChannelCount> textures{};
};

// The tiles the viewport shows: 1001..1100, the first ten rows of UDIM space.
inline constexpr int kFirstShownTile = kFirstUdim;
inline constexpr int kShownTiles = 100;

class PbrPass {
  public:
    // `normalFormat`: the viewport filters' normals attachment (ADR-035), for the pipelines
    // of a filtered frame; UNDEFINED where the filters are not supported.
    static std::unique_ptr<PbrPass> create(gpu::Device& device, VkFormat colorFormat, bool srgbTarget,
                                           VkFormat depthFormat, VkSampleCountFlagBits samples,
                                           VkFormat normalFormat, std::string& error);
    ~PbrPass();
    PbrPass(const PbrPass&) = delete;
    PbrPass& operator=(const PbrPass&) = delete;

    // The environment's maps (null: none, so only the lights shine). The same pointer again
    // does nothing. Waits for the GPU before replacing maps a frame may still read. Maps
    // that do not fit in GPU memory are not tried again; the previous ones stay.
    bool setEnvironment(const std::shared_ptr<const EnvironmentMaps>& maps, std::string& error);
    // Material i is mesh i's (null or missing: the default material). Unchanged pointers
    // keep their GPU state; others are rebuilt (textures uploaded) after waiting for the
    // GPU. On failure (no GPU memory) the failing material draws untextured.
    bool setMaterials(std::span<const std::shared_ptr<const MaterialBinding>> materials, std::string& error);

    // Outside rendering, before the frame's draws: this frame's lighting and material
    // uniforms (vkCmdUpdateBuffer, between barriers).
    void recordUpdates(VkCommandBuffer commands, const Camera& camera, const LightRig& lights) const;
    // Inside rendering: the shown meshes, lit. `normals`: a filtered frame's first scope,
    // which has the normals attachment as well (render/viewport_filters.h).
    void recordMeshes(VkCommandBuffer commands, std::span<const std::unique_ptr<GpuMesh>> meshes,
                      const std::vector<bool>& visible, const Camera& camera, float aspect,
                      float freezeOpacity, float freezeStripePixels, bool normals) const;

    uint32_t maxTextures() const { return m_maxTextures; }
    bool texturesSupported() const { return m_uvPipeline.operator bool(); }
    // The paint textures' images (render/live_texture.h).
    LiveTextureStore& liveTextures() { return m_live; }

  private:
    struct GpuTexture;
    struct GpuMaterial;
    explicit PbrPass(gpu::Device& device);
    bool createResources(std::string& error);
    bool createPipelines(VkFormat colorFormat, bool srgbTarget, VkFormat depthFormat,
                         VkSampleCountFlagBits samples, VkFormat normalFormat, std::string& error);
    std::unique_ptr<GpuMaterial> buildMaterial(const std::shared_ptr<const MaterialBinding>& binding,
                                               std::string& error);
    std::shared_ptr<GpuTexture> textureFor(const std::shared_ptr<const Image>& image, bool colour,
                                           std::string& error);
    void writeSet(const GpuMaterial& material) const;
    const GpuMaterial& materialOf(std::size_t mesh) const;

    gpu::Device& m_device;
    uint32_t m_maxTextures = 16;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkSampler m_environmentSampler = VK_NULL_HANDLE;
    VkSampler m_lutSampler = VK_NULL_HANDLE;
    VkSampler m_textureSampler = VK_NULL_HANDLE;
    gpu::Pipeline m_plainPipeline;
    gpu::Pipeline m_uvPipeline;           // empty without non-uniform texture indexing
    gpu::Pipeline m_plainNormalsPipeline; // a filtered frame's (empty when they are unsupported)
    gpu::Pipeline m_uvNormalsPipeline;
    gpu::Buffer m_lightingBuffer;
    gpu::Image m_brdfLut;
    gpu::Image m_environment;
    float m_environmentLastLevel = 0.0f;
    ShCoefficients m_irradiance{};
    std::shared_ptr<const EnvironmentMaps> m_environmentSource;
    gpu::Image m_white; // fills unused texture slots
    std::vector<std::shared_ptr<const MaterialBinding>> m_bindings;
    std::vector<std::unique_ptr<GpuMaterial>> m_materials; // per mesh
    std::unique_ptr<GpuMaterial> m_defaultMaterial;
    std::vector<std::weak_ptr<GpuTexture>> m_textureCache;
    LiveTextureStore m_live;
};

} // namespace cumadh::render
