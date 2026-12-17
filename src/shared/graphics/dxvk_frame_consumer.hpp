#pragma once
#include "shared/cpu_timer.hpp"
#include "shared/ipc/dxvk_frame_ipc.hpp"
#include "shared/frame_metrics.hpp"
#include "on12_frame_consumer.hpp"
#include <algorithm>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <vector>

namespace ContractsDxvk {
struct Consumer {
  struct Generation {
    std::shared_ptr<Section> section;
    ContractsOn12::Object<ID3D11DeviceContext> context;
    unsigned id = 0, request = 0, width = 0, height = 0;
    bool pending[Slots]{};
    ContractsOn12::Object<ID3D11Texture2D> texture[Slots], image[6];
    ContractsOn12::Object<ID3D11ShaderResourceView> srv[Slots];
    ContractsOn12::Object<ID3D11Texture2D> probeReadback;
    ContractsOn12::Object<ID3D11RenderTargetView> rtv[6];
    ContractsOn12::Object<ID3D11Query> done[Slots];
    void FinishRead(unsigned slot) {
      context->End(done[slot].p);
      pending[slot] = true;
      Change(section->shared->slots[slot], id, Reading, ReadPending);
    }
    bool Poll() {
      bool complete = true;
      for (unsigned i = 0; i < Slots; ++i)
        if (pending[i]) {
          const auto h = context->GetData(done[i].p, nullptr, 0,
                                          D3D11_ASYNC_GETDATA_DONOTFLUSH);
          if (h == S_FALSE) {
            complete = false;
            continue;
          }
          if (FAILED(h)) {
            complete = false;
            continue;
          }
          pending[i] = false;
          Change(section->shared->slots[i], id, ReadPending, Free);
        }
      return complete;
    }
  };
  DWORD pid = 0;
  std::uint64_t creation = 0;
  ContractsOn12::Handle process;
  ID3D11Device *device = nullptr;
  ID3D11DeviceContext *context = nullptr;
  std::shared_ptr<Section> section;
  std::shared_ptr<Generation> active;
  std::vector<std::shared_ptr<Generation>> retired;
  LUID adapter{};
  unsigned generation = 0, rejected = 0;
  DWORD lastConnect = 0;
  bool enabled = false;
  const char *reason = "shared9_disabled";
  HRESULT result = S_OK;
  std::uint64_t copies = 0, bytesAvoided = 0, pairs = 0;
  ContractsOn12::OpaqueCopy opaque;
  std::uint64_t seen[2]{};
  ~Consumer() {
    if (section &&
        Load(section->shared->offer.pid) == LONG(GetCurrentProcessId())) {
      InterlockedExchange(&section->shared->offer.enabled, 0);
      InterlockedCompareExchange(&section->shared->offer.pid, 0,
                                 GetCurrentProcessId());
    }
  }
  bool Open(DWORD gamePid, ID3D11Device *d, ID3D11DeviceContext *c, bool use) {
    enabled = use;
    pid = gamePid;
    device = d;
    context = c;
    if (!enabled)
      return false;
    process.p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                            FALSE, pid);
    if (!process.p)
      return false;
    creation = Born(process.p);
    ContractsOn12::Object<IDXGIDevice> dxgi;
    ContractsOn12::Object<IDXGIAdapter> gpu;
    DXGI_ADAPTER_DESC desc{};
    result = d->QueryInterface(__uuidof(IDXGIDevice),
                               reinterpret_cast<void **>(dxgi.Put()));
    if (SUCCEEDED(result))
      result = dxgi->GetAdapter(gpu.Put());
    if (SUCCEEDED(result))
      result = gpu->GetDesc(&desc);
    adapter = desc.AdapterLuid;
    enabled = SUCCEEDED(result);
    Tick();
    return enabled;
  }
  bool Connect() {
    if (section)
      return true;
    const auto now = GetTickCount();
    if (lastConnect && DWORD(now - lastConnect) < 250)
      return false;
    lastConnect = now;
    section = OpenSection(pid, creation, false);
    if (!section)
      return false;
    auto &o = section->shared->offer;
    const LONG own = GetCurrentProcessId(), old = Load(o.pid);
    if (old && old != own) {
      ContractsOn12::Handle previous;
      previous.p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                               FALSE, DWORD(old));
      if (previous.p && Born(previous.p) == o.creation &&
          WaitForSingleObject(previous.p, 0) == WAIT_TIMEOUT) {
        section.reset();
        return false;
      }
    }
    if (InterlockedCompareExchange(&o.pid, own, old) != old) {
      section.reset();
      return false;
    }
    Description previous;
    if (ReadOffer(*section->shared, previous))
      generation = std::max(generation, previous.generation);
    generation =
        std::max(generation, unsigned(Load(section->shared->source.accepted)));
    InterlockedExchange(&o.enabled, 0);
    o.creation = Born(GetCurrentProcess());
    return true;
  }
  bool Active() const {
    return active && section &&
           section->shared->offer.generation == active->id &&
           unsigned(Load(section->shared->offer.failedRequest)) !=
               active->request;
  }
  void Reject(unsigned request, const char *why) {
    rejected = request;
    reason = why;
    if (section)
      InterlockedExchange(&section->shared->offer.failedRequest, LONG(request));
  }
  // Verify every pixel once per imported texture layout. This transfer is
  // independent of scene frames, and an incompatible driver stays on CPU.
  bool Qualify() {
    auto &o = section->shared->offer;
    if (unsigned(Load(o.qualifiedGeneration)) == active->id)
      return true;
    auto &slot = section->shared->slots[ProbeSlot];
    reason = "shared9_checking_texture_layout";
    if (!active->probeReadback.p) {
      if (!Change(slot, active->id, Ready, Reading))
        return false;
      D3D11_TEXTURE2D_DESC desc{};
      active->texture[ProbeSlot]->GetDesc(&desc);
      desc.Usage = D3D11_USAGE_STAGING;
      desc.BindFlags = desc.MiscFlags = 0;
      desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      result = device->CreateTexture2D(&desc, nullptr, active->probeReadback.Put());
      if (FAILED(result)) {
        Reject(active->request, "shared9_layout_probe_allocation_failed");
        return false;
      }
      context->CopyResource(active->probeReadback.p, active->texture[ProbeSlot].p);
      context->Flush();
      return false;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    result = context->Map(active->probeReadback.p, 0, D3D11_MAP_READ,
                          D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
    if (result == DXGI_ERROR_WAS_STILL_DRAWING)
      return false;
    if (FAILED(result)) {
      Reject(active->request, "shared9_layout_probe_map_failed");
      return false;
    }
    bool matched = true;
    for (unsigned y = 0; y < active->height && matched; ++y) {
      const auto *row = reinterpret_cast<const std::uint32_t *>(
          static_cast<const std::uint8_t *>(mapped.pData) + y * mapped.RowPitch);
      for (unsigned x = 0; x < active->width; ++x) {
        if ((row[x] ^ ProbePixel(x, y, active->width)) & 0x00ffffffu) {
          matched = false;
          break;
        }
      }
    }
    context->Unmap(active->probeReadback.p, 0);
    active->probeReadback.Reset();
    if (!matched) {
      Reject(active->request, "shared9_incompatible_texture_layout");
      return false;
    }
    Change(slot, active->id, Reading, Free);
    InterlockedExchange(&o.qualifiedGeneration, LONG(active->id));
    return true;
  }
  bool Tick() {
    if (!enabled || !process.p ||
        WaitForSingleObject(process.p, 0) != WAIT_TIMEOUT || !Connect())
      return false;
    auto &s = *section->shared;
    if (Load(s.offer.pid) != LONG(GetCurrentProcessId()))
      return false;
    InterlockedExchange(&s.offer.tick, LONG(GetTickCount()));
    InterlockedExchange(&s.offer.enabled, 1);
    if (active)
      active->Poll();
    for (auto it = retired.begin(); it != retired.end();) {
      if ((*it)->Poll())
        it = retired.erase(it);
      else
        ++it;
    }
    Request request;
    if (!ReadRequest(s, request))
      return false;
    if (active && active->request == request.id) {
      if (!Active() || !Qualify())
        return false;
      reason = "shared9_gpu_active";
      return true;
    }
    if (active) {
      retired.push_back(std::move(active));
      InterlockedIncrement(&s.offer.sequence);
      s.offer.generation = 0;
      MemoryBarrier();
      InterlockedIncrement(&s.offer.sequence);
    }
    if (!request.id || !ValidSize(request.width, request.height)) {
      reason = "shared9_waiting_for_source";
      return false;
    }
    if (rejected == request.id)
      return false;
    if (!opaque.Create(device)) {
      Reject(request.id, "shared9_copy_shader_unavailable");
      return false;
    }
    if (!SameAdapter(request.adapter, adapter)) {
      Reject(request.id, "shared9_adapter_mismatch");
      return false;
    }
    if (retired.size() >= 3) {
      Reject(request.id, "shared9_retirement_limit");
      return false;
    }
    auto next = std::make_shared<Generation>();
    next->section = section;
    next->id = ++generation;
    next->request = request.id;
    next->width = request.width;
    next->height = request.height;
    next->context.p = context;
    context->AddRef();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = request.width;
    desc.Height = request.height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
    D3D11_QUERY_DESC query{D3D11_QUERY_EVENT, 0};
    std::uint64_t handles[Slots]{};
    result = S_OK;
    for (unsigned i = 0; i < Slots && SUCCEEDED(result); ++i) {
      result = device->CreateTexture2D(&desc, nullptr, next->texture[i].Put());
      ContractsOn12::Object<IDXGIResource> resource;
      HANDLE handle = nullptr;
      if (SUCCEEDED(result))
        result = next->texture[i]->QueryInterface(
            __uuidof(IDXGIResource), reinterpret_cast<void **>(resource.Put()));
      if (SUCCEEDED(result))
        result = resource->GetSharedHandle(&handle);
      handles[i] = reinterpret_cast<std::uintptr_t>(handle);
      if (SUCCEEDED(result))
        result = device->CreateShaderResourceView(next->texture[i].p, nullptr,
                                                  next->srv[i].Put());
      if (SUCCEEDED(result))
        result = device->CreateQuery(&query, next->done[i].Put());
    }
    auto local = desc;
    local.MiscFlags = 0;
    for (unsigned i = 0; i < 6 && SUCCEEDED(result); ++i) {
      result = device->CreateTexture2D(&local, nullptr, next->image[i].Put());
      if (SUCCEEDED(result))
        result = device->CreateRenderTargetView(next->image[i].p, nullptr,
                                                next->rtv[i].Put());
    }
    Request checked;
    if (FAILED(result) || !ReadRequest(s, checked) ||
        checked.id != request.id) {
      Reject(request.id, "shared9_host_create_failed");
      return false;
    }
    InterlockedIncrement(&s.offer.sequence);
    s.offer.request = request.id;
    s.offer.generation = next->id;
    s.offer.width = request.width;
    s.offer.height = request.height;
    s.offer.format = 87;
    s.offer.adapter = adapter;
    std::memcpy(s.offer.handles, handles, sizeof(handles));
    for (auto &slot : s.slots) {
      InterlockedExchange64(reinterpret_cast<volatile LONG64 *>(&slot),
                            LONG64(std::uint64_t(next->id) << 32));
    }
    InterlockedExchange(&s.offer.failedRequest, 0);
    InterlockedExchange(&s.offer.qualifiedGeneration, 0);
    active = std::move(next);
    MemoryBarrier();
    InterlockedIncrement(&s.offer.sequence);
    reason = "shared9_textures_offered";
    return false;
  }
  bool Claim(unsigned slot, unsigned epoch, const VRIPC::EyeMetadata &expected,
             unsigned eye) {
    if (!Active() || slot >= Slots || eye > 1)
      return false;
    auto &s = section->shared->slots[slot];
    if (!Change(s, active->id, Ready, Reading))
      return false;
    if (s.epoch != epoch || !(s.mask & (1u << eye)) ||
        std::memcmp(&s.metadata, &expected, sizeof(expected)) ||
        expected.width != active->width || expected.height != active->height) {
      Change(s, active->id, Reading, Ready);
      return false;
    }
    return true;
  }
  bool ReadLatestPair(const DWORD minimum[2], VRIPC::EyeMetadata metadata[2],
                      ID3D11Texture2D *output[2],
                      ID3D11Texture2D *const preserve[2],
                      ID3D11Texture2D *const presented[2]) {
    if (!Tick())
      return false;
    auto &shared = *section->shared;
    const unsigned epoch[2] = {
        static_cast<unsigned>(Load(shared.source.cpuEpoch[0])),
        static_cast<unsigned>(Load(shared.source.cpuEpoch[1]))};
    struct Candidate {
      bool valid = false;
      VRIPC::EyeMetadata meta{};
    } candidates[Slots];
    for (unsigned index = 0; index < Slots; ++index) {
      const unsigned eye = index / PerEye;
      const auto &slot = shared.slots[index];
      if (Load(slot.state) != Ready || slot.generation != active->id ||
          slot.epoch != epoch[eye])
        continue;
      const auto serial = slot.serial;
      const auto meta = slot.metadata;
      const auto mask = slot.mask;
      MemoryBarrier();
      std::size_t bytes = 0;
      if (Load(slot.state) != Ready || slot.generation != active->id ||
          serial != slot.serial || mask != (1u << eye) ||
          meta.poseValid != VRIPC::kSceneFrame || !meta.frameId ||
          (meta.frameId & 1) != eye || meta.frameId <= seen[eye] ||
          static_cast<LONG>(meta.tick - minimum[eye]) < 0 ||
          meta.width != active->width || meta.height != active->height ||
          !VRIPC::ImageBytes(meta.width, meta.height, meta.stride, bytes))
        continue;
      candidates[index] = {true, meta};
    }
    unsigned chosen[2] = {Slots, Slots};
    for (unsigned left = 0; left < PerEye; ++left)
      for (unsigned right = PerEye; right < Slots; ++right) {
        const auto &a = candidates[left];
        const auto &b = candidates[right];
        if (!a.valid || !b.valid || a.meta.frameId + 1 != b.meta.frameId ||
            FrameMetrics::TickGap(a.meta.tick, b.meta.tick) > 100 ||
            !SamePose(a.meta, b.meta))
          continue;
        if (chosen[0] == Slots ||
            a.meta.frameId > candidates[chosen[0]].meta.frameId) {
          chosen[0] = left;
          chosen[1] = right;
        }
      }
    if (chosen[0] == Slots)
      return false;
    if (!Claim(chosen[0], epoch[0], candidates[chosen[0]].meta, 0))
      return false;
    if (!Claim(chosen[1], epoch[1], candidates[chosen[1]].meta, 1)) {
      Change(shared.slots[chosen[0]], active->id, Reading, Ready);
      return false;
    }
    unsigned copied = 0;
    ID3D11Texture2D *images[2]{};
    for (unsigned eye = 0; eye < 2; ++eye) {
      const unsigned slot = chosen[eye], end = 3 * (eye + 1);
      unsigned target = 3 * eye;
      while (target < end && (active->image[target].p == preserve[eye] ||
                              active->image[target].p == presented[eye]))
        ++target;
      if (target == end ||
          !opaque.Draw(context, active->srv[slot].p, active->rtv[target].p,
                       active->width, active->height))
        break;
      active->FinishRead(slot);
      images[eye] = active->image[target].p;
      ++copied;
    }
    if (copied)
      context->Flush();
    if (copied != 2 || FAILED(device->GetDeviceRemovedReason())) {
      for (const auto slot : chosen)
        Change(shared.slots[slot], active->id, Reading, Ready);
      Reject(active->request, "shared9_host_copy_failed");
      return false;
    }
    if (epoch[0] != static_cast<unsigned>(Load(shared.source.cpuEpoch[0])) ||
        epoch[1] != static_cast<unsigned>(Load(shared.source.cpuEpoch[1])))
      return false;
    for (unsigned eye = 0; eye < 2; ++eye) {
      metadata[eye] = candidates[chosen[eye]].meta;
      output[eye] = images[eye];
      seen[eye] = metadata[eye].frameId;
      ++copies;
      bytesAvoided +=
          std::uint64_t(metadata[eye].stride) * metadata[eye].height;
    }
    ++pairs;
    return true;
  }
};
} // namespace ContractsDxvk
