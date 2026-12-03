#include "render/pbr_pass.h"

#include "core/image/image.h"
#include "core/scene/camera.h"
#include "gpu/barrier.h"
#include "gpu/device.h"
#include "render/gpu_mesh.h"
#include "render/half.h"
#include "render/shader_code.h"
#include "render/texture_data.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace cumadh::render {
namespace {

// Laid out as the shaders declare them (std140; shaders/pbr.frag).
struct LightingUniforms {
    float lightDirection[kRigLightCount][4];
    float lightRadiance[kRigLightCount][4];
    float sh[9][4];
    float environment[4];
    float exposure[4];
    float viewRows[3][4]; // the world -> view rotation, by rows: the normals variants' (ADR-035)
};
struct MaterialUniforms {
    float channelValue[kMaterialChannelCount][4];
    int32_t channelInfo[kMaterialChannelCount][4];
    float amounts[4];
    int32_t tiles[kMaterialChannelCount * kShownTiles];
};
struct PbrPush {
    Mat4 viewProjection;
    float eye[4];
    float towardViewer[4];
    float freezeOverlay[4];
};
static_assert(sizeof(LightingUniforms) == 320 && sizeof(MaterialUniforms) == 3040 && sizeof(PbrPush) == 112);
// vkCmdUpdateBuffer takes at most 65536 bytes, in multiples of 4.
static_assert(sizeof(MaterialUniforms) % 4 == 0 && sizeof(MaterialUniforms) <= 65536);

constexpr uint32_t kMostTextures = 32;

VkFormat vulkanFormat(TexelFormat format) {
    switch (format) {
    case TexelFormat::Rgba8Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
    case TexelFormat::Rgba8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case TexelFormat::Rgba16Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
    }
    return VK_FORMAT_R8G8B8A8_UNORM;
}

std::vector<std::span<const std::byte>> spansOf(const std::vector<std::vector<std::byte>>& levels) {
    std::vector<std::span<const std::byte>> spans;
    for (const std::vector<std::byte>& level : levels) {
        spans.emplace_back(level);
    }
    return spans;
}

template <typename T>
std::span<const std::byte> bytesOf(const std::vector<T>& values) {
    return std::as_bytes(std::span<const T>(values));
}

// A sampled image with the given levels uploaded; empty on failure.
gpu::Image uploadedImage(gpu::Device& device, VkFormat format, uint32_t width, uint32_t height,
                         uint32_t texelSize, std::span<const std::span<const std::byte>> levels) {
    gpu::ImageDesc desc;
    desc.format = format;
    desc.extent = {width, height};
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    desc.mipLevels = static_cast<uint32_t>(levels.size());
    gpu::Image image = device.createImage(desc);
    if (!image || !device.uploadImageLevels(image, texelSize, levels)) {
        return gpu::Image{};
    }
    return image;
}

void setVec(float out[4], Vec3 v, float w) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = w;
}

} // namespace

struct PbrPass::GpuTexture {
    std::shared_ptr<const Image> source;
    bool colour = false;
    gpu::Image image;
};

struct PbrPass::GpuMaterial {
    const gpu::Device* device = nullptr;
    std::shared_ptr<const MaterialBinding> source;
    MaterialUniforms uniforms{};
    gpu::Buffer buffer;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::vector<std::shared_ptr<const gpu::Image>> textures; // by texture slot (kept alive here)

    GpuMaterial() = default;
    GpuMaterial(const GpuMaterial&) = delete;
    GpuMaterial& operator=(const GpuMaterial&) = delete;
    ~GpuMaterial() {
        if (pool != VK_NULL_HANDLE) {
            device->vk().vkDestroyDescriptorPool(device->handle(), pool, nullptr); // frees the set
        }
    }
};

PbrPass::PbrPass(gpu::Device& device) : m_device(device), m_live(device) {}

