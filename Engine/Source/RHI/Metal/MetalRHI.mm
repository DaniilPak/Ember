#include "RHI/RHI.h"

#include "Core/Log.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cstring>
#include <functional>
#include <unordered_map>

// Metal backend. Buffer slot convention shared with the shaders: vertex data is buffer 0,
// uniform slot N is buffer N + 1 in both stages.

namespace ember::rhi {
namespace {

MTLPixelFormat ToMetal(Format format)
{
    switch (format) {
    case Format::RGBA8Unorm: return MTLPixelFormatRGBA8Unorm;
    case Format::BGRA8Unorm: return MTLPixelFormatBGRA8Unorm;
    case Format::RGBA16Float: return MTLPixelFormatRGBA16Float;
    case Format::Depth32Float: return MTLPixelFormatDepth32Float;
    case Format::Unknown: break;
    }
    return MTLPixelFormatInvalid;
}

Format FromMetal(MTLPixelFormat format)
{
    switch (format) {
    case MTLPixelFormatRGBA8Unorm: return Format::RGBA8Unorm;
    case MTLPixelFormatBGRA8Unorm: return Format::BGRA8Unorm;
    case MTLPixelFormatRGBA16Float: return Format::RGBA16Float;
    case MTLPixelFormatDepth32Float: return Format::Depth32Float;
    default: return Format::Unknown;
    }
}

MTLLoadAction ToMetal(LoadOp op)
{
    switch (op) {
    case LoadOp::Load: return MTLLoadActionLoad;
    case LoadOp::Clear: return MTLLoadActionClear;
    case LoadOp::DontCare: return MTLLoadActionDontCare;
    }
    return MTLLoadActionDontCare;
}

class MetalTexture final : public Texture {
public:
    id<MTLTexture> texture = nil;
    id<CAMetalDrawable> drawable = nil; // set for swapchain textures
};

class MetalBuffer final : public Buffer {
public:
    id<MTLBuffer> buffer = nil;
};

class MetalShader final : public Shader {
public:
    id<MTLFunction> function = nil;
};

class MetalPipeline final : public Pipeline {
public:
    id<MTLRenderPipelineState> state = nil;
    id<MTLDepthStencilState> depthState = nil;
    MTLCullMode cull = MTLCullModeBack;
    float depthBias = 0.0f;
    float slopeBias = 0.0f;
};

class MetalCommandList final : public CommandList {
public:
    id<MTLCommandBuffer> commandBuffer = nil;
    id<MTLRenderCommandEncoder> encoder = nil;

    void BeginRenderPass(const RenderPassDesc& desc) override
    {
        EMBER_CHECK(encoder == nil);
        MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        for (uint32_t i = 0; i < desc.colorCount; ++i) {
            const ColorAttachment& color = desc.colors[i];
            EMBER_CHECK(color.texture != nullptr);
            pass.colorAttachments[i].texture = static_cast<MetalTexture*>(color.texture)->texture;
            pass.colorAttachments[i].loadAction = ToMetal(color.load);
            pass.colorAttachments[i].storeAction = MTLStoreActionStore;
            pass.colorAttachments[i].clearColor = MTLClearColorMake(color.clear[0], color.clear[1], color.clear[2], color.clear[3]);
        }
        if (desc.depth.texture) {
            pass.depthAttachment.texture = static_cast<MetalTexture*>(desc.depth.texture)->texture;
            pass.depthAttachment.loadAction = ToMetal(desc.depth.load);
            pass.depthAttachment.storeAction = MTLStoreActionStore;
            pass.depthAttachment.clearDepth = desc.depth.clearDepth;
        }
        encoder = [commandBuffer renderCommandEncoderWithDescriptor:pass];
        encoder.label = [NSString stringWithUTF8String:desc.name];
        [encoder setFrontFacingWinding:MTLWindingCounterClockwise];
    }

    void EndRenderPass() override
    {
        EMBER_CHECK(encoder != nil);
        [encoder endEncoding];
        encoder = nil;
    }

    void SetPipeline(Pipeline* pipeline) override
    {
        auto* p = static_cast<MetalPipeline*>(pipeline);
        [encoder setRenderPipelineState:p->state];
        [encoder setDepthStencilState:p->depthState];
        [encoder setCullMode:p->cull];
        [encoder setDepthBias:p->depthBias slopeScale:p->slopeBias clamp:0.0f];
    }

    void SetVertexBuffer(Buffer* buffer) override
    {
        [encoder setVertexBuffer:static_cast<MetalBuffer*>(buffer)->buffer offset:0 atIndex:0];
    }

    void SetUniforms(ShaderStage stage, uint32_t slot, const void* data, size_t size) override
    {
        EMBER_CHECK(size <= 4096);
        if (stage == ShaderStage::Vertex) {
            [encoder setVertexBytes:data length:size atIndex:slot + 1];
        } else {
            [encoder setFragmentBytes:data length:size atIndex:slot + 1];
        }
    }

