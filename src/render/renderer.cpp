#include "render/renderer.h"

#include "core/math/mat4.h"
#include "core/mesh/mesh.h"
#include "core/scene/camera.h"
#include "gpu/barrier.h"
#include "gpu/device.h"
#include "render/matcap.h"
#include "render/shader_code.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace cumadh::render {
namespace {

// Push constants, laid out exactly as the shaders declare them (shaders/*.vert).
struct MeshPush {
    Mat4 viewProjection;
    float viewRows[3][4];   // the view matrix's rotation, by rows
    float freezeOverlay[4]; // opacity (0: hidden), stripe period in framebuffer pixels, flat (1), unused
};
struct WireframePush {
    Mat4 viewProjection;
    float color[4];
};
struct GridPush {
    Mat4 viewProjection;
    float params[4]; // minor spacing, half size, grid on, ground on
};
struct CursorPush {
    float ring[4];     // centre x, y, radius, half width (framebuffer pixels)
    float viewport[4]; // width, height, unused, unused
    float color[4];    // sRGB-encoded, alpha
};
// 128 bytes is the most push-constant space every Vulkan device guarantees.
static_assert(sizeof(MeshPush) == 128 && sizeof(WireframePush) == 80 && sizeof(GridPush) == 80 &&
              sizeof(CursorPush) == 48);

constexpr uint32_t kMatcapSize = 256;
constexpr VkSampleCountFlagBits kWantedSamples = VK_SAMPLE_COUNT_4_BIT;
// Wireframe lines: near-black, mostly opaque, sRGB-encoded.
constexpr float kWireframeColor[4] = {0.08f, 0.09f, 0.11f, 0.75f};
// Guide curves: a saturated orange (sRGB-encoded), opaque: apart from the grey matcap, the
// slate background and the wireframe at more than 3:1 against the matcap's mid greys.
constexpr float kGuideColor[4] = {1.0f, 0.55f, 0.0f, 1.0f};
// The brush cursor: a light ring on a dark one (sRGB-encoded), half widths in logical
// pixels. The light ring against the background and the dark one against the matcap's
// lightest grey both exceed the 3:1 a UI component needs.
constexpr std::array<float, 4> kCursorOuterColor = {0.0f, 0.0f, 0.0f, 0.85f};
constexpr std::array<float, 4> kCursorInnerColor = {1.0f, 1.0f, 1.0f, 1.0f};
constexpr float kCursorOuterHalfWidth = 1.75f;
constexpr float kCursorInnerHalfWidth = 0.75f;
constexpr uint32_t kCursorSegments = 96; // as brush_cursor.vert

bool isSrgb(VkFormat format) {
    return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB ||
           format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
}

float srgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

} // namespace

std::unique_ptr<Renderer> Renderer::create(gpu::Device& device, VkFormat targetFormat, std::string& error) {
    std::unique_ptr<Renderer> renderer(new Renderer(device));
    renderer->m_targetFormat = targetFormat;
    renderer->m_targetIsSrgb = isSrgb(targetFormat);
    renderer->m_depthFormat = device.depthFormat();
    renderer->m_samples = device.sampleCountUpTo(kWantedSamples);
    if (!renderer->createMatcap(error) || !renderer->createPipelines(error)) {
        return nullptr;
    }
    spdlog::info("Renderer: target format {}, depth format {}, {}x multisampling",
                 static_cast<int>(targetFormat), static_cast<int>(renderer->m_depthFormat),
                 static_cast<int>(renderer->m_samples));
    return renderer;
}

Renderer::~Renderer() {
    m_device.waitIdle();
    const gpu::DeviceFunctions& vk = m_device.vk();
    if (m_descriptorPool != VK_NULL_HANDLE) {
        vk.vkDestroyDescriptorPool(m_device.handle(), m_descriptorPool, nullptr); // frees m_matcapSets
    }
    if (m_setLayout != VK_NULL_HANDLE) {
        vk.vkDestroyDescriptorSetLayout(m_device.handle(), m_setLayout, nullptr);
    }
    if (m_sampler != VK_NULL_HANDLE) {
        vk.vkDestroySampler(m_device.handle(), m_sampler, nullptr);
    }
}