std::unique_ptr<PbrPass> PbrPass::create(gpu::Device& device, VkFormat colorFormat, bool srgbTarget,
                                         VkFormat depthFormat, VkSampleCountFlagBits samples,
                                         VkFormat normalFormat, std::string& error) {
    std::unique_ptr<PbrPass> pass(new PbrPass(device));
    const VkPhysicalDeviceLimits& limits = device.properties().limits;
    // Two sampled images for the environment and the BRDF table; uniform buffers and the
    // outputs (colour, and the filters' normals) count against the per-stage resources.
    const uint32_t sampled =
        std::min(limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSampledImages);
    pass->m_maxTextures = std::clamp(std::min({kMostTextures, sampled - 2, limits.maxPerStageResources - 7}),
                                     1u, kMostTextures);
    if (!pass->createResources(error) ||
        !pass->createPipelines(colorFormat, srgbTarget, depthFormat, samples, normalFormat, error)) {
        return nullptr;
    }
    spdlog::info("Lit shading: {} textures per material, UDIM textures {}", pass->m_maxTextures,
                 pass->texturesSupported() ? "on" : "off (no non-uniform texture indexing)");
    return pass;
}

PbrPass::~PbrPass() {
    m_device.waitIdle();
    m_materials.clear();
    m_defaultMaterial.reset();
    const gpu::DeviceFunctions& vk = m_device.vk();
    for (VkSampler sampler : {m_environmentSampler, m_lutSampler, m_textureSampler}) {
        if (sampler != VK_NULL_HANDLE) {
            vk.vkDestroySampler(m_device.handle(), sampler, nullptr);
        }
    }
    if (m_setLayout != VK_NULL_HANDLE) {
        vk.vkDestroyDescriptorSetLayout(m_device.handle(), m_setLayout, nullptr);
    }
}

bool PbrPass::createResources(std::string& error) {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const VkShaderStageFlags fragment = VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, fragment, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fragment, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, fragment, nullptr},
        {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, fragment, nullptr},
        {4, VK_DESCRIPTOR_TYPE_SAMPLER, 1, fragment, nullptr},
        {5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, m_maxTextures, fragment, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo layoutInfo = {};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(std::size(bindings));
    layoutInfo.pBindings = bindings;

    const auto sampler = [&](VkSamplerAddressMode u, VkSamplerAddressMode v, VkSampler& out) {
        VkSamplerCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        info.magFilter = VK_FILTER_LINEAR;
        info.minFilter = VK_FILTER_LINEAR;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.addressModeU = u;
        info.addressModeV = v;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.maxLod = VK_LOD_CLAMP_NONE;
        return vk.vkCreateSampler(m_device.handle(), &info, nullptr, &out) == VK_SUCCESS;
    };
    const VkSamplerAddressMode repeat = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    const VkSamplerAddressMode clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vk.vkCreateDescriptorSetLayout(m_device.handle(), &layoutInfo, nullptr, &m_setLayout) != VK_SUCCESS ||
        !sampler(repeat, clamp, m_environmentSampler) || !sampler(clamp, clamp, m_lutSampler) ||
        !sampler(repeat, repeat, m_textureSampler)) {
        error = "could not create the lit shading's samplers or descriptor layout";
        return false;
    }

    m_lightingBuffer = m_device.createBuffer(
        sizeof(LightingUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        gpu::MemoryUsage::GpuOnly);
    const std::vector<uint16_t> lut = brdfLut();
    const std::span<const std::byte> lutLevel[] = {bytesOf(lut)};
    m_brdfLut = uploadedImage(m_device, VK_FORMAT_R16G16_SFLOAT, kBrdfLutSize, kBrdfLutSize, 4, lutLevel);
    const std::vector<uint16_t> black = {floatToHalf(0.0f), floatToHalf(0.0f), floatToHalf(0.0f),
                                         floatToHalf(1.0f)};
    const std::span<const std::byte> blackLevel[] = {bytesOf(black)};
    m_environment = uploadedImage(m_device, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1, 8, blackLevel);
    const std::vector<uint8_t> white = {255, 255, 255, 255};
    const std::span<const std::byte> whiteLevel[] = {bytesOf(white)};
    m_white = uploadedImage(m_device, VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 4, whiteLevel);
    if (!m_lightingBuffer || !m_brdfLut || !m_environment || !m_white) {
        error = "could not upload the lit shading's tables";
        return false;
    }
    m_defaultMaterial = buildMaterial(nullptr, error);
    return m_defaultMaterial != nullptr;
}