    void SetBuffer(ShaderStage stage, uint32_t slot, Buffer* buffer) override
    {
        id<MTLBuffer> b = static_cast<MetalBuffer*>(buffer)->buffer;
        if (stage == ShaderStage::Vertex) {
            [encoder setVertexBuffer:b offset:0 atIndex:slot + 1];
        } else {
            [encoder setFragmentBuffer:b offset:0 atIndex:slot + 1];
        }
    }

    void SetTexture(uint32_t slot, Texture* texture) override
    {
        [encoder setFragmentTexture:static_cast<MetalTexture*>(texture)->texture atIndex:slot];
    }

    void Draw(uint32_t vertexCount) override
    {
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:vertexCount];
    }

    void DrawIndexed(Buffer* indexBuffer, uint32_t indexCount) override
    {
        [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                            indexCount:indexCount
                             indexType:MTLIndexTypeUInt32
                           indexBuffer:static_cast<MetalBuffer*>(indexBuffer)->buffer
                     indexBufferOffset:0];
    }
};

class MetalSwapchain final : public Swapchain {
public:
    explicit MetalSwapchain(CAMetalLayer* layer) : layer_(layer) {}

    Format GetFormat() const override { return FromMetal(layer_.pixelFormat); }

    void Resize(uint32_t width, uint32_t height) override
    {
        CGSize size = CGSizeMake(width, height);
        if (!CGSizeEqualToSize(layer_.drawableSize, size)) layer_.drawableSize = size;
    }

    TextureRef AcquireNextTexture() override
    {
        id<CAMetalDrawable> drawable = [layer_ nextDrawable];
        if (!drawable) return nullptr;
        auto texture = std::make_shared<MetalTexture>();
        texture->texture = drawable.texture;
        texture->drawable = drawable;
        texture->name = "Backbuffer";
        texture->desc.width = static_cast<uint32_t>(drawable.texture.width);
        texture->desc.height = static_cast<uint32_t>(drawable.texture.height);
        texture->desc.format = FromMetal(drawable.texture.pixelFormat);
        texture->desc.usage = Usage_RenderTarget;
        return texture;
    }

private:
    CAMetalLayer* layer_;
};

class MetalDevice final : public Device {
public:
    MetalDevice()
    {
        device_ = MTLCreateSystemDefaultDevice();
        EMBER_CHECK(device_ != nil);
        queue_ = [device_ newCommandQueue];
        EMBER_LOG(RHI, "Metal device: %s", device_.name.UTF8String);
    }

    const char* BackendName() const override { return "Metal"; }

    TextureRef CreateTexture(const TextureDesc& desc, const char* name) override
    {
        MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:ToMetal(desc.format)
                                                                                     width:desc.width
                                                                                    height:desc.height
                                                                                 mipmapped:NO];
        MTLTextureUsage usage = 0;
        if (desc.usage & Usage_RenderTarget) usage |= MTLTextureUsageRenderTarget;
        if (desc.usage & Usage_Sampled) usage |= MTLTextureUsageShaderRead;
        d.usage = usage;
        // Colour targets stay CPU-readable so finished frames can be read back.
        d.storageMode = IsDepthFormat(desc.format) ? MTLStorageModePrivate : MTLStorageModeShared;

        auto texture = std::make_shared<MetalTexture>();
        texture->texture = [device_ newTextureWithDescriptor:d];
        EMBER_CHECK(texture->texture != nil);
        texture->desc = desc;
        texture->name = name ? name : "";
        texture->texture.label = [NSString stringWithUTF8String:texture->name.c_str()];
        return texture;
    }

    BufferRef CreateBuffer(const void* data, size_t size) override
    {
        auto buffer = std::make_shared<MetalBuffer>();
        buffer->buffer = data ? [device_ newBufferWithBytes:data length:size options:MTLResourceStorageModeShared]
                              : [device_ newBufferWithLength:size options:MTLResourceStorageModeShared];
        buffer->size = size;
        return buffer;
    }

    void UpdateBuffer(Buffer* buffer, const void* data, size_t size) override
    {
        EMBER_CHECK(size <= buffer->size);
        std::memcpy(static_cast<MetalBuffer*>(buffer)->buffer.contents, data, size);
    }

    ShaderRef CreateShader(const std::string& source, const char* entryPoint, ShaderStage) override
    {
        // One library per distinct source text; the vertex and fragment entry points of a
        // file share it.
        size_t key = std::hash<std::string>{}(source);
        id<MTLLibrary> library = nil;
        auto it = libraries_.find(key);
        if (it != libraries_.end()) {
            library = it->second;
        } else {
            NSError* error = nil;
            library = [device_ newLibraryWithSource:[NSString stringWithUTF8String:source.c_str()]
                                            options:[MTLCompileOptions new]
                                              error:&error];
            if (!library) {
                EMBER_ERROR(RHI, "shader compile failed (%s): %s", entryPoint, error.localizedDescription.UTF8String);
                return nullptr;
            }
            libraries_.emplace(key, library);
        }

        auto shader = std::make_shared<MetalShader>();
        shader->function = [library newFunctionWithName:[NSString stringWithUTF8String:entryPoint]];
        if (!shader->function) {
            EMBER_ERROR(RHI, "shader entry point '%s' not found", entryPoint);
            return nullptr;
        }
        return shader;
    }