bool Renderer::createMatcap(std::string& error) {
    // MUDBOX_PARITY §10 "Matcap (with library)": every style on the GPU, 1 MiB in all.
    for (std::size_t i = 0; i < kMatcapStyles.size(); ++i) {
        const MatcapImage matcap = generateMatcap(kMatcapStyles[i], kMatcapSize);
        gpu::ImageDesc desc;
        desc.format =
            VK_FORMAT_R8G8B8A8_UNORM; // holds sRGB-encoded bytes; the shader treats them as display colours
        desc.extent = {matcap.size, matcap.size};
        desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        m_matcaps[i] = m_device.createImage(desc);
        if (!m_matcaps[i] || !m_device.uploadImage(m_matcaps[i], std::as_bytes(std::span(matcap.rgba)))) {
            error = "could not upload the matcap images";
            return false;
        }
    }

    const gpu::DeviceFunctions& vk = m_device.vk();
    VkSamplerCreateInfo samplerInfo = {};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

    // One descriptor set per matcap: binding 0 = the matcap, sampled in the fragment shader.
    VkDescriptorSetLayoutBinding binding = {};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo = {};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;

    const auto count = static_cast<uint32_t>(kMatcapStyles.size());
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count};
    VkDescriptorPoolCreateInfo poolInfo = {};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = count;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;

    if (vk.vkCreateSampler(m_device.handle(), &samplerInfo, nullptr, &m_sampler) != VK_SUCCESS ||
        vk.vkCreateDescriptorSetLayout(m_device.handle(), &layoutInfo, nullptr, &m_setLayout) != VK_SUCCESS ||
        vk.vkCreateDescriptorPool(m_device.handle(), &poolInfo, nullptr, &m_descriptorPool) != VK_SUCCESS) {
        error = "could not create the matcap sampler or descriptors";
        return false;
    }

    std::array<VkDescriptorSetLayout, kMatcapStyles.size()> layouts;
    layouts.fill(m_setLayout);
    VkDescriptorSetAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = m_descriptorPool;
    allocInfo.descriptorSetCount = count;
    allocInfo.pSetLayouts = layouts.data();
    if (vk.vkAllocateDescriptorSets(m_device.handle(), &allocInfo, m_matcapSets.data()) != VK_SUCCESS) {
        error = "could not allocate the matcap descriptor sets";
        return false;
    }
    for (std::size_t i = 0; i < kMatcapStyles.size(); ++i) {
        const VkDescriptorImageInfo imageInfo{m_sampler, m_matcaps[i].view(),
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write = {};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = m_matcapSets[i];
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &imageInfo;
        vk.vkUpdateDescriptorSets(m_device.handle(), 1, &write, 0, nullptr);
    }
    return true;
}

