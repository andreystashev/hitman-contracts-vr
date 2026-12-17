#include "native_weather.hpp"
#include "game/core/native_profile.hpp"
#include "MinHook.h"
#include <d3d8.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace NativeWeather {
namespace {
// The native weather loader allocates and initializes this many 48-byte
// particles and the corresponding 16-byte simulation entries. Keep the
// expansion within a 16-bit index buffer and bound scene-loading work.
constexpr unsigned MaxParticles = 8192;
constexpr unsigned VerticesPerParticle = 4, IndicesPerParticle = 6;
constexpr unsigned VertexStride = 40, IndexStride = 2;
constexpr std::size_t CountOffset = 0x34, ShapeOffset = 0x18, DensityOffset = 0x1278;
constexpr float DensePreset = 3.5f;

struct Layout {
    std::uintptr_t system, readCount, countReturn, draw;
    std::size_t device, shaderWeather, vertexStream, indexStream;
    unsigned char countCall[11];
};
constexpr Layout Legacy{
    0x393DDC, 0x21A900, 0x49A2C, 0x1EBF60, 0x1369, 0x13AC, 0x13C2, 0x13B6,
    {0x8D, 0x5E, 0x34, 0x53, 0x8B, 0xCF, 0xE8, 0xD4, 0x0E, 0x1D, 0x00}
};
constexpr Layout Steam{
    0x39457C, 0x21AC30, 0x499AC, 0x1EBDD0, 0x136D, 0x13B0, 0x13C6, 0x13BA,
    {0x8D, 0x5E, 0x34, 0x53, 0x8B, 0xCF, 0xE8, 0x84, 0x12, 0x1D, 0x00}
};
constexpr unsigned char ReadEntry[]{0xE9, 0x3B, 0x01, 0x00, 0x00};
constexpr unsigned char DrawEntry[]{
    0x8B, 0x44, 0x24, 0x0C, 0xD9, 0x40, 0x18, 0x81, 0xEC, 0x78, 0x02, 0x00, 0x00
};

// The renderer owns these objects and releases their buffers on Reset.
#pragma pack(push, 1)
struct VertexStream {
    IDirect3DVertexBuffer8* buffer;
    unsigned capacity, next, generation;
    bool locked, discard;
    D3DVERTEXBUFFER_DESC desc;
};
struct IndexStream {
    IDirect3DIndexBuffer8* buffer;
    unsigned capacity, next;
    bool locked, discard;
    D3DINDEXBUFFER_DESC desc;
};
struct WeatherPacket {
    unsigned count;
    const void* particles;
};
#pragma pack(pop)
static_assert(offsetof(VertexStream, desc) == 0x12 && offsetof(IndexStream, desc) == 0x0e);

using ReadIntegers = std::uintptr_t (__thiscall*)(void*, unsigned*, int);
using DrawWeather = void (__thiscall*)(void*, const void*, const void*, const WeatherPacket*);
std::uintptr_t image = 0;
const Layout* layout = nullptr;
ReadIntegers readIntegers = nullptr;
DrawWeather drawWeather = nullptr;
bool usePreset = false;
void (*writeLog)(const char*) = nullptr;

template<class T>
T Load(const void* base, std::size_t offset) {
    T value;
    std::memcpy(&value, static_cast<const unsigned char*>(base) + offset, sizeof(value));
    return value;
}

bool Match(std::uintptr_t address, const unsigned char* expected, std::size_t size) {
    unsigned char bytes[sizeof(DrawEntry)]{};
    SIZE_T read = 0;
    return size <= sizeof(bytes) &&
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes, size, &read) &&
        read == size && std::memcmp(bytes, expected, size) == 0;
}

void* MainD3D8Renderer() {
    const auto* system = Load<void*>(reinterpret_cast<const void*>(image), layout->system);
    auto* renderer = system ? Load<void*>(system, 0x1719) : nullptr;
    return renderer && Load<std::uintptr_t>(renderer, 0) == image + 0x32B110 ? renderer : nullptr;
}

