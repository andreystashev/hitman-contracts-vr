#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <xaudio2.h>
#include "native_reload_audio.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <vector>

namespace {
namespace PR=PhysicalReload;
constexpr auto CueCount=static_cast<unsigned>(PR::Cue::Count);
struct Clip {unsigned rate=0;std::vector<std::int16_t> pcm;};
using Bytes=std::vector<unsigned char>;
std::map<std::string,Clip> clips;
const Clip* bank[std::size(PR::Profiles)][CueCount]{};
Clip cycleParts[std::size(PR::Profiles)][2]{};
const Clip* emptyClick=nullptr;
const Clip* holsterSounds[2]{};
const Clip* inventorySounds[2]{};
HMODULE library=nullptr;
IXAudio2* engine=nullptr;
IXAudio2MasteringVoice* output=nullptr;
IXAudio2SourceVoice* voices[12]{};
unsigned channels=0;
std::atomic<std::uint64_t> played{0};
SRWLOCK audioLock=SRWLOCK_INIT;

Bytes ReadFile(const std::filesystem::path& path,std::size_t limit){
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    const auto length=file.tellg();
    if(length<=0||static_cast<std::uint64_t>(length)>limit)return {};
    Bytes bytes(static_cast<std::size_t>(length));
    file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(bytes.data()),length))return {};
    return bytes;
}
unsigned U32(const unsigned char* at){unsigned result=0;std::memcpy(&result,at,4);return result;}
// Contracts' WHD entries describe standard mono IMA WAV blocks. Both block
// sizes occur in the same bank. Offsets refer to the installed WAV archive.
Clip Load(const Bytes& header,const Bytes& wave,const std::string& name){
    const auto found=std::search(header.begin(),header.end(),name.c_str(),name.c_str()+name.size()+1);
    if(found==header.end())return {};
    const auto index=static_cast<std::size_t>(found-header.begin());
    if(index&&header[index-1]!=0)return {};
    const auto end=index+name.size()+1;
    for(auto at=end+4;at+40<=header.size()&&at<end+20;++at){
        const auto* record=header.data()+at;
        if(U32(record-4)!=index||U32(record)!=0x11||U32(record+8)!=4||U32(record+20)!=1)continue;
        const unsigned rate=U32(record+4),size=U32(record+16),offset=U32(record+24),samples=U32(record+28);
        const unsigned block=U32(record+32),stride=U32(record+36);
        if(rate<8000||rate>96000||(block!=512&&block!=1024)||stride!=(block-4)*2+1||
           !size||size%block||!samples||samples>rate*4||U32(record+12)!=samples*2||
           samples>std::uint64_t(size/block)*stride||samples<=std::uint64_t(size/block-1)*stride||
           std::uint64_t(offset)+size>wave.size())continue;
        constexpr int steps[]={7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,
            88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,
            963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,
            6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
        constexpr int delta[]={-1,-1,-1,-1,2,4,6,8};
        Clip result;result.rate=rate;result.pcm.reserve(samples);
        for(unsigned start=0;start<size&&result.pcm.size()<samples;start+=block){
            const auto* data=wave.data()+offset+start;
            std::int16_t first=0;std::memcpy(&first,data,2);
            int predictor=first,step=data[2];
            if(step>88||data[3])return {};
            result.pcm.push_back(first);
            for(unsigned byte=4;byte<block&&result.pcm.size()<samples;++byte){
                for(unsigned shift:{0u,4u}){
                    if(result.pcm.size()==samples)break;
                    const unsigned code=(data[byte]>>shift)&15u;
                    const int v=steps[step];
                    const int difference=(v>>3)+((code&1)?v>>2:0)+((code&2)?v>>1:0)+((code&4)?v:0);
                    predictor=std::clamp(predictor+((code&8)?-difference:difference),-32768,32767);
                    step=std::clamp(step+delta[code&7],0,88);
                    result.pcm.push_back(static_cast<std::int16_t>(predictor));
                }
            }
        }
        if(result.pcm.size()==samples)return result;
    }
    return {};
}
const Clip* Cue(const Bytes& header,const Bytes& wave,const std::string& key){
    if(key.empty())return nullptr;
    for(const char* suffix:{".wav","_01.wav"}){
        const auto name=key+suffix;
        auto [it,inserted]=clips.try_emplace(name);
        if(inserted)it->second=Load(header,wave,name);
        if(!it->second.pcm.empty())return &it->second;
    }
    return nullptr;
}
std::string Key(const PR::Profile& profile,PR::Cue event){
    const bool shell=profile.feed==PR::Feed::Break||profile.feed==PR::Feed::Tube;
    const std::string stem=std::string("W_")+profile.sound;
    switch(event){
    case PR::Cue::Eject:return stem+"_ClipOut";
    case PR::Cue::Seat:
        if(shell)return "W_Shotgun_Load";
        if(!std::strcmp(profile.sound,"SG220"))return "W_SG200_ClipIn"; // original bank spelling
        return stem+"_ClipIn";
    case PR::Cue::Back:return stem+"_ChamberClick";
    case PR::Cue::Cycle:return !std::strcmp(profile.sound,"Shotgun")?"W_Shotgun_Close":stem+"_Chamber";
    case PR::Cue::Open:return shell?"W_Shotgun_Open":stem+"_ClipOut";
    case PR::Cue::Close:return shell?"W_Shotgun_Close":stem+"_Chamber";
    case PR::Cue::Impact:return "Drop_Item_01";
    case PR::Cue::TakeSpare:return "PickUp_Item";
    case PR::Cue::Count:return {};
    }
    return {};
}
void SplitCycle(const Clip& source,Clip (&parts)[2]){
    const auto size=source.pcm.size();
    const auto radius=std::max<std::size_t>(1,source.rate/500);
    if(size<12*radius)return;
    const auto first=size/3,last=2*size/3;
    auto split=size/2;
    auto best=UINT64_MAX;
    // Split at the quietest window between the first and last transients.
    for(auto sample=first;sample<last;sample+=radius){
        std::uint64_t energy=0;
        for(auto at=sample-radius;at<sample+radius;++at){
            const int value=source.pcm[at];
            energy+=std::uint64_t(value*value);
        }
        if(energy<best){best=energy;split=sample;}
    }
    parts[0]={source.rate,{source.pcm.begin(),source.pcm.begin()+split}};
    parts[1]={source.rate,{source.pcm.begin()+split,source.pcm.end()}};
    for(std::size_t i=0;i<radius;++i){
        const auto fade=[&](int value){return static_cast<std::int16_t>(value*static_cast<int>(i)/static_cast<int>(radius));};
        parts[0].pcm[split-1-i]=fade(parts[0].pcm[split-1-i]);
        parts[1].pcm[i]=fade(parts[1].pcm[i]);
    }
}
std::wstring GameAudioEndpoint(){
    wchar_t requested[80]{};
    const auto size=GetEnvironmentVariableW(L"CONTRACTS_VR_AUDIO_GUID",requested,static_cast<DWORD>(std::size(requested)));
    if(!size||size>=std::size(requested))return {};
    const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(com)&&com!=RPC_E_CHANGED_MODE)return {};
    std::wstring result;
    IMMDeviceEnumerator* enumerator=nullptr;
    const auto created=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,
        __uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&enumerator));
    if(SUCCEEDED(created)){
        IMMDeviceCollection* endpoints=nullptr;
        if(SUCCEEDED(enumerator->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&endpoints))){
            constexpr PROPERTYKEY key{{0x1da5d803,0xd492,0x4edd,{0x8c,0x23,0xe0,0xc0,0xff,0xee,0x7f,0x0e}},4};
            UINT count=0;
            if(SUCCEEDED(endpoints->GetCount(&count)))for(UINT i=0;i<count&&result.empty();++i){
                IMMDevice* device=nullptr;
                if(FAILED(endpoints->Item(i,&device)))continue;
                IPropertyStore* store=nullptr;
                if(SUCCEEDED(device->OpenPropertyStore(STGM_READ,&store))){
                    PROPVARIANT property{};
                    if(SUCCEEDED(store->GetValue(key,&property))&&property.vt==VT_LPWSTR&&property.pwszVal&&
                       CompareStringOrdinal(requested,-1,property.pwszVal,-1,TRUE)==CSTR_EQUAL){
                        LPWSTR id=nullptr;
                        if(SUCCEEDED(device->GetId(&id))){result=id;CoTaskMemFree(id);}
                    }
                    PropVariantClear(&property);
                    store->Release();
                }
                device->Release();
            }
            endpoints->Release();
        }
        enumerator->Release();
    }
    if(SUCCEEDED(com))CoUninitialize();
    return result;
}
}