bool Renderer::createPipelines(std::string& error) {
    const std::vector<uint32_t> srgbConstant = {m_targetIsSrgb ? 1u : 0u};
    // A filtered frame's first scope draws the grid and the surfaces with a second colour
    // attachment, the normals (ADR-035): pipelines must match the scope's attachments, so
    // each of those has a variant for it.
    const VkFormat normalFormat = ViewportFiltersPass::normalFormat(m_device, m_depthFormat);
    const gpu::VertexStream vec3Stream{sizeof(Vec3), VK_FORMAT_R32G32B32_SFLOAT};

    gpu::GraphicsPipelineDesc mesh;
    mesh.vertexShader = shaders::meshVert();
    mesh.fragmentShader = shaders::meshFrag();
    mesh.fragmentConstants = srgbConstant;
    const gpu::VertexStream floatStream{sizeof(float), VK_FORMAT_R32_SFLOAT};
    mesh.vertexStreams = {vec3Stream, vec3Stream, floatStream}; // positions, normals, freeze
    // Push the surface slightly away from the camera so the wireframe drawn on top of
    // it wins the depth test (reversed depth: negative bias = farther).
    mesh.depthBiasConstant = -1.0f;
    mesh.depthBiasSlope = -1.0f;
    mesh.colorFormat = m_targetFormat;
    mesh.depthFormat = m_depthFormat;
    mesh.samples = m_samples;
    mesh.descriptorSetLayout = m_setLayout;
    mesh.pushConstantBytes = sizeof(MeshPush);
    m_meshPipeline = gpu::createGraphicsPipeline(m_device, mesh, error);
    if (m_meshPipeline && normalFormat != VK_FORMAT_UNDEFINED) {
        mesh.fragmentShader = shaders::meshNormalsFrag();
        mesh.secondColorFormat = normalFormat;
        m_meshNormalsPipeline = gpu::createGraphicsPipeline(m_device, mesh, error);
        if (!m_meshNormalsPipeline) {
            return false;
        }
    }

    gpu::GraphicsPipelineDesc wireframe;
    wireframe.vertexShader = shaders::wireframeVert();
    wireframe.fragmentShader = shaders::wireframeFrag();
    wireframe.fragmentConstants = srgbConstant;
    wireframe.vertexStreams = {vec3Stream};
    wireframe.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    wireframe.depthWrite = false;
    wireframe.alphaBlend = true;
    wireframe.colorFormat = m_targetFormat;
    wireframe.depthFormat = m_depthFormat;
    wireframe.samples = m_samples;
    wireframe.pushConstantBytes = sizeof(WireframePush);
    if (m_meshPipeline) {
        m_wireframePipeline = gpu::createGraphicsPipeline(m_device, wireframe, error);
    }

    gpu::GraphicsPipelineDesc grid;
    grid.vertexShader = shaders::gridVert();
    grid.fragmentShader = shaders::gridFrag();
    grid.fragmentConstants = srgbConstant;
    grid.depthWrite = false; // a backdrop drawn before the meshes, which then cover it
    grid.alphaBlend = true;
    grid.colorFormat = m_targetFormat;
    grid.depthFormat = m_depthFormat;
    grid.samples = m_samples;
    grid.pushConstantBytes = sizeof(GridPush);
    if (m_wireframePipeline) {
        m_gridPipeline = gpu::createGraphicsPipeline(m_device, grid, error);
    }
    if (m_gridPipeline && normalFormat != VK_FORMAT_UNDEFINED) {
        grid.fragmentShader = shaders::gridNormalsFrag();
        grid.secondColorFormat = normalFormat;
        m_gridNormalsPipeline = gpu::createGraphicsPipeline(m_device, grid, error);
        if (!m_gridNormalsPipeline) {
            return false;
        }
    }

    gpu::GraphicsPipelineDesc cursor;
    cursor.vertexShader = shaders::brushCursorVert();
    cursor.fragmentShader = shaders::brushCursorFrag();
    cursor.fragmentConstants = srgbConstant;
    cursor.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    cursor.depthTest = false; // over everything
    cursor.depthWrite = false;
    cursor.alphaBlend = true;
    cursor.colorFormat = m_targetFormat;
    cursor.depthFormat = m_depthFormat;
    cursor.samples = m_samples;
    cursor.pushConstantBytes = sizeof(CursorPush);
    if (m_gridPipeline) {
        m_cursorPipeline = gpu::createGraphicsPipeline(m_device, cursor, error);
    }
    if (m_cursorPipeline) {
        m_stencil = StencilOverlayPass::create(m_device, m_targetFormat, m_targetIsSrgb, m_depthFormat,
                                               m_samples, error);
    }
    if (m_stencil) {
        m_pbr = PbrPass::create(m_device, m_targetFormat, m_targetIsSrgb, m_depthFormat, m_samples,
                                normalFormat, error);
    }
    if (m_pbr) {
        m_filters = ViewportFiltersPass::create(m_device, m_targetFormat, m_depthFormat, m_samples, error);
    }
    return m_filters != nullptr;
}