float RenderDensity(const void* renderer) {
    const float configured = Load<float>(renderer, DensityOffset);
    // A disabled native effect still stays disabled.
    return usePreset && configured > 0.f ? std::max(configured, DensePreset) : configured;
}

std::uintptr_t __fastcall ReadEmitterCount(void* reader, void*, unsigned* count, int items) {
    const auto result = readIntegers(reader, count, items);
    if (reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)) != image + layout->countReturn ||
        items != 1 || !count || !*count || *count >= MaxParticles) return result;

    auto* renderer = MainD3D8Renderer();
    if (!renderer || !Load<unsigned char>(renderer, layout->shaderWeather)) return result;
    const auto* emitter = reinterpret_cast<const unsigned char*>(count) - CountOffset;
    const float shape = Load<float>(emitter, ShapeOffset);
    const float density = RenderDensity(renderer);
    // The zero-shape variant allocates 32-byte particles and already limits
    // its draw fraction to one. Scale the shader weather format here, before
    // the loader allocates either array or writes the per-view packet counts.
    if (!std::isfinite(shape) || shape == 0.f || !std::isfinite(density) || density <= 1.f) return result;
    const unsigned original = *count;
    *count = static_cast<unsigned>(std::min(static_cast<double>(MaxParticles), original * double(density)));
    if (writeLog && *count != original) {
        char line[120]{};
        std::snprintf(line, sizeof(line), "Native weather: prepared %u particles (scene %u, density %.2f).",
                      *count, original, density);
        writeLog(line);
    }
    return result;
}

unsigned StreamLimit(const VertexStream& vertex, const IndexStream& index) {
    return std::min(vertex.capacity / VerticesPerParticle, index.capacity / IndicesPerParticle);
}

struct BufferRefs {
    IDirect3DVertexBuffer8* vertex = nullptr;
    IDirect3DIndexBuffer8* index = nullptr;
    ~BufferRefs() {
        if (vertex) vertex->Release();
        if (index) index->Release();
    }
};

bool Grow(IDirect3DDevice8& device, VertexStream& vertex, IndexStream& index,
          unsigned count, BufferRefs& replaced) {
    if (count > MaxParticles || vertex.locked || index.locked ||
        vertex.desc.Format != D3DFMT_VERTEXDATA || index.desc.Format != D3DFMT_INDEX16 ||
        vertex.desc.Size != vertex.capacity * VertexStride || index.desc.Size != index.capacity * IndexStride)
        return false;
    D3DCAPS8 caps{};
    if (FAILED(device.GetDeviceCaps(&caps)) || caps.MaxVertexIndex < count * VerticesPerParticle - 1 ||
        caps.MaxPrimitiveCount < count * 2) return false;

    const unsigned vertices = count * VerticesPerParticle, indices = count * IndicesPerParticle;
    auto vertexDesc = vertex.desc;
    auto indexDesc = index.desc;
    if (vertices > vertex.capacity) {
        vertexDesc.Size = vertices * VertexStride;
        if (FAILED(device.CreateVertexBuffer(vertexDesc.Size, vertexDesc.Usage, vertexDesc.FVF,
                                             vertexDesc.Pool, &replaced.vertex)) || !replaced.vertex) return false;
    }
    if (indices > index.capacity) {
        indexDesc.Size = indices * IndexStride;
        if (FAILED(device.CreateIndexBuffer(indexDesc.Size, indexDesc.Usage, indexDesc.Format,
                                            indexDesc.Pool, &replaced.index)) || !replaced.index) return false;
    }

    // Commit both replacements together. Their predecessor references stay
    // alive until the native draw has rebound the device's streams.
    if (replaced.vertex) {
        auto* old = vertex.buffer;
        vertex.buffer = replaced.vertex;
        replaced.vertex = old;
        vertex.capacity = vertices;
        vertex.desc = vertexDesc;
        vertex.next = 0;
        vertex.discard = true;
    }
    if (replaced.index) {
        auto* old = index.buffer;
        index.buffer = replaced.index;
        replaced.index = old;
        index.capacity = indices;
        index.desc = indexDesc;
        index.next = 0;
        index.discard = true;
    }
    if (writeLog) {
        char line[128]{};
        std::snprintf(line, sizeof(line), "Native weather: D3D8 streams expanded to %u vertices and %u indices.",
                      vertex.capacity, index.capacity);
        writeLog(line);
    }
    return true;
}

