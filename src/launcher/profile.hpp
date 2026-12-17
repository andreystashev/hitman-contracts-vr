#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>
#include <cstring>
// Explicit fingerprints: game version strings alone do not identify native
// layouts. The two executables have different, piecewise-shifted code RVAs.
constexpr const char* kSupportedSha256="51a17df39de3d725484c6b4b4a96bf0d45b4ab6e82effc80230e58ca7859f09d";
constexpr const char* kSteam175Sha256="189f8ce2e40603db1387266e960fcf102c479ad4de83d31b1cbfe3647b6cd702";
namespace ContractsProfile {
enum class Id : unsigned {Unsupported=0,Legacy174=174,Steam175=175};
struct Profile {Id id;const char* sha256;const char* name;bool steam;};
inline constexpr Profile Profiles[]={
    {Id::Legacy174,kSupportedSha256,"Hitman: Contracts 1.74",false},
    {Id::Steam175,kSteam175Sha256,"Hitman: Contracts Steam 1.75 (247430)",true},
};
inline const Profile* Identify(const char* sha256){
    if(!sha256)return nullptr;
    for(const auto& profile:Profiles)if(!std::strcmp(sha256,profile.sha256))return &profile;
    return nullptr;
}
}
inline bool HashFile(const wchar_t* path, char out[65]) {
    out[0]=0;
    HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE alg=nullptr; BCRYPT_HASH_HANDLE hash=nullptr;
    bool ok=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok) ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0;
    unsigned char buf[65536], digest[32]; DWORD n=0;
    while(ok) {
        if(!ReadFile(f,buf,sizeof(buf),&n,nullptr)){ok=false;break;}
        if(!n)break;
        ok=BCryptHashData(hash,buf,n,0)>=0;
    }
    if(ok)ok=BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if(hash)BCryptDestroyHash(hash); if(alg)BCryptCloseAlgorithmProvider(alg,0); CloseHandle(f);
    if(ok)for(int i=0;i<32;++i)std::sprintf(out+i*2,"%02x",digest[i]);
    return ok;
}
