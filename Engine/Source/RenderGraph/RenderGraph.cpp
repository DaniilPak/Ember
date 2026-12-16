#include "RenderGraph/RenderGraph.h"

#include "Core/Log.h"

#include <algorithm>

namespace ember {

// ---- RGTexturePool -----------------------------------------------------------------------

rhi::TextureRef RGTexturePool::Acquire(rhi::Device& device, const rhi::TextureDesc& desc, const char* name)
{
    for (Entry& entry : entries_) {
        if (!entry.inUse && entry.texture->desc == desc) {
            entry.inUse = true;
            entry.lastUsedFrame = frame_;
            return entry.texture;
        }
    }
    Entry entry;
    entry.texture = device.CreateTexture(desc, name);
    entry.inUse = true;
    entry.lastUsedFrame = frame_;
    ++numCreated_;
    entries_.push_back(entry);
    return entry.texture;
}

void RGTexturePool::Release(const rhi::TextureRef& texture)
{
    for (Entry& entry : entries_) {
        if (entry.texture == texture) {
            entry.inUse = false;
            return;
        }
    }
}

void RGTexturePool::EndFrame()
{
    constexpr uint32_t kKeepFrames = 30;
    ++frame_;
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [this](const Entry& e) { return !e.inUse && frame_ - e.lastUsedFrame > kKeepFrames; }),
                   entries_.end());
}

// ---- RGPassBuilder / RGPassContext ----------------------------------------------------------

void RGPassBuilder::Read(RGTexture texture)
{
    EMBER_CHECK(texture.index < graph_.resources_.size());
    graph_.passes_[pass_].reads.push_back(texture.index);
}

void RGPassBuilder::WriteColor(uint32_t slot, RGTexture texture, rhi::LoadOp load, const Vec4& clear)
{
    EMBER_CHECK(slot < rhi::kMaxColorTargets && texture.index < graph_.resources_.size());
    RenderGraph::Pass& pass = graph_.passes_[pass_];
    pass.colors[slot].texture = texture.index;
    pass.colors[slot].load = load;
    pass.colors[slot].clear = clear;
    pass.colorCount = std::max(pass.colorCount, slot + 1);
}

void RGPassBuilder::WriteDepth(RGTexture texture, rhi::LoadOp load, float clearDepth)
{
    EMBER_CHECK(texture.index < graph_.resources_.size());
    RenderGraph::Pass& pass = graph_.passes_[pass_];
    pass.depth.texture = texture.index;
    pass.depth.load = load;
    pass.depth.clearDepth = clearDepth;
}

void RGPassBuilder::NeverCull()
{
    graph_.passes_[pass_].neverCull = true;
}

rhi::Texture* RGPassContext::Texture(RGTexture texture) const
{
    EMBER_CHECK(texture.index < graph_.resources_.size());
    rhi::Texture* physical = graph_.resources_[texture.index].physical.get();
    EMBER_CHECK(physical != nullptr); // only textures declared by the running pass are resolved
    return physical;
}

// ---- RenderGraph -------------------------------------------------------------------------

RGTexture RenderGraph::CreateTexture(const rhi::TextureDesc& desc, const char* name)
{
    Resource resource;
    resource.desc = desc;
    resource.name = name;
    resources_.push_back(resource);
    return RGTexture{static_cast<uint32_t>(resources_.size() - 1)};
}

RGTexture RenderGraph::ImportTexture(const rhi::TextureRef& texture, const char* name)
{
    EMBER_CHECK(texture != nullptr);
    Resource resource;
    resource.desc = texture->desc;
    resource.name = name;
    resource.physical = texture;
    resource.imported = true;
    resources_.push_back(resource);
    return RGTexture{static_cast<uint32_t>(resources_.size() - 1)};
}

uint32_t RenderGraph::BeginPass(const char* name)
{
    EMBER_CHECK(!compiled_);
    Pass pass;
    pass.name = name;
    passes_.push_back(std::move(pass));
    return static_cast<uint32_t>(passes_.size() - 1);
}

void RenderGraph::AddProducer(Pass& pass, uint32_t producer)
{
    if (producer == UINT32_MAX) return;
    if (std::find(pass.producers.begin(), pass.producers.end(), producer) == pass.producers.end()) {
        pass.producers.push_back(producer);
    }
}

void RenderGraph::EndPass(uint32_t index, std::function<void(RGPassContext&)> execute)
{
    Pass& pass = passes_[index];
    pass.execute = std::move(execute);

    // A pass depends on whichever pass last wrote each texture it reads. A write that keeps
    // the existing contents (LoadOp::Load) depends on the previous writer in the same way.
    for (uint32_t texture : pass.reads) {
        Resource& resource = resources_[texture];
        if (resource.lastWriter == UINT32_MAX && !resource.imported) {
            EMBER_WARN(RenderGraph, "pass '%s' reads '%s' before anything wrote it", pass.name.c_str(), resource.name.c_str());
        }
        AddProducer(pass, resource.lastWriter);
    }
    for (uint32_t i = 0; i < pass.colorCount; ++i) {
        if (pass.colors[i].texture == UINT32_MAX) continue;
        if (pass.colors[i].load == rhi::LoadOp::Load) AddProducer(pass, resources_[pass.colors[i].texture].lastWriter);
    }
    if (pass.depth.texture != UINT32_MAX && pass.depth.load == rhi::LoadOp::Load) {
        AddProducer(pass, resources_[pass.depth.texture].lastWriter);
    }

    // Only now does this pass become the writer, so the lookups above saw the previous one.
    for (uint32_t i = 0; i < pass.colorCount; ++i) {
        if (pass.colors[i].texture != UINT32_MAX) resources_[pass.colors[i].texture].lastWriter = index;
    }
    if (pass.depth.texture != UINT32_MAX) resources_[pass.depth.texture].lastWriter = index;
}