void __fastcall Draw(void* renderer, void*, const void* view, const void* transform, const WeatherPacket* packet) {
    const float configured = Load<float>(renderer, DensityOffset);
    if (!std::isfinite(configured) || configured <= 0.f) return;
    if (!usePreset && configured <= 1.f) {
        drawWeather(renderer, view, transform, packet);
        return;
    }
    if (!packet || !packet->count || !packet->particles) return;

    auto* vertex = Load<VertexStream*>(renderer, layout->vertexStream);
    auto* index = Load<IndexStream*>(renderer, layout->indexStream);
    auto* device = Load<IDirect3DDevice8*>(renderer, layout->device);
    if (!device || !vertex || !vertex->buffer || !index || !index->buffer ||
        FAILED(device->TestCooperativeLevel())) return;
    BufferRefs replaced;
    const auto count = packet->count;
    auto limit = StreamLimit(*vertex, *index);
    if (count > limit) {
        // Avoid repeatedly allocating on a driver that refuses the larger
        // streams. The native packet stays usable at the smaller capacity.
        static thread_local ULONGLONG retryAfter = 0;
        static thread_local bool reportedLimit = false;
        const auto now = GetTickCount64();
        if (now >= retryAfter) {
            if (Grow(*device, *vertex, *index, count, replaced)) {
                limit = StreamLimit(*vertex, *index);
                reportedLimit = false;
            } else {
                retryAfter = now + 1000;
                if (!reportedLimit && writeLog)
                    writeLog("Native weather: stream expansion declined; drawing within the existing capacity.");
                reportedLimit = true;
            }
        }
    }
    if (!limit) return;
    // The count now describes real initialized particles. Never ask the
    // engine to multiply it again, or to lock beyond either stream.
    const float fraction = count <= limit ? 1.f : (double(limit) + 0.25) / count;
    auto* density = static_cast<unsigned char*>(renderer) + DensityOffset;
    std::memcpy(density, &fraction, sizeof(fraction));
    drawWeather(renderer, view, transform, packet);
    std::memcpy(density, &configured, sizeof(configured));
}
}

bool Install(bool densePreset, void (*log)(const char*)) {
    image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    layout = NativeProfile::Selected() == ContractsProfile::Id::Steam175 ? &Steam : &Legacy;
    if (!image || !Match(image + layout->countReturn - sizeof(layout->countCall), layout->countCall,
                         sizeof(layout->countCall)) ||
        !Match(image + layout->readCount, ReadEntry, sizeof(ReadEntry)) ||
        !Match(image + layout->draw, DrawEntry, sizeof(DrawEntry))) return false;

    usePreset = densePreset;
    writeLog = log;
    auto* read = reinterpret_cast<void*>(image + layout->readCount);
    auto* draw = reinterpret_cast<void*>(image + layout->draw);
    if (MH_CreateHook(draw, reinterpret_cast<void*>(&Draw), reinterpret_cast<void**>(&drawWeather)) != MH_OK)
        return false;
    if (MH_CreateHook(read, reinterpret_cast<void*>(&ReadEmitterCount), reinterpret_cast<void**>(&readIntegers)) == MH_OK &&
        MH_QueueEnableHook(draw) == MH_OK && MH_QueueEnableHook(read) == MH_OK && MH_ApplyQueued() == MH_OK)
        return true;
    MH_RemoveHook(read);
    MH_RemoveHook(draw);
    return false;
}
}