bool PbrPass::createPipelines(VkFormat colorFormat, bool srgbTarget, VkFormat depthFormat,
                              VkSampleCountFlagBits samples, VkFormat normalFormat, std::string& error) {
    const gpu::VertexStream vec3Stream{sizeof(Vec3), VK_FORMAT_R32G32B32_SFLOAT};
    const gpu::VertexStream floatStream{sizeof(float), VK_FORMAT_R32_SFLOAT};
    gpu::GraphicsPipelineDesc desc;
    desc.vertexShader = shaders::pbrVert();
    desc.fragmentShader = shaders::pbrFrag();
    desc.fragmentConstants = {srgbTarget ? 1u : 0u, m_maxTextures};
    desc.vertexStreams = {vec3Stream, vec3Stream, floatStream}; // positions, normals, freeze
    // As the matcap surface: pushed back so the wireframe drawn over it wins the depth test.
    desc.depthBiasConstant = -1.0f;
    desc.depthBiasSlope = -1.0f;
    desc.colorFormat = colorFormat;
    desc.depthFormat = depthFormat;
    desc.samples = samples;
    desc.descriptorSetLayout = m_setLayout;
    desc.pushConstantBytes = sizeof(PbrPush);
    m_plainPipeline = gpu::createGraphicsPipeline(m_device, desc, error);
    if (!m_plainPipeline) {
        return false;
    }
    // A filtered frame's variants (ADR-035): the same, with the normals as a second attachment.
    const bool normals = normalFormat != VK_FORMAT_UNDEFINED;
    gpu::GraphicsPipelineDesc normalsDesc = desc;
    normalsDesc.fragmentShader = shaders::pbrNormalsFrag();
    normalsDesc.secondColorFormat = normalFormat;
    if (normals && !(m_plainNormalsPipeline = gpu::createGraphicsPipeline(m_device, normalsDesc, error))) {
        return false;
    }
    if (!m_device.nonUniformTextureIndexing()) {
        return true; // meshes with UVs draw untextured, through the plain pipeline
    }
    desc.vertexShader = shaders::pbrUvVert();
    desc.fragmentShader = shaders::pbrUvFrag();
    desc.vertexStreams.push_back({sizeof(Vec2), VK_FORMAT_R32G32_SFLOAT});             // UVs
    desc.vertexStreams.push_back({4 * sizeof(int16_t), VK_FORMAT_R16G16B16A16_SNORM}); // tangents
    m_uvPipeline = gpu::createGraphicsPipeline(m_device, desc, error);
    if (!m_uvPipeline) {
        return false;
    }
    if (normals) {
        normalsDesc = desc;
        normalsDesc.fragmentShader = shaders::pbrUvNormalsFrag();
        normalsDesc.secondColorFormat = normalFormat;
        m_uvNormalsPipeline = gpu::createGraphicsPipeline(m_device, normalsDesc, error);
        return static_cast<bool>(m_uvNormalsPipeline);
    }
    return true;
}

std::shared_ptr<PbrPass::GpuTexture> PbrPass::textureFor(const std::shared_ptr<const Image>& image,
                                                         bool colour, std::string& error) {
    std::erase_if(m_textureCache, [](const std::weak_ptr<GpuTexture>& entry) { return entry.expired(); });
    for (const std::weak_ptr<GpuTexture>& entry : m_textureCache) {
        std::shared_ptr<GpuTexture> texture = entry.lock();
        if (texture && texture->source == image && texture->colour == colour) {
            return texture;
        }
    }
    const TextureData data = textureFromImage(*image, colour);
    auto texture = std::make_shared<GpuTexture>();
    texture->source = image;
    texture->colour = colour;
    const std::vector<std::span<const std::byte>> levels = spansOf(data.levels);
    texture->image = uploadedImage(m_device, vulkanFormat(data.format), static_cast<uint32_t>(data.width),
                                   static_cast<uint32_t>(data.height), texelBytes(data.format), levels);
    if (!texture->image) {
        error = "not enough GPU memory for a " + std::to_string(data.width) + " x " +
                std::to_string(data.height) + " material texture";
        return nullptr;
    }
    m_textureCache.push_back(texture);
    return texture;
}

