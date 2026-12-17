#include "launcher/contracts_steamvr_audio.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstddef>

namespace {
unsigned checks=0,initializes=0,shutdowns=0,queries=0,interfaces=0;
bool initFails=false,interfaceFails=false,propertyFails=false,unterminated=false;
struct System {void** table;} fakeSystem{};
const char* endpoint="{0.0.0.00000000}.{fixture-headset-id}";
void Check(bool okay,const char* text){++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
std::uint32_t VR_CALLTYPE Initialize(vr::EVRInitError* error,vr::EVRApplicationType type,const char* startup){++initializes;Check(type==vr::VRApplication_Background&&startup==nullptr,"audio query uses Background without scene/launch startup info");*error=initFails?vr::VRInitError_Init_NoServerForBackgroundApp:vr::VRInitError_None;return 1;}
void VR_CALLTYPE Shutdown(){++shutdowns;}
void* VR_CALLTYPE Interface(const char* name,vr::EVRInitError* error){++interfaces;Check(!std::strcmp(name,"IVRSystem_026"),"exact upstream IVRSystem ABI requested");*error=interfaceFails?vr::VRInitError_Init_InterfaceNotFound:vr::VRInitError_None;return interfaceFails?nullptr:&fakeSystem;}
std::uint32_t Property(System* self,vr::TrackedDeviceIndex_t device,vr::ETrackedDeviceProperty property,char* value,std::uint32_t size,vr::ETrackedPropertyError* error){++queries;Check(self==&fakeSystem&&device==0&&property==vr::Prop_Audio_DefaultPlaybackDeviceId_String&&static_cast<unsigned>(property)==2300,"actual IVRSystem virtual call reads only HMD playback identifier");const auto count=static_cast<std::uint32_t>(std::strlen(endpoint)+1);Check(size>=count,"audio output buffer bounded and large enough");std::memcpy(value,endpoint,count);if(unterminated)value[count-1]='x';*error=propertyFails?vr::TrackedProp_UnknownProperty:vr::TrackedProp_Success;return count;}
}
int main(){
    // Construct only the called virtual slot using the compiler's upstream
    // IVRSystem member-pointer ABI. Read executes the real production virtual
    // call; no runtime, scene session, audio API, registry or headset is used.
    const auto method=&vr::IVRSystem::GetStringTrackedDeviceProperty;
    struct Member {std::uintptr_t address;std::ptrdiff_t adjust;};static_assert(sizeof(method)==sizeof(Member),"x64 MinGW virtual member-pointer ABI");
    Member member{};std::memcpy(&member,&method,sizeof(member));Check((member.address&1)&&!member.adjust,"upstream IVRSystem property method is a direct virtual slot");
    const auto slot=(member.address-1)/sizeof(void*);std::array<void*,128> table{};Check(slot<table.size(),"bounded upstream virtual method slot");table[slot]=reinterpret_cast<void*>(&Property);fakeSystem.table=table.data();
    ContractsSteamVRAudio::Api api{&Initialize,&Shutdown,&Interface};
    auto result=ContractsSteamVRAudio::Read(api);Check(result.endpoint==L"{0.0.0.00000000}.{fixture-headset-id}"&&result.error.empty(),"exact headset endpoint returned");Check(initializes==1&&interfaces==1&&queries==1&&shutdowns==1,"successful utility initialization is shut down exactly once");
    initFails=true;result=ContractsSteamVRAudio::Read(api);Check(result.endpoint.empty()&&!result.error.empty()&&shutdowns==1&&interfaces==1,"unavailable Background server never starts a scene or shuts down an unowned init");initFails=false;
    interfaceFails=true;result=ContractsSteamVRAudio::Read(api);Check(result.endpoint.empty()&&shutdowns==2&&queries==1,"missing exact interface releases only its owned init");interfaceFails=false;
    propertyFails=true;result=ContractsSteamVRAudio::Read(api);Check(result.endpoint.empty()&&shutdowns==3,"unknown HMD property cannot invent an endpoint");propertyFails=false;
    unterminated=true;result=ContractsSteamVRAudio::Read(api);Check(result.endpoint.empty()&&shutdowns==4,"malformed unterminated runtime identifier fails closed");unterminated=false;
    const auto previous=initializes;result=ContractsSteamVRAudio::Read({});Check(result.endpoint.empty()&&initializes==previous,"missing exports cannot initialize the runtime");
    Check(ContractsSteamVRAudio::ReadInstalled(L"runtime.json").endpoint.empty(),"relative installed runtime cannot load an unrelated OpenVR library");
    std::printf("SteamVR headset audio: %u checks passed; real IVRSystem virtual dispatch, Background-only init and exact owned shutdown.\n",checks);
}
