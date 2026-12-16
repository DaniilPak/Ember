#pragma once

#include "RenderGraph/RenderGraph.h"
#include "Renderer/RenderScene.h"

#include <map>

namespace ember {

// Draws a RenderScene with a deferred pipeline, expressed as a frame graph.
//
//   r.TracedLighting 1 (default):  BasePass -> TracedLighting -> Denoise -> Bloom -> Tonemap -> SmoothEdges
//       Shadows, bounced light and reflections come from rays traced against the scene's
//       boxes and spheres, averaged over frames.
//   r.TracedLighting 0:            ShadowDepth -> BasePass -> Lighting -> Bloom -> Tonemap -> SmoothEdges
//       Shadow map and a flat ambient term; no bounced light.
class DeferredRenderer {
public:
    explicit DeferredRenderer(rhi::Device& device);

    bool IsValid() const { return valid_; }

    void Render(rhi::CommandList& cmd, const RenderScene& scene, const ViewInfo& view, const rhi::TextureRef& output);

    const RenderGraph::Stats& LastStats() const { return stats_; }
    const std::vector<std::string>& LastPasses() const { return passes_; }

private:
    enum class OutputKind { Tonemap, Visualize, SmoothEdges };
    rhi::PipelineRef OutputPipeline(rhi::Format format, OutputKind kind);
    void EnsureHistory(uint32_t width, uint32_t height);

    rhi::Device& device_;
    RGTexturePool pool_;
    rhi::PipelineRef shadowPipeline_;
    rhi::PipelineRef basePipeline_;
    rhi::PipelineRef lightingPipeline_;
    rhi::ShaderRef fullscreenVS_;
    rhi::PipelineRef tracedPipeline_;
    rhi::PipelineRef denoisePipeline_;
    rhi::PipelineRef bloomDownPipeline_;
    rhi::PipelineRef bloomUpPipeline_;
    rhi::ShaderRef tonemapFS_;
    rhi::ShaderRef visualizeFS_;
    rhi::ShaderRef smoothEdgesFS_;
    std::map<std::pair<rhi::Format, OutputKind>, rhi::PipelineRef> outputPipelines_;

    // Traced lighting keeps last frame's result to average with. Two sets, swapped each frame.
    rhi::TextureRef historyColor_[2];
    rhi::TextureRef historyInfo_[2];
    rhi::BufferRef traceBuffers_[3]; // rotated so a frame still on the GPU keeps its copy
    Mat4 prevViewProj_;
    Vec3 prevCameraPos_;
    uint32_t frameIndex_ = 0;
    bool historyValid_ = false;
    RenderGraph::Stats stats_;
    std::vector<std::string> passes_;
    bool valid_ = false;
};

} // namespace ember