std::unique_ptr<PbrPass::GpuMaterial>
PbrPass::buildMaterial(const std::shared_ptr<const MaterialBinding>& binding, std::string& error) {
    static const MaterialBinding kDefault;
    const MaterialBinding& source = binding ? *binding : kDefault;
    const Material fallback = defaultMaterial();
    auto gpuMaterial = std::make_unique<GpuMaterial>();
    gpuMaterial->device = &m_device;
    gpuMaterial->source = binding;
    MaterialUniforms& u = gpuMaterial->uniforms;
    std::fill(std::begin(u.tiles), std::end(u.tiles), -1);
    for (std::size_t c = 0; c < kMaterialChannelCount; ++c) {
        const auto channel = static_cast<MaterialChannel>(c);
        // A channel switched off shows what the default material has there, untextured.
        const MaterialChannelSlot& slot =
            source.material.channels[c].enabled ? source.material.channels[c] : fallback.channels[c];
        setVec(u.channelValue[c], slot.value, 1.0f);
        if (!source.material.channels[c].enabled || !texturesSupported()) {
            continue;
        }
        for (const MaterialTextureTile& tile : source.textures[c]) {
            const int index = tile.tile - kFirstShownTile;
            const bool hasTexels = tile.live || (tile.image && !tile.image->empty());
            if (!hasTexels || index < 0 || index >= kShownTiles) {
                spdlog::warn("Material {}: the {} texture of tile {} is not shown (tiles 1001-1100 are)",
                             source.material.name, materialChannelId(channel), tile.tile);
                continue;
            }
            if (gpuMaterial->textures.size() >= m_maxTextures) {
                spdlog::warn("Material {}: more than {} textures; tile {} of {} is not shown",
                             source.material.name, m_maxTextures, tile.tile, materialChannelId(channel));
                continue;
            }
            std::shared_ptr<const gpu::Image> texture;
            if (tile.live) {
                texture = m_live.image(tile.live, error);
            } else if (std::shared_ptr<GpuTexture> fromFile =
                           textureFor(tile.image, isColourChannel(channel), error)) {
                texture = std::shared_ptr<const gpu::Image>(fromFile, &fromFile->image);
            }
            if (!texture) {
                spdlog::error("Material {}: {}", source.material.name, error);
                continue;
            }
            u.tiles[c * kShownTiles + static_cast<std::size_t>(index)] =
                static_cast<int32_t>(gpuMaterial->textures.size());
            u.channelInfo[c][0] = 1;
            gpuMaterial->textures.push_back(std::move(texture));
        }
    }
    const Material& m = source.material;
    u.amounts[0] = m.channel(MaterialChannel::Bump).amount;
    u.amounts[1] = m.channel(MaterialChannel::Normal).amount;
    u.amounts[2] =
        m.channel(MaterialChannel::Emissive).enabled ? m.channel(MaterialChannel::Emissive).amount : 0.0f;
    u.amounts[3] = m.normalFlipGreen ? 1.0f : 0.0f;

    const gpu::DeviceFunctions& vk = m_device.vk();
    gpuMaterial->buffer = m_device.createBuffer(
        sizeof(MaterialUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        gpu::MemoryUsage::GpuOnly);
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
                                          {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
                                          {VK_DESCRIPTOR_TYPE_SAMPLER, 1},
                                          {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, m_maxTextures}};
    VkDescriptorPoolCreateInfo poolInfo = {};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(std::size(sizes));
    poolInfo.pPoolSizes = sizes;
    VkDescriptorSetAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &m_setLayout;
    if (!gpuMaterial->buffer ||
        vk.vkCreateDescriptorPool(m_device.handle(), &poolInfo, nullptr, &gpuMaterial->pool) != VK_SUCCESS) {
        error = "could not create a material's GPU resources";
        return nullptr;
    }
    allocInfo.descriptorPool = gpuMaterial->pool;
    if (vk.vkAllocateDescriptorSets(m_device.handle(), &allocInfo, &gpuMaterial->set) != VK_SUCCESS) {
        error = "could not allocate a material's descriptor set";
        return nullptr;
    }
    writeSet(*gpuMaterial);
    return gpuMaterial;
}

void PbrPass::writeSet(const GpuMaterial& material) const {
    const VkDescriptorBufferInfo lighting{m_lightingBuffer.handle(), 0, sizeof(LightingUniforms)};
    const VkDescriptorBufferInfo uniforms{material.buffer.handle(), 0, sizeof(MaterialUniforms)};
    const VkDescriptorImageInfo environment{m_environmentSampler, m_environment.view(),
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo lut{m_lutSampler, m_brdfLut.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo sampler{m_textureSampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
    std::vector<VkDescriptorImageInfo> textures(
        m_maxTextures, {VK_NULL_HANDLE, m_white.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    for (std::size_t i = 0; i < material.textures.size(); ++i) {
        textures[i].imageView = material.textures[i]->view();
    }
    const auto write = [&material](uint32_t binding, VkDescriptorType type, uint32_t count) {
        VkWriteDescriptorSet w = {};
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = material.set;
        w.dstBinding = binding;
        w.descriptorCount = count;
        w.descriptorType = type;
        return w;
    };
    VkWriteDescriptorSet writes[6] = {write(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1),
                                      write(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1),
                                      write(2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1),
                                      write(3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1),
                                      write(4, VK_DESCRIPTOR_TYPE_SAMPLER, 1),
                                      write(5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, m_maxTextures)};
    writes[0].pBufferInfo = &lighting;
    writes[1].pImageInfo = &environment;
    writes[2].pImageInfo = &lut;
    writes[3].pBufferInfo = &uniforms;
    writes[4].pImageInfo = &sampler;
    writes[5].pImageInfo = textures.data();
    m_device.vk().vkUpdateDescriptorSets(m_device.handle(), 6, writes, 0, nullptr);
}

bool PbrPass::setEnvironment(const std::shared_ptr<const EnvironmentMaps>& maps, std::string& error) {
    if (maps == m_environmentSource) {
        return true;
    }
    m_device.waitIdle(); // frames in flight may still sample the old maps
    gpu::Image image;
    if (maps && !maps->specularLevels.empty()) {
        std::vector<std::span<const std::byte>> levels;
        for (const std::vector<uint16_t>& level : maps->specularLevels) {
            levels.push_back(bytesOf(level));
        }
        image = uploadedImage(m_device, VK_FORMAT_R16G16B16A16_SFLOAT, static_cast<uint32_t>(maps->width),
                              static_cast<uint32_t>(maps->height), 8, levels);
        if (!image) {
            error = "not enough GPU memory for the environment";
            m_environmentSource = maps; // not tried again every frame; the old maps stay
            return false;
        }
        m_environmentLastLevel = static_cast<float>(maps->specularLevels.size() - 1);
        m_irradiance = maps->irradiance;
    } else {
        const std::vector<uint16_t> black = {0, 0, 0, floatToHalf(1.0f)};
        const std::span<const std::byte> blackLevel[] = {bytesOf(black)};
        image = uploadedImage(m_device, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1, 8, blackLevel);
        m_environmentLastLevel = 0.0f;
        m_irradiance = {};
    }
    m_environment = std::move(image);
    m_environmentSource = maps;
    writeSet(*m_defaultMaterial);
    for (const std::unique_ptr<GpuMaterial>& material : m_materials) {
        if (material) {
            writeSet(*material);
        }
    }
    return true;
}

bool PbrPass::setMaterials(std::span<const std::shared_ptr<const MaterialBinding>> materials,
                           std::string& error) {
    bool changed = materials.size() != m_bindings.size();
    for (std::size_t i = 0; !changed && i < materials.size(); ++i) {
        changed = materials[i] != m_bindings[i];
    }
    if (!changed) {
        return true;
    }
    m_device.waitIdle(); // frames in flight may still use the old sets and textures
    std::vector<std::unique_ptr<GpuMaterial>> built(materials.size());
    bool ok = true;
    for (std::size_t i = 0; i < materials.size(); ++i) {
        if (!materials[i]) {
            continue; // the default material
        }
        if (i < m_bindings.size() && m_bindings[i] == materials[i] && m_materials[i]) {
            built[i] = std::move(m_materials[i]);
            continue;
        }
        built[i] = buildMaterial(materials[i], error);
        ok = ok && built[i] != nullptr;
    }
    m_materials = std::move(built);
    m_bindings.assign(materials.begin(), materials.end());
    m_live.collect(); // the GPU idles: a paint texture no material holds and paint let go of
    return ok;
}

const PbrPass::GpuMaterial& PbrPass::materialOf(std::size_t mesh) const {
    return mesh < m_materials.size() && m_materials[mesh] ? *m_materials[mesh] : *m_defaultMaterial;
}

void PbrPass::recordUpdates(VkCommandBuffer commands, const Camera& camera, const LightRig& lights) const {
    LightingUniforms lighting{};
    const Vec3 right = camera.right();
    const Vec3 up = camera.up();
    const Vec3 back = -camera.forward();
    for (std::size_t i = 0; i < kRigLightCount; ++i) {
        const DirectionalLight& light = lights.lights[i];
        const Vec3 d = lightDirection(light);
        const Vec3 world = lights.followCamera ? normalize(right * d.x + up * d.y + back * d.z) : d;
        setVec(lighting.lightDirection[i], world, light.enabled ? 1.0f : 0.0f);
        setVec(lighting.lightRadiance[i], light.colour * light.intensity, 0.0f);
    }
    for (std::size_t i = 0; i < 9; ++i) {
        setVec(lighting.sh[i], m_irradiance[i], 0.0f);
    }
    const float rotation = lights.environmentRotationDegrees * std::numbers::pi_v<float> / 180.0f;
    lighting.environment[0] = std::cos(rotation);
    lighting.environment[1] = std::sin(rotation);
    lighting.environment[2] = m_environmentSource ? lights.environmentIntensity : 0.0f;
    lighting.environment[3] = m_environmentLastLevel;
    lighting.exposure[0] = std::exp2(lights.exposure);
    lighting.exposure[1] = lights.toneMapping ? 1.0f : 0.0f;
    const Mat4 view = camera.viewMatrix();
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            lighting.viewRows[row][column] = view.at(row, column);
        }
    }

    const gpu::DeviceFunctions& vk = m_device.vk();
    const VkPipelineStageFlags2 shaders =
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    // Earlier frames' reads first (write after read: an execution dependency), then the
    // writes made visible to this frame's shaders.
    gpu::memoryBarrier(vk, commands, shaders, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                       VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vk.vkCmdUpdateBuffer(commands, m_lightingBuffer.handle(), 0, sizeof(lighting), &lighting);
    vk.vkCmdUpdateBuffer(commands, m_defaultMaterial->buffer.handle(), 0, sizeof(MaterialUniforms),
                         &m_defaultMaterial->uniforms);
    for (const std::unique_ptr<GpuMaterial>& material : m_materials) {
        if (material) {
            vk.vkCmdUpdateBuffer(commands, material->buffer.handle(), 0, sizeof(MaterialUniforms),
                                 &material->uniforms);
        }
    }
    gpu::memoryBarrier(vk, commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                       shaders, VK_ACCESS_2_UNIFORM_READ_BIT);
}

void PbrPass::recordMeshes(VkCommandBuffer commands, std::span<const std::unique_ptr<GpuMesh>> meshes,
                           const std::vector<bool>& visible, const Camera& camera, float aspect,
                           float freezeOpacity, float freezeStripePixels, bool normals) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    PbrPush push{camera.viewProjection(aspect), {}, {}, {}};
    const bool perspective = camera.projection == ProjectionMode::Perspective;
    setVec(push.eye, camera.eye(), perspective ? 1.0f : 0.0f);
    setVec(push.towardViewer, -camera.forward(), 0.0f);
    push.freezeOverlay[0] = std::clamp(freezeOpacity, 0.0f, 1.0f);
    push.freezeOverlay[1] = freezeStripePixels;

    const gpu::Pipeline* bound = nullptr;
    for (std::size_t i = 0; i < meshes.size(); ++i) {
        if (i < visible.size() && !visible[i]) {
            continue;
        }
        const GpuMesh& mesh = *meshes[i];
        const bool textured = mesh.hasUvs() && m_uvPipeline;
        const gpu::Pipeline* pipeline = textured ? (normals ? &m_uvNormalsPipeline : &m_uvPipeline)
                                                 : (normals ? &m_plainNormalsPipeline : &m_plainPipeline);
        if (pipeline != bound) {
            vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->handle());
            vk.vkCmdPushConstants(commands, pipeline->layout(),
                                  VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push),
                                  &push);
            bound = pipeline;
        }
        const VkDescriptorSet set = materialOf(i).set;
        vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->layout(), 0, 1, &set,
                                   0, nullptr);
        const VkBuffer streams[] = {mesh.positions.handle(), mesh.normals.handle(), mesh.freeze.handle(),
                                    mesh.uvs.handle(), mesh.tangents.handle()};
        const VkDeviceSize offsets[] = {0, 0, 0, 0, 0};
        vk.vkCmdBindVertexBuffers(commands, 0, textured ? 5 : 3, streams, offsets);
        vk.vkCmdBindIndexBuffer(commands, mesh.triangles.handle(), 0, VK_INDEX_TYPE_UINT32);
        vk.vkCmdDrawIndexed(commands, mesh.triangleIndexCount, 1, 0, 0, 0);
    }
}

} // namespace cumadh::render
