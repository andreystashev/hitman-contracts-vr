#pragma once
#include "shared/ipc/on12_frame_ipc.hpp"
#include "on12_frame_objects.hpp"
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <string>
#include <memory>

namespace ContractsOn12 {
// The copy shader preserves BGRA bytes and makes alpha opaque, matching CPU
// publication. It uses Load at integer pixel coordinates: no scaling/filtering.
struct OpaqueCopy {
  Object<ID3D11DeviceContext> deferred;
  Object<ID3D11VertexShader> vs;
  Object<ID3D11PixelShader> ps;
  bool Create(ID3D11Device *device) {
    if (vs.p && ps.p)
      return true;
    wchar_t system[MAX_PATH]{};
    if (!GetSystemDirectoryW(system, MAX_PATH))
      return false;
    const auto path = std::wstring(system) + L"\\d3dcompiler_47.dll";
    HMODULE dll =
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll)
      return false;
    auto compile = reinterpret_cast<decltype(&D3DCompile)>(
        GetProcAddress(dll, "D3DCompile"));
    constexpr char text[] =
        "Texture2D<float4> image:register(t0);float4 VS(uint "
        "id:SV_VertexID):SV_POSITION{float2 p=float2((id<<1)&2,id&2);return "
        "float4(p*float2(2,-2)+float2(-1,1),0,1);}float4 PS(float4 "
        "p:SV_POSITION):SV_Target{return "
        "float4(image.Load(int3(int2(p.xy),0)).rgb,1);}";
    Object<ID3DBlob> vertex, pixel, errors;
    HRESULT hr =
        compile ? compile(text, sizeof(text) - 1, nullptr, nullptr, nullptr,
                          "VS", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                          vertex.Put(), errors.Put())
                : E_FAIL;
    if (SUCCEEDED(hr))
      hr = compile(text, sizeof(text) - 1, nullptr, nullptr, nullptr, "PS",
                   "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, pixel.Put(),
                   errors.Put());
    if (SUCCEEDED(hr))
      hr = device->CreateVertexShader(vertex->GetBufferPointer(),
                                      vertex->GetBufferSize(), nullptr,
                                      vs.Put());
    if (SUCCEEDED(hr))
      hr = device->CreatePixelShader(pixel->GetBufferPointer(),
                                     pixel->GetBufferSize(), nullptr, ps.Put());
    if (SUCCEEDED(hr))hr=device->CreateDeferredContext(0,deferred.Put());
    // Release compiler-owned blobs before unloading their implementation.
    errors.Reset();
    pixel.Reset();
    vertex.Reset();
    FreeLibrary(dll);
    return SUCCEEDED(hr);
  }
  bool Draw(ID3D11DeviceContext *immediate, ID3D11ShaderResourceView *source,
            ID3D11RenderTargetView *target, unsigned width, unsigned height) {
    auto* context=deferred.p;context->ClearState();
    D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
    context->RSSetViewports(1, &viewport);
    context->RSSetState(nullptr);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    context->OMSetDepthStencilState(nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs.p, nullptr, 0);
    context->PSSetShader(ps.p, nullptr, 0);
    context->PSSetShaderResources(0, 1, &source);
    context->OMSetRenderTargets(1, &target, nullptr);
    context->Draw(3, 0);
    ID3D11ShaderResourceView *empty = nullptr;
    context->PSSetShaderResources(0, 1, &empty);
    context->OMSetRenderTargets(0, nullptr, nullptr);
    Object<ID3D11CommandList> list;
    if(FAILED(context->FinishCommandList(FALSE,list.Put())))return false;
    immediate->ExecuteCommandList(list.p,TRUE);return true;
  }
};
struct Section {
  Handle mapping;
  Shared *shared = nullptr;
  ~Section() {
    if (shared)
      UnmapViewOfFile(shared);
  }
};
// Keep the shared slot claimed until the last GPU read has been queued. A
// lease owns its handles/context/view independently of Consumer generations.
struct ImageLease {
  std::shared_ptr<Section> section;
  std::shared_ptr<OpaqueCopy> opaque;
  Object<ID3D11Texture2D> texture;
  Object<ID3D11ShaderResourceView> srv;
  Object<ID3D11Fence> done;
  Object<ID3D11DeviceContext4> context;
  unsigned slotIndex = 0, generation = 0;
  std::uint64_t value = 0;
  bool used = false;
  // State+generation occupy the first aligned eight bytes. Compare both in
  // one operation: releasing an old lease must never free a new generation's
  // Reading slot, even when Reset races this destructor.
  static bool ChangeSlot(Slot &slot, unsigned generation, LONG from, LONG to) {
    static_assert(offsetof(Slot, state) == 0 && offsetof(Slot, generation) == 4,
                  "atomic slot identity");
    const auto identity = std::uint64_t(generation) << 32;
    const auto expected = LONG64(identity | std::uint32_t(from));
    return InterlockedCompareExchange64(reinterpret_cast<volatile LONG64 *>(&slot),
                                        LONG64(identity | std::uint32_t(to)),
                                        expected) == expected;
  }
  static void ReleaseSlot(Slot &slot, unsigned generation, LONG state) {
    ChangeSlot(slot, generation, Reading, state);
  }
  ~ImageLease() {
    HRESULT hr = S_OK;
    if (used) {
      hr = context->Signal(done.p, value);
      context->Flush();
    }
    if (FAILED(hr)) {
      auto &s = *section->shared;
      if (s.generation == generation &&
          Atomic(s.consumerPid) == LONG(GetCurrentProcessId()))
        InterlockedExchange(&s.cpuRequested, 1);
      return; // An unfenced read cannot make the slot reusable.
    }
    ReleaseSlot(section->shared->slots[slotIndex], generation,
                used ? Free : Ready);
  }
  void Draw(ID3D11RenderTargetView *target, unsigned width, unsigned height) {
    used = true;
    opaque->Draw(context.p, srv.p, target, width, height);
  }
};
struct UploadTarget {
  Object<ID3D11RenderTargetView> rtv;
  Object<ID3D11Texture2D> intermediate;
  bool Create(ID3D11Device *device, ID3D11Texture2D *target) {
    D3D11_TEXTURE2D_DESC desc{};
    target->GetDesc(&desc);
    if (desc.ArraySize != 1 || desc.MipLevels != 1 || desc.SampleDesc.Count != 1 ||
        (desc.Format != DXGI_FORMAT_B8G8R8A8_TYPELESS &&
         desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
         desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB))
      return false;
    // Source RGB already contains the game's display-encoded bytes. An UNORM
    // view prevents a second sRGB encode when the runtime uses an sRGB chain.
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (SUCCEEDED(device->CreateRenderTargetView(target, &view, rtv.Put())))
      return true;
    // Retain the two-pass path if a runtime disallows the required view.
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    desc.CPUAccessFlags = desc.MiscFlags = 0;
    return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, intermediate.Put())) &&
           SUCCEEDED(device->CreateRenderTargetView(intermediate.p, &view, rtv.Put()));
  }
};
struct Consumer {
  static constexpr unsigned ImagesPerEye=3;
  Handle process;
  std::shared_ptr<Section> section;
  Shared *shared = nullptr;
  DWORD pid = 0;
  Object<ID3D11Device1> device1;
  Object<ID3D11Device5> device5;
  Object<ID3D11DeviceContext4> context4;
  Object<ID3D11Fence> ready, done[SlotCount];
  Object<ID3D11Texture2D> texture[SlotCount], image[2*ImagesPerEye];
  Object<ID3D11ShaderResourceView> srv[SlotCount];
  Object<ID3D11RenderTargetView> rtv[2*ImagesPerEye];
  ID3D11Device *device = nullptr;
  ID3D11DeviceContext *context = nullptr;
  LUID adapter{};
  std::shared_ptr<OpaqueCopy> opaque = std::make_shared<OpaqueCopy>();
  std::uint32_t generation = 0, rejected = 0;
  bool capable = false, direct = false;
  const char *reason = "disabled";
  std::uint64_t copies = 0, bytesAvoided = 0, rejections = 0, directReads = 0;
  DWORD lastOpen=0;bool attempted=false;
  std::uint64_t seenFrame[2]{};DWORD seenTick[2]{};
  bool Poll(DWORD gamePid,ID3D11Device* d,ID3D11DeviceContext* c){
    const auto now=GetTickCount();
    if(!shared&&(!attempted||now-lastOpen>=250)){attempted=true;lastOpen=now;Open(gamePid,d,c,true);}
    return Tick();
  }
  ~Consumer() {
    if (shared && Atomic(shared->consumerPid) == LONG(GetCurrentProcessId())) {
      InterlockedExchange(&shared->consumerEnabled, 0);
      InterlockedCompareExchange(&shared->consumerPid, 0,
                                 GetCurrentProcessId());
    }
  }
  bool Open(DWORD gamePid, ID3D11Device *d, ID3D11DeviceContext *c,
            bool enabled, bool directUpload = false) {
    direct = directUpload;
    if (!enabled) {
      reason = "disabled";
      return false;
    }
    device = d;
    context = c;
    pid = gamePid;
    wchar_t name[100];
    Name(name, 100, pid);
    section = std::make_shared<Section>();
    section->mapping.p = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (!section->mapping.p) {
      reason = "gpu_source_not_enabled";
      return false;
    }
    shared = static_cast<Shared *>(
        MapViewOfFile(section->mapping.p, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    section->shared = shared;
    if (!Compatible(shared, pid)) {
      reason = "gpu_protocol_mismatch";
      shared=nullptr;section.reset();
      return false;
    }
    const LONG own = LONG(GetCurrentProcessId()),
               previous = Atomic(shared->consumerPid);
    if (previous && previous != own) {
      Handle prior;
      prior.p = OpenProcess(SYNCHRONIZE, FALSE, DWORD(previous));
      const bool dead = prior.p
                            ? WaitForSingleObject(prior.p, 0) == WAIT_OBJECT_0
                            : GetLastError() == ERROR_INVALID_PARAMETER;
      if (!dead) {
        reason = "gpu_consumer_already_owned";
        return false;
      }
    }
    if (InterlockedCompareExchange(&shared->consumerPid, own, previous) !=
        previous) {
      reason = "gpu_consumer_claim_failed";
      return false;
    }
    process.p = OpenProcess(PROCESS_DUP_HANDLE | SYNCHRONIZE, FALSE, pid);
    if (!process.p) {
      reason = "gpu_source_process_unavailable";
      return false;
    }
    Object<IDXGIDevice> dxgi;
    Object<IDXGIAdapter> gpu;
    DXGI_ADAPTER_DESC desc{};
    HRESULT hr = d->QueryInterface(__uuidof(IDXGIDevice),
                                   reinterpret_cast<void **>(dxgi.Put()));
    if (SUCCEEDED(hr))
      hr = dxgi->GetAdapter(gpu.Put());
    if (SUCCEEDED(hr))
      hr = gpu->GetDesc(&desc);
    adapter = desc.AdapterLuid;
    if (SUCCEEDED(hr))
      hr = d->QueryInterface(__uuidof(ID3D11Device1),
                             reinterpret_cast<void **>(device1.Put()));
    if (SUCCEEDED(hr))
      hr = d->QueryInterface(__uuidof(ID3D11Device5),
                             reinterpret_cast<void **>(device5.Put()));
    if (SUCCEEDED(hr))
      hr = c->QueryInterface(__uuidof(ID3D11DeviceContext4),
                             reinterpret_cast<void **>(context4.Put()));
    capable = SUCCEEDED(hr) && opaque->Create(d);
    reason = capable ? "waiting_for_gpu_source"
                     : "gpu_fence_or_copy_shader_unavailable";
    Tick();
    return capable;
  }
  void RequestCPU(const char *why) {
    reason = why;
    ++rejections;
    if (shared)
      InterlockedExchange(&shared->cpuRequested, 1);
  }
  bool Duplicate(std::uint64_t remote, Handle &local) {
    return remote &&
           DuplicateHandle(
               process.p, reinterpret_cast<HANDLE>(std::uintptr_t(remote)),
               GetCurrentProcess(), &local.p, 0, FALSE, DUPLICATE_SAME_ACCESS);
  }
  void ClearImages() {
    ready.Reset();
    for (unsigned i = 0; i < SlotCount; ++i) {
      srv[i].Reset();
      texture[i].Reset();
      done[i].Reset();
    }
    for(auto& target:rtv)target.Reset();
    for(auto& target:image)target.Reset();
    generation = 0;
    seenFrame[0]=seenFrame[1]=0;seenTick[0]=seenTick[1]=0;
  }
  bool Tick() {
    if (!shared || Atomic(shared->consumerPid) != LONG(GetCurrentProcessId()))
      return false;
    InterlockedExchange(&shared->consumerTick, GetTickCount());
    Header h{};
    const bool headerValid=ReadHeader(*shared,h);
    if (!headerValid || !h.generation) {
      if (headerValid&&!h.generation) {
        rejected = 0;
        InterlockedExchange(&shared->cpuRequested, 0);
      }
      InterlockedExchange(&shared->consumerEnabled, capable);
      return false;
    }
    InterlockedExchange(&shared->consumerEnabled,
                        capable && rejected != h.generation);
    if (!capable || rejected == h.generation)
      return false;
    if (generation == h.generation)
      return true;
    ClearImages();
    if (!ValidHeader(h) || !SameAdapter(h.adapter, adapter)) {
      rejected = h.generation;
      RequestCPU("gpu_adapter_or_description_mismatch");
      return false;
    }
    Handle handle;
    HRESULT hr =
        Duplicate(h.readyHandle, handle)
            ? device5->OpenSharedFence(handle.p, __uuidof(ID3D11Fence),
                                       reinterpret_cast<void **>(ready.Put()))
            : E_FAIL;
    for (unsigned i = 0; i < SlotCount && SUCCEEDED(hr); ++i) {
      handle.Reset();
      if (!Duplicate(h.textureHandle[i], handle)) {
        hr = E_FAIL;
        break;
      }
      hr = device1->OpenSharedResource1(
          handle.p, __uuidof(ID3D11Texture2D),
          reinterpret_cast<void **>(texture[i].Put()));
      D3D11_TEXTURE2D_DESC desc{};
      if (SUCCEEDED(hr)) {
        texture[i]->GetDesc(&desc);
        if (desc.Width != h.width || desc.Height != h.height ||
            desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || desc.MipLevels != 1 ||
            desc.ArraySize != 1 || desc.SampleDesc.Count != 1)
          hr = E_INVALIDARG;
      }
      if (SUCCEEDED(hr))
        hr = device->CreateShaderResourceView(texture[i].p, nullptr,
                                              srv[i].Put());
      handle.Reset();
      if (SUCCEEDED(hr) && !Duplicate(h.doneHandle[i], handle))
        hr = E_FAIL;
      if (SUCCEEDED(hr))
        hr = device5->OpenSharedFence(handle.p, __uuidof(ID3D11Fence),
                                      reinterpret_cast<void **>(done[i].Put()));
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = h.width;
    desc.Height = h.height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    for (unsigned i = 0; !direct && i < 2*ImagesPerEye && SUCCEEDED(hr); ++i) {
      hr = device->CreateTexture2D(&desc, nullptr, image[i].Put());
      if (SUCCEEDED(hr))
        hr = device->CreateRenderTargetView(image[i].p, nullptr, rtv[i].Put());
    }
    Header verified{};
    if (FAILED(hr) || !ReadHeader(*shared, verified) ||
        verified.generation != h.generation) {
      ClearImages();
      rejected = h.generation;
      RequestCPU("gpu_resource_open_failed");
      return false;
    }
    generation = h.generation;
    InterlockedExchange(&shared->cpuRequested, 0);
    MemoryBarrier();
    InterlockedExchange(&shared->acceptedGeneration, generation);
    reason = "gpu_resources_ready";
    return true;
  }
  bool Read(unsigned eye, unsigned slotIndex, unsigned epoch,
            const VRIPC::EyeMetadata &expected, ID3D11Texture2D *&output,
            ID3D11Texture2D *preserve = nullptr,
            std::shared_ptr<ImageLease> *lease = nullptr,
            ID3D11Texture2D *presented = nullptr,bool deferFlush = false) {
    output = nullptr;
    if (lease)
      lease->reset();
    if (direct && !lease)
      return false;
    if (eye > 1 || slotIndex >= SlotCount || !Tick())
      return false;
    auto &slot = shared->slots[slotIndex];
    if (!ImageLease::ChangeSlot(slot, generation, Ready, Reading))
      return false;
    const auto ownGeneration = generation;
    const auto release = [&](LONG state) {
      ImageLease::ReleaseSlot(slot, ownGeneration, state);
    };
    if (slot.generation != generation || slot.transportEpoch != epoch ||
        !(slot.eyeMask & (1u << eye)) ||
        std::memcmp(&slot.metadata, &expected, sizeof(expected))) {
      release(Ready);
      return false;
    }
    const auto value = slot.value;
    const auto complete = ready->GetCompletedValue();
    if (complete == UINT64_MAX) {
      release(Free);
      RequestCPU("gpu_source_device_removed");
      return false;
    }
    if (complete < value) {
      release(Ready);
      return false;
    }
    if (direct) {
      std::shared_ptr<ImageLease> held;
      try { held = std::make_shared<ImageLease>(); }
      catch (...) {
        release(Ready);
        RequestCPU("gpu_lease_allocation_failed");
        return false;
      }
      held->section = section;
      held->opaque = opaque;
      held->slotIndex = slotIndex;
      held->generation = generation;
      held->value = value;
      held->texture.p = texture[slotIndex].p; held->texture->AddRef();
      held->srv.p = srv[slotIndex].p; held->srv->AddRef();
      held->done.p = done[slotIndex].p; held->done->AddRef();
      held->context.p = context4.p; held->context->AddRef();
      output = held->texture.p;
      *lease = std::move(held);
      ++directReads;
      ++copies;
      bytesAvoided += std::uint64_t(expected.stride) * expected.height;
      reason = "gpu_direct_ready";
      return true;
    }
    unsigned target=eye*ImagesPerEye;
    const unsigned end=target+ImagesPerEye;
    while(target<end&&(image[target].p==preserve||image[target].p==presented))++target;
    if(target==end){
      release(Ready);
      return false;
    }
    if(!opaque->Draw(context, srv[slotIndex].p, rtv[target].p, expected.width,expected.height)){
      release(Ready);RequestCPU("gpu_copy_shader_failed");return false;
    }
    HRESULT hr = context4->Signal(done[slotIndex].p, value);
    if(!deferFlush)context->Flush();
    if (FAILED(hr) || FAILED(device->GetDeviceRemovedReason())) {
      release(Free);
      RequestCPU("gpu_consumer_copy_failed");
      return false;
    }
    MemoryBarrier();
    release(Free);
    output = image[target].p;
    ++copies;
    bytesAvoided += std::uint64_t(expected.stride) * expected.height;
    reason = "gpu_active";
    return true;
  }
  bool ReadLatest(unsigned eye,DWORD minimumTick,VRIPC::EyeMetadata& metadata,
                  ID3D11Texture2D*& output,ID3D11Texture2D* preserve=nullptr){
    if(eye>1||!Tick())return false;
    const unsigned epoch=static_cast<unsigned>(Atomic(shared->cpuEpoch[eye]));
    unsigned selected=SlotCount;VRIPC::EyeMetadata expected{};
    for(unsigned i=eye*2;i<eye*2+2;++i){
      auto& slot=shared->slots[i];if(Atomic(slot.state)!=Ready||slot.generation!=generation||slot.transportEpoch!=epoch)continue;
      const auto meta=slot.metadata;std::size_t bytes=0;
      if(!(slot.eyeMask&(1u<<eye))||meta.poseValid!=VRIPC::kSceneFrame||!meta.frameId||
         meta.width!=shared->width||meta.height!=shared->height||
         !VRIPC::ImageBytes(meta.width,meta.height,meta.stride,bytes)||
         static_cast<LONG>(meta.tick-minimumTick)<0||
         meta.frameId<=seenFrame[eye])continue;
      if(selected==SlotCount||static_cast<LONG>(meta.tick-expected.tick)>0||
         (meta.tick==expected.tick&&meta.frameId>expected.frameId)){selected=i;expected=meta;}
    }
    if(selected==SlotCount||!Read(eye,selected,epoch,expected,output,preserve))return false;
    if(epoch!=static_cast<unsigned>(Atomic(shared->cpuEpoch[eye])))return false;
    seenFrame[eye]=expected.frameId;seenTick[eye]=expected.tick;metadata=expected;return true;
  }
  // The producer can be one eye ahead while the host is runtime-paced.
  // Select a complete pair from the ring, rather than independently selecting
  // the newest eyes (which can discard a ready, coherent stereo pair).
  // Publication to the caller is all-or-nothing; contention drops the pair
  // without blocking the game or exposing a half-updated view to the host.
  bool ReadLatestPair(const DWORD minimumTick[2],VRIPC::EyeMetadata metadata[2],
                      ID3D11Texture2D* output[2],ID3D11Texture2D* const preserve[2],
                      ID3D11Texture2D* const presented[2]=nullptr){
    output[0]=output[1]=nullptr;
    if(direct||!Tick())return false;
    const unsigned epoch[2]={static_cast<unsigned>(Atomic(shared->cpuEpoch[0])),
                             static_cast<unsigned>(Atomic(shared->cpuEpoch[1]))};
    const auto ownGeneration=generation;
    const auto complete=ready->GetCompletedValue();
    if(complete==UINT64_MAX){RequestCPU("gpu_source_device_removed");return false;}
    struct Candidate {bool valid=false;VRIPC::EyeMetadata meta{};} candidates[SlotCount];
    for(unsigned i=0;i<SlotCount;++i){
      const unsigned eye=i/2;
      auto& slot=shared->slots[i];
      if(Atomic(slot.state)!=Ready||slot.generation!=ownGeneration||slot.transportEpoch!=epoch[eye])continue;
      const auto meta=slot.metadata;std::size_t bytes=0;
      if(!(slot.eyeMask&(1u<<eye))||meta.poseValid!=VRIPC::kSceneFrame||!meta.frameId||
         (meta.frameId&1)!=eye||meta.width!=shared->width||meta.height!=shared->height||
         !VRIPC::ImageBytes(meta.width,meta.height,meta.stride,bytes)||
         static_cast<LONG>(meta.tick-minimumTick[eye])<0||slot.value>complete||
         meta.frameId<=seenFrame[eye])continue;
      candidates[i]={true,meta};
    }
    unsigned selected[2]={SlotCount,SlotCount};
    for(unsigned left=0;left<2;++left)for(unsigned right=2;right<SlotCount;++right){
      const auto& a=candidates[left];const auto& b=candidates[right];
      const auto gap=static_cast<LONG>(a.meta.tick-b.meta.tick);
      if(!a.valid||!b.valid||a.meta.frameId/2!=b.meta.frameId/2||gap < -100||gap > 100)continue;
      if(selected[0]==SlotCount||a.meta.frameId>candidates[selected[0]].meta.frameId){selected[0]=left;selected[1]=right;}
    }
    if(selected[0]==SlotCount)return false;
    VRIPC::EyeMetadata expected[2]={candidates[selected[0]].meta,candidates[selected[1]].meta};
    ID3D11Texture2D* images[2]{};
    const auto before=copies;
    bool read=true;
    for(unsigned eye=0;eye<2;++eye)
      if(!Read(eye,selected[eye],epoch[eye],expected[eye],images[eye],preserve[eye],nullptr,
               presented?presented[eye]:nullptr,true)){read=false;break;}
    // Both copies and their release fences can reach the GPU together.
    // The producer also checks its done fence before reusing any Free slot.
    if(copies!=before)context->Flush();
    if(!read||generation!=ownGeneration||epoch[0]!=static_cast<unsigned>(Atomic(shared->cpuEpoch[0]))||
       epoch[1]!=static_cast<unsigned>(Atomic(shared->cpuEpoch[1])))return false;
    for(unsigned eye=0;eye<2;++eye){
      seenFrame[eye]=expected[eye].frameId;seenTick[eye]=expected[eye].tick;
      metadata[eye]=expected[eye];output[eye]=images[eye];
    }
    return true;
  }
};
} // namespace ContractsOn12