    PipelineRef CreatePipeline(const PipelineDesc& desc) override
    {
        EMBER_CHECK(desc.vertexShader != nullptr);
        MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new];
        d.label = [NSString stringWithUTF8String:desc.name];
        d.vertexFunction = static_cast<MetalShader*>(desc.vertexShader.get())->function;
        if (desc.fragmentShader) d.fragmentFunction = static_cast<MetalShader*>(desc.fragmentShader.get())->function;
        for (uint32_t i = 0; i < desc.colorCount; ++i) d.colorAttachments[i].pixelFormat = ToMetal(desc.colorFormats[i]);
        if (desc.depthFormat != Format::Unknown) d.depthAttachmentPixelFormat = ToMetal(desc.depthFormat);

        if (desc.layout == VertexLayout::PositionNormal) {
            MTLVertexDescriptor* v = [MTLVertexDescriptor vertexDescriptor];
            v.attributes[0].format = MTLVertexFormatFloat3;
            v.attributes[0].offset = 0;
            v.attributes[0].bufferIndex = 0;
            v.attributes[1].format = MTLVertexFormatFloat3;
            v.attributes[1].offset = 12;
            v.attributes[1].bufferIndex = 0;
            v.layouts[0].stride = 24;
            v.layouts[0].stepFunction = MTLVertexStepFunctionPerVertex;
            d.vertexDescriptor = v;
        }

        NSError* error = nil;
        auto pipeline = std::make_shared<MetalPipeline>();
        pipeline->state = [device_ newRenderPipelineStateWithDescriptor:d error:&error];
        if (!pipeline->state) {
            EMBER_ERROR(RHI, "pipeline '%s' failed: %s", desc.name, error.localizedDescription.UTF8String);
            return nullptr;
        }

        MTLDepthStencilDescriptor* ds = [MTLDepthStencilDescriptor new];
        ds.depthWriteEnabled = desc.depthWrite;
        switch (desc.depthCompare) {
        case CompareOp::Always: ds.depthCompareFunction = MTLCompareFunctionAlways; break;
        case CompareOp::Less: ds.depthCompareFunction = MTLCompareFunctionLess; break;
        case CompareOp::LessEqual: ds.depthCompareFunction = MTLCompareFunctionLessEqual; break;
        }
        pipeline->depthState = [device_ newDepthStencilStateWithDescriptor:ds];

        switch (desc.cull) {
        case CullMode::None: pipeline->cull = MTLCullModeNone; break;
        case CullMode::Back: pipeline->cull = MTLCullModeBack; break;
        case CullMode::Front: pipeline->cull = MTLCullModeFront; break;
        }
        pipeline->depthBias = desc.depthBias;
        pipeline->slopeBias = desc.slopeScaledDepthBias;
        return pipeline;
    }

    std::unique_ptr<Swapchain> CreateSwapchain(void* nativeLayer) override
    {
        CAMetalLayer* layer = (__bridge CAMetalLayer*)nativeLayer;
        layer.device = device_;
        layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        layer.framebufferOnly = YES;
        return std::make_unique<MetalSwapchain>(layer);
    }

    CommandList& BeginFrame() override
    {
        EMBER_CHECK(list_.commandBuffer == nil);
        list_.commandBuffer = [queue_ commandBuffer];
        return list_;
    }

    void EndFrame(Texture* presentTexture) override
    {
        EMBER_CHECK(list_.commandBuffer != nil && list_.encoder == nil);
        id<MTLCommandBuffer> commandBuffer = list_.commandBuffer;
        list_.commandBuffer = nil;

        id<CAMetalDrawable> drawable = presentTexture ? static_cast<MetalTexture*>(presentTexture)->drawable : nil;
        if (drawable) [commandBuffer presentDrawable:drawable];
        [commandBuffer commit];
        if (!drawable) [commandBuffer waitUntilCompleted];
    }

    bool ReadTextureRGBA8(Texture* texture, std::vector<uint8_t>& out) override
    {
        auto* t = static_cast<MetalTexture*>(texture);
        Format format = t->desc.format;
        if (format != Format::RGBA8Unorm && format != Format::BGRA8Unorm) return false;
        uint32_t w = t->desc.width, h = t->desc.height;
        out.resize(static_cast<size_t>(w) * h * 4);
        [t->texture getBytes:out.data() bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
        if (format == Format::BGRA8Unorm) {
            for (size_t i = 0; i < out.size(); i += 4) std::swap(out[i], out[i + 2]);
        }
        return true;
    }

private:
    id<MTLDevice> device_ = nil;
    id<MTLCommandQueue> queue_ = nil;
    std::unordered_map<size_t, id<MTLLibrary>> libraries_;
    MetalCommandList list_;
};

} // namespace

std::unique_ptr<Device> Device::CreateMetal()
{
    return std::make_unique<MetalDevice>();
}

} // namespace ember::rhi