bool Renderer::resize(VkExtent2D extent) {
    releaseTargets();
    m_extent = extent;
    m_filtersFailed = false; // a new size may fit where the old one did not
    // A filtered frame stores the multisampled colour and depth at the end of its first
    // scope and loads them in the second (ADR-035), so where the filters can run they are
    // not transient: on a tiler (MoltenVK) transient may mean memoryless, with nothing kept.
    const VkImageUsageFlags transient = m_filters->supported()
                                            ? VkImageUsageFlags{0}
                                            : VkImageUsageFlags{VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT};
    if (m_samples != VK_SAMPLE_COUNT_1_BIT) {
        gpu::ImageDesc color;
        color.format = m_targetFormat;
        color.extent = extent;
        color.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | transient;
        color.samples = m_samples;
        m_colorTarget = m_device.createImage(color);
    }
    gpu::ImageDesc depth;
    depth.format = m_depthFormat;
    depth.extent = extent;
    // Single-sampled, the viewport filters read this depth itself (ADR-035), so it is
    // sampleable; multisampled, they read a resolved copy of their own.
    depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                  (m_samples == VK_SAMPLE_COUNT_1_BIT ? VK_IMAGE_USAGE_SAMPLED_BIT : transient);
    depth.samples = m_samples;
    depth.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    m_depthTarget = m_device.createImage(depth);
    return static_cast<bool>(m_depthTarget) && (m_samples == VK_SAMPLE_COUNT_1_BIT || m_colorTarget);
}

bool Renderer::setStencilImage(const std::shared_ptr<const OverlayImage>& image, std::string& error) {
    return m_stencil->setImage(image, error);
}

bool Renderer::setGuideLines(const std::shared_ptr<const std::vector<Vec3>>& lines, std::string& error) {
    if (lines == m_guideLines) {
        return true;
    }
    m_device.waitIdle(); // frames in flight may still read the old lines
    m_guideBuffer = gpu::Buffer{};
    m_guideVertices = 0;
    m_guideLines = lines;
    if (!lines || lines->size() < 2) {
        return true;
    }
    const VkDeviceSize bytes = lines->size() * sizeof(Vec3);
    m_guideBuffer = m_device.createBuffer(bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, gpu::MemoryUsage::Upload);
    if (!m_guideBuffer) {
        error = "no memory for the guide curves' lines";
        return false;
    }
    std::memcpy(m_guideBuffer.mapped(), lines->data(), static_cast<std::size_t>(bytes));
    m_guideBuffer.flush();
    m_guideVertices = static_cast<uint32_t>(lines->size() / 2 * 2);
    return true;
}

bool Renderer::setEnvironment(const std::shared_ptr<const EnvironmentMaps>& maps, std::string& error) {
    return m_pbr->setEnvironment(maps, error);
}

bool Renderer::setMaterials(std::span<const std::shared_ptr<const MaterialBinding>> materials,
                            std::string& error) {
    return m_pbr->setMaterials(materials, error);
}

bool Renderer::prepareFilters(const DisplayOptions& options, std::string& error) {
    if (!options.filters.any()) {
        if (m_filters->ready()) {
            // Turned off: the images go at once, between frames, once the GPU is done with
            // them, so a frame without filters never has them allocated.
            m_device.waitIdle();
            m_filters->release();
        }
        return true;
    }
    if (m_meshes.empty() || !m_depthTarget || !m_filters->supported() || m_filtersFailed) {
        // Nothing to filter, a device without them (logged once at start), or images that
        // could not be had at this size (reported once; tried again after the next resize).
        return true;
    }
    if (!m_filters->prepare(m_extent, m_samples == VK_SAMPLE_COUNT_1_BIT ? &m_depthTarget : nullptr, error)) {
        m_filtersFailed = true;
        return false;
    }
    return true;
}