namespace NativeReloadAudio {
bool Initialize(){
    wchar_t exe[32768]{};
    const auto size=GetModuleFileNameW(nullptr,exe,static_cast<DWORD>(std::size(exe)));
    if(!size||size>=std::size(exe))return false;
    const auto root=std::filesystem::path(exe).parent_path()/L"Scenes"/L"C00-1";
    const auto header=ReadFile(root/L"C00-1_MAIN.WHD",2*1024*1024);
    const auto wave=ReadFile(root/L"C00-1_MAIN.WAV",32*1024*1024);
    if(header.empty()||wave.empty())return false;
    bool loaded=false;
    emptyClick=Cue(header,wave,"W_Empty");
    holsterSounds[0]=Cue(header,wave,"GUI_IngameMenu_Cursor");
    holsterSounds[1]=Cue(header,wave,"Gun_Holster");
    inventorySounds[0]=Cue(header,wave,"PickUp_Item");
    inventorySounds[1]=Cue(header,wave,"PickUp_Gun");
    for(unsigned i=0;i<std::size(PR::Profiles);++i){
        for(unsigned slot=0;slot<CueCount;++slot){
            const auto event=static_cast<PR::Cue>(slot);
            auto*& clip=bank[i][slot];
            clip=Cue(header,wave,Key(PR::Profiles[i],event));
            loaded|=clip!=nullptr;
        }
        const auto action=PR::Profiles[i].action;
        auto*& back=bank[i][static_cast<unsigned>(PR::Cue::Back)];
        auto*& forward=bank[i][static_cast<unsigned>(PR::Cue::Cycle)];
        if(forward&&(action==PR::Action::Slide||action==PR::Action::Bolt||action==PR::Action::Pump)){
            SplitCycle(*forward,cycleParts[i]);
            if(!cycleParts[i][0].pcm.empty()){
                if(!back)back=&cycleParts[i][0];
                forward=&cycleParts[i][1];
            }
        }
    }
    if(!loaded)return false;
    library=LoadLibraryExW(L"xaudio2_9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!library)return false;
    using Create=HRESULT (WINAPI*)(IXAudio2**,UINT32,XAUDIO2_PROCESSOR);
    const auto create=reinterpret_cast<Create>(GetProcAddress(library,"XAudio2Create"));
    const auto endpoint=GameAudioEndpoint();
    if(!create||FAILED(create(&engine,0,XAUDIO2_DEFAULT_PROCESSOR))||
       FAILED(engine->CreateMasteringVoice(&output,XAUDIO2_DEFAULT_CHANNELS,XAUDIO2_DEFAULT_SAMPLERATE,
            0,endpoint.empty()?nullptr:endpoint.c_str(),nullptr,AudioCategory_GameEffects))){
        Shutdown();return false;
    }
    XAUDIO2_VOICE_DETAILS details{};
    output->GetVoiceDetails(&details);channels=details.InputChannels;
    const WAVEFORMATEX format{WAVE_FORMAT_PCM,1,22050,44100,2,16,0};
    for(auto& voice:voices){
        if(FAILED(engine->CreateSourceVoice(&voice,&format)))continue;
        voice->Start();
    }
    return std::any_of(std::begin(voices),std::end(voices),[](auto* voice){return voice!=nullptr;});
}
static void PlayClip(const Clip* clip,float gain,unsigned side){
    if(!clip)return;
    AcquireSRWLockExclusive(&audioLock);
    for(auto* voice:voices){
        if(!voice)continue;
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state,XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if(state.BuffersQueued)continue;
        if(FAILED(voice->SetSourceSampleRate(clip->rate)))continue;
        if(channels==2){
            const float pan[2]={side?.58f:.82f,side?.82f:.58f};
            voice->SetOutputMatrix(output,1,2,pan);
        }
        voice->SetVolume(gain);
        XAUDIO2_BUFFER buffer{};
        buffer.AudioBytes=static_cast<UINT32>(clip->pcm.size()*sizeof(clip->pcm[0]));
        buffer.pAudioData=reinterpret_cast<const BYTE*>(clip->pcm.data());
        buffer.Flags=XAUDIO2_END_OF_STREAM;
        if(SUCCEEDED(voice->SubmitSourceBuffer(&buffer)))++played;
        break;
    }
    ReleaseSRWLockExclusive(&audioLock);
}
void Play(const PR::Profile& profile,PR::Cue cue,unsigned side){
    const auto number=static_cast<unsigned>(cue);
    if(number>=CueCount)return;
    for(unsigned i=0;i<std::size(PR::Profiles);++i)
        if(&profile==PR::Profiles+i){
            PlayClip(bank[i][number],cue==PR::Cue::Impact?.44f:.75f,side);
            return;
        }
}
void PlayEmpty(unsigned side){PlayClip(emptyClick,.68f,side);}
void PlayHolster(bool stored,unsigned side){PlayClip(holsterSounds[stored],stored?.75f:.28f,side);}
void PlayInventory(bool stored,bool firearm,unsigned side){
    PlayClip(stored?holsterSounds[1]:inventorySounds[firearm],stored?.48f:.60f,side);
}
std::uint64_t Played(){return played.load();}
void Shutdown(){
    AcquireSRWLockExclusive(&audioLock);
    for(auto& voice:voices)if(voice){voice->DestroyVoice();voice=nullptr;}
    if(output){output->DestroyVoice();output=nullptr;}
    if(engine){engine->Release();engine=nullptr;}
    if(library){FreeLibrary(library);library=nullptr;}
    ReleaseSRWLockExclusive(&audioLock);
}
}
