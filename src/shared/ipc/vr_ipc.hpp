#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cwchar>
#include <cstring>

// Fixed-width, pointer-free ABI shared by the x86 game and x64 Meta host.
// Sequence is odd during a write; reader accepts matching even values only.
// Layout follows the proven Hitman Blood Money VR transport; only the names,
// magic and frame-kind set differ. Keep sizeof/offsetof asserts in sync.
namespace VRIPC {
constexpr std::uint32_t kMagic=0x43565248;
// v6 realigns the eye array after the v5 tracking block broke 16-byte
// alignment (aligned SSE stores in Publish faulted on misaligned metadata).
// v7 reserves capability bits above the low-byte input context. Reject old
// hosts which would otherwise treat native capability flags as a menu.
// v8 supports the full bounded D3D8 image range. The large pointer-free
// section reserves address space; only metadata and published pixels commit.
constexpr std::uint32_t kVersion=8;
// Scene frames carry a tracked stereo view (game renders alternating eyes);
// kUiFrame stays the monoscopic flat-panel fallback (StereoMode=0).
constexpr std::uint32_t kSceneFrame=1,kUiFrame=2,kScopeFrame=3,kContextFrame=4;
constexpr LONG kInputUnknown=0,kInputMenu=1,kInputGame=2,kInputSuspended=3,kInputInventory=4,kInputMap=5;
constexpr LONG kInputContextMask=0xff,kInputNativeInteractions=0x100;
constexpr LONG kInputNativeReload=0x200; // Raw X/A are owned by the per-hand reload adapter.
constexpr std::uint32_t kMaxWidth=8192,kMaxHeight=8192;
constexpr std::size_t kMaxImageBytes=std::size_t(kMaxWidth)*kMaxHeight*4;
// Optional, backwards-compatible use of the v8 eye's reserved words. Only
// publishers advertising this exact tag participate in the upload lease.
constexpr std::uint32_t kDirectUploadLease=0x554c0001;

#pragma pack(push,8)
struct EyeMetadata {
    std::uint32_t width,height,stride,tick;
    std::uint64_t frameId;
    double sensorTime;
    // Head pose in tracking space at source rendering time: x,y,z,w then xyz.
    float headOrientation[4];
    float headPosition[3];
    // Actual rendered projection tangents: left,right,up,down. All positive.
    float fov[4];
    // 1=stereo scene, 2=mono UI, 3=full-view mono scope, 4=native context list.
    std::uint32_t poseValid;
};
struct alignas(64) EyeFrame {
    volatile LONG sequence;
    volatile LONG uploadLease; // 0=free, -1=producer, positive=host PID
    std::uint32_t uploadFeatures,reserved;
    EyeMetadata metadata;
    alignas(16) std::uint8_t pixels[kMaxImageBytes];
};
struct alignas(64) SharedFrames {
    std::uint32_t magic,version,bytes,gamePid;
    volatile LONG captureEnabled,shutdown,hostReady,hostError;
    volatile LONG hostSubmittedFrames,hostVisible,hostHmdPresent,hostHeartbeatTick;
    // Published before hostReady=1; immutable for a given host session.
    float eyeOffset[2][3];
    float eyeFov[2][4];
    std::uint32_t recommendedWidth[2],recommendedHeight[2];
    // Panel placement in millimetres; zero keeps the host defaults.
    volatile LONG panelWidthMm,panelDistanceMm;
    // Version 6: host->game live tracking for in-process stereo steering.
    // trackingTick uses GetTickCount; a reader younger than 250 ms may steer.
    volatile LONG trackingTick;
    float trackingOrientation[4]; // x,y,z,w in LibOVR space
    float trackingPosition[3];    // metres, floor-level origin
    volatile LONG recenterRequest,recenterAck;
    // Padding keeps eyes 64-byte aligned; EyeFrame stores use aligned SSE.
    volatile LONG inputContext;
    volatile LONG trackingSequence;
    // Game->host heading relative to the native WASD axes, radians toward right.
    volatile LONG movementSequence,movementTick;
    float movementYaw;
    // Part of the same movementSequence snapshot; signed native turn error
    // (radians toward right). Camera compensates observed automatic yaw.
    float bodyTurn;
    EyeFrame eyes[2];
};
#pragma pack(pop)
static_assert(sizeof(LONG)==4,"IPC requires 32-bit interlocked integers");
static_assert(sizeof(EyeMetadata)==80,"IPC metadata ABI changed");
static_assert(offsetof(EyeFrame,metadata)==16,"IPC metadata alignment changed");
static_assert(offsetof(SharedFrames,eyes)==192,"IPC header ABI changed");
static_assert(offsetof(EyeFrame,pixels)==96&&sizeof(EyeFrame)==268435584,"IPC eye ABI changed");
static_assert(sizeof(SharedFrames)==536871360,"IPC mapping ABI changed");
static_assert(offsetof(EyeFrame,uploadLease)==4&&offsetof(EyeFrame,uploadFeatures)==8,"Optional upload lease ABI changed");
struct UploadLease {
    EyeFrame* frame=nullptr;
    UploadLease(EyeFrame& eye,LONG owner){if(owner&&InterlockedCompareExchange(&eye.uploadLease,owner,0)==0)frame=&eye;}
    ~UploadLease(){if(frame)InterlockedExchange(&frame->uploadLease,0);}
    explicit operator bool()const{return frame!=nullptr;}
    UploadLease(const UploadLease&)=delete;UploadLease& operator=(const UploadLease&)=delete;
};
inline void MappingName(wchar_t* out,std::size_t count,DWORD pid) {
    swprintf(out,count,L"Local\\ContractsVR-%lu",pid);
}
inline bool Compatible(const SharedFrames* shared,DWORD pid){
    return shared&&shared->magic==kMagic&&shared->version==kVersion&&
        shared->bytes==sizeof(SharedFrames)&&shared->gamePid==pid;
}
inline bool ImageBytes(std::uint32_t width,std::uint32_t height,std::uint32_t stride,std::size_t& bytes){
    bytes=0;
    if(!width||!height||width>kMaxWidth||height>kMaxHeight||stride!=width*4)return false;
    bytes=std::size_t(stride)*height;return bytes<=kMaxImageBytes;
}
inline bool CommitRange(void* address,std::size_t bytes){
    if(!address||!bytes){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    static const std::size_t page=[](){SYSTEM_INFO info{};GetSystemInfo(&info);return std::size_t(info.dwPageSize);}();
    const auto first=reinterpret_cast<std::uintptr_t>(address);
    const auto begin=first-first%page;
    if(bytes>SIZE_MAX-first||first+bytes>SIZE_MAX-(page-1)){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    const auto end=(first+bytes+page-1)/page*page;
    return VirtualAlloc(reinterpret_cast<void*>(begin),end-begin,MEM_COMMIT,PAGE_READWRITE)!=nullptr;
}
inline bool CommitHeaders(SharedFrames* shared){
    if(!shared||!CommitRange(shared,offsetof(SharedFrames,eyes)))return false;
    for(auto& eye:shared->eyes)if(!CommitRange(&eye,offsetof(EyeFrame,pixels)))return false;
    return true;
}
// committed is producer-local high-water state, never a cross-process pointer.
// Previously published pages stay committed across resolution/F9 changes so
// an in-flight reader cannot fault while it rejects a changed sequence.
inline bool CommitEyePixels(EyeFrame& eye,std::size_t bytes,std::size_t& committed){
    if(!bytes||bytes>kMaxImageBytes||committed>kMaxImageBytes){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    if(bytes<=committed)return true;
    if(!CommitRange(eye.pixels+committed,bytes-committed))return false;
    committed=bytes;return true;
}
inline HANDLE CreateSection(const wchar_t* name){
    HANDLE created=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE|SEC_RESERVE,0,sizeof(SharedFrames),name);
    if(created&&GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(created);SetLastError(ERROR_ALREADY_EXISTS);return nullptr;}
    return created;
}
inline bool CreateMapping(const wchar_t* name,DWORD pid,HANDLE& handle,SharedFrames*& shared){
    handle=nullptr;shared=nullptr;
    const auto created=CreateSection(name);
    if(!created)return false;
    auto* view=static_cast<SharedFrames*>(MapViewOfFile(created,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedFrames)));
    if(!view||!CommitHeaders(view)){
        const DWORD error=GetLastError();if(view)UnmapViewOfFile(view);CloseHandle(created);SetLastError(error);return false;
    }
    std::memset(view,0,offsetof(SharedFrames,eyes));
    for(auto& eye:view->eyes)std::memset(&eye,0,offsetof(EyeFrame,pixels));
    view->version=kVersion;view->bytes=sizeof(SharedFrames);view->gamePid=pid;
    MemoryBarrier();view->magic=kMagic;handle=created;shared=view;return true;
}
}