void Renderer::releaseTargets() {
    m_device.waitIdle();
    m_filters->release();
    m_colorTarget = gpu::Image{};
    m_depthTarget = gpu::Image{};
    m_extent = {};
}

bool Renderer::setMeshes(std::span<const MeshSource> meshes, std::string& error,
                         const std::function<bool()>& stop) {
    clearMeshes(); // before uploading, so old and new never need GPU memory together
    std::vector<std::unique_ptr<GpuMesh>> uploaded;
    uploaded.reserve(meshes.size());
    for (const MeshSource& mesh : meshes) {
        if (stop && stop()) {
            error = "stopped";
            return false; // `uploaded` frees what was done
        }
        auto gpuMesh = std::make_unique<GpuMesh>();
        if (!gpuMesh->upload(m_device, *mesh.mesh, mesh.order, error)) {
            return false; // `uploaded` frees what did fit
        }
        uploaded.push_back(std::move(gpuMesh));
    }
    m_meshes = std::move(uploaded);
    return true;
}

bool Renderer::replaceMesh(std::size_t index, const MeshSource& mesh, std::string& error) {
    if (index >= m_meshes.size()) {
        error = "there is no such object to display";
        return false;
    }
    auto gpuMesh = std::make_unique<GpuMesh>();
    if (!gpuMesh->upload(m_device, *mesh.mesh, mesh.order, error)) {
        return false;
    }
    m_device.waitIdle(); // frames in flight may still read the old buffers
    m_meshes[index] = std::move(gpuMesh);
    return true;
}

bool Renderer::vertexPatchWrites(std::size_t index, const VertexPatch& patch,
                                 std::vector<gpu::BufferWrite>& writes,
                                 std::deque<ExtraPatch>& extras) const {
    return index < m_meshes.size() && m_meshes[index]->patchWrites(patch, writes, extras);
}

void Renderer::clearMeshes() {
    if (!m_meshes.empty()) {
        m_device.waitIdle(); // frames in flight may still read the old buffers
        m_meshes.clear();
    }
}

Aabb Renderer::sceneBounds() const {
    Aabb bounds;
    for (const std::unique_ptr<GpuMesh>& mesh : m_meshes) {
        if (!mesh->bounds.empty()) {
            bounds.extend(mesh->bounds.min);
            bounds.extend(mesh->bounds.max);
        }
    }
    if (bounds.empty()) {
        bounds.extend({-1.0f, -1.0f, -1.0f});
        bounds.extend({1.0f, 1.0f, 1.0f});
    }
    return bounds;
}

