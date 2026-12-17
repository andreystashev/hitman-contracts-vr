// Execute production initialization/adapters against private native-like
// memory and rejoin stubs. No game, real hooks, runtime, input or named IPC.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
namespace {
HMODULE fixtureImage=nullptr;void* fixtureMapping=nullptr;
HMODULE WINAPI FixtureModule(LPCWSTR name){return fixtureImage?fixtureImage:GetModuleHandleW(name);}
HANDLE WINAPI FixtureCreateMapping(HANDLE,LPSECURITY_ATTRIBUTES,DWORD,DWORD,DWORD,LPCWSTR){return reinterpret_cast<HANDLE>(47);}
LPVOID WINAPI FixtureMapView(HANDLE,DWORD,DWORD,DWORD,SIZE_T){return fixtureMapping;}
}
#define GetModuleHandleW FixtureModule
#define CreateFileMappingW FixtureCreateMapping
#define MapViewOfFile FixtureMapView
#include "game/hud/native_ui.cpp"
#undef GetModuleHandleW
#undef CreateFileMappingW
#undef MapViewOfFile
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <initializer_list>
#include <array>
namespace {
struct FakeHook {void* target=nullptr;void* detour=nullptr;std::array<unsigned char,5> original{};bool enabled=false;};
std::array<FakeHook,8> fakeHooks{};bool fakeHooksActive=false;unsigned fakeHookEnables=0;
}
extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID target,LPVOID detour,LPVOID* original){
    if(!fakeHooksActive)return MH_ERROR_UNSUPPORTED_FUNCTION;
    for(const auto& hook:fakeHooks)if(hook.target==target)return MH_ERROR_ALREADY_CREATED;
    for(auto& hook:fakeHooks)if(!hook.target){hook.target=target;hook.detour=detour;std::memcpy(hook.original.data(),target,5);if(original)*original=target;return MH_OK;}
    return MH_ERROR_MEMORY_ALLOC;
}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID target){
    if(fakeHooksActive)for(auto& hook:fakeHooks)if(hook.target==target){
        // Real MinHook changes the entry bytes; a no-op mock missed the
        // production regression where another installer rechecked them.
        const unsigned char detour[5]={0xE9,1,2,3,4};std::memcpy(target,detour,sizeof(detour));hook.enabled=true;++fakeHookEnables;return MH_OK;
    }
    return MH_ERROR_NOT_CREATED;
}
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID target){
    if(fakeHooksActive)for(auto& hook:fakeHooks)if(hook.target==target){std::memcpy(target,hook.original.data(),5);hook={};return MH_OK;}
    return MH_ERROR_NOT_CREATED;
}
namespace NativeVisibility {bool ActiveForDraw(std::uintptr_t){return false;}}
namespace NativeRig {bool VisualSnapshot(VisualFrame&){return false;}}
namespace NativeCamera {Frame fixtureFrame{};Frame CurrentFrame(){return fixtureFrame;}bool fixtureCinematic=false;bool CinematicActive(){return fixtureCinematic;}long fixtureContext=VRIPC::kInputGame;long InputContext(){return fixtureContext;}bool ActionViewActive(){return false;}}
namespace NativeHands {bool GetVisualTargets(VisualTargets&){return false;}}
namespace NativeInteractions {
bool fixtureWheelAvailable=false;
std::uintptr_t fixtureWheelPlayer=0;
bool WheelAvailable(){return fixtureWheelAvailable;}
Stats Snapshot(){return {};}
void SetWheelPreview(std::uintptr_t player){fixtureWheelPlayer=player;}
void ObserveNativeMenu(std::uintptr_t){}
void ObserveActionMenu(std::uintptr_t){}
void ObserveScriptedItemAction(std::uintptr_t){}
ContainerAction AvailableContainerAction(std::uintptr_t){return ContainerAction::None;}
void RequestContainerAction(std::uintptr_t,ContainerAction){}
InventoryWheel::View WheelView(){return {};}
bool ReadPickupHint(PickupHint&){return false;}
bool ReplacesPickup(std::uint32_t){return false;}
void ObserveSavedInventory(){}
bool ReadEquipment(std::uintptr_t,int,Equipment&){return false;}
bool ReadWheelEquipment(std::uintptr_t,std::uint32_t,Equipment&){return false;}
}
namespace NativeBriefing {bool Navigate(std::uintptr_t,std::uintptr_t,unsigned){return false;}}
namespace NativeMenuNavigation {
unsigned calls=0,lastCode=0;bool result=false;
Window fixtureWindow{};
bool Snapshot(std::uintptr_t,Window& window){window=fixtureWindow;return window.root!=0;}
void ForgetFocus(){}
void UpdateControllerOwnership(std::uintptr_t,bool,bool,bool){}
std::uintptr_t fixtureCursorGeometry=0,restoredCursorGeometry=0;bool fixtureControllerChange=false;
bool IsCursorGeometry(std::uintptr_t,std::uintptr_t geometry){return geometry&&geometry==fixtureCursorGeometry;}
bool ControllerCursorVisibilityChange(){return fixtureControllerChange;}
void RestoreCursorVisibility(std::uintptr_t,std::uintptr_t geometry){restoredCursorGeometry=geometry;}
bool Navigate(std::uintptr_t,unsigned code,std::uint32_t){++calls;lastCode=code;return result;}
}
namespace NativeScope {bool Active(){return false;}bool PanelActive(){return false;}std::uintptr_t PanelEntity(){return 0;}bool ExitPanel(std::uintptr_t){return false;}}
namespace NativeAimUI {bool fixtureReticleHidden=false;bool ShouldSkipNativeReticle(void*,unsigned index){return fixtureReticleHidden&&(index==43||index==44);}}
namespace VRBridge {
bool fixtureRequested=true,fixtureReady=true;
bool Requested(){return fixtureRequested;}
bool Ready(){
    __asm__ __volatile__("fninit\n\tfld1\n\tpxor %%xmm0,%%xmm0\n\tpxor %%xmm1,%%xmm1\n\tpxor %%xmm2,%%xmm2\n\tpxor %%xmm3,%%xmm3\n\tpxor %%xmm4,%%xmm4\n\tpxor %%xmm5,%%xmm5\n\tpxor %%xmm6,%%xmm6\n\tpxor %%xmm7,%%xmm7\n\t":::"xmm0","xmm1","xmm2","xmm3","xmm4","xmm5","xmm6","xmm7");
    return fixtureReady;
}
}
struct alignas(16) State {std::uint32_t regs[9]{};std::uint8_t pad[12]{};alignas(16)std::uint8_t fx[512]{};};
static_assert(offsetof(State,fx)==48,"ABI fixture alignment");
extern "C" {
State* NativeUIAbiOutput=nullptr;
void* NativeUIAbiFunction=nullptr;
unsigned NativeUIAbiIndex=0;
std::uintptr_t NativeUIAbiHud=0;
std::uint16_t NativeUIAbiControl=0x077F;
alignas(16)std::uint32_t NativeUIAbiPattern[32]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
__attribute__((naked)) void NativeUIAbiOriginal(){__asm__ __volatile__("movl $0x12345678,%eax\n\tcmpl $1,%eax\n\tret\n\t");}
__attribute__((naked)) void NativeUIAbiSkip(){__asm__ __volatile__("movl $0x87654321,%eax\n\tcmpl $1,%eax\n\tret\n\t");}
__attribute__((naked)) void NativeUIAbiRun(){
    __asm__ __volatile__(
        "pushfl\n\tpushl %ebp\n\tpushl %ebx\n\tpushl %esi\n\tpushl %edi\n\tfninit\n\tfldpi\n\tfldcw _NativeUIAbiControl\n\t"
        "movups _NativeUIAbiPattern,%xmm0\n\tmovups _NativeUIAbiPattern+16,%xmm1\n\tmovups _NativeUIAbiPattern+32,%xmm2\n\tmovups _NativeUIAbiPattern+48,%xmm3\n\t"
        "movups _NativeUIAbiPattern+64,%xmm4\n\tmovups _NativeUIAbiPattern+80,%xmm5\n\tmovups _NativeUIAbiPattern+96,%xmm6\n\tmovups _NativeUIAbiPattern+112,%xmm7\n\t"
        "movl $0x11223344,%eax\n\tmovl _NativeUIAbiIndex,%ecx\n\tmovl $0x22334455,%edx\n\tmovl $0x33445566,%ebx\n\t"
        "movl $0x44556677,%ebp\n\tmovl _NativeUIAbiHud,%esi\n\tmovl $0x778899AA,%edi\n\tcall *_NativeUIAbiFunction\n\t"
        "pushfl\n\tpushal\n\tmovl %esp,%esi\n\tmovl _NativeUIAbiOutput,%edi\n\tmovl $9,%ecx\n\trep movsl\n\t"
        "movl _NativeUIAbiOutput,%eax\n\tfxsave 48(%eax)\n\taddl $36,%esp\n\tfninit\n\t"
        "popl %edi\n\tpopl %esi\n\tpopl %ebx\n\tpopl %ebp\n\tpopfl\n\tret\n\t");
}
}
namespace {unsigned checks=0;void Check(bool ok,const char* label){++checks;if(!ok){std::fprintf(stderr,"FAIL: %s\n",label);std::exit(1);}}}
namespace {
unsigned captionBuilds=0,captionClears=0;
std::uintptr_t captionStream=0;
template<class T>void CaptionPut(void* bytes,unsigned offset,const T& value){
    std::memcpy(static_cast<unsigned char*>(bytes)+offset,&value,sizeof(value));
}
bool __thiscall BuildCaptionFixture(void* widget){
    ++captionBuilds;
    CaptionPut(widget,0x30,captionStream);
    CaptionPut(widget,0x34,9u);
    return true;
}
void __thiscall ClearCaptionFixture(void*){++captionClears;}
struct OptionText {const char* caption=nullptr;Vec3 position{};unsigned light=0;};
std::array<OptionText,5> optionText{};
unsigned optionTextCount=0;
void __thiscall CaptureOptionText(void* widget,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t position,unsigned){
    Check(optionTextCount<optionText.size()&&frontendDraw,"VR settings draws each native text part once");
    auto& entry=optionText[optionTextCount++];
    Read(reinterpret_cast<std::uintptr_t>(widget)+0xA1,entry.caption);
    Read(position,entry.position);
    entry.light=frontendDraw->textLight;
}
void PhysicalReloadOption(void* source){
    using namespace NativeMenuNavigation;
    wchar_t temporary[MAX_PATH]{};
    Check(GetTempPathW(MAX_PATH,temporary)!=0,"temporary folder for native menus");
    const auto folder=std::wstring(temporary)+L"contracts-native-options-"+std::to_wstring(GetCurrentProcessId());
    Check(CreateDirectoryW(folder.c_str(),nullptr)!=FALSE,"private native menu INI folder");
    ContractsVRSettings::Initialize(folder.c_str());
    std::array<unsigned char,0x1C8> manager{};
    std::array<unsigned char,0x60> root{},sourceGeometry{},rootGeometry{};
    constexpr char control[32]="2Controls";
    auto* owner=&rootGeometry;
    CaptionPut(owner,4,reinterpret_cast<std::uintptr_t>(control));
    CaptionPut(source,8,reinterpret_cast<std::uintptr_t>(sourceGeometry.data()));
    CaptionPut(root.data(),8,reinterpret_cast<std::uintptr_t>(rootGeometry.data()));
    CaptionPut(sourceGeometry.data(),0x54,reinterpret_cast<std::uintptr_t>(owner));
    CaptionPut(sourceGeometry.data(),0x50,reinterpret_cast<std::uintptr_t>(rootGeometry.data()));
    fixtureWindow={reinterpret_cast<std::uint32_t>(manager.data()),reinterpret_cast<std::uint32_t>(root.data())};
    vrOptions={fixtureWindow.manager,fixtureWindow.root,{{{200,120,0},{200,144,0},{200,168,0}}},7};
    vrOptions.open=true;
    frontendLayout={NativeFrontendLayout::Screen::Main,{1920,1080},vrOptions.root};
    const auto press=[&](unsigned code){return OptionsDispatchHook(manager.data(),nullptr,4,code,0,0);};
    Check(press(Down)&&vrOptions.selected==VRSettingsReload,"Down from Crosshair selects Physical reload");
    originalTextEmit=&CaptureOptionText;
    Check(DrawOptionsMenu(reinterpret_cast<std::uintptr_t>(source),0,0,0,{200,168,0},"Normal",0)&&optionTextCount==5,
          "the native submenu emits Crosshair, Physical reload and Back");
    Check(!std::strcmp(optionText[0].caption,"Crosshair")&&!std::strcmp(optionText[2].caption,"Physical reload")&&
          !std::strcmp(optionText[3].caption,"On")&&!std::strcmp(optionText[4].caption,"Back")&&optionText[2].position.y==144.f&&
          optionText[2].light==255&&optionText[0].light==163&&optionText[4].light==163,
          "Physical reload is enabled by default and highlighted directly below Crosshair");
    Check(press(Left)&&!ContractsVRSettings::PhysicalReload()&&!ContractsVRSettings::Crosshair()&&vrOptions.open,
          "controller selection disables physical reload independently of Crosshair");
    frontendLayout.vrSettingsDrawn=false;optionTextCount=0;
    Check(DrawOptionsMenu(reinterpret_cast<std::uintptr_t>(source),0,0,0,{200,168,0},"Normal",0)&&
          optionTextCount==5&&!std::strcmp(optionText[3].caption,"Off"),"the next menu draw immediately displays the disabled setting");
    CaptionPut(manager.data(),0x5C,360.f);CaptionPut(manager.data(),0x60,144.f);
    Check(press(1)&&vrOptions.selected==VRSettingsReload&&ContractsVRSettings::PhysicalReload(),
          "clicking the Physical reload row re-enables it through the same settings action");
    Check(press(Down)&&vrOptions.selected==VRSettingsBack&&press(Confirm)&&!vrOptions.open,
          "Back remains the following row and closes the submenu");
    originalTextEmit=nullptr;frontendLayout={};vrOptions={};vrOptionCaptions={};fixtureWindow={};
    DeleteFileW((folder+L"\\vr.ini").c_str());RemoveDirectoryW(folder.c_str());
}
void CaptionArenaLifetime(){
    auto* module=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x400000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(module!=nullptr,"private native image for ZText ownership");
    const auto savedImage=image;
    image=reinterpret_cast<std::uintptr_t>(module);
    std::array<unsigned char,0x18C0> engine{};
    std::array<unsigned char,0xAE0> database{};
    std::array<unsigned char,0xA8> renderer{},allocator{};
    std::array<unsigned char,0x3410> bins{};
    std::array<std::uintptr_t,11> allocatorTable{};
    std::array<unsigned char,0x12D> source{};
    CaptionPut(module,0x393DDC,reinterpret_cast<std::uintptr_t>(engine.data()));
    CaptionPut(engine.data(),0xA5,reinterpret_cast<std::uintptr_t>(database.data()));
    CaptionPut(database.data(),0xAD8,std::uintptr_t(0x1234));
    CaptionPut(engine.data(),0x18AE,reinterpret_cast<std::uintptr_t>(renderer.data()));
    CaptionPut(renderer.data(),0x18,std::uintptr_t(0x5678));
    CaptionPut(engine.data(),0x1719,reinterpret_cast<std::uintptr_t>(renderer.data()));
    CaptionPut(renderer.data(),0,image+0x32B110);
    CaptionPut(renderer.data(),0x9E,reinterpret_cast<std::uintptr_t>(allocator.data()));
    CaptionPut(allocator.data(),0,reinterpret_cast<std::uintptr_t>(allocatorTable.data()));
    allocatorTable[0x1C/4]=image+0x2B3230;
    allocatorTable[0x28/4]=image+0x2B33A0;
    CaptionPut(allocator.data(),0x90,reinterpret_cast<std::uintptr_t>(bins.data()));
    constexpr std::uintptr_t oldBase=0x2a3c8000,newBase=0x2aa2b050;
    CaptionPut(allocator.data(),0x94,oldBase);
    CaptionPut(bins.data(),0x3404,14u);CaptionPut(bins.data(),0x3408,256u);
    CaptionPut(source.data(),0,image+0x31C738);
    CaptionPut(source.data(),8,std::uintptr_t(0x5432));
    CaptionPut(source.data(),0x125,std::uintptr_t(0x8765));
    captionTable[0]=1;
    captionTable[0x13C/4]=reinterpret_cast<std::uintptr_t>(&ClearCaptionFixture);
    captionTable[0x15C/4]=reinterpret_cast<std::uintptr_t>(&BuildCaptionFixture);
    NativeCaption caption;
    captionStream=0x2a3c8400; // Pointer freed in the crash dump.
    Check(PrepareCaption(caption,reinterpret_cast<std::uintptr_t>(source.data()),"Silverballer")&&
          PrepareCaption(caption,reinterpret_cast<std::uintptr_t>(source.data()),"Silverballer")&&
          captionBuilds==1&&captionClears==0,"the existing caption is reused inside its live arena");
    CaptionPut(allocator.data(),0x94,newBase);
    captionStream=newBase+0x400;
    Check(PrepareCaption(caption,reinterpret_cast<std::uintptr_t>(source.data()),"Silverballer")&&
          captionBuilds==2&&captionClears==0,"same renderer with a new arena abandons the old stream without invoking native Clear");
    Check(PrepareCaption(caption,reinterpret_cast<std::uintptr_t>(source.data()),"Cancel")&&
          captionBuilds==3&&captionClears==1,"a changed caption releases its live native streams");
    CaptionPut(caption.widget.data(),0x40,newBase-1);CaptionPut(caption.widget.data(),0x38,1u);
    Check(PrepareCaption(caption,reinterpret_cast<std::uintptr_t>(source.data()),"Cancel")&&
          captionBuilds==4&&captionClears==1,"a stale batch stream never reaches Clear even with a matching arena");
    PhysicalReloadOption(source.data());
    captionTable={};image=savedImage;VirtualFree(module,0,MEM_RELEASE);
}
void ActionHookInitialization(){
    // Independent retail entry fixtures. Run the actual Initialize path with
    // a private mapping and a fake MinHook that really overwrites entry bytes.
    struct Signature {unsigned rva;const char* bytes;};
    const Signature signatures[]={
        {0x189400,"8b 44 24 04 85 c0 7d 0c c7 81 b4 0c 00 00 00 00 00 00"},
        {0x1895A0,"d9 81 b8 0c 00 00 d8 1d 5c 2f 71 00"},
        {0x111DD0,"51 a1 dc 3d 79 00 56 8b f1 8a 8e 9a 0b 00 00 84 c9 57 75 17"},
        {0x299A0,"8b 49 04 e9 c8 5b 00 00"},
        {0x14EFA0,"56 8b f1 8b 46 6c 83 f8 02 72 45 8b 8e 7c 26 00 00 41"},
        {0x14F000,"56 8b f1 83 7e 6c 02 72 47 8b 86 7c 26 00 00 85 c0 74 3d"},
        {0x14EFE3,"89 96 7c 26 00 00 5e ff a0 b4 00 00 00"},
        {0x14F043,"89 96 7c 26 00 00 5e ff a0 b4 00 00 00"},
        {0x15ADD6,"6a 40 50 8d 84 24 20 01 00 00 50"},
        {0x15AE01,"c7 84 24 14 01 00 00 00 00 00 00 8b 11"},
        {0x14EAC0,"8b 81 7c 26 00 00 33 d2 89 91 7c 26 00 00"},
        {0x14F3D0,"8b 44 24 04 39 41 6c 76 0a 8d 04 c0 8d 44 c1 70"},
        {0x14F060,"83 ec 10 53 55 56 8b f1 8a 8e 04 27 00 00"},
        {0x111EE0,"51 53 55 8b e9 8a 85 98 0b 00 00 84 c0 56 57"},
        {0x11204B,"5f 5e 5d 5b 59 c2 04 00"},
        {0x14E971,"3d 80 00 00 00"},
        {0x14E940,"83 ec 4c 55 56 8b 74 24 58"},
        {0x14EA8B,"5e 5d 83 c4 4c c2 04 00"},
        {0x14EC80,"53 55 56 8b f1 8b 46 6c 57 33 ff 85 c0"},
        {0x14ED44,"8b 16 8b ce ff 92 b4 00 00 00 5f 5e 5d 5b c2 04 00"},
        {0x31C10,"8b c1 c7 00 18 23 71 00"},
        {0x31E90,"8b 54 24 04 81 ec c8 00 00 00"},
        {0x31EF0,"5f 5e 5b 81 c4 c8 00 00 00 c2 08 00"},
        {0x14F500,"83 ec 30 53 55 56 8b f1 8a 86 01 27 00 00 84 c0 57"},
        {0x14F5E0,"5f 5e 5d 5b 83 c4 30 c2 10 00"},
        {0x14F3A0,"8b 41 6c 85 c0 74 15 8b 44 24 04 8d 04 c0 8d 44 c1 70"},
        {0x217E00,"8a 44 24 04 56 8b f1 84 c0 8b 46 3c 74 37"},
        {0x217E87,"5e c2 04 00"},
        {0x189278,"8b 45 00 83 38 00 74 33 83 f9 33 77 16"},
        {0x1892B3,"8b 4c 24 44 41 83 c3 04 83 c5 2c"}
    };
    auto* memory=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x3C0000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    Check(memory!=nullptr,"initialization regression owns its entire private signature image");
    NativeUIIPC::Shared channel;fixtureMapping=&channel;fixtureImage=reinterpret_cast<HMODULE>(memory);fakeHooksActive=true;
    for(unsigned variant=0;variant<5;++variant){
        std::memset(memory,0,0x3C0000);
        for(const auto& signature:signatures){
            auto* output=memory+signature.rva;const char* at=signature.bytes;
            while(*at){char* end=nullptr;*output++=static_cast<unsigned char>(std::strtoul(at,&end,16));at=end;while(*at==' ')++at;}
        }
        // A failed panel-opening signature must not disable genuine captions;
        // an unknown original commit must still reject both consumers.
        if(variant==1)memory[0x111EE0]^=1;
        if(variant==2)memory[0x14EAC0]^=1;
        if(variant==4)memory[0x217E00]^=1;
        NativeUI::Settings settings;settings.hideScreenVitals=settings.hideScreenWeapon=false;settings.actionsAtHand=variant!=3;
        fakeHookEnables=0;
        Check(NativeUI::Initialize(settings,nullptr),"actual native UI initialization accepts valid base HUD signatures without game/runtime/IPC");
        const bool extensions=variant!=1&&variant!=2,draw=variant!=2&&variant!=3;
        Check(actionExtensionsReady==extensions&&actionsInstalled==draw&&actionNavigationReady,
              "native panel-choice and draw hooks coexist; each independent option/signature remains enforced");
        Check(fakeHookEnables==1u+(extensions?2u:0u)+(draw?1u:0u)+(variant!=4?1u:0u),"actual Initialize enables exactly its validated final-submit/commit/add/draw/cursor-geometry hooks");
        Check(installed&&memory[0x189278]==0xE9,"final HUD/reticle submit guard remains installed even when replacement HUD preferences are disabled");
        Check((memory[0x217E00]==0xE9)==(variant!=4),"only verified retail geometry visibility accepts the narrow cursor guard");
        Check((memory[0x14EAC0]==0xE9)==extensions&&(memory[0x14F500]==0xE9)==draw,
              "fake MH_EnableHook changes actual entry bytes before subsequent production installer checks");
        if(!variant){
            const unsigned char original[]={0x8B,0x81,0x7C,0x26,0,0,0x33,0xD2,0x89,0x91,0x7C,0x26,0,0};
            Check(!Match(0x14EAC0,original,sizeof(original))&&actionExtensionsReady&&actionsInstalled,
                  "both real installers stay enabled even though a late original-entry Match correctly rejects our own detour");
        }
        for(auto& hook:fakeHooks)if(hook.target)MH_RemoveHook(hook.target);
        initialized=installed=actionsInstalled=actionNavigationReady=actionExtensionsReady=ammoReady=weaponDrawInstalled=false;
        originalActionCommit=nullptr;originalActionAdd=nullptr;originalActionDraw=nullptr;nativeActionPrevious=nativeActionNext=nullptr;
        nativeActionSelect=nullptr;nativeActionRefresh=nativeBriefingToggle=nullptr;nativeMapOpen=nullptr;
    }
    fakeHooksActive=false;fixtureMapping=nullptr;fixtureImage=nullptr;mapping=nullptr;shared=nullptr;image=0;
    VirtualFree(memory,0,MEM_RELEASE);
}
unsigned cursorGeometryCalls=0;bool cursorGeometryHidden=false;void* cursorGeometryObject=nullptr;
void __thiscall CursorGeometryOriginal(void* object,bool hidden){++cursorGeometryCalls;cursorGeometryObject=object;cursorGeometryHidden=hidden;}
std::uintptr_t CursorStack(){std::uintptr_t result;__asm__ __volatile__("movl %%esp,%0":"=r"(result));return result;}
void CursorGeometryPolicy(){
    std::array<unsigned char,0x80> geometry{},other{};
    auto* object=geometry.data();const auto owned=reinterpret_cast<std::uintptr_t>(object);
    NativeMenuNavigation::fixtureCursorGeometry=owned;originalCursorGeometryVisibility=&CursorGeometryOriginal;
    void* detour=reinterpret_cast<void*>(&CursorGeometryVisibilityHook);
    CursorGeometryVisibility volatile draw=reinterpret_cast<CursorGeometryVisibility>(detour);
    const auto stack=CursorStack();draw(object,false);
    Check(CursorStack()==stack&&cursorGeometryCalls==1&&cursorGeometryObject==object&&cursorGeometryHidden&&forcedCursorGeometry==owned,
          "actual final geometry Hide(bool) guard converts direct cursor Show before rendering and preserves RET4 ABI");
    draw(other.data(),false);Check(!cursorGeometryHidden&&cursorGeometryObject==other.data(),"every unrelated geometry retains its original visibility and this pointer");
    NativeMenuNavigation::fixtureControllerChange=true;draw(object,true);NativeMenuNavigation::fixtureControllerChange=false;
    Check(forcedCursorGeometry==owned,"controller maintenance Hide cannot overwrite the last genuine native Show request");
    draw(object,true);Check(cursorGeometryHidden&&!forcedCursorGeometry,"genuine native Hide cancels restoration so closing Map cannot resurrect its cursor");
    draw(object,false);VRBridge::fixtureRequested=false;NativeUI::Tick();
    Check(!forcedCursorGeometry&&NativeMenuNavigation::restoredCursorGeometry==owned,"VR-off restores the native cursor only when its last genuine request was visible");
    draw(object,false);Check(!cursorGeometryHidden,"VR-off forwards original native cursor visibility");
    VRBridge::fixtureRequested=true;NativeMenuNavigation::restoredCursorGeometry=0;
    NativeMenuNavigation::fixtureControllerChange=true;draw(object,true);
    Check(!forcedCursorGeometry,"initially visible native cursor can be hidden by controller ownership without a pending native Show");
    draw(object,false);NativeMenuNavigation::fixtureControllerChange=false;
    Check(cursorGeometryHidden&&forcedCursorGeometry==owned,
          "controller release while VR is active remembers its suppressed restoration of the original visible cursor");
    VRBridge::fixtureRequested=false;NativeUI::Tick();
    Check(!forcedCursorGeometry&&NativeMenuNavigation::restoredCursorGeometry==owned,
          "VR-off restores the cursor after controller ownership already ended while VR remained active");
    VRBridge::fixtureRequested=true;VRBridge::fixtureReady=false;draw(object,false);
    Check(!cursorGeometryHidden&&!forcedCursorGeometry,"disconnected VR cannot suppress native geometry visibility");
    VRBridge::fixtureReady=true;NativeMenuNavigation::fixtureCursorGeometry=0;
}
unsigned actionDrawCalls=0;
unsigned previousCalls=0,nextCalls=0;
void* expectedActionObject=nullptr;
void __thiscall ActionPrevious(void* object){++previousCalls;Check(object==expectedActionObject,"native previous receives exact owning ActionDisplay this pointer and no stack arguments");}
void __thiscall ActionNext(void* object){++nextCalls;Check(object==expectedActionObject,"native next receives exact owning ActionDisplay this pointer and no stack arguments");}
void __thiscall ActionOriginal(void*,std::uintptr_t a,std::uintptr_t b,std::uintptr_t c,std::uintptr_t d){
    ++actionDrawCalls;Check(a==11&&b==22&&c==33&&d==44,"native action draw passthrough preserves all four thiscall stack arguments");
}
void ActionRenderLease(){
    std::array<unsigned char,0x2800> display{};std::array<unsigned char,0xD20> hud{};
    const auto widget=reinterpret_cast<std::uintptr_t>(display.data()),owner=reinterpret_cast<std::uintptr_t>(hud.data());
    auto put=[&](unsigned offset,const auto& value){std::memcpy(display.data()+offset,&value,sizeof(value));};
    const std::uintptr_t table=0x725668;image=0x400000;put(0,table);const std::uint32_t count=2;put(0x6C,count);const unsigned char open=1;put(0x2703,open);
    NativeActionList::Entry entry{};entry.command=264523;std::strcpy(entry.caption,"Open door");put(0x70,entry);
    entry.command=264524;std::strcpy(entry.caption,"Look through keyhole");put(0x70+0x48,entry);
    std::memcpy(hud.data()+0xCA3,&widget,sizeof(widget));currentHud=owner;currentActionDisplay=widget;actionsInstalled=true;
    const std::uintptr_t hudTable=image+0x328AB8;std::memcpy(hud.data(),&hudTable,4);currentPlayer=0x12345678;config.actionsAtHand=true;
    originalActionDraw=&ActionOriginal;void* detour=reinterpret_cast<void*>(&ActionDrawHook);
    ActionDraw volatile draw=reinterpret_cast<ActionDraw>(detour);NativeUIIPC::Actions native;
    Check(CaptureActions(owner,native)&&NativeUIIPC::ValidActions(native),"production action reader accepts verified native door captions");
    shared->hostPid=47;shared->hostTick=static_cast<LONG>(GetTickCount());
    shared->actionPanelSerial=static_cast<LONG>(native.serial);shared->actionPanelSelected=0;shared->actionPanelTick=0;
    draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==1&&!NativeUIShouldSkip(owner,48),"first held-Y frame retains native text/sprites until the wrist layer has actually been submitted");
    shared->actionPanelTick=static_cast<LONG>(GetTickCount());
    draw(display.data(),11,22,33,44);Check(actionDrawCalls==1&&hiddenActionDraws==1,"matching actually submitted native action panel suppresses original text draw");
    Check(NativeUIShouldSkip(owner,48)&&NativeUIShouldSkip(owner,49)&&NativeUIShouldSkip(owner,50),"action sprite suppression uses the same submitted-layer receipt as native text");
    const std::uint32_t selected=1;put(0x267C,selected);draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==2&&!NativeUIShouldSkip(owner,48),"a changed native selection remains visible while its wrist replacement is pending");
    shared->actionPanelSelected=1;shared->actionPanelTick=static_cast<LONG>(GetTickCount()-101);draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==3&&!NativeUIShouldSkip(owner,48),"tracking loss or an expired wrist receipt restores native text and sprites");
    shared->actionPanelTick=static_cast<LONG>(GetTickCount());std::strcpy(entry.caption,"Close door");put(0x70+0x48,entry);draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==4,"a different live interaction cannot be hidden by a receipt for previous captions");
    Check(CaptureActions(owner,native)&&NativeUIIPC::ValidActions(native),"changed native action list remains exportable for the wrist replacement");
    shared->actionPanelSerial=static_cast<LONG>(native.serial);shared->hostTick=shared->actionPanelTick=static_cast<LONG>(GetTickCount());
    draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==4,"the refreshed matching replacement can take over immediately without a hold timer");
    shared->hostTick=static_cast<LONG>(GetTickCount()-251);draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==5,"a stalled host cannot hide native actions using its last successful wrist receipt");
    shared->hostPid=0;shared->actionPanelTick=0;sampleTick=GetTickCount()-1000;
    NativeCamera::fixtureContext=VRIPC::kInputInventory;draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==6,"inventory camera and absent wrist receipt retain native action rendering");
    VRBridge::fixtureRequested=false;draw(display.data(),11,22,33,44);
    Check(actionDrawCalls==7,"VR-off restores native action drawing with its original thiscall ABI");
    VRBridge::fixtureRequested=true;NativeCamera::fixtureContext=VRIPC::kInputGame;
    wchar_t caption[160]{};Check(Widen(u8"\u041e\u0442\u043a\u0440\u044b\u0442\u044c \u0434\u0432\u0435\u0440\u044c",caption,160)&&std::wcscmp(caption,L"\u041e\u0442\u043a\u0440\u044b\u0442\u044c \u0434\u0432\u0435\u0440\u044c")==0,"actual production text conversion preserves Unicode native captions");
    actionNavigationReady=true;nativeActionPrevious=&ActionPrevious;nativeActionNext=&ActionNext;expectedActionObject=display.data();
    config.actionsAtHand=false;
    Check(NavigateActions(owner,NativeUIIPC::Command::ActionNext)&&NavigateActions(owner,NativeUIIPC::Command::ActionPrevious)&&nextCalls==1&&previousCalls==1,"native navigation works with hand-menu rendering disabled and keeps E release separate");
    NativeCamera::fixtureContext=VRIPC::kInputInventory;
    Check(!NavigateActions(owner,NativeUIIPC::Command::ActionNext)&&nextCalls==1,"inventory/menu context cannot change nearby world action selection");
    NativeCamera::fixtureContext=VRIPC::kInputGame;
    const unsigned char closed=0;put(0x2703,closed);
    Check(!NavigateActions(owner,NativeUIIPC::Command::ActionNext)&&nextCalls==1,"E release immediately rejects a late action-navigation intent");
    put(0x2703,open);actionNavigationReady=false;
    Check(!NavigateActions(owner,NativeUIIPC::Command::ActionNext)&&nextCalls==1,"unverified native navigation methods are never called");
    config.actionsAtHand=true;
    currentActionDisplay=currentHud=0;actionsInstalled=false;
}
void WeaponRenderPolicy(){
    std::array<unsigned char,0xD20> hud{};std::array<unsigned char,0x120> widget{};
    const auto owner=reinterpret_cast<std::uintptr_t>(hud.data()),object=reinterpret_cast<std::uintptr_t>(widget.data());
    const std::uintptr_t table=0x728900;std::memcpy(widget.data(),&table,4);std::memcpy(hud.data()+0xC8C,&object,4);
    const std::uintptr_t hudTable=image+0x328AB8;std::memcpy(hud.data(),&hudTable,4);
    currentHud=owner;currentPlayer=0x12345678;sampleTick=GetTickCount();config.hideScreenWeapon=true;ammoReady=true;
    originalWeaponDraw=&ActionOriginal;const unsigned before=actionDrawCalls;
    void* detour=reinterpret_cast<void*>(&WeaponDrawHook);ActionDraw volatile draw=reinterpret_cast<ActionDraw>(detour);
    draw(widget.data(),11,22,33,44);Check(actionDrawCalls==before&&hiddenWeaponDraws==1,"only actual owned WeaponAmmo native widget draw is suppressed in VR");
    const unsigned spriteBefore=static_cast<unsigned>(hiddenWeaponBatches.load());
    Check(NativeUIShouldSkip(owner,3)&&NativeUIShouldSkip(owner,47)&&!NativeUIShouldSkip(owner,43)&&!NativeUIShouldSkip(owner,44)&&hiddenWeaponBatches==spriteBefore+2,
        "native weapon HUD removes verified icon/ammo groups while retaining unrelated batches43/44");
    NativeCamera::fixtureContext=VRIPC::kInputMenu;draw(widget.data(),11,22,33,44);
    Check(actionDrawCalls==before&&NativeUIShouldSkip(owner,3),"a native menu or animation camera cannot reveal the owned screen weapon HUD");
    NativeCamera::fixtureContext=VRIPC::kInputGame;sampleTick=GetTickCount()-251;draw(widget.data(),11,22,33,44);
    Check(actionDrawCalls==before,"a stale sample cannot resurrect the verified owned native weapon display");
    sampleTick=GetTickCount();ammoReady=false;draw(widget.data(),11,22,33,44);
    Check(actionDrawCalls==before&&NativeUIShouldSkip(owner,3),"missing ammunition samples cannot override the explicit hide-screen-weapon preference");
    VRBridge::fixtureReady=false;draw(widget.data(),11,22,33,44);
    Check(actionDrawCalls==before+1&&!NativeUIShouldSkip(owner,3),"disconnected VR restores original native weapon draw and texture groups");
    VRBridge::fixtureReady=true;config.hideScreenWeapon=false;draw(widget.data(),11,22,33,44);
    Check(actionDrawCalls==before+2&&!NativeUIShouldSkip(owner,3),"explicitly disabled screen-weapon suppression restores native drawing");
    config.hideScreenWeapon=false;currentHud=currentPlayer=0;
}

