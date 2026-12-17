// Read-only audit against both actual PE files. No game, hooks or VR session.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "game/core/native_profile.hpp"
#include "game/interaction/native_action_list.hpp"
namespace {
unsigned checks=0;
void Check(bool value,const char* name){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",name);std::exit(1);}}
std::vector<unsigned char> Image(const wchar_t* path){
    FILE* file=_wfopen(path,L"rb");Check(file!=nullptr,"open owned executable");
    Check(!std::fseek(file,0,SEEK_END),"seek executable");const auto length=std::ftell(file);
    Check(length>0&&length<32*1024*1024,"bounded file length");std::rewind(file);
    std::vector<unsigned char> raw(static_cast<std::size_t>(length));Check(std::fread(raw.data(),1,raw.size(),file)==raw.size(),"read PE");std::fclose(file);
    Check(raw.size()>sizeof(IMAGE_DOS_HEADER),"DOS header");const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(raw.data());
    Check(dos->e_magic==IMAGE_DOS_SIGNATURE&&dos->e_lfanew>0&&static_cast<std::size_t>(dos->e_lfanew)+sizeof(IMAGE_NT_HEADERS32)<=raw.size(),"PE header bounds");
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS32*>(raw.data()+dos->e_lfanew);
    Check(pe->Signature==IMAGE_NT_SIGNATURE&&pe->OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC&&pe->OptionalHeader.ImageBase==0x400000,"native x86 image ABI");
    Check(pe->OptionalHeader.SizeOfImage<32*1024*1024&&pe->OptionalHeader.SizeOfHeaders<=raw.size(),"mapped image bounds");
    std::vector<unsigned char> image(pe->OptionalHeader.SizeOfImage);
    std::memcpy(image.data(),raw.data(),pe->OptionalHeader.SizeOfHeaders);
    const auto* section=IMAGE_FIRST_SECTION(pe);
    for(unsigned i=0;i<pe->FileHeader.NumberOfSections;++i){const auto& s=section[i];
        Check(std::size_t(s.PointerToRawData)+s.SizeOfRawData<=raw.size()&&std::size_t(s.VirtualAddress)+s.SizeOfRawData<=image.size(),"section bounds");
        if(s.SizeOfRawData)std::memcpy(image.data()+s.VirtualAddress,raw.data()+s.PointerToRawData,s.SizeOfRawData);}
    return image;
}
std::uint32_t U32(const std::vector<unsigned char>& image,std::uintptr_t at){Check(at+4<=image.size(),"read scalar bounds");std::uint32_t value=0;std::memcpy(&value,image.data()+at,4);return value;}
void ActualGetters(const std::vector<unsigned char>& steam){
    auto* code=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));Check(code!=nullptr,"private native getter executable buffer");
    std::vector<unsigned char> player(0x1800),renderer(0x1800),engine(0x100);
    const std::uintptr_t source=0x12345678,baseline=0x11223344,effect=0x55667788;
    std::memcpy(player.data()+0x5C,&source,4);
    // Actual retail175 MOV EAX,[ECX+5C]; RET. The callback must read the
    // correct source field, not the unrelated primitive used by old r3.
    std::memcpy(code,steam.data()+0x7C0B0,4);FlushInstructionCache(GetCurrentProcess(),code,4);
    using Source=std::uintptr_t(__thiscall*)(void*);
    Check(reinterpret_cast<Source>(code)(player.data())==source,"execute actual Steam player source getter");
    // Actual5E53A0 scene-selector body. Relocate ONLY its A1 engine-global
    // operand into our own pointer; all branch offsets and field reads remain
    // exact Steam instructions. No game memory or device is used.
    constexpr unsigned bytes=36;std::memcpy(code,steam.data()+0x1E53A0,bytes);
    Check(code[0]==0xA1&&U32(steam,0x1E53A1)==0x79457C,"actual scene getter global relocation site");
    std::uintptr_t engineAddress=reinterpret_cast<std::uintptr_t>(engine.data());
    const auto slot=reinterpret_cast<std::uintptr_t>(&engineAddress);std::memcpy(code+1,&slot,4);
    std::memcpy(renderer.data()+0x13EA,&baseline,4);std::memcpy(renderer.data()+0x13F2,&effect,4);
    std::uint32_t amount=0;std::memcpy(engine.data()+0x5E,&amount,4);engine[0x5D]=0;FlushInstructionCache(GetCurrentProcess(),code,bytes);
    Check(reinterpret_cast<Source>(code)(renderer.data())==baseline,"execute Steam ordinary scene surface field");
    engine[0x5D]=1;Check(reinterpret_cast<Source>(code)(renderer.data())==effect,"execute Steam effect scene surface field");
    amount=0xBF800000;std::memcpy(engine.data()+0x5E,&amount,4);
    Check(reinterpret_cast<Source>(code)(renderer.data())==baseline,"execute Steam disabled-effect scene fallback");
    Check(VirtualFree(code,0,MEM_RELEASE)!=FALSE,"release private getter code");
}
void ActualNavigationTargets(){
    constexpr std::uintptr_t base=0x400000,display=0x10000000;
    std::vector<unsigned char> object(0x2800);const std::uint32_t table=base+0x325668,count=1;
    std::memcpy(object.data(),&table,4);std::memcpy(object.data()+0x6C,&count,4);object[0x2703]=1;
    const auto reader=[&](std::uintptr_t at,auto& value){if(at<display||at-display+sizeof(value)>object.size())return false;std::memcpy(&value,object.data()+at-display,sizeof(value));return true;};
    Check(NativeActionList::NavigationTarget(base,display,1,reader)==base+0x14EFB0,"production held-action Next target maps Steam rather than legacy alias");
    Check(NativeActionList::NavigationTarget(base,display,-1,reader)==base+0x14F010,"production held-action Previous target maps Steam");
    Check(!NativeActionList::NavigationTarget(base,display,0,reader),"invalid action navigation direction rejected");
}
}
int wmain(int argc,wchar_t** argv){
    if(argc!=3){std::fprintf(stderr,"Usage: native-profile-test LEGACY_EXE STEAM_EXE\n");return 2;}
    char digest[65]{};Check(HashFile(argv[1],digest)&&!std::strcmp(digest,kSupportedSha256),"exact legacy profile hash");
    Check(HashFile(argv[2],digest)&&!std::strcmp(digest,kSteam175Sha256),"exact Steam profile hash");
    auto old=Image(argv[1]),steam=Image(argv[2]);constexpr std::uintptr_t base=0x400000;
    const auto reader=[&](std::uintptr_t at,auto& value){if(at<base||at-base+sizeof(value)>steam.size())return false;std::memcpy(&value,steam.data()+at-base,sizeof(value));return true;};
    Check(NativeProfile::Selected()==ContractsProfile::Id::Legacy174,"private fixture default remains legacy");
    for(const auto& entry:NativeProfile::Detail::Entries){
        Check(NativeProfile::Address(base,entry.legacy)==base+entry.legacy,"legacy addresses unchanged");
        Check(entry.legacy+NativeProfile::Detail::PrefixBytes<=old.size()&&entry.steam+NativeProfile::Detail::PrefixBytes<=steam.size(),"profile prefix bounds");
        Check(!std::memcmp(old.data()+entry.legacy,entry.oldBytes,NativeProfile::Detail::PrefixBytes),"exact audited legacy prefix");
        Check(!std::memcmp(steam.data()+entry.steam,entry.newBytes,NativeProfile::Detail::PrefixBytes),"exact audited Steam prefix");
    }
    Check(NativeProfile::Select(ContractsProfile::Id::Steam175),"select Steam");
    struct Anchor {std::uint32_t legacy,steam;unsigned char prefix[8];};
    constexpr Anchor independent[]={
        {0xC1920,0xC1930,{0x8B,0x55,0,0x57,0x8D,0x44,0x24,0x18}},
        {0x223720,0x223A50,{0x51,0x53,0x55,0x56,0x8B,0xF1,0x57,0x8B}},
        {0x1E6340,0x1E64C0,{0x83,0xEC,0x14,0x8B,0x44,0x24,0x20,0x8B}},
        {0x2AC150,0x2AC480,{0x83,0xEC,0x30,0x53,0x56,0x57,0x8B,0xF1}},
        {0x77240,0x77250,{0x81,0xEC,0x10,1,0,0,0x53,0x55}},
        {0x1368D0,0x1368E0,{0x8A,0x44,0x24,4,0x84,0xC0,0x56,0x8B}},
        {0x189400,0x189560,{0x8B,0x44,0x24,4,0x85,0xC0,0x7D,0x0C}},
        {0x217E00,0x218130,{0x8A,0x44,0x24,4,0x56,0x8B,0xF1,0x84}}};
    for(const auto& anchor:independent){
        Check(NativeProfile::Address(base,anchor.legacy)==base+anchor.steam,"independent camera/rig/fire/UI address anchor");
        Check(!std::memcmp(steam.data()+anchor.steam,anchor.prefix,sizeof(anchor.prefix)),"independent actual Steam native instructions");
    }
    for(const auto& entry:NativeProfile::Detail::Entries){
        Check(NativeProfile::Address(base,entry.legacy)==base+entry.steam,"explicit Steam address map");
        Check(NativeProfile::LegacyRva(entry.steam)==entry.legacy,"caller address inverse");
        Check(NativeProfile::Match(base,entry.legacy,entry.oldBytes,64,reader),"actual Steam prefix accepted using original exact source signature");
        auto wrong=std::vector<unsigned char>(entry.oldBytes,entry.oldBytes+64);wrong[0]^=1;
        Check(!NativeProfile::Match(base,entry.legacy,wrong.data(),wrong.size(),reader),"changed source signature rejected");
        const auto saved=steam[entry.steam];steam[entry.steam]^=1;
        Check(!NativeProfile::Match(base,entry.legacy,entry.oldBytes,64,reader),"changed live Steam byte rejected");steam[entry.steam]=saved;
    }
    for(const auto pair:{std::pair<std::uintptr_t,std::uintptr_t>{0x393DD0,0x394570},{0x393DDC,0x39457C},{0x393E04,0x3945A4},{0x3A1BE4,0x3A2384},
                         {0x323D80,0x323D80},{0x32B9A0,0x32B9A8},{0x32C654,0x32C664},{0x32C90C,0x32C91C},{0x33E4D0,0x33E4E8}})
        Check(NativeProfile::Address(base,pair.first)==base+pair.second,"independently reviewed static/global map");
    Check(U32(old,0x32B9A0)==base+0x1F5430&&U32(steam,0x32B9A8)==base+0x1F5700,
        "independent native OpenGL vtable identities from both original executable images");
    Check(NativeProfile::LegacyRva(0x32B9A8)==0x32B9A0,"OpenGL renderer vtable has an explicit eight-byte shift");
    Check(U32(old,0x2E0906)==base+0x33E4D0&&U32(old,0x33E4D0+0x24)==base+0x2E0A70,
        "actual legacy draw-buffer constructor and DrawSprites vtable slot agree");
    Check(U32(steam,0x2E0D86)==NativeProfile::Address(base,0x33E4D0)&&
          U32(steam,0x33E4E8+0x24)==NativeProfile::Address(base,0x2E0A70),
        "actual Steam constructor owns translated DrawSprites table, including its extra eight-byte shift");
    Check(NativeProfile::LegacyRva(0x33E4E8)==0x33E4D0,"Steam draw-buffer table inverse uses the exact constructor address");
    Check(U32(old,0x33E4D0+0x20)==base+0x2E0A00&&U32(steam,0x33E4E8+0x20)==NativeProfile::Address(base,0x2E0A00),
        "native HUD enqueue hook targets the sprite queue slot in both editions");
    Check(U32(steam,NativeProfile::Address(base,0x76DF0)-base+0x16)==NativeProfile::Address(base,0x393DDC),"real Steam FireStart uses translated engine global");
    Check(U32(steam,0x1DD371)==NativeProfile::RendererField(0x1292),"real Steam alpha flag field moved by four");
    Check(U32(steam,0x1E53B7)==NativeProfile::RendererField(0x13EE)&&U32(steam,0x1E53BE)==NativeProfile::RendererField(0x13E6),"actual scene getter uses both translated surface fields");
    Check(!std::strcmp(reinterpret_cast<const char*>(steam.data()+NativeProfile::Address(base,0x35D148)-base),"HitTorsoBack"),"damage clip literal map");
    Check(!std::strcmp(reinterpret_cast<const char*>(steam.data()+NativeProfile::Address(base,0x36A82C)-base),"AllLevels/Interface/")&&
          !std::strcmp(reinterpret_cast<const char*>(steam.data()+NativeProfile::Address(base,0x36A844)-base),"Cancel"),"localized action manager key literals");
    Check(U32(steam,0x323D80+0x144)==NativeProfile::Address(base,0x7E8D0),"real player v144 matches translated damage animation method");
    Check(U32(steam,0x323D80+0x1BC)==NativeProfile::Address(base,0x7C0A0),"real player source getter identity");
    Check(U32(steam,0x323D80+0x3B8)==NativeProfile::Address(base,0x133690),"real player native AIM method");
    Check(U32(steam,0x808BC+11*4)==NativeProfile::Address(base,0x80760)&&U32(steam,0x808BC+12*4)==NativeProfile::Address(base,0x806FC),"real native reload branch table addresses");
    for(const auto caller:{0x1D593Cu,0x1D62B4u,0x1D6D62u}){
        const auto instruction=NativeProfile::Address(base,caller-5)-base,end=NativeProfile::Address(base,caller)-base;
        Check(instruction+5==end&&steam[instruction]==0xE8,"actual GPU palette call instruction is mapped before return point");
        std::int32_t relative=0;std::memcpy(&relative,steam.data()+instruction+1,4);
        Check(base+end+relative==NativeProfile::Address(base,0x2BA4F0),"actual Steam GPU call resolves to translated palette builder");
    }
    ActualGetters(steam);
    ActualNavigationTargets();
    Check(!NativeProfile::Select(ContractsProfile::Id::Unsupported)&&!NativeProfile::Address(base,0x77240)&&!NativeProfile::Match(base,0x77240,old.data()+0x77240,16,reader),"unsupported profile fails closed");
    NativeProfile::Select(ContractsProfile::Id::Legacy174);
    std::printf("Native profile: %u checks passed against both real PE files; no game/hooks/input.\n",checks);return 0;
}