void Renderer::record(VkCommandBuffer commands, const FrameTarget& target, const Camera& camera,
                      const DisplayOptions& options, const std::vector<bool>& visible,
                      const BrushCursor& cursor, const StencilOverlay& stencil) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const bool multisampled = m_samples != VK_SAMPLE_COUNT_1_BIT;
    // The viewport filters split the frame into two rendering scopes (ADR-035); without
    // them it is one scope, recorded exactly as before they existed.
    const bool filtered = options.filters.any() && !m_meshes.empty() && m_filters->ready();

    // Start of frame: every attachment's old contents are discarded (UNDEFINED). The
    // source stages also make this frame wait for the previous frame's writes to the
    // shared colour and depth targets (and, once the filters have run, their reads).
    const VkAccessFlags2 colorWrite = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    const VkPipelineStageFlags2 colorStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkPipelineStageFlags2 depthReaders = !multisampled && m_filters->ready()
                                                   ? depthStages | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                                                   : depthStages;
    if (options.shading == ShadingMode::Lit && !m_meshes.empty()) {
        m_pbr->recordUpdates(commands, camera, options.lights); // outside the rendering scope
    }
    gpu::transitionImage(vk, commands,
                         {target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, colorStage, VK_ACCESS_2_NONE, colorStage,
                          colorWrite});
    if (multisampled) {
        gpu::transitionImage(vk, commands,
                             {m_colorTarget.handle(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, colorStage, colorWrite, colorStage,
                              colorWrite});
    }
    gpu::transitionImage(
        vk, commands,
        {m_depthTarget.handle(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
         VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, depthReaders,
         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, depthStages,
         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT});
    if (filtered) {
        m_filters->recordFrameStart(commands);
    }

    beginScope(commands, target, true, !filtered, filtered && multisampled, filtered);
    const VkViewport viewport{
        0.0f, 0.0f, static_cast<float>(target.extent.width), static_cast<float>(target.extent.height),
        0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, target.extent};
    vk.vkCmdSetViewport(commands, 0, 1, &viewport);
    vk.vkCmdSetScissor(commands, 0, 1, &scissor);

    const float aspect =
        static_cast<float>(target.extent.width) / std::max(1.0f, float(target.extent.height));
    // The grid first, as a backdrop (it writes no depth): the meshes then cover it
    // wherever they are, also below y = 0.
    if (options.grid || options.groundPlane) {
        recordGrid(commands, camera, aspect, options, filtered);
    }
    if (!m_meshes.empty()) {
        recordMeshes(commands, camera, aspect, options, visible, filtered);
    }
    if (filtered) {
        // The surfaces are drawn: the filters' compute pass reads their depth, then a second
        // scope continues on the same attachments, multiplying the surfaces by its result
        // before the overlays go on top.
        vk.vkCmdEndRendering(commands);
        const float sceneRadius = sceneBounds().radius();
        m_filters->recordCompute(
            commands, multisampled ? m_filters->resolvedDepth().handle() : m_depthTarget.handle(),
            !multisampled, camera.projectionMatrix(aspect), options.filters, sceneRadius);
        gpu::memoryBarrier(vk, commands, colorStage | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                           colorWrite | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                           colorStage | depthStages,
                           VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | colorWrite |
                               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        beginScope(commands, target, false, true, false, false);
        vk.vkCmdSetViewport(commands, 0, 1, &viewport);
        vk.vkCmdSetScissor(commands, 0, 1, &scissor);
        m_filters->recordComposite(commands, options.filters, sceneRadius);
    }
    if (options.wireframe && !m_meshes.empty()) {
        recordWireframe(commands, camera, aspect, visible);
    }
    if (m_guideVertices > 0) {
        recordGuides(commands, camera, aspect);
    }
    m_stencil->record(commands, stencil); // nothing unless shown
    if (cursor.visible && cursor.radius > 0.0f) {
        recordCursor(commands, target.extent, cursor);
    }
    vk.vkCmdEndRendering(commands);

    // Hand the frame target over for presentation, or for a copy (readback).
    const bool forCopy = target.finalLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    gpu::transitionImage(vk, commands,
                         {target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          target.finalLayout, colorStage, colorWrite,
                          forCopy ? VK_PIPELINE_STAGE_2_COPY_BIT : VK_PIPELINE_STAGE_2_NONE,
                          forCopy ? VK_ACCESS_2_TRANSFER_READ_BIT : VK_ACCESS_2_NONE});
}

void Renderer::beginScope(VkCommandBuffer commands, const FrameTarget& target, bool first, bool last,
                          bool resolveDepth, bool normals) const {
    const bool multisampled = m_samples != VK_SAMPLE_COUNT_1_BIT;
    // The background, converted so the presented bytes equal kBackgroundColor.
    const auto channel = [this](uint8_t value) {
        const float c = static_cast<float>(value) / 255.0f;
        return m_targetIsSrgb ? srgbToLinear(c) : c;
    };
    VkRenderingAttachmentInfo color = {};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = first ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    color.clearValue.color = {
        {channel(kBackgroundColor.r), channel(kBackgroundColor.g), channel(kBackgroundColor.b), 1.0f}};
    if (multisampled) {
        // Render into the multisampled target; the last scope resolves (averages) it into
        // the frame target, an earlier one keeps it for the next.
        color.imageView = m_colorTarget.view();
        color.storeOp = last ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
        if (last) {
            color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            color.resolveImageView = target.view;
            color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
    } else {
        color.imageView = target.view;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkRenderingAttachmentInfo depth = {};
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = m_depthTarget.view();
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = first ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.storeOp = last ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    depth.clearValue.depthStencil = {0.0f, 0}; // reversed depth: 0 is the far plane
    if (resolveDepth) {
        // Sample 0 of each pixel, for the viewport filters (every Vulkan 1.2+ device and
        // MoltenVK offer this mode).
        depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        depth.resolveImageView = m_filters->resolvedDepth().view();
        depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    }

    // The viewport filters' normals, location 1 of the surfaces' shaders.
    const std::array<VkRenderingAttachmentInfo, 2> colors = {color, normals ? m_filters->normalAttachment()
                                                                            : VkRenderingAttachmentInfo{}};

    VkRenderingInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, target.extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = normals ? 2 : 1;
    rendering.pColorAttachments = colors.data();
    rendering.pDepthAttachment = &depth;
    m_device.vk().vkCmdBeginRendering(commands, &rendering);
}

// The surfaces: lit, or matcap and flat with the matcap pipeline.
void Renderer::recordMeshes(VkCommandBuffer commands, const Camera& camera, float aspect,
                            const DisplayOptions& options, const std::vector<bool>& visible,
                            bool normals) const {
    const float freezeOpacity = options.showFreeze ? std::clamp(options.freezeOpacity, 0.0f, 1.0f) : 0.0f;
    if (options.shading == ShadingMode::Lit) {
        m_pbr->recordMeshes(commands, m_meshes, visible, camera, aspect, freezeOpacity,
                            options.freezeStripePixels, normals);
    } else {
        recordMatcapMeshes(commands, camera, aspect, options, freezeOpacity, visible, normals);
    }
}

// One line-list draw per shown object; the pipeline and camera are bound once.
void Renderer::recordWireframe(VkCommandBuffer commands, const Camera& camera, float aspect,
                               const std::vector<bool>& visible) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const auto shown = [&visible](std::size_t index) { return index >= visible.size() || visible[index]; };
    WireframePush wirePush{camera.viewProjection(aspect), {}};
    std::copy(std::begin(kWireframeColor), std::end(kWireframeColor), wirePush.color);
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_wireframePipeline.handle());
    vk.vkCmdPushConstants(commands, m_wireframePipeline.layout(),
                          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(wirePush),
                          &wirePush);
    const VkDeviceSize offset = 0;
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        const GpuMesh& mesh = *m_meshes[i];
        if (!shown(i) || mesh.edgeIndexCount == 0) {
            continue;
        }
        const VkBuffer positions = mesh.positions.handle();
        vk.vkCmdBindVertexBuffers(commands, 0, 1, &positions, &offset);
        vk.vkCmdBindIndexBuffer(commands, mesh.edges.handle(), 0, VK_INDEX_TYPE_UINT32);
        vk.vkCmdDrawIndexed(commands, mesh.edgeIndexCount, 1, 0, 0, 0);
    }
}

// The matcap and flat surfaces: one indexed draw per shown object; the pipeline, matcap and
// camera are bound once for all of them.
void Renderer::recordMatcapMeshes(VkCommandBuffer commands, const Camera& camera, float aspect,
                                  const DisplayOptions& options, float freezeOpacity,
                                  const std::vector<bool>& visible, bool normals) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const auto shown = [&visible](std::size_t index) { return index >= visible.size() || visible[index]; };
    const VkDeviceSize offsets[] = {0, 0, 0};
    MeshPush push{camera.viewProjection(aspect), {}, {}};
    const Mat4 view = camera.viewMatrix();
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            push.viewRows[row][column] = view.at(row, column);
        }
    }
    push.freezeOverlay[0] = freezeOpacity;
    push.freezeOverlay[1] = options.freezeStripePixels;
    push.freezeOverlay[2] = options.shading == ShadingMode::Flat ? 1.0f : 0.0f;
    const auto style = static_cast<std::size_t>(options.matcap);
    const VkDescriptorSet matcap = m_matcapSets[style < m_matcapSets.size() ? style : 0];
    const gpu::Pipeline& pipeline = normals ? m_meshNormalsPipeline : m_meshPipeline;
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle());
    vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout(), 0, 1, &matcap, 0,
                               nullptr);
    vk.vkCmdPushConstants(commands, pipeline.layout(),
                          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    for (std::size_t i = 0; i < m_meshes.size(); ++i) {
        if (!shown(i)) {
            continue;
        }
        const GpuMesh& mesh = *m_meshes[i];
        const VkBuffer streams[] = {mesh.positions.handle(), mesh.normals.handle(), mesh.freeze.handle()};
        vk.vkCmdBindVertexBuffers(commands, 0, 3, streams, offsets);
        vk.vkCmdBindIndexBuffer(commands, mesh.triangles.handle(), 0, VK_INDEX_TYPE_UINT32);
        vk.vkCmdDrawIndexed(commands, mesh.triangleIndexCount, 1, 0, 0, 0);
    }
}