void RenderGraph::TouchLifetime(uint32_t texture, uint32_t pass)
{
    Resource& resource = resources_[texture];
    resource.firstUse = std::min(resource.firstUse, pass);
    resource.lastUse = std::max(resource.lastUse, pass);
}

void RenderGraph::Compile()
{
    if (compiled_) return;
    compiled_ = true;

    // Culling: every pass starts out culled. The roots are the passes whose result leaves the
    // graph (the final writer of each imported texture) plus anything marked NeverCull.
    // Walking producer links from the roots revives exactly the passes that matter.
    std::vector<uint32_t> stack;
    for (uint32_t i = 0; i < passes_.size(); ++i) {
        if (passes_[i].neverCull) stack.push_back(i);
    }
    for (const Resource& resource : resources_) {
        if (resource.imported && resource.lastWriter != UINT32_MAX) stack.push_back(resource.lastWriter);
    }
    while (!stack.empty()) {
        uint32_t index = stack.back();
        stack.pop_back();
        Pass& pass = passes_[index];
        if (!pass.culled) continue;
        pass.culled = false;
        stack.insert(stack.end(), pass.producers.begin(), pass.producers.end());
    }

    // Lifetimes: first and last surviving pass that touches each texture.
    stats_ = Stats();
    stats_.passes = static_cast<uint32_t>(passes_.size());
    for (uint32_t i = 0; i < passes_.size(); ++i) {
        const Pass& pass = passes_[i];
        if (pass.culled) {
            ++stats_.culledPasses;
            continue;
        }
        for (uint32_t texture : pass.reads) TouchLifetime(texture, i);
        for (uint32_t c = 0; c < pass.colorCount; ++c) {
            if (pass.colors[c].texture != UINT32_MAX) TouchLifetime(pass.colors[c].texture, i);
        }
        if (pass.depth.texture != UINT32_MAX) TouchLifetime(pass.depth.texture, i);
    }
    for (const Resource& resource : resources_) {
        if (!resource.imported && resource.firstUse != UINT32_MAX) ++stats_.graphTextures;
    }
}

void RenderGraph::Execute(rhi::CommandList& cmd)
{
    Compile();
    executed_.clear();
    std::vector<rhi::Texture*> distinct;

    for (uint32_t i = 0; i < passes_.size(); ++i) {
        Pass& pass = passes_[i];
        if (pass.culled) continue;

        // Back each texture that starts here with a pooled GPU texture.
        for (Resource& resource : resources_) {
            if (resource.imported || resource.firstUse != i) continue;
            resource.physical = pool_.Acquire(device_, resource.desc, resource.name.c_str());
            if (std::find(distinct.begin(), distinct.end(), resource.physical.get()) == distinct.end()) {
                distinct.push_back(resource.physical.get());
            }
        }

        bool hasAttachments = pass.colorCount > 0 || pass.depth.texture != UINT32_MAX;
        if (hasAttachments) {
            rhi::RenderPassDesc desc;
            desc.name = pass.name.c_str();
            desc.colorCount = pass.colorCount;
            for (uint32_t c = 0; c < pass.colorCount; ++c) {
                EMBER_CHECK(pass.colors[c].texture != UINT32_MAX);
                desc.colors[c].texture = resources_[pass.colors[c].texture].physical.get();
                desc.colors[c].load = pass.colors[c].load;
                desc.colors[c].clear[0] = pass.colors[c].clear.x;
                desc.colors[c].clear[1] = pass.colors[c].clear.y;
                desc.colors[c].clear[2] = pass.colors[c].clear.z;
                desc.colors[c].clear[3] = pass.colors[c].clear.w;
            }
            if (pass.depth.texture != UINT32_MAX) {
                desc.depth.texture = resources_[pass.depth.texture].physical.get();
                desc.depth.load = pass.depth.load;
                desc.depth.clearDepth = pass.depth.clearDepth;
            }
            cmd.BeginRenderPass(desc);
        }

        RGPassContext context(cmd, *this);
        pass.execute(context);
        if (hasAttachments) cmd.EndRenderPass();
        executed_.push_back(pass.name);

        // Textures whose last user was this pass go back to the pool, so a later texture
        // with the same description can reuse the memory within the same frame.
        for (Resource& resource : resources_) {
            if (resource.imported || resource.firstUse == UINT32_MAX || resource.lastUse != i) continue;
            pool_.Release(resource.physical);
            resource.physical.reset();
        }
    }

    stats_.physicalTextures = static_cast<uint32_t>(distinct.size());
}

} // namespace ember
