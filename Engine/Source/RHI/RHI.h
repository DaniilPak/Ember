#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Render Hardware Interface: the only layer that knows which graphics API is underneath.
// Everything above it (frame graph, renderer) talks to these types. Backends: Metal, Null.

namespace ember::rhi {

enum class Format : uint8_t { Unknown, RGBA8Unorm, BGRA8Unorm, RGBA16Float, Depth32Float };

inline bool IsDepthFormat(Format format) { return format == Format::Depth32Float; }

enum TextureUsage : uint32_t {
    Usage_RenderTarget = 1u << 0,
    Usage_Sampled = 1u << 1,
};

struct TextureDesc {
    uint32_t width = 1;
    uint32_t height = 1;
    Format format = Format::RGBA8Unorm;
    uint32_t usage = Usage_RenderTarget | Usage_Sampled;

    bool operator==(const TextureDesc& o) const
    {
        return width == o.width && height == o.height && format == o.format && usage == o.usage;
    }
};

class Texture {
public:
    virtual ~Texture() = default;
    TextureDesc desc;
    std::string name;
};

class Buffer {
public:
    virtual ~Buffer() = default;
    size_t size = 0;
};

class Shader {
public:
    virtual ~Shader() = default;
};

class Pipeline {
public:
    virtual ~Pipeline() = default;
};

using TextureRef = std::shared_ptr<Texture>;
using BufferRef = std::shared_ptr<Buffer>;
using ShaderRef = std::shared_ptr<Shader>;
using PipelineRef = std::shared_ptr<Pipeline>;

enum class ShaderStage : uint8_t { Vertex, Fragment };
enum class CullMode : uint8_t { None, Back, Front };
enum class CompareOp : uint8_t { Always, Less, LessEqual };
enum class VertexLayout : uint8_t {
    None,           // no vertex buffer (fullscreen triangle from the vertex id)
    PositionNormal, // float3 position, float3 normal
};
enum class LoadOp : uint8_t { Load, Clear, DontCare };

constexpr uint32_t kMaxColorTargets = 4;

struct PipelineDesc {
    const char* name = "Pipeline";
    ShaderRef vertexShader;
    ShaderRef fragmentShader; // may be null for depth-only pipelines
    Format colorFormats[kMaxColorTargets] = {};
    uint32_t colorCount = 0;
    Format depthFormat = Format::Unknown;
    bool depthWrite = false;
    CompareOp depthCompare = CompareOp::Always;
    CullMode cull = CullMode::Back;
    VertexLayout layout = VertexLayout::None;
    float depthBias = 0.0f;
    float slopeScaledDepthBias = 0.0f;
};

struct ColorAttachment {
    Texture* texture = nullptr;
    LoadOp load = LoadOp::Clear;
    float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

struct DepthAttachment {
    Texture* texture = nullptr;
    LoadOp load = LoadOp::Clear;
    float clearDepth = 1.0f;
};

struct RenderPassDesc {
    const char* name = "Pass";
    ColorAttachment colors[kMaxColorTargets];
    uint32_t colorCount = 0;
    DepthAttachment depth;
};

class CommandList {
public:
    virtual ~CommandList() = default;

    virtual void BeginRenderPass(const RenderPassDesc& desc) = 0;
    virtual void EndRenderPass() = 0;

    virtual void SetPipeline(Pipeline* pipeline) = 0;
    virtual void SetVertexBuffer(Buffer* buffer) = 0;
    // Copies a small block of constants (at most 4 KB) to a numbered slot of one stage.
    virtual void SetUniforms(ShaderStage stage, uint32_t slot, const void* data, size_t size) = 0;
    // Binds a whole buffer to a uniform slot, for data too large for SetUniforms.
    virtual void SetBuffer(ShaderStage stage, uint32_t slot, Buffer* buffer) = 0;
    virtual void SetTexture(uint32_t slot, Texture* texture) = 0; // fragment stage

    virtual void Draw(uint32_t vertexCount) = 0;
    virtual void DrawIndexed(Buffer* indexBuffer, uint32_t indexCount) = 0; // 32-bit indices
};

class Swapchain {
public:
    virtual ~Swapchain() = default;
    virtual Format GetFormat() const = 0;
    virtual void Resize(uint32_t width, uint32_t height) = 0;
    // Returns null when no drawable is available this frame.
    virtual TextureRef AcquireNextTexture() = 0;
};

class Device {
public:
    static std::unique_ptr<Device> CreateMetal();
    static std::unique_ptr<Device> CreateNull();

    virtual ~Device() = default;
    virtual const char* BackendName() const = 0;

    virtual TextureRef CreateTexture(const TextureDesc& desc, const char* name) = 0;
    virtual BufferRef CreateBuffer(const void* data, size_t size) = 0; // data may be null
    virtual void UpdateBuffer(Buffer* buffer, const void* data, size_t size) = 0;
    virtual ShaderRef CreateShader(const std::string& source, const char* entryPoint, ShaderStage stage) = 0;
    virtual PipelineRef CreatePipeline(const PipelineDesc& desc) = 0;
    virtual std::unique_ptr<Swapchain> CreateSwapchain(void* nativeLayer) = 0;

    // One command list per frame. EndFrame submits it; with a swapchain texture it presents,
    // without one it blocks until the GPU has finished so results can be read back.
    virtual CommandList& BeginFrame() = 0;
    virtual void EndFrame(Texture* presentTexture) = 0;

    // Reads a finished RGBA8/BGRA8 texture back as tightly packed RGBA bytes.
    virtual bool ReadTextureRGBA8(Texture* texture, std::vector<uint8_t>& out) = 0;

    // Null backend only: the recorded command stream, for tests.
    virtual const std::vector<std::string>* DebugCommands() const { return nullptr; }
};

} // namespace ember::rhi