void Renderer::recordGrid(VkCommandBuffer commands, const Camera& camera, float aspect,
                          const DisplayOptions& options, bool normals) const {
    // Spacing follows the model's size: major lines at the power of ten nearest its
    // radius, minor lines ten per major cell. The plane reaches well past the model.
    const Aabb bounds = sceneBounds();
    const float radius = std::max(bounds.radius(), 1e-6f);
    const float major = std::pow(10.0f, std::round(std::log10(radius)));
    const float halfSize = std::max(20.0f * radius, 10.0f * major) + length(bounds.center());

    GridPush push{camera.viewProjection(aspect),
                  {major / 10.0f, halfSize, options.grid ? 1.0f : 0.0f, options.groundPlane ? 1.0f : 0.0f}};
    const gpu::DeviceFunctions& vk = m_device.vk();
    const gpu::Pipeline& pipeline = normals ? m_gridNormalsPipeline : m_gridPipeline;
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle());
    vk.vkCmdPushConstants(commands, pipeline.layout(),
                          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vk.vkCmdDraw(commands, 6, 1, 0, 0);
}

// The guide curves with the wireframe's pipeline (lines, depth tested, not written; the
// surface is pushed back by its depth bias, so lines on it win) in their own colour.
void Renderer::recordGuides(VkCommandBuffer commands, const Camera& camera, float aspect) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    WireframePush push{camera.viewProjection(aspect), {}};
    std::copy(std::begin(kGuideColor), std::end(kGuideColor), push.color);
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_wireframePipeline.handle());
    vk.vkCmdPushConstants(commands, m_wireframePipeline.layout(),
                          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    const VkDeviceSize offset = 0;
    const VkBuffer buffer = m_guideBuffer.handle();
    vk.vkCmdBindVertexBuffers(commands, 0, 1, &buffer, &offset);
    vk.vkCmdDraw(commands, m_guideVertices, 1, 0, 0);
}

void Renderer::recordCursor(VkCommandBuffer commands, VkExtent2D extent, const BrushCursor& cursor) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_cursorPipeline.handle());
    const auto draw = [&](const std::array<float, 4>& color, float halfWidth) {
        const CursorPush push{
            {cursor.x, cursor.y, cursor.radius, halfWidth * cursor.scale},
            {static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 0.0f},
            {color[0], color[1], color[2], color[3]}};
        vk.vkCmdPushConstants(commands, m_cursorPipeline.layout(),
                              VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push),
                              &push);
        vk.vkCmdDraw(commands, 2 * (kCursorSegments + 1), 1, 0, 0);
    };
    draw(kCursorOuterColor, kCursorOuterHalfWidth);
    draw(kCursorInnerColor, kCursorInnerHalfWidth);
}

} // namespace cumadh::render
