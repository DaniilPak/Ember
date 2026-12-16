#pragma once

#include "Core/Math.h"
#include "RHI/RHI.h"

#include <functional>
#include <string>
#include <vector>

// Frame graph. A frame is described as passes that declare which textures they read and
// write; nothing touches the GPU until Execute. From the declarations the graph works out
// which passes contribute to an output (the rest are skipped), how long each texture is
// alive, and which pooled GPU texture backs it for that span.

namespace ember {

class RenderGraph;

struct RGTexture {
    uint32_t index = UINT32_MAX;
    bool IsValid() const { return index != UINT32_MAX; }
};

// GPU textures kept between frames and handed out to graph textures with a matching description.
class RGTexturePool {
public:
    rhi::TextureRef Acquire(rhi::Device& device, const rhi::TextureDesc& desc, const char* name);
    void Release(const rhi::TextureRef& texture);
    void EndFrame(); // frees textures that have gone unused for a while

    uint32_t NumCreated() const { return numCreated_; }
    size_t NumPooled() const { return entries_.size(); }

private:
    struct Entry {
        rhi::TextureRef texture;
        bool inUse = false;
        uint32_t lastUsedFrame = 0;
    };
    std::vector<Entry> entries_;
    uint32_t frame_ = 0;
    uint32_t numCreated_ = 0;
};

class RGPassBuilder {
public:
    void Read(RGTexture texture);
    void WriteColor(uint32_t slot, RGTexture texture, rhi::LoadOp load = rhi::LoadOp::Clear, const Vec4& clear = Vec4());
    void WriteDepth(RGTexture texture, rhi::LoadOp load = rhi::LoadOp::Clear, float clearDepth = 1.0f);
    // Keeps the pass even when nothing downstream uses what it writes.
    void NeverCull();

private:
    friend class RenderGraph;
    RGPassBuilder(RenderGraph& graph, uint32_t pass) : graph_(graph), pass_(pass) {}
    RenderGraph& graph_;
    uint32_t pass_;
};

class RGPassContext {
public:
    rhi::CommandList& cmd;
    // The GPU texture behind a graph texture this pass declared.
    rhi::Texture* Texture(RGTexture texture) const;

private:
    friend class RenderGraph;
    RGPassContext(rhi::CommandList& c, const RenderGraph& g) : cmd(c), graph_(g) {}
    const RenderGraph& graph_;
};

class RenderGraph {
public:
    struct Stats {
        uint32_t passes = 0;
        uint32_t culledPasses = 0;
        uint32_t graphTextures = 0;    // textures created through the graph and used
        uint32_t physicalTextures = 0; // distinct GPU textures that backed them
    };

    RenderGraph(rhi::Device& device, RGTexturePool& pool) : device_(device), pool_(pool) {}

    // A texture that lives only inside this frame's graph.
    RGTexture CreateTexture(const rhi::TextureDesc& desc, const char* name);
    // A texture owned outside the graph. Writing to one is what makes a pass count as output.
    RGTexture ImportTexture(const rhi::TextureRef& texture, const char* name);

    // setup(RGPassBuilder&) runs immediately and declares accesses.
    // execute(RGPassContext&) runs during Execute if the pass survives culling. If the pass
    // declared attachments, the graph has already begun the render pass.
    template <typename SetupFn, typename ExecuteFn>
    void AddPass(const char* name, SetupFn&& setup, ExecuteFn&& execute)
    {
        uint32_t index = BeginPass(name);
        RGPassBuilder builder(*this, index);
        setup(builder);
        EndPass(index, std::function<void(RGPassContext&)>(std::forward<ExecuteFn>(execute)));
    }

    void Compile();
    void Execute(rhi::CommandList& cmd);

    const Stats& GetStats() const { return stats_; }
    const std::vector<std::string>& ExecutedPasses() const { return executed_; }

private:
    friend class RGPassBuilder;
    friend class RGPassContext;

    struct ColorWrite {
        uint32_t texture = UINT32_MAX;
        rhi::LoadOp load = rhi::LoadOp::Clear;
        Vec4 clear;
    };
    struct DepthWrite {
        uint32_t texture = UINT32_MAX;
        rhi::LoadOp load = rhi::LoadOp::Clear;
        float clearDepth = 1.0f;
    };
    struct Pass {
        std::string name;
        std::vector<uint32_t> reads;
        ColorWrite colors[rhi::kMaxColorTargets];
        uint32_t colorCount = 0;
        DepthWrite depth;
        std::vector<uint32_t> producers; // passes whose output this pass consumes
        std::function<void(RGPassContext&)> execute;
        bool neverCull = false;
        bool culled = true;
    };
    struct Resource {
        rhi::TextureDesc desc;
        std::string name;
        rhi::TextureRef physical; // set up front for imported textures, during Execute otherwise
        bool imported = false;
        uint32_t lastWriter = UINT32_MAX; // most recent pass that wrote it, while building
        uint32_t firstUse = UINT32_MAX;   // among surviving passes
        uint32_t lastUse = 0;
    };

    uint32_t BeginPass(const char* name);
    void EndPass(uint32_t index, std::function<void(RGPassContext&)> execute);
    void AddProducer(Pass& pass, uint32_t producer);
    void TouchLifetime(uint32_t texture, uint32_t pass);

    rhi::Device& device_;
    RGTexturePool& pool_;
    std::vector<Pass> passes_;
    std::vector<Resource> resources_;
    std::vector<std::string> executed_;
    Stats stats_;
    bool compiled_ = false;
};

} // namespace ember
