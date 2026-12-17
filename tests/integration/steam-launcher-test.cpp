// Real profile fingerprints and owned-process lifetime checks. This launches
// only its own short-lived fixture executable, never the game or Steam.
#define wmain ContractsLauncherEntryFixture
#include "launcher/launcher.cpp"
#undef wmain
#include <cassert>
#include <vector>

namespace {
unsigned checks=0;
void Check(bool okay){++checks;if(!okay)std::fprintf(stderr,"Steam launcher check %u failed.\n",checks);assert(okay);}
void Profiles(){
    using namespace ContractsProfile;
    const auto* legacy=Identify(kSupportedSha256);const auto* steam=Identify(kSteam175Sha256);
    Check(legacy&&legacy->id==Id::Legacy174&&!legacy->steam);
    Check(steam&&steam->id==Id::Steam175&&steam->steam);
    Check(std::strstr(steam->name,"247430")!=nullptr);
    Check(!Identify(nullptr));Check(!Identify(""));Check(!Identify("189f8ce2"));
    Check(!Identify("189f8ce2e40603db1387266e960fcf102c479ad4de83d31b1cbfe3647b6cd703"));
    Check(!Identify("51a17df39de3d725484c6b4b4a96bf0d45b4ab6e82effc80230e58ca7859f09dextra"));
}
void FileFingerprint(){
    wchar_t temporary[MAX_PATH]{},file[MAX_PATH]{};Check(GetTempPathW(MAX_PATH,temporary)!=0);
    Check(GetTempFileNameW(temporary,L"csp",0,file)!=0);
    HANDLE output=CreateFileW(file,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,FILE_ATTRIBUTE_TEMPORARY,nullptr);
    Check(output!=INVALID_HANDLE_VALUE);DWORD wrote=0;Check(WriteFile(output,"abc",3,&wrote,nullptr)&&wrote==3);CloseHandle(output);
    char digest[65]{};Check(HashFile(file,digest));
    Check(!std::strcmp(digest,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    Check(!ContractsProfile::Identify(digest));Check(DeleteFileW(file)!=FALSE);
}
void OwnedProcess(const wchar_t* executable){
    auto command=L"\""+std::wstring(executable)+L"\" --child";
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    Check(CreateProcessW(executable,command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)!=FALSE);
    Check(Running(child.hProcess));
    // A real, still-alive but unsupported binary cannot reach RemoteLoad.
    Check(!SupportedProcess(child.hProcess));
    Check(ResumeThread(child.hThread)!=static_cast<DWORD>(-1));CloseHandle(child.hThread);
    Check(WaitForSingleObject(child.hProcess,10000)==WAIT_OBJECT_0);
    Check(!Running(child.hProcess));
    Package absent;absent.folder=L"not-used";absent.module=L"not-loaded.dll";
    Check(!LoadPackage(child.hProcess,child.dwProcessId,absent));
    CloseHandle(child.hProcess);
}
Package LoadedFixtureModule(){
    wchar_t path[MAX_PATH]{};Check(GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"),path,MAX_PATH)!=0);
    Package package;package.module=path;return package;
}
void ExistingModuleIdentity(){
    const auto exact=LoadedFixtureModule();const auto pid=GetCurrentProcessId();
    Check(InspectModule(pid,exact.module)==ExistingModule::SamePath);
    Check(LoadPackage(GetCurrentProcess(),pid,exact,false));
    Package foreign;foreign.module=L"C:\\contracts-launcher-private-fixture\\kernel32.dll";
    Check(InspectModule(pid,foreign.module)==ExistingModule::OtherPath);
    Check(!LoadPackage(GetCurrentProcess(),pid,foreign,false));
    Package missing;missing.module=L"C:\\contracts-launcher-private-fixture\\not-loaded.dll";
    Check(InspectModule(pid,missing.module)==ExistingModule::Missing);
    Check(!LoadPackage(GetCurrentProcess(),pid,missing,false));
    // A matching loaded module path never makes an unknown EXE supported.
    Check(!AttachPackage(GetCurrentProcess(),pid,exact));
}
std::vector<unsigned char> MappedFile(const wchar_t* path){
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);Check(file!=INVALID_HANDLE_VALUE);
    const DWORD count=GetFileSize(file,nullptr);Check(count>sizeof(IMAGE_DOS_HEADER)&&count<16*1024*1024);
    std::vector<unsigned char> bytes(count);DWORD got=0;Check(ReadFile(file,bytes.data(),count,&got,nullptr)&&got==count);CloseHandle(file);
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes.data());Check(dos->e_magic==IMAGE_DOS_SIGNATURE&&dos->e_lfanew>0);
    Check(static_cast<std::size_t>(dos->e_lfanew)+sizeof(IMAGE_NT_HEADERS32)<=bytes.size());
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(bytes.data()+dos->e_lfanew);
    Check(nt->Signature==IMAGE_NT_SIGNATURE&&nt->OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC);
    Check(nt->OptionalHeader.SizeOfImage>nt->OptionalHeader.SizeOfHeaders&&nt->OptionalHeader.SizeOfImage<16*1024*1024);
    std::vector<unsigned char> image(nt->OptionalHeader.SizeOfImage,0);
    Check(nt->OptionalHeader.SizeOfHeaders<=bytes.size());std::memcpy(image.data(),bytes.data(),nt->OptionalHeader.SizeOfHeaders);
    const auto* sections=IMAGE_FIRST_SECTION(nt);
    Check(reinterpret_cast<const unsigned char*>(sections+nt->FileHeader.NumberOfSections)<=bytes.data()+bytes.size());
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i){const auto& section=sections[i];
        Check(static_cast<std::size_t>(section.PointerToRawData)+section.SizeOfRawData<=bytes.size());
        Check(static_cast<std::size_t>(section.VirtualAddress)+section.SizeOfRawData<=image.size());
        std::memcpy(image.data()+section.VirtualAddress,bytes.data()+section.PointerToRawData,section.SizeOfRawData);
    }
    return image;
}
void NativeImage(const wchar_t* path,ContractsProfile::Id expected){
    using namespace ContractsProfile;auto image=MappedFile(path);constexpr std::uintptr_t base=0x1000000;
    const auto reader=[&](std::uintptr_t at,void* data,std::size_t count){if(at<base||at-base>image.size()||count>image.size()-(at-base))return false;
        std::memcpy(data,image.data()+(at-base),count);return true;};
    const char* failed=nullptr;Check(NativeCompatible(expected,base,reader,&failed)&&!failed);
    const auto other=expected==Id::Steam175?Id::Legacy174:Id::Steam175;
    Check(!NativeCompatible(other,base,reader,&failed)&&failed);
    Check(!NativeCompatible(Id::Unsupported,base,reader));Check(!NativeCompatible(expected,0,reader));
    Check(!NativeCompatible(expected,base,[](auto,void*,auto){return false;}));
    unsigned nativeChecks=0,loads=0;bool allowed=false;
    const auto native=[&]{++nativeChecks;return NativeCompatible(expected,base,reader);};
    const auto load=[&](bool allowNewLoad){++loads;allowed=allowNewLoad;return true;};
    Check(AttachVerifiedModule([]{return ExistingModule::Missing;},native,load));
    Check(nativeChecks==1&&loads==1&&allowed);
    const auto rva=expected==Id::Steam175?NativeAnchors[0].steamRva:NativeAnchors[0].legacyRva;
    image[rva]^=1;Check(!NativeCompatible(expected,base,reader,&failed)&&failed&&!std::strcmp(failed,"camera"));
    nativeChecks=loads=0;
    Check(AttachVerifiedModule([]{return ExistingModule::SamePath;},native,load));
    Check(!nativeChecks&&loads==1&&!allowed);
    nativeChecks=loads=0;
    Check(!AttachVerifiedModule([]{return ExistingModule::Missing;},native,load));
    Check(nativeChecks==1&&!loads);
    nativeChecks=loads=0;
    Check(!AttachVerifiedModule([]{return ExistingModule::OtherPath;},native,load));
    Check(!nativeChecks&&!loads);
    Check(!AttachVerifiedModule([]{return ExistingModule::Unavailable;},native,load));
    Check(!nativeChecks&&!loads);
    // The same production branch rechecks the real loaded path. If it
    // disappeared after inspection, it cannot turn reuse into a new load.
    Package disappeared;disappeared.module=L"C:\\contracts-launcher-private-fixture\\not-loaded.dll";
    Check(!AttachVerifiedModule([]{return ExistingModule::SamePath;},native,
        [&](bool allowNewLoad){Check(!allowNewLoad);return LoadPackage(GetCurrentProcess(),GetCurrentProcessId(),disappeared,allowNewLoad);}));
}
}
int wmain(int argc,wchar_t** argv){
    if(argc==2&&!std::wcscmp(argv[1],L"--child"))return 0;
    Profiles();FileFingerprint();ExistingModuleIdentity();
    wchar_t executable[32768]{};Check(GetModuleFileNameW(nullptr,executable,32768)!=0);OwnedProcess(executable);
    if(argc>=2){char digest[65]{};Check(HashFile(argv[1],digest));
        const auto* profile=ContractsProfile::Identify(digest);Check(profile&&profile->id==ContractsProfile::Id::Steam175);
        NativeImage(argv[1],ContractsProfile::Id::Steam175);}
    if(argc>=3)NativeImage(argv[2],ContractsProfile::Id::Legacy174);
    std::printf("Steam profile and exact owned process: %u checks passed; no game/Steam/VR launch.\n",checks);return 0;
}