Part capturedTextPart=Part::None;
void __thiscall InspectText(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t){
    capturedTextPart=wristPass?wristPass->widget:Part::None;
}
std::array<std::uintptr_t,5> emittedTextArguments{};
void __thiscall InspectTextEmit(void*,std::uintptr_t buffer,std::uintptr_t camera,std::uintptr_t basis,
                                std::uintptr_t position,unsigned flags){
    emittedTextArguments={buffer,camera,basis,position,flags};
}
void PickupIconLayout(){
    const Basis axes{{0,0,1},{0,1,0},{1,0,0}};
    Transform art{axes,{0,0,6}},name{axes,{0,0,6}},ammo{axes,{0,0,6}},farArt{axes,{0,0,6}};
    NativeReticle::Sprite icon{};icon.width=.60f;icon.height=.20f;icon.u1=1.f;icon.v0=1.f;
    NativeReticle::Sprite letter{};letter.width=.08f;letter.height=.10f;
    NativeReticle::Sprite digits=letter;digits.width=.20f;
    const Sprites icons{1,&icon},letters{1,&letter},counter{1,&digits};
    Check(UsablePickupArt(icon),"the equipment row accepts the original inverted V icon texture");
    Group artGroup,nameGroup,ammoGroup,farGroup;
    artGroup.Add(&art,icons);nameGroup.Add(&name,letters);ammoGroup.Add(&ammo,counter);farGroup.Add(&farArt,icons);
    Check(artGroup.Place({20,0,60},100,Part::EquipmentIcon,nullptr,false,90)&&
          nameGroup.Place({24,.5f,60},100,Part::EquipmentLabel,nullptr,false,90)&&
          ammoGroup.Place({24,-.5f,60},100,Part::EquipmentLabel,nullptr,false,90),
          "the common equipment row places all three parts");
    const float nameLeft=name.origin.x-.5f*letter.width*name.basis.right.x;
    const float ammoLeft=ammo.origin.x-.5f*digits.width*ammo.basis.right.x;
    const float artRight=art.origin.x+.5f*icon.width*art.basis.right.x;
    Check(artRight<nameLeft&&std::fabs(ammoLeft-nameLeft)<.0001f&&name.origin.y>art.origin.y&&ammo.origin.y<art.origin.y,
          "the icon stays left of the aligned name and ammo");
    Check(farGroup.Place({20,0,180},100,Part::EquipmentIcon,nullptr,false,90)&&
          std::fabs(farArt.basis.right.x-art.basis.right.x)<.0001f&&std::fabs(farArt.origin.x-art.origin.x)>.1f,
          "the world label keeps its apparent size when the item moves away");
    Transform plate{axes,{0,0,10}},grip{axes,{0,0,6}};
    Group plateGroup,gripGroup;
    plateGroup.Add(&plate,icons);gripGroup.Add(&grip,counter);
    const float artLeft=(art.origin.x-.5f*icon.width*art.basis.right.x)/art.origin.z;
    const float artY=art.origin.y/art.origin.z;
    Check(PlacePickupBadge(plateGroup,gripGroup,artLeft,artY,.016f)&&
          (plate.origin.x+.5f*icon.width*plate.basis.right.x)/plate.origin.z<artLeft&&
          std::fabs(plate.origin.x/plate.origin.z-grip.origin.x/grip.origin.z)<.0001f&&
          std::fabs(grip.origin.y/grip.origin.z-artY)<.0001f,
          "the original button plate and Grip text share an anchor just left of the weapon icon");
    Transform utility{axes,{0,0,6}};
    Group utilityGroup;utilityGroup.Add(&utility,icons);
    Check(utilityGroup.Place({19,0,60},100,Part::EquipmentIcon,nullptr,false,90,1.65f)&&
        utility.basis.right.x>1.6f*art.basis.right.x,
        "an equipment icon without ammunition can use the same layout with a larger silhouette");
    std::array<std::uintptr_t,8> command{};
    command[7]=reinterpret_cast<std::uintptr_t>(&icons);
    CutOutPlate(command.data(),&icons);
    Check(!NativeUI::ConsumeEquipmentCutout(reinterpret_cast<std::uintptr_t>(&command[1]))&&
          NativeUI::ConsumeEquipmentCutout(reinterpret_cast<std::uintptr_t>(command.data()))&&
          !NativeUI::ConsumeEquipmentCutout(reinterpret_cast<std::uintptr_t>(command.data())),
          "the cutout applies only to the exact queued native silhouette");
    CutOutPlate(command.data(),&icons);
    command[7]=reinterpret_cast<std::uintptr_t>(&letters);
    Check(!NativeUI::ConsumeEquipmentCutout(reinterpret_cast<std::uintptr_t>(command.data())),
          "another sprite batch at a reused queue address keeps native blending");
}
void NativeTextRoles(){
    WristPass pass;
    pass.buffer=100;pass.subtitle=200;pass.subtitleOutline=201;pass.messages={300,301};pass.messageBackdrop=302;
    wristPass=&pass;originalTextDraw=&InspectText;
    const auto check=[&](unsigned text,unsigned buffer,Part part){
        TextDrawHook(reinterpret_cast<void*>(text),nullptr,buffer,0,0,0);
        Check(capturedTextPart==part&&pass.widget==Part::None,"native text roles use the exact owned glyph object and current eye draw buffer");
    };
    check(200,100,Part::Subtitles);check(201,100,Part::Subtitles);
    check(300,100,Part::Messages);check(301,100,Part::Messages);
    check(302,100,Part::None);
    pass.active[static_cast<unsigned>(Part::Messages)]=true;
    capturedTextPart=Part::Weapon;
    TextDrawHook(reinterpret_cast<void*>(302),nullptr,100,0,0,0);
    Check(capturedTextPart==Part::Weapon,"the full-width stock strip does not reduce the VR notification glyph size");
    check(200,101,Part::None);check(399,100,Part::None);
    wristPass=nullptr;
    NativeCamera::fixtureFrame.cameraApplied=true;NativeCamera::fixtureFrame.pair=31;NativeCamera::fixtureFrame.eye=1;
    cuiSubtitleDraw={500,501,31,1};originalTextEmit=&InspectTextEmit;
    emittedTextArguments={};
    TextEmitHook(reinterpret_cast<void*>(500),nullptr,100,200,300,400,5);
    Check(emittedTextArguments[0]==0,"an already submitted CUI line suppresses its corner copy for the same eye");
    TextEmitHook(reinterpret_cast<void*>(502),nullptr,100,200,300,400,5);
    Check(emittedTextArguments==std::array<std::uintptr_t,5>{100,200,300,400,5},
          "an unrelated native glyph object keeps all five emitter arguments");
    NativeCamera::fixtureFrame.eye=0;
    TextEmitHook(reinterpret_cast<void*>(501),nullptr,111,200,300,400,5);
    Check(emittedTextArguments[0]==111,"another eye can still draw its native CUI outline before replacement");
    originalTextEmit=nullptr;
    NativeCamera::fixtureFrame={};cuiSubtitleDraw={};originalTextDraw=nullptr;
}
void NativeWristPlacement(){
    using namespace NativeWristHud;
    const char* continuation=nullptr;
    const auto longName=SplitWheelCaption("Precision Tactical Sniper Rifle Mark II",continuation);
    Check(continuation&&!std::strcmp(longName.data(),"Precision Tactical")&&
          !std::strcmp(continuation,"Sniper Rifle Mark II"),"wheel splits long names at whole words across two centred rows");
    const auto shortName=SplitWheelCaption("Silverballer",continuation);
    Check(!continuation&&!std::strcmp(shortName.data(),"Silverballer"),"short wheel names keep a single full-size row");
    SubtitleLines lines{};
    Check(SplitSubtitle("The patrol is coming back through the courtyard. Stay here until they leave.",lines)==2&&
          !std::strcmp(lines[0].data(),"The patrol is coming back through the courtyard. Stay here")&&
          !std::strcmp(lines[1].data(),"until they leave."),"subtitle uses longer lines and wraps at whole words");
    Check(SplitSubtitle("Yes sir.  Been workin' the bar all day. My knees are just killin' me.",lines)==1,
          "the original bartender line fits on a single wider subtitle row");
    const CameraPose subtitleLeftEye{{{0,0,1},{0,1,0},{1,0,0}},{-3.2f,1.f,0.5f}};
    const CameraPose subtitleRightEye{subtitleLeftEye.basis,{3.2f,-1.f,-0.5f}};
    const auto leftSubtitle=SubtitleAnchor(subtitleLeftEye,{},true,100.f);
    const auto rightSubtitle=SubtitleAnchor(subtitleRightEye,{},true,100.f);
    const auto leftWorld=Add(subtitleLeftEye.position,leftSubtitle);
    const auto rightWorld=Add(subtitleRightEye.position,rightSubtitle);
    Check(std::abs(leftWorld.x-rightWorld.x)<.001f&&std::abs(leftWorld.y-rightWorld.y)<.001f&&
          std::abs(leftWorld.z-rightWorld.z)<.001f&&leftSubtitle.x>0.f&&rightSubtitle.x<0.f,
          "subtitle uses one binocular target despite asymmetric eye offsets");
    const float subtitleFov[]={.8f,.7f,.6f,.7f};
    for(const float raster:{.5f,1.f,3.f}){
        std::array<NativeReticle::Sprite,22> native{};
        for(unsigned i=0;i<native.size();++i){
            native[i].position={raster*(6.f*i+3.f*(i/10)),0,0};
            native[i].width=5.f*raster;native[i].height=10.f*raster;
            native[i].color=0xFFFFFFFFu;
        }
        for(const auto part:{Part::Subtitles,Part::Messages}){
            Transform transform{{{0,0,1},{0,.01f,0},{.01f,0,0}},{0,0,10}};
            Group group;group.Add(&transform,{static_cast<std::uint32_t>(native.size()),native.data()});
            const bool subtitle=part==Part::Subtitles;
            const Vec3 anchor=subtitle?Vec3{0,-35,125}:Vec3{0,21.5f,90};
            Check(group.Place(anchor,100,part,subtitleFov)&&
                  (group.right-group.left)*transform.basis.right.x/.01f<=ScreenTextWidth(subtitleFov)+.001f&&
                  std::fabs(10*raster*transform.basis.up.y/10-ScreenGlyphHeight)<.001f&&
                  (subtitle?transform.origin.y<0:transform.origin.y>0),
                  "original dialogue and messages share an angular font size across raster scales");
        }
    }
    NativeReticle::Sprite noticeIcon{},noticeLetter{};
    noticeIcon.width=20.f;noticeIcon.height=28.f;
    noticeLetter.width=5.f;noticeLetter.height=10.f;
    const Sprites title{1,&noticeIcon},body{1,&noticeLetter};
    Transform titleTransform{{{0,0,1},{0,.01f,0},{.01f,0,0}},{-.2f,0,10}};
    Transform bodyTransform=titleTransform;bodyTransform.origin.x=.1f;
    DrawGroup notice;
    notice.Add(&titleTransform,&title,Widget);
    notice.Add(&bodyTransform,&body,MessageBody);
    Check(notice.Place({0,21.5f,90},100,Part::Messages,subtitleFov)&&
          std::fabs(noticeLetter.height*bodyTransform.basis.up.y/bodyTransform.origin.z-ScreenGlyphHeight)<.001f,
          "the text body keeps its intended angular height beside the larger original warning icon");
    std::array<ActionPlateSlot,2> expanded;
    WristPass menu;
    menu.actionPlate=expanded.data();menu.actionRow=2;menu.actionRows=5;
    NativeReticle::Sprite cells[3]{};
    for(unsigned row=0;row<3;++row){
        cells[row].position.y=static_cast<float>(row+1);
        cells[row].v0=.6875f-(row+(row==2?4u:0u))*(11.f/128.f);
        cells[row].v1=cells[row].v0-11.f/128.f;
    }
    const Sprites stock{3,cells};
    const auto* plateRows=ExpandActionPlate(menu,50,&stock);
    Check(plateRows->count==5&&plateRows->data[4].position.y==5.f&&plateRows->data[3].v0==.6015625f&&
        stock.count==3&&cells[2].v0==.171875f,"fourth action row extends the original alpha atlas and preserves the selected stock cell");
    Check(expanded[1].selected.count==1&&expanded[1].selected.data==plateRows->data+2&&
        expanded[1].selected.data->v0==.171875f,"only the highlighted action plate reaches the renderer");
    const auto actionPositions=[&](unsigned selected){
        menu.actionRow=selected;
        const auto* rows=ExpandActionPlate(menu,50,&stock);
        const Basis axes{{0,0,1},{0,.04f,0},{.04f,0,0}};
        Transform background{axes,{0,0,10}};
        std::array<Transform,5> captions{};
        for(auto& caption:captions)caption={axes,{0,0,6}};
        NativeReticle::Sprite letter{};letter.width=1.f;letter.height=.25f;
        const Sprites text{1,&letter};
        DrawGroup panel;
        panel.Add(&background,rows,50);
        for(unsigned row=0;row<captions.size();++row)panel.Add(&captions[row],&text,ActionRowFirst+row);
        Check(panel.Place({-12,6,60},100,Part::Actions),
              "expanded action grid and selected row can be placed together at a fixed wrist");
        std::array<float,6> position{};
        for(unsigned row=0;row<captions.size();++row)position[row]=captions[row].origin.y;
        position.back()=background.origin.y+background.basis.up.y*expanded[1].selected.data->position.y;
        return position;
    };
    for(auto& cell:cells){cell.width=4.f;cell.height=1.f;}
    const auto lower=actionPositions(0),upper=actionPositions(4);
    Check(std::equal(lower.begin(),lower.end()-1,upper.begin())&&upper.back()>lower.back(),
          "moving focus keeps each expanded caption in place while the black plate crosses the rows");
    std::array<unsigned char,0x2800> actionDisplay{};
    const auto display=reinterpret_cast<std::uintptr_t>(actionDisplay.data());
    const NativeActionList::State manyActions{9,3,1,0};
    Write(display+0x26F8,5u);Write(display+0x2678,2u);
    std::array<std::uint32_t,4> viewport{};
    Check(SetActionViewport(display,manyActions,4,true)&&Read(display+0x2674,viewport)&&
          viewport==std::array<std::uint32_t,4>{2,2,4,0},"restoring an existing action preserves a viewport that already contains it");
    Check(SetActionViewport(display,manyActions,7,true)&&Read(display+0x2674,viewport)&&
          viewport==std::array<std::uint32_t,4>{4,3,7,0},"restoring an off-screen action scrolls just one row into view");
    Check(SetActionViewport(display,manyActions,7,false)&&Read(display+0x2674,viewport)&&
          viewport==std::array<std::uint32_t,4>{3,4,7,0},"the opened list retains the initial viewport with Inventory above the primary action");
    const LayoutReferences saved{1,13,2,0,99};
    const auto visible=VisibleLayout(saved,[](auto ref){return ref!=13;});
    Check(visible==LayoutReferences{1,2,0,0,0}&&saved[1]==13,
        "load layout skips the stale reference and keeps the later valid item before the native terminator");
    const Basis cameraAxes{{0,0,1},{0,1,0},{1,0,0}};
    Transform plate{cameraAxes,{-9,-12,10}};
    Transform font{{{0,0,1},{0,.02f,0},{.02f,0,0}},{-5.4f,-7.2f,6}};
    NativeReticle::Sprite shape{};shape.width=3;shape.height=1;shape.color=0x98765432;
    NativeReticle::Sprite glyph{};glyph.position={10,15,0};glyph.width=10;glyph.height=10;glyph.color=0xfedcba98;
    const auto savedGlyph=glyph;
    Group actions;
    actions.Add(&plate,{1,&shape});actions.Add(&font,{1,&glyph});
    Check(actions.Place({-12,6,60},100,Part::Actions),"native action background and font queue at the tracked wrist");
    const float scale=plate.basis.right.x;
    const auto glyphCenter=Add(font.origin,Add(Scale(font.basis.right,10),Scale(font.basis.up,15)));
    Check(std::fabs((glyphCenter.x/6-plate.origin.x/10)/scale-.02f/.6f)<.0001f&&
        std::fabs((glyphCenter.y/6-plate.origin.y/10)/scale-.03f/.6f)<.0001f&&glyphCenter.z==6&&plate.origin.z==10,
        "native fonts at depth six keep their projected alignment with backgrounds at depth ten");
    Check(!std::memcmp(&glyph,&savedGlyph,sizeof(glyph))&&shape.color==0x98765432,"native sprite art and vertex colors are untouched");
    Transform quickTitle{cameraAxes,{0,0,6}},quickButton=quickTitle;
    DrawGroup prompt;
    const Sprites quickText{1,&glyph};
    prompt.Add(&quickTitle,&quickText,ActionRowFirst);
    prompt.Add(&quickButton,&quickText,ActionButtonGlyph);
        Check(prompt.Place({-12,6,60},100,Part::Actions,nullptr,true)&&
        (quickButton.origin.x+glyph.position.x*quickButton.basis.right.x)<
            (quickTitle.origin.x+glyph.position.x*quickTitle.basis.right.x)&&
        std::fabs(quickTitle.origin.y+glyph.position.y*quickTitle.basis.up.y-
                  quickButton.origin.y-glyph.position.y*quickButton.basis.up.y)<.0001f&&
        !prompt.Has(49)&&!prompt.Has(50),"the closed action hint aligns its key to the left of the caption without any backing batch");
    Transform unchanged{cameraAxes,{-9,-12,10}};
    const auto before=unchanged;
    Group incomplete;incomplete.Add(&unchanged,{1,&shape});incomplete.Add(nullptr,{1,&glyph});
    Check(!incomplete.Place({-12,6,60},100,Part::Actions)&&!std::memcmp(&unchanged,&before,sizeof(before)),
        "an incomplete native group retains all its stock transforms");
    const CameraPose head{cameraAxes,{0,0,0}},leftEye{cameraAxes,{-3.2f,0,0}},rightEye{cameraAxes,{3.2f,0,0}};
    const CameraPose wrist{cameraAxes,{-22,-30,60}};
    const auto left=Anchor(leftEye,head,wrist,-.03f,.1f,100),right=Anchor(rightEye,head,wrist,-.03f,.1f,100);
    Check(std::fabs(left.x-right.x-6.4f)<.0001f&&left.z==right.z&&left.y==right.y,
        "each eye sees the same world wrist placement with native stereo disparity");
    Check(Batch(0)==Part::Weapon&&Batch(47)==Part::Weapon&&Batch(49)==Part::Actions&&
        Batch(53)==Part::Vitals&&Batch(43)==Part::None&&Batch(55)==Part::None,
        "native capacity and atlas ownership leave the reticle and unrelated batches separate");

    for(const auto part:{Part::Vitals,Part::Weapon}){
        const float expectedWidth=part==Part::Vitals?5.2f:11.2f;
        for(float rasterScale:{.5f,1.f,2.f}){
            Transform art{cameraAxes,{2.f*rasterScale,1.f*rasterScale,10}};
            NativeReticle::Sprite sprite{};sprite.width=4.f*rasterScale;sprite.height=rasterScale;
            Group group;
            group.Add(&art,{1,&sprite});
            const bool placed=group.Place({24,-12,60},100,part);
            const float projectedWidth=sprite.width*art.basis.right.x/art.origin.z;
            Check(placed&&std::fabs(projectedWidth*60-expectedWidth)<.0001f,
                "weapon and vitals retain their respective wrist dimensions at all raster scales");
        }
    }
    for(const auto& fov: {std::array<float,4>{.61f,.84f,.72f,.51f},std::array<float,4>{.84f,.61f,.72f,.51f}}){
        Transform action{cameraAxes,{0,0,10}},vitals=action,button=action,buttonGlyph=action,caption=action;
        NativeReticle::Sprite row{},strip{},key{},title{};
        row.width=4.f;row.height=1.f;strip.width=.5f;strip.height=3.f;
        key.width=key.height=1.f;title.width=1.f;title.height=.6f;
        const Sprites rows{1,&row},healthArt{1,&strip},buttonArt{1,&key},text{1,&title};
        DrawGroup actions,health;
        actions.Add(&action,&rows,50);actions.Add(&caption,&text,ActionRowFirst);
        actions.Add(&button,&buttonArt,ActionButtonPlate);actions.Add(&buttonGlyph,&buttonArt,ActionButtonGlyph);
        health.Add(&vitals,&healthArt,53);
        Check(actions.Place({-38,-41,24},100,Part::Actions,fov.data(),false,&health)&&!health.count,
            "the held action and vitals batches fit at a lowered off-axis wrist in either eye");
        Group placedHealth,placedButton,placedAction;
        placedHealth.Add(&vitals,healthArt);placedButton.Add(&button,buttonArt);placedAction.Add(&action,rows);
        Check(placedHealth.left>-fov[0]&&placedHealth.bottom>-fov[3]&&placedAction.right<fov[1]&&placedAction.top<fov[2]&&
            placedHealth.right<placedButton.left&&placedButton.right<placedAction.left&&
            std::fabs(placedHealth.top-placedAction.top)<.0001f&&std::fabs(placedButton.top-placedAction.top)<.0001f,
            "health, Y, and the first row share their top edge in left-to-right order");
    }
    {
        Transform art{cameraAxes,{0,0,10}};
        NativeReticle::Sprite strip{};strip.width=.5f;strip.height=3.f;
        Group health;
        health.Add(&art,{1,&strip});
        const float fov[]{.61f,.84f,.72f,.51f};
        Check(health.Place({-12,6,60},100,Part::Vitals,fov)&&
            std::fabs(art.origin.x/art.origin.z+.2f)<.0001f&&std::fabs(art.origin.y/art.origin.z-.1f)<.0001f,
            "a visible health strip retains its centered wrist anchor");
    }
    for(float viewportScale:{.51f,1.f}){
        Transform actionPlate{cameraAxes,{-9.f*viewportScale,-12.f*viewportScale,10}};
        Transform actionFont{{{0,0,1},{0,.01365f,0},{.009735f,0,0}},{-5.4f,-7.2f,6}};
        NativeReticle::Sprite row{};row.width=4.f*viewportScale;row.height=.25025f*viewportScale;
        NativeReticle::Sprite letter{};letter.position.y=-11;letter.width=8;letter.height=8;
        const Sprites rows{1,&row},letters{1,&letter};
        DrawGroup group;
        group.Add(&actionPlate,&rows,50);group.Add(&actionFont,&letters,Widget);
        Check(group.Place({-12,6,60},100,Part::Actions),"native action group accepts cached fonts and recalculated plates at different viewport scales");
        const float letterY=(actionFont.origin.y+letter.position.y*actionFont.basis.up.y)/6;
        Check(std::fabs(actionPlate.origin.y/10-letterY)<.0001f&&
            std::fabs(actionPlate.origin.x/10-actionFont.origin.x/6)<.0001f,
            "native action plate aligns with the first line at either viewport scale");

        Transform menu{cameraAxes,{-9.f*viewportScale,-12.f*viewportScale,10}};
        Transform topLine{{{0,0,1},{0,.01365f,0},{.009735f,0,0}},{-5.4f,-7.2f,6}};
        auto doorLine=topLine;doorLine.origin.y+=1.2f;
        Transform footer{cameraAxes,{-9.f*viewportScale,-12.4f*viewportScale,10}};
        auto footerTitle=topLine;footerTitle.origin.y-=2.f;
        NativeReticle::Sprite bands[]{row,row};bands[1].position.y=row.height;
        const Sprites horizontalBands{2,bands};
        auto button=menu,buttonText=topLine;
        auto square=row;square.width=square.height;
        const Sprites buttonPlate{1,&square};
        const float eyeFov[]{.61f,.84f,.72f,.51f};
        DrawGroup edge;
        edge.Add(&menu,&horizontalBands,50);edge.Add(&topLine,&letters,ActionRowFirst);
        edge.Add(&doorLine,&letters,ActionRowFirst+1);
        edge.Add(&footer,&rows,48);edge.Add(&footerTitle,&letters,ActionFooter);
        edge.Add(&button,&buttonPlate,ActionButtonPlate);edge.Add(&buttonText,&letters,ActionButtonGlyph);
        Check(edge.Place({-49,41,28},100,Part::Actions,eyeFov),"action panel fits a posed wrist at an asymmetric eye boundary");
        Transform shortTitle{{{0,0,1},{0,.01365f,0},{.009735f,0,0}},{0,0,6}};
        auto shortKey=shortTitle;
        Transform shortPlate{cameraAxes,{0,0,10}};
        DrawGroup compact;
        compact.Add(&shortTitle,&letters,ActionRowFirst);
        compact.Add(&shortPlate,&buttonPlate,ActionButtonPlate);
        compact.Add(&shortKey,&letters,ActionButtonGlyph);
        Check(compact.Place({-12,6,60},100,Part::Actions,eyeFov,true)&&
            !compact.Has(50)&&shortKey.origin.z<shortPlate.origin.z,
            "closed action cue has a square key backing and no list row backing");
        auto sampleExpanded=doorLine;
        auto sampleMenu=menu;
        DrawGroup expandedPosition;
        expandedPosition.Add(&sampleExpanded,&letters,ActionRowFirst+1);
        expandedPosition.Add(&sampleMenu,&horizontalBands,50);
        Check(expandedPosition.Place({-12,6,60},100,Part::Actions,eyeFov),
            "the expanded list starts at the anchored first row");
        Group compactBounds,expandedBounds,expandedPlate;
        compactBounds.Add(&shortTitle,letters);
        expandedBounds.Add(&sampleExpanded,letters);
        expandedPlate.Add(&sampleMenu,horizontalBands);
        Check(std::fabs(compactBounds.left-expandedBounds.left)<.0001f&&
            std::fabs(.5f*(compactBounds.top+compactBounds.bottom)-expandedPlate.top)<.0001f&&
            std::fabs(compactBounds.glyphHeight-expandedBounds.glyphHeight)<.0001f,
            "the expanded first row and the compact cue use the same wrist point and caption height");

        const float selectedY=(menu.origin.y+menu.basis.up.y*bands[1].position.y)/menu.origin.z;
        const float textY=(doorLine.origin.y+doorLine.basis.up.y*letter.position.y)/doorLine.origin.z;
        Check(std::fabs(textY-selectedY)<.0001f&&textY<eyeFov[2]&&menu.origin.x/menu.origin.z> -eyeFov[0],
              "the selected door text stays within its visible plate");
        const float footerY=(footerTitle.origin.y+footerTitle.basis.up.y*letter.position.y)/footerTitle.origin.z;
        Check(std::fabs(footerY-footer.origin.y/footer.origin.z)<.0001f,
              "the native Action title stays on the footer plate as viewport scales change");
        const float buttonY=button.origin.y/button.origin.z;
        const float firstTop=(menu.origin.y+(bands[1].position.y+.5f*row.height)*menu.basis.up.y)/menu.origin.z;
        Check(std::fabs(buttonY+.5f*square.height*button.basis.up.y/button.origin.z-firstTop)<.0001f&&
              button.origin.x/button.origin.z<menu.origin.x/menu.origin.z-.5f*row.width*menu.basis.right.x/menu.origin.z&&
              std::fabs((buttonText.origin.y+letter.position.y*buttonText.basis.up.y)/buttonText.origin.z-buttonY)<.0001f,
              "the button plate sits left of the top row with its glyph centered at either viewport scale");

        Transform art{cameraAxes,{10.9032f*viewportScale,-11.898333f*viewportScale,10}};
        Transform bar{cameraAxes,{12.314775f,-12.179567f,10}};
        Transform band{cameraAxes,{11.4224f*viewportScale,-12.3959f*viewportScale,10}};
        Transform reserve{{{0,0,1},{0,.01365f,0},{.009735f,0,0}},{7.51542f,-7.684868f,6}};
        NativeReticle::Sprite icon{};icon.width=2.0768f*viewportScale;icon.height=.6922667f*viewportScale;
        NativeReticle::Sprite segment{};segment.width=.7788f;segment.height=.1298f;
        NativeReticle::Sprite strip{};strip.width=1.0384f*viewportScale;strip.height=.346133f*viewportScale;
        const Sprites icons{1,&icon},segments{1,&segment},strips{1,&strip};
        DrawGroup weapon;
        weapon.Add(&art,&icons,2);weapon.Add(&bar,&segments,0);
        weapon.Add(&band,&strips,47);weapon.Add(&reserve,&letters,Widget);
        Check(weapon.Place({24,-12,60},100,Part::Weapon),"native weapon art and ammo strip share the same hand after a viewport change");
        Check(std::fabs((bar.origin.x-art.origin.x)/bar.basis.right.x-1.411575f)<.0001f&&
            std::fabs((art.origin.y-bar.origin.y)/bar.basis.up.y-.281233f)<.0001f,
            "old ammo-strip layout cannot pull the original icon away from the weapon panel");
        const float reserveY=(reserve.origin.y+letter.position.y*reserve.basis.up.y)/6;
        Check(std::fabs(reserveY-band.origin.y/10)<.0001f,"the native reserve font stays inside its original bottom band");
    }
}
void* extensionHud=nullptr;
void* extensionDatabase=nullptr;
void* extensionOsd=nullptr;
unsigned extensionRefreshes=0,extensionMapCalls=0,extensionBriefingCalls=0,extensionCommits=0,extensionLocaleCalls=0;
unsigned extensionNativeAdds=0,extensionResolves=0;
unsigned checkedLayouts=0;
std::uint32_t loadedObjectReference=0;
void* __thiscall ReadSavedReference(void* stream,std::uint32_t* reference){
    Check(reference&&!*reference,"save reader initializes the reference before the native four-byte read");
    *reference=loadedObjectReference;
    return stream;
}
std::uintptr_t __thiscall RestoredLayoutResolve(void*,std::uint32_t reference){
    return reference==47?reinterpret_cast<std::uintptr_t>(extensionHud):0;
}
void __thiscall RestoredLayout(void* object){
    LayoutReferences applied{};
    Check(Read(reinterpret_cast<std::uintptr_t>(object)+0x56,applied)&&applied==LayoutReferences{47,0x40000010u,0,0,0},
        "base layout retains valid dynamic and tagged children after skipping stale saved references");
    ++checkedLayouts;
}
std::uintptr_t __thiscall ExtensionResolve(void* database,std::uint32_t reference){
    ++extensionResolves;
    Check(database==extensionDatabase&&reference==47,"actual extension ownership resolver receives the verified database/reference RET4 ABI");
    return reinterpret_cast<std::uintptr_t>(extensionHud);
}
const char* __thiscall ExtensionLocale(void*,const char* group,const char* key){
    Check(!std::strcmp(group,"AllLevels/Interface/")&&!std::strcmp(key,"Cancel"),"actual localized Cancel lookup uses the native group/key RET8 ABI");
    ++extensionLocaleCalls;static const char caption[64]="Annuler";return caption;
}
void __thiscall ExtensionRefresh(void*){++extensionRefreshes;}
void __thiscall ExtensionMap(void* osd,int mode){
    Check(osd==extensionOsd&&mode==1&&extensionCommits>0,"actual Map adapter uses force-open RET4 after original native commit");
    ++extensionMapCalls;*reinterpret_cast<unsigned char*>(reinterpret_cast<std::uintptr_t>(osd)+0xB99)=1;
}
void __thiscall ExtensionBriefing(void* osd){
    Check(osd==extensionOsd&&extensionCommits>0,"actual Briefing adapter receives exact OSD and no stack arguments after commit");
    ++extensionBriefingCalls;*reinterpret_cast<unsigned char*>(reinterpret_cast<std::uintptr_t>(osd)+0xB9A)=1;
}
NativeActionList::Entry* __thiscall ExtensionCommit(void* object){
    ++extensionCommits;auto* data=static_cast<unsigned char*>(object);
    const auto selected=*reinterpret_cast<std::uint32_t*>(data+0x267C),count=*reinterpret_cast<std::uint32_t*>(data+0x6C);
    *reinterpret_cast<std::uint32_t*>(data+0x267C)=0;
    *reinterpret_cast<std::uint32_t*>(data+0x2674)=*reinterpret_cast<std::uint32_t*>(data+0x2678)=0;
    return selected<count?reinterpret_cast<NativeActionList::Entry*>(data+0x70+selected*sizeof(NativeActionList::Entry)):nullptr;
}
void __thiscall ExtensionAdd(void* object,const NativeActionList::Entry* entry){
    auto* data=static_cast<unsigned char*>(object);auto& count=*reinterpret_cast<std::uint32_t*>(data+0x6C);
    Check(count<128&&!NativeActionExtension::Reserved(entry->command),"native collector receives a free slot and a genuine Entry pointer before its own capacity check");
    auto* entries=reinterpret_cast<NativeActionList::Entry*>(data+0x70);
    Check(count&&NativeActionExtension::Cancel(entries[count-1]),"native collector retains its original localized Cancel after reclaiming private entries");
    // This dummy native callee inserts a genuine positive-priority action
    // before its own Cancel, as the verified stock sorting method does.
    entries[count]=entries[count-1];entries[count-1]=*entry;++count;++extensionNativeAdds;
}
void __thiscall ExtensionSelect(void* object,const NativeActionList::Entry* entry){
    auto* data=static_cast<unsigned char*>(object);const auto count=*reinterpret_cast<std::uint32_t*>(data+0x6C);
    auto* entries=reinterpret_cast<NativeActionList::Entry*>(data+0x70);
    Check(entry>=entries&&entry<entries+count&&NativeActionExtension::Cancel(*entry),"native Entry-based RET4 selector follows the moved Cancel rather than its previous index");
    *reinterpret_cast<std::uint32_t*>(data+0x267C)=static_cast<std::uint32_t>(entry-entries);
}
std::uintptr_t ExtensionStack(){std::uintptr_t value;__asm__ __volatile__("movl %%esp,%0":"=r"(value));return value;}
std::uintptr_t __thiscall LockedDoorState(void*,void* owner){return reinterpret_cast<std::uintptr_t>(owner);}
bool __thiscall LockedDoorCanPerform(void*,void*){return true;}
void LockedDoorPriority(){
    const auto previousImage=image;
    const auto previousDoorState=nativeDoorState;
    const auto previousPredicate=originalCanPerformAction;
    auto* lookup=VirtualAlloc(nullptr,0x394000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    Check(lookup!=nullptr,"allocate the private action handle table");
    image=reinterpret_cast<std::uintptr_t>(lookup);
    nativeDoorState=&LockedDoorState;originalCanPerformAction=&LockedDoorCanPerform;
    std::array<unsigned char,0x30> pool{};
    std::array<std::uintptr_t,3> versions{0,0x40000,0x40000},objects{};
    CaptionPut(lookup,0x393DD0,reinterpret_cast<std::uintptr_t>(pool.data()));
    CaptionPut(pool.data(),0x24,reinterpret_cast<std::uintptr_t>(versions.data()));
    CaptionPut(pool.data(),0x28,reinterpret_cast<std::uintptr_t>(objects.data()));
    constexpr std::uint32_t pick=0x40001,peek=0x40002;
    std::array<unsigned char,0x88> door{},pickAction{},peekAction{};
    const char captions[2][64]={"Pick lock","Look through keyhole"};
    const auto owner=reinterpret_cast<std::uintptr_t>(door.data());
    for(unsigned i=0;i<2;++i){
        auto& memory=i?peekAction:pickAction;
        objects[i+1]=reinterpret_cast<std::uintptr_t>(memory.data()+4);
        CaptionPut(memory.data(),0,pick+i);
        CaptionPut(memory.data(),4,image+0x31A310);
        CaptionPut(memory.data(),8,owner);
        CaptionPut(memory.data(),0x40,10u+i);
        CaptionPut(memory.data(),0x67,reinterpret_cast<std::uintptr_t>(captions[i]));
    }
    CaptionPut(door.data(),0x40,objects[1]);CaptionPut(door.data(),0x44,objects[2]);
    std::array<unsigned char,0x2800> display{};
    NativeActionList::Entry entry{pick,"Pick lock",0};
    CaptionPut(display.data(),0x70,entry);
    NativeActionList::State state{1,0,1,0};
    const auto widget=reinterpret_cast<std::uintptr_t>(display.data());
    unsigned selected=0;NativeActionList::Entry primary;
    Check(PrimaryAction(widget,state,47,selected,primary)&&selected==0&&primary.command==pick,
          "the real lockpick action is primary at a locked door");
    const auto policy=DoorActions(47,widget,state);
    Check(policy.Secondary()==peek&&!std::strcmp(policy.peekEntry.caption,"Look through keyhole"),
          "a lockpick-only list recovers the same locked door's secondary keyhole");
    entry={peek,"Look through keyhole",0};CaptionPut(display.data(),0x70,entry);
    Check(PrimaryAction(widget,state,47,selected,primary)&&selected==1&&primary.command==pick,
          "the actual lockpick command is primary even when the stock list has only the keyhole");
    nativeDoorState=previousDoorState;originalCanPerformAction=previousPredicate;image=previousImage;
    Check(VirtualFree(lookup,0,MEM_RELEASE)!=FALSE,"release the private locked-door fixture");
}
void ActionExtensionAdapter(){
    auto* allocation=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x3C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    Check(allocation!=nullptr,"extension fixture uses its own private ABI image rather than a game or named IPC");
    image=reinterpret_cast<std::uintptr_t>(allocation);
    std::array<unsigned char,0x1800> player{};std::array<unsigned char,0xD20> hud{};
    std::array<unsigned char,0xD00> osd{};std::array<unsigned char,0x40> data{};
    std::array<unsigned char,0x200> engine{};std::array<unsigned char,0xB00> database{};
    std::array<unsigned char,0x2800> display{};
    const auto actor=reinterpret_cast<std::uintptr_t>(player.data()),owner=reinterpret_cast<std::uintptr_t>(hud.data());
    const auto screen=reinterpret_cast<std::uintptr_t>(osd.data()),widget=reinterpret_cast<std::uintptr_t>(display.data());
    const auto put=[](void* base,unsigned offset,const auto& value){std::memcpy(static_cast<unsigned char*>(base)+offset,&value,sizeof(value));};
    const auto jump=[&](unsigned rva,const void* function){allocation[rva]=0xE9;const auto delta=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(function)-image-rva-5);put(allocation,rva+1,delta);};
    jump(0x299A0,reinterpret_cast<void*>(&ExtensionResolve));jump(0x31E90,reinterpret_cast<void*>(&ExtensionLocale));
    FlushInstructionCache(GetCurrentProcess(),allocation,0x3C0000);
    put(allocation,0x393E04,reinterpret_cast<std::uintptr_t>(data.data()));put(data.data(),8,actor);put(data.data(),0x18,screen);
    put(allocation,0x393DDC,reinterpret_cast<std::uintptr_t>(engine.data()));put(engine.data(),0xA5,reinterpret_cast<std::uintptr_t>(database.data()));
    put(database.data(),4,image+0x330200);
    put(database.data(),0xAF4,image+0x330100);put(allocation,0x330100,image+0x312318);put(allocation,0x312318,image+0x31E90);
    std::strcpy(reinterpret_cast<char*>(allocation+0x36A82C),"AllLevels/Interface/");std::strcpy(reinterpret_cast<char*>(allocation+0x36A844),"Cancel");
    put(player.data(),0,image+0x323D80);put(player.data(),0xBE6,std::uint32_t(47));put(osd.data(),0,image+0x321238);
    put(hud.data(),0,image+0x328AB8);put(hud.data(),0xCA3,widget);put(display.data(),0,image+0x325668);
    extensionHud=hud.data();extensionDatabase=database.data();extensionOsd=osd.data();
    originalActionCommit=&ExtensionCommit;originalActionAdd=&ExtensionAdd;nativeActionSelect=&ExtensionSelect;nativeActionRefresh=&ExtensionRefresh;nativeMapOpen=&ExtensionMap;nativeBriefingToggle=&ExtensionBriefing;
    actionExtensionsReady=actionsInstalled=true;config={};config.ammoAtWeapon=false;ammoReady=false;cinematicReady=false;
    shared->command=0;NativeCamera::fixtureContext=VRIPC::kInputGame;
    ActionCommit volatile commit=reinterpret_cast<ActionCommit>(reinterpret_cast<void*>(&ActionCommitHook));
    for(bool empty:{false,true})for(const auto request:{NativeActionExtension::Request::Map,NativeActionExtension::Request::Briefing}){
        std::memset(osd.data()+0xB97,0,6);actionExtension.Forget();pendingAction.Clear();actionCancelOwner=0;
        const std::uint32_t count=empty?0:3;put(display.data(),0x6C,count);put(display.data(),0x267C,std::uint32_t(0));
        put(display.data(),0x2703,std::uint8_t(1));put(display.data(),0x2701,std::uint8_t(empty));
        for(unsigned n=0;n<count;++n){NativeActionList::Entry entry{};entry.command=n==2?0:264523+n;std::strcpy(entry.caption,n==2?"Annuler":n?"Look through keyhole":"Open door");put(display.data(),0x70+n*sizeof(entry),entry);}
        const auto beforeLocale=extensionLocaleCalls,beforeRefresh=extensionRefreshes;
        const auto before=ExtensionStack();NativeUI::Tick();Check(before==ExtensionStack(),"actual extension localization/refresh adapter preserves x86 native caller stack");
        const unsigned nativeCount=empty?1:3;
        Check(*reinterpret_cast<std::uint32_t*>(display.data()+0x6C)==nativeCount+2&&extensionRefreshes==beforeRefresh+1,
              "actual native UI Tick appends Map/Briefing and refreshes the genuine native widget list");
        NativeUIIPC::Frame rendered;Check(NativeUIIPC::Read(shared,rendered)&&NativeUIIPC::ValidActions(rendered.actions)&&rendered.actions.total==nativeCount+2,
              "native UI exports the full actual extended list with the same serial/selection protocol");
        shared->hostPid=47;shared->actionPanelSerial=static_cast<LONG>(rendered.actions.serial);
        shared->actionPanelSelected=0;shared->hostTick=shared->actionPanelTick=static_cast<LONG>(GetTickCount());
        Check(HideScreenActions(owner),"extended native captions yield only after the host acknowledges their exact wrist replacement");
        Check(extensionLocaleCalls==beforeLocale+(empty?1:0),"only an empty original list queries its genuine localized Cancel");
        const std::uint32_t selected=nativeCount+(request==NativeActionExtension::Request::Briefing?1:0);put(display.data(),0x267C,selected);put(display.data(),0x2703,std::uint8_t(0));
        const unsigned beforeMap=extensionMapCalls,beforeBrief=extensionBriefingCalls;
        const auto stack=ExtensionStack();auto* result=commit(display.data());
        Check(stack==ExtensionStack(),"actual fastcall detour called through the native no-argument thiscall preserves ESP");
        Check(result==reinterpret_cast<NativeActionList::Entry*>(display.data()+0x70+(nativeCount-1)*sizeof(NativeActionList::Entry))&&
              NativeActionExtension::Cancel(*result),"actual detour returns the genuine localized Cancel Entry pointer rather than a command number");
        Check(extensionMapCalls==beforeMap&&extensionBriefingCalls==beforeBrief&&pendingAction.request==request,
              "panel open waits until after original native Cancel caller finishes");
        // Model only the native caller's already verified Cancel removal.
        put(display.data(),0x6C,static_cast<std::uint32_t>(nativeCount-1));
        NativeUI::Tick();
        Check(extensionMapCalls==beforeMap+(request==NativeActionExtension::Request::Map?1:0)&&
              extensionBriefingCalls==beforeBrief+(request==NativeActionExtension::Request::Briefing?1:0)&&pendingAction.request==NativeActionExtension::Request::None,
              "completed-frame native UI dispatch opens exactly the chosen Map or Briefing once");
        NativeUI::Tick();Check(extensionMapCalls==beforeMap+(request==NativeActionExtension::Request::Map?1:0)&&
              extensionBriefingCalls==beforeBrief+(request==NativeActionExtension::Request::Briefing?1:0),"a second completed frame cannot toggle the opened panel back off");
    }
    std::memset(osd.data()+0xB97,0,6);put(display.data(),0x2703,std::uint8_t(1));put(display.data(),0x6C,std::uint32_t(2));
    NativeActionList::Entry genuine{},cancel{};genuine.command=264523;std::strcpy(genuine.caption,"Open door");std::strcpy(cancel.caption,"Annuler");
    put(display.data(),0x70,genuine);put(display.data(),0x70+sizeof(genuine),cancel);put(display.data(),0x267C,std::uint32_t(0));
    NativeUI::Tick();put(display.data(),0x2703,std::uint8_t(0));
    const auto nativeStack=ExtensionStack();auto* genuineResult=commit(display.data());
    Check(nativeStack==ExtensionStack()&&genuineResult==reinterpret_cast<NativeActionList::Entry*>(display.data()+0x70)&&
          genuineResult->command==264523&&pendingAction.request==NativeActionExtension::Request::None,
          "actual detour preserves the genuine original world-action Entry pointer and creates no VR-panel request");
    const auto previousText=originalTextDraw;
    const bool previousQueue=NativeUIWristQueueInstalled;
    originalTextDraw=&ActionOriginal;NativeUIWristQueueInstalled=true;
    put(display.data(),0x267C,1u);
    NativeUIIPC::PublishActionGesture(shared,ActionGesture::Mode::Tap,GetTickCount());
    Check(commit(display.data())==reinterpret_cast<NativeActionList::Entry*>(display.data()+0x70),
          "a Y tap selects the primary native action after E-up has already closed the display");
    NativeUIIPC::PublishActionGesture(shared,ActionGesture::Mode::Cancel,GetTickCount());
    Check(!commit(display.data())&&pendingAction.request==NativeActionExtension::Request::None,
          "interrupting a Y gesture closes the display without executing the primary action");
    NativeUIIPC::PublishActionGesture(shared,ActionGesture::Mode::Native,GetTickCount());
    originalTextDraw=previousText;NativeUIWristQueueInstalled=previousQueue;
    NativeInteractions::fixtureWheelAvailable=true;
    put(display.data(),0x2703,std::uint8_t(1));NativeUI::Tick();
    put(display.data(),0x267C,std::uint32_t(4));NativeUI::Tick();
    NativeUIIPC::Frame inventoryFrame{};
    Check(NativeUIIPC::Read(shared,inventoryFrame)&&(inventoryFrame.enabled&NativeUIIPC::InventoryFocused)&&
          NativeInteractions::fixtureWheelPlayer==actor&&pendingAction.request==NativeActionExtension::Request::None,
          "highlighting Inventory previews immediately while the native action is still held");
    put(display.data(),0x267C,std::uint32_t(3));NativeUI::Tick();
    Check(!NativeInteractions::fixtureWheelPlayer,"highlighting another action closes the held carousel");
    put(display.data(),0x267C,std::uint32_t(4));NativeUI::Tick();
    put(display.data(),0x2703,std::uint8_t(0));auto* releasedInventory=commit(display.data());
    Check(releasedInventory&&NativeActionExtension::Cancel(*releasedInventory)&&!NativeInteractions::fixtureWheelPlayer&&
          pendingAction.request==NativeActionExtension::Request::None,"release closes the preview through native Cancel without committing Inventory");
    NativeInteractions::fixtureWheelAvailable=false;
    put(display.data(),0x6C,std::uint32_t(126));put(display.data(),0x2703,std::uint8_t(1));
    for(unsigned n=0;n<126;++n){NativeActionList::Entry entry{};entry.command=n==125?0:264523+n;std::strcpy(entry.caption,n==125?"Annuler":"Native world choice");put(display.data(),0x70+n*sizeof(entry),entry);}
    NativeUI::Tick();Check(*reinterpret_cast<std::uint32_t*>(display.data()+0x6C)==128,"fixture reaches full native capacity with its two private choices");
    put(display.data(),0x267C,std::uint32_t(127));
    ActionAdd volatile add=reinterpret_cast<ActionAdd>(reinterpret_cast<void*>(&ActionAddHook));
    const auto addStack=ExtensionStack();add(display.data(),&genuine);
    Check(addStack==ExtensionStack()&&extensionNativeAdds==1&&*reinterpret_cast<std::uint32_t*>(display.data()+0x6C)==127,
          "actual RET4 add detour reclaims private slots before a changing world can overflow native capacity128");
    Check(*reinterpret_cast<std::uint32_t*>(display.data()+0x267C)==126,"changed world list leaves an invalidated virtual highlight on the moved native Cancel");
    Check(pendingAction.request==NativeActionExtension::Request::None,"world-list changes invalidate the prior virtual highlight without opening a panel");
    const auto secondAddStack=ExtensionStack();add(display.data(),&genuine);
    Check(secondAddStack==ExtensionStack()&&extensionNativeAdds==2&&*reinterpret_cast<std::uint32_t*>(display.data()+0x6C)==128,
          "two consecutive native insertions before the next completed frame retain all genuine capacity and RET4 stack");
    Check(*reinterpret_cast<std::uint32_t*>(display.data()+0x267C)==127&&actionCancelOwner==widget,
          "the second insertion follows the genuine Cancel again rather than highlighting its new world action");
    NativeUI::Tick();Check(*reinterpret_cast<std::uint32_t*>(display.data()+0x6C)==128,"capacity shortage retains all genuine native choices instead of forcing extra VR entries");
    put(display.data(),0x2703,std::uint8_t(0));
    auto* changedResult=commit(display.data());
    Check(changedResult==reinterpret_cast<NativeActionList::Entry*>(display.data()+0x70+127*sizeof(genuine))&&NativeActionExtension::Cancel(*changedResult)&&
          !actionCancelOwner&&pendingAction.request==NativeActionExtension::Request::None,
          "E release after a changing multi-insert list returns actual Cancel and revokes its selection lease");
    put(display.data(),0x6C,std::uint32_t(2));put(display.data(),0x267C,std::uint32_t(0));put(display.data(),0x2703,std::uint8_t(1));
    put(display.data(),0x70,genuine);put(display.data(),0x70+sizeof(genuine),cancel);NativeUI::Tick();
    put(display.data(),0x267C,std::uint32_t(3));add(display.data(),&genuine);
    Check(actionCancelOwner==widget&&*reinterpret_cast<std::uint32_t*>(display.data()+0x267C)==2,"virtual selection starts a genuine Cancel lease while native source changes");
    put(display.data(),0x267C,std::uint32_t(0));add(display.data(),&genuine);
    Check(!actionCancelOwner&&*reinterpret_cast<std::uint32_t*>(display.data()+0x267C)==0,
          "a deliberate new native selection revokes Cancel preservation before subsequent insertions");
    put(display.data(),0x2703,std::uint8_t(0));
    put(display.data(),0x6C,std::uint32_t(0));
    pendingAction={NativeActionExtension::Request::Map,actor,screen,GetTickCount()-251};const unsigned before=extensionMapCalls;
    NativeUI::Tick();Check(extensionMapCalls==before&&pendingAction.request==NativeActionExtension::Request::None,"expired deferred virtual action cannot open a later game/menu context");
    pendingAction={NativeActionExtension::Request::Map,actor+4,screen,GetTickCount()};NativeUI::Tick();
    Check(extensionMapCalls==before&&pendingAction.request==NativeActionExtension::Request::None,"changed player ownership revokes deferred panel open");
    NativeCamera::fixtureCinematic=true;
    pendingAction={NativeActionExtension::Request::Map,actor,screen,GetTickCount()};NativeUI::Tick();
    Check(extensionMapCalls==before&&pendingAction.request==NativeActionExtension::Request::None,
          "a newly started native cinematic revokes pending Map despite stale gameplay OSD flags");
    NativeCamera::fixtureCinematic=false;
    // Scene teardown releases the collection before its database/HUD/widget
    // storage. Old readable vtables must not authorize Resolve or refresh.
    put(display.data(),0x2703,std::uint8_t(1));put(display.data(),0x6C,std::uint32_t(2));put(display.data(),0x267C,std::uint32_t(0));
    put(display.data(),0x70,genuine);put(display.data(),0x70+sizeof(genuine),cancel);NativeUI::Tick();
    Check(actionExtension.Owner()==widget,"teardown fixture retains a real extended list from the departing scene");
    const auto beforeResolve=extensionResolves,beforeRefresh=extensionRefreshes;
    const auto oldCount=*reinterpret_cast<std::uint32_t*>(display.data()+0x6C);put(database.data(),4,std::uint32_t(0));
    NativeUI::Tick();
    Check(extensionResolves==beforeResolve&&extensionRefreshes==beforeRefresh&&!actionExtension.Owner()&&
          *reinterpret_cast<std::uint32_t*>(display.data()+0x6C)==oldCount,
          "released collection revokes native Resolve and forgets old widget ownership without mutation or native refresh");
    put(database.data(),4,image+0x330200);
    // Even a damaged/orphaned private entry cannot escape to the stock action
    // executor when the normal ownership/extension reader correctly refuses it.
    put(display.data(),0,std::uintptr_t(0));put(display.data(),0x6C,std::uint32_t(1));
    const auto privateEntry=NativeActionExtension::Choice(NativeActionExtension::Request::Map);put(display.data(),0x70,privateEntry);
    put(display.data(),0x267C,std::uint32_t(0));Check(commit(display.data())==nullptr,"unrecognized private command is filtered from the native Entry return on fallback");
    actionExtension.Forget();pendingAction.Clear();actionCancelOwner=0;actionExtensionsReady=false;actionsInstalled=false;currentHud=currentPlayer=currentActionDisplay=0;
    jump(0x299A0,reinterpret_cast<void*>(&RestoredLayoutResolve));
    FlushInstructionCache(GetCurrentProcess(),allocation,0x3C0000);
    put(hud.data(),8,owner+0x100);
    std::array<unsigned char,0x90> layout{};
    std::array<unsigned char,0x80> geometryPool{};
    const auto pool=reinterpret_cast<std::uintptr_t>(geometryPool.data());
    put(allocation,0x330200+0x14,reinterpret_cast<std::uintptr_t>(engine.data())+0x50);
    put(engine.data(),0x54,pool);
    put(geometryPool.data(),0x10+0x54,owner);
    put(layout.data(),0,image+0x328800);
    put(layout.data(),0x7B,std::uint8_t(1));
    const LayoutReferences saved{777,0x7ffffff0u,47,0x40000010u,0};
    put(layout.data(),0x56,saved);
    originalHudLayout=&RestoredLayout;
    HudLayoutHook(layout.data(),nullptr);
    LayoutReferences retained{};
    Check(checkedLayouts==1&&Read(reinterpret_cast<std::uintptr_t>(layout.data())+0x56,retained)&&retained==saved,
        "the original list is restored after native resize, even when the saved layout calls through a subclass");
    readSavedReference=&ReadSavedReference;
    std::uintptr_t loadedObject=owner;
    loadedObjectReference=0xcccd0000u;
    Check(ReadSavedObjectHook(data.data(),nullptr,&loadedObject)==data.data()&&!loadedObject,
        "the object deserializer replaces the unreadable tagged reference with an empty object and preserves its return ABI");
    loadedObjectReference=0x40000010u;
    Check(ReadSavedObjectHook(data.data(),nullptr,&loadedObject)==data.data()&&loadedObject==owner,
        "the object deserializer resolves valid tagged geometry from the current scene");
    readSavedReference=nullptr;
    originalHudLayout=nullptr;
    image=0;VirtualFree(allocation,0,MEM_RELEASE);
}
std::array<const Sprites*,128> submittedRows{};
void* __thiscall RememberRow(void*,unsigned index,const Sprites* sprites,const Basis*,const Vec3*,unsigned,unsigned){
    submittedRows[index]=sprites;
    return nullptr;
}
void* __thiscall RememberVitals(void*,unsigned batch,const Sprites* sprites,const Basis* basis,const Vec3* origin,
                                unsigned blend,unsigned kind){
    static Transform transforms[4];
    static struct {std::uint32_t reserved[4];Transform* transform;} queue[4];
    Check(batch>=51&&batch<=54&&blend==(batch==51?10u:11u)&&kind==1,"wrist vitals use the game's own render modes");
    const auto index=batch-51;
    submittedRows[batch]=sprites;
    transforms[index]={*basis,*origin};
    queue[index].transform=&transforms[index];
    return &queue[index];
}
void HiddenVitalsUseStockArt(){
    alignas(4) std::array<unsigned char,0xD20> hud{};
    const auto put=[&](unsigned offset,const auto& value){std::memcpy(hud.data()+offset,&value,sizeof(value));};
    const Basis basis{{0,0,1},{0,1,0},{1,0,0}};
    const Vec3 origin{1,2,6};
    put(0xC28,basis);
    std::array<std::array<NativeReticle::Sprite,2>,4> art{};
    std::array<Sprites,4> headers{};
    for(unsigned i=0;i<headers.size();++i){
        const auto batch=51+i;
        const auto address=0x2B0+0x2C*batch;
        art[i][0]={{},.1f,.3f,.9f,.4f,.2f,float(i+1)*.1f,0xcafeca00u+batch};
        if(batch==54)art[i][0].height=-art[i][0].height;
        art[i][1]=art[i][0];art[i][1].color=0x55ffffffu;
        headers[i]={0,art[i].data()};
        put(address,&headers[i]);put(address+4,batch==54?2u:1u);put(address+8,origin);
        put(0x1C+4*batch,batch);
    }
    put(0xCB4,42);put(0xCC4,.6f);
    WristPass pass;
    constexpr auto vitals=static_cast<unsigned>(Part::Vitals);
    pass.hud=reinterpret_cast<std::uintptr_t>(hud.data());pass.buffer=0x40;
    pass.submission=&hudSubmissions[0];pass.active[vitals]=true;
    wristPass=&pass;originalEnqueue=&RememberVitals;
    auto& group=pass.groups[vitals];
    RestoreHiddenVitals(pass);
    Check(group.count==4&&submittedRows[54]->count==2,"restore both native alarm layers along with the stock health icon");
    for(unsigned i=0;i<headers.size();++i){
        const auto* queued=submittedRows[51+i];
        Check(queued!=&headers[i]&&headers[i].count==0&&queued->data!=art[i].data()&&
              std::memcmp(queued->data,art[i].data(),queued->count*sizeof(art[i][0]))==0,
              "queued stock cells keep their atlas region, geometry and tint without changing the game's HUD state");
    }
    RestoreHiddenVitals(pass);
    Check(group.count==4,"a native vitals batch already queued for this eye is preserved");
    group.entries[0].layout.origin={(31.f-1920.f)*.003f,(50.f-1080.f)*.005f,6};
    group.entries[3].layout.origin={(39.f-1920.f)*.006f,(66.f-1080.f)*.010f,6};
    group.AlignAlarm(3840.f,2160.f);
    const auto& alarmLayout=group.entries[3].layout;
    Check(std::abs(alarmLayout.origin.x-(39.f-1920.f)*.003f)<.00001f&&
          std::abs(alarmLayout.origin.y-(66.f-1080.f)*.005f)<.00001f&&
          std::abs(alarmLayout.basis.right.x-.5f)<.00001f&&std::abs(alarmLayout.basis.up.y-.5f)<.00001f&&
          alarmLayout.origin.z==6,"alarm cells share the cached health projection without changing depth or native art");
    put(0xCB4,0);put(0xCC4,0.f);
    group.count=0;
    RestoreHiddenVitals(pass);
    Check(group.count==2&&group.Has(51)&&group.Has(52),"empty health and zero alarm omit both native fills");
    wristPass=nullptr;originalEnqueue=nullptr;
}
void LongInventoryGlyphs(){
    originalEnqueue=&RememberRow;
    frontendLayout={};
    const FrontendDraw draw{{},0x40,152};
    frontendDraw=&draw;
    const Basis basis{{0,0,1},{0,1,0},{1,0,0}};
    const Vec3 origin{0,0,100};
    NativeReticle::Sprite glyph{};
    const Sprites packet{1,&glyph};
    for(unsigned index=0;index<submittedRows.size();++index){
        glyph.position.x=static_cast<float>(index);
        glyph.color=0xFF06040Cu;
        EnqueueHook(reinterpret_cast<void*>(draw.buffer),nullptr,index,&packet,&basis,&origin,10,1);
    }
    for(unsigned index=0;index<submittedRows.size();++index){
        const auto* row=submittedRows[index];
        Check(row&&row!=&packet&&row->data[0].color==0xFF989898u&&row->data[0].position.x==index,
            "all queued loadout glyphs keep their brightness and packet lifetime beyond the old 64 batches");
    }
    const FrontendDraw selection{{},draw.buffer,0,true};
    frontendDraw=&selection;
    glyph.color=0xB0787878u;
    EnqueueHook(reinterpret_cast<void*>(draw.buffer),nullptr,0,&packet,&basis,&origin,10,1);
    Check(submittedRows[0]&&submittedRows[0]->data[0].color==0xB0000000u&&glyph.color==0xB0787878u,
          "selection strip is black with its original opacity while the stock sprite stays intact");
    const FrontendDraw focusedOption{{},draw.buffer,0,false,255};
    frontendDraw=&focusedOption;
    EnqueueHook(reinterpret_cast<void*>(draw.buffer),nullptr,0,&packet,&basis,&origin,10,1);
    const FrontendDraw idleOption{{},draw.buffer,0,false,163};
    frontendDraw=&idleOption;
    glyph.color=0xB0FFFFFFu;
    EnqueueHook(reinterpret_cast<void*>(draw.buffer),nullptr,1,&packet,&basis,&origin,10,1);
    Check(submittedRows[0]->data[0].color==0xB0FFFFFFu&&submittedRows[1]->data[0].color==0xB0A3A3A3u&&
          glyph.color==0xB0FFFFFFu,"VR settings can brighten and dim native glyphs without changing their opacity");
    frontendDraw=nullptr;
    frontendLayout={};
    originalEnqueue=nullptr;
}
}
int main(){
    using NativeFrontendLayout::Canvas;
    using NativeFrontendLayout::Screen;
    Check(NativeFrontendLayout::StandardWindow("GraphicsMenu1")&&NativeFrontendLayout::StandardWindow("GraphicsMenu2")&&
          NativeFrontendLayout::StandardWindow("CreditsMenu"),
          "both stock graphics and credits roots receive scaled interface controls");
    for(const Canvas canvas: {Canvas{1280,960,108.f},Canvas{3840,2160,108.f}}){
        const float w=static_cast<float>(canvas.width),h=static_cast<float>(canvas.height);
        const auto label=NativeFrontendLayout::Widget(Screen::Main,canvas,"Continue",{.5f*w,.55f*h,0});
        const auto scene=NativeFrontendLayout::Widget(Screen::None,canvas,"Panorama",{.5f*w,.55f*h,0});
        Check(std::fabs(label.x*1480.f-w)<1.f&&scene.x==1.f&&scene.y==1.f&&scene.dx==0.f&&scene.dy==0.f,
              "the main menu gets resolution-relative labels while the full panorama keeps its original geometry");
        Check(NativeFrontendLayout::ListPosition(canvas,"Normal",{w*.6f,93.f,0.f})&&
              !NativeFrontendLayout::ListPosition(canvas,"SelectionBar",{w*.6f,h-50.f,0.f}),
              "moving focus to the footer cannot compress loadout rows");
        Canvas dense=canvas;
        dense.listBottom=625.f;
        const auto rowA=NativeFrontendLayout::Widget(Screen::Equipment,dense,"Normal",{w*.55f,75.f,0.f});
        const auto rowB=NativeFrontendLayout::Widget(Screen::Equipment,dense,"Normal",{w*.55f,90.f,0.f});
        const auto mid=[&](const auto& transform,float y){return h*.5f+(y-h*.5f)*transform.y+transform.dy;};
        Check(rowA.x==rowA.y&&rowB.x==rowB.y&&mid(rowB,90.f)-mid(rowA,75.f)>15.f*rowB.y,
              "a full weapon list keeps the aspect of the original glyphs with space between consecutive rows");
        const auto strip=NativeFrontendLayout::Widget(Screen::Equipment,dense,"SelectionBar",{w*.55f,81.f,0});
        Check(strip.y==rowA.y&&std::fabs(mid(strip,81.f)-2.f*strip.y-mid(rowA,75.f))<.01f,
              "the stock strip and row lettering use the same vertical transform at either resolution");
        NativeFrontendLayout::Viewport scroll{.5f-261.f/w,.5f-124.f/h,550.f/w,169.f/h};
        const auto originalScroll=scroll;
        Check(NativeFrontendLayout::ResizeViewport(canvas,scroll)&&
              std::fabs(scroll.width-originalScroll.width*label.x)<.0001f&&
              std::fabs(scroll.x-(.5f+(originalScroll.x-.5f)*label.x))<.0001f,
              "save-slot viewport follows the same transforms as the surrounding labels");
        NativeFrontendLayout::Viewport sceneViewport{0,0,1,1};
        Check(!NativeFrontendLayout::ResizeViewport(canvas,sceneViewport)&&sceneViewport.width==1.f,
              "full panorama never enters the save-slot viewport transform");
        for(const auto x:{36.f,w-40.f}){
            const auto footer=NativeFrontendLayout::Widget(Screen::Equipment,canvas,"Footer",{x,h-50.f,0});
            const float placedX=.5f*w+(x-.5f*w)*footer.x+footer.dx;
            const float placedY=.5f*h+(h-50.f-.5f*h)*footer.y+footer.dy;
            Check(std::fabs(placedY-h*.831f)<.02f&&std::fabs(placedX-w*(x<.5f*w?.245f:.755f))<.02f,
                  "pre-mission footer uses the same normalized position at both tested resolutions");
            const bool back=x<.5f*w;
            auto button=canvas;button.footer=back?NativeFrontendLayout::FooterFocus::Back:NativeFrontendLayout::FooterFocus::Accept;
            const float origin=back?32.f:w-632.f;
            const auto bar=NativeFrontendLayout::Widget(Screen::Equipment,button,"SelectionBar",{origin,h-46.f,0});
            const float left=w*.5f+(origin-w*.5f)*bar.x+bar.dx,right=left+592.f*bar.x;
            Check(left<placedX&&placedX<right&&(back?right<w*.5f:left>w*.5f),
                  "the native footer bar fits only the selected Back or Accept control");
        }
    }
    HiddenVitalsUseStockArt();
    LongInventoryGlyphs();
    CaptionArenaLifetime();
    ActionHookInitialization();
    NativeUIIPC::Shared wire;shared=&wire;config={};config.hideScreenVitals=true;config.wristHUD=config.actionsAtHand=config.hideScreenWeapon=false;
    std::array<unsigned char,0xD20> hud{};image=0x400000;const std::uintptr_t hudTable=image+0x328AB8;std::memcpy(hud.data(),&hudTable,4);
    NativeUIAbiHud=reinterpret_cast<std::uintptr_t>(hud.data());currentHud=NativeUIAbiHud;currentPlayer=0x12345678;vitalsValid=true;
    NativeUIBatchOriginal=reinterpret_cast<void*>(&NativeUIAbiOriginal);NativeUIBatchSkip=reinterpret_cast<void*>(&NativeUIAbiSkip);
    for(bool valid:{false,true})for(unsigned texture:{0u,43u,50u,51u,52u,53u,54u,55u}){
        wire.hostPid=47;wire.panelTick=static_cast<LONG>(GetTickCount());sampleTick=GetTickCount();vitalsValid=valid;
        const bool skip=texture>=51&&texture<=54;State expected,actual;NativeUIAbiIndex=texture;
        NativeUIAbiFunction=skip?reinterpret_cast<void*>(&NativeUIAbiSkip):reinterpret_cast<void*>(&NativeUIAbiOriginal);NativeUIAbiOutput=&expected;NativeUIAbiRun();
        NativeUIAbiFunction=reinterpret_cast<void*>(&NativeUIBatchHook);NativeUIAbiOutput=&actual;NativeUIAbiRun();
        Check(actual.regs[7]==expected.regs[7],"actual native UI thunk selects exact skip/pass rejoin from texture index and native owner");
        Check(!std::memcmp(actual.regs,expected.regs,sizeof(actual.regs)),"all GPR/ESP and native rejoin EFLAGS survive C++ helper");
        Check(!std::memcmp(actual.fx,expected.fx,sizeof(actual.fx)),"live x87 stack/control and XMM0..7 survive actual native UI helper");
    }
    Check(hiddenBatches==8,"all four native vitals batches stay hidden even while the wrist is disabled or its sample is missing");
    wire.hostPid=wire.panelTick=0;shared=nullptr;sampleTick=GetTickCount()-1000;NativeCamera::fixtureContext=VRIPC::kInputMenu;
    Check(NativeUIShouldSkip(NativeUIAbiHud,51),"no host lease, no data sample, and a different native camera cannot reveal owned health");
    VRBridge::fixtureRequested=false;Check(!NativeUIShouldSkip(NativeUIAbiHud,51),"VR-off immediately restores native health textures");VRBridge::fixtureRequested=true;
    Check(!NativeUIShouldSkip(NativeUIAbiHud+4,51),"foreign or unverified HUD cannot be hidden");
    NativeAimUI::fixtureReticleHidden=true;
    Check(NativeUIShouldSkip(NativeUIAbiHud,43)&&NativeUIShouldSkip(NativeUIAbiHud,44),"actual final texture-loop adapter consumes the reticle veto after native layout can repopulate counts");
    NativeAimUI::fixtureReticleHidden=false;
    Check(!NativeUIShouldSkip(NativeUIAbiHud,43)&&!NativeUIShouldSkip(NativeUIAbiHud,44),"the real optical-panel policy can preserve its original reticle at final submit");
    NativeUIWristQueueInstalled=true;NativeAimUI::fixtureReticleHidden=true;
    for(unsigned texture:{0u,43u,44u,49u,53u,55u}){
        State expected,actual;NativeUIAbiIndex=texture;
        NativeUIAbiFunction=texture==43||texture==44?NativeUIBatchSkip:NativeUIBatchOriginal;
        NativeUIAbiOutput=&expected;NativeUIAbiRun();
        NativeUIAbiFunction=reinterpret_cast<void*>(&NativeUIBatchHook);NativeUIAbiOutput=&actual;NativeUIAbiRun();
        Check(!std::memcmp(actual.regs,expected.regs,sizeof(actual.regs))&&!std::memcmp(actual.fx,expected.fx,sizeof(actual.fx)),
            "native wrist batch fast path preserves CPU state and retains the exact reticle veto");
    }
    NativeUIWristQueueInstalled=false;NativeAimUI::fixtureReticleHidden=false;
    NativeWristPlacement();
    PickupIconLayout();
    NativeTextRoles();
    shared=&wire;NativeCamera::fixtureContext=VRIPC::kInputGame;
    ActionRenderLease();
    WeaponRenderPolicy();
    CursorGeometryPolicy();
    image=0;config.enabled=false;wire.hostPid=47;NativeMenuNavigation::result=true;
    wire.hostTick=wire.commandTick=static_cast<LONG>(GetTickCount());
    wire.command=static_cast<LONG>(NativeUIIPC::Command::MenuDown);const LONG beforeAck=wire.commandAck;
    NativeUI::Tick();NativeUIIPC::Frame frontEnd{};
    Check(NativeMenuNavigation::calls==1&&NativeMenuNavigation::lastCode==0x100&&wire.commandAck==beforeAck+1&&wire.command==0,
        "native front-end commands are consumed without a player/HUD or enabled wrist rendering");
    Check(NativeUIIPC::Read(&wire,frontEnd)&&frontEnd.enabled&&!frontEnd.gameplay&&!frontEnd.vitalsValid,
        "playerless native menu publishes a fresh enabled bridge without fabricated gameplay/vitals");
    wire.hostTick=wire.commandTick=static_cast<LONG>(GetTickCount()-300);wire.command=static_cast<LONG>(NativeUIIPC::Command::MenuConfirm);
    NativeUI::Tick();Check(NativeMenuNavigation::calls==1&&wire.commandAck==beforeAck+2&&wire.command==0,
        "expired front-end confirm is acknowledged and discarded before native dispatch");
    NativeCamera::fixtureCinematic=true;wire.hostTick=wire.commandTick=static_cast<LONG>(GetTickCount());
    wire.command=static_cast<LONG>(NativeUIIPC::Command::MenuConfirm);NativeUI::Tick();
    Check(NativeMenuNavigation::calls==1&&wire.commandAck==beforeAck+3&&wire.command==0,
        "cinematic entry discards an already queued native menu Confirm; Escape skip remains the game's input");
    NativeCamera::fixtureCinematic=false;
    ActionExtensionAdapter();
    LockedDoorPriority();
    std::printf("Native UI x86 ABI: %u checks passed.\n",checks);
}
