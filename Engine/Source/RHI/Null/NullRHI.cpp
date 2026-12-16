#include "RHI/RHI.h"

// A backend with no GPU behind it. Resources are plain objects and the command list records
// what it was asked to do, so everything above the RHI can be tested headless.

namespace ember::rhi {
namespace {

class NullCommandList final : public CommandList {
public:
    std::vector<std::string> commands;

    void BeginRenderPass(const RenderPassDesc& desc) override { commands.push_back(std::string("BeginRenderPass ") + desc.name); }
    void EndRenderPass() override { commands.push_back("EndRenderPass"); }
    void SetPipeline(Pipeline*) override { commands.push_back("SetPipeline"); }
    void SetVertexBuffer(Buffer*) override {}
    void SetUniforms(ShaderStage, uint32_t, const void*, size_t) override {}
    void SetBuffer(ShaderStage, uint32_t, Buffer*) override {}
    void SetTexture(uint32_t slot, Texture* texture) override
    {
        commands.push_back("SetTexture " + std::to_string(slot) + " " + (texture ? texture->name : std::string("null")));
    }
    void Draw(uint32_t vertexCount) override { commands.push_back("Draw " + std::to_string(vertexCount)); }
    void DrawIndexed(Buffer*, uint32_t indexCount) override { commands.push_back("DrawIndexed " + std::to_string(indexCount)); }
};

class NullDevice final : public Device {
public:
    const char* BackendName() const override { return "Null"; }

    TextureRef CreateTexture(const TextureDesc& desc, const char* name) override
    {
        auto texture = std::make_shared<Texture>();
        texture->desc = desc;
        texture->name = name ? name : "";
        return texture;
    }
    BufferRef CreateBuffer(const void*, size_t size) override
    {
        auto buffer = std::make_shared<Buffer>();
        buffer->size = size;
        return buffer;
    }
    void UpdateBuffer(Buffer*, const void*, size_t) override {}
    ShaderRef CreateShader(const std::string&, const char*, ShaderStage) override { return std::make_shared<Shader>(); }
    PipelineRef CreatePipeline(const PipelineDesc&) override { return std::make_shared<Pipeline>(); }
    std::unique_ptr<Swapchain> CreateSwapchain(void*) override { return nullptr; }

    CommandList& BeginFrame() override
    {
        list_.commands.clear();
        return list_;
    }
    void EndFrame(Texture*) override {}
    bool ReadTextureRGBA8(Texture*, std::vector<uint8_t>&) override { return false; }
    const std::vector<std::string>* DebugCommands() const override { return &list_.commands; }

private:
    NullCommandList list_;
};

} // namespace

std::unique_ptr<Device> Device::CreateNull()
{
    return std::make_unique<NullDevice>();
}

} // namespace ember::rhi
