#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace NativeShotgunShell {
using NativeCameraMath::Vec3;
struct Vertex { Vec3 point,normal; std::uint32_t color; float u,v; };
static_assert(sizeof(Vertex)==36);
struct Asset {
    std::array<Vertex,46> vertices{};
    std::array<std::uint16_t,58> strip{};
    std::array<unsigned char,512> texture{};
    bool valid=false;
};

template<class T>bool ReadArchive(const std::wstring& zip,const char* entryName,long offset,T& result){
    const auto module=LoadLibraryExW(L"archiveint.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!module)return false;
    const auto newReader=reinterpret_cast<void*(WINAPI*)()>(GetProcAddress(module,"archive_read_new"));
    const auto supportZip=reinterpret_cast<int(WINAPI*)(void*)>(GetProcAddress(module,"archive_read_support_format_zip"));
    const auto open=reinterpret_cast<int(WINAPI*)(void*,const wchar_t*,std::size_t)>(GetProcAddress(module,"archive_read_open_filename_w"));
    const auto next=reinterpret_cast<int(WINAPI*)(void*,void**)>(GetProcAddress(module,"archive_read_next_header"));
    const auto name=reinterpret_cast<const char*(WINAPI*)(void*)>(GetProcAddress(module,"archive_entry_pathname"));
    const auto read=reinterpret_cast<std::intptr_t(WINAPI*)(void*,void*,std::size_t)>(GetProcAddress(module,"archive_read_data"));
    const auto freeReader=reinterpret_cast<int(WINAPI*)(void*)>(GetProcAddress(module,"archive_read_free"));
    bool okay=false;
    if(newReader&&supportZip&&open&&next&&name&&read&&freeReader){
        if(auto* reader=newReader()){
            if(!supportZip(reader)&&!open(reader,zip.c_str(),64*1024)){
                for(unsigned i=0;i<32;++i){
                    void* entry=nullptr;
                    if(next(reader,&entry)||!entry)break;
                    const auto* path=name(entry);
                    if(!path||_stricmp(path,entryName))continue;
                    std::array<unsigned char,64*1024> skip;
                    while(offset){
                        const auto got=read(reader,skip.data(),std::min<std::size_t>(offset,skip.size()));
                        if(got<=0)break;
                        offset-=static_cast<long>(got);
                    }
                    if(!offset)okay=read(reader,&result,sizeof(result))==sizeof(result);
                    break;
                }
            }
            freeReader(reader);
        }
    }
    FreeLibrary(module);
    return okay;
}

inline std::wstring GameDirectory(){
    wchar_t executable[32768];
    const auto length=GetModuleFileNameW(nullptr,executable,static_cast<DWORD>(std::size(executable)));
    if(!length||length>=std::size(executable))return {};
    const std::wstring path(executable,length);
    const auto slash=path.find_last_of(L"\\/");
    return slash==std::wstring::npos?std::wstring{}:path.substr(0,slash+1);
}

template<class T>bool ReadScene(const std::wstring& scene,const wchar_t* extension,const char* entry,long offset,T& result){
    if(auto* file=_wfopen((scene+extension).c_str(),L"rb")){
        const bool okay=std::fseek(file,offset,SEEK_SET)==0&&std::fread(&result,sizeof(result),1,file)==1;
        std::fclose(file);
        return okay;
    }
    return ReadArchive(scene+L".ZIP",entry,offset,result);
}

inline Asset Load(const std::wstring& folder){
    Asset result;
    if(folder.empty())return result;
    const auto scene=folder+L"Scenes\\C06-2\\C06-2_MAIN";
    // The stock sawed-off Clip in Traditions of the Trade contains two
    // independently textured shells. Read the original retail asset from
    // the game installation, including its UVs and the original DXT1 map.
    constexpr long vertexOffset=0x500C63,indexOffset=0x5012DB,clipOffset=0x50138B;
    constexpr long textureName=0xB15B89;
    constexpr char assetName[]="HMC_WPN_Ammo_08a";
    std::array<unsigned char,clipOffset+60-vertexOffset> primitive;
    std::array<unsigned char,32+sizeof(assetName)+4+512> texture;
    if(!ReadScene(scene,L".PRM","SCENES/C06-2/C06-2_MAIN.PRM",vertexOffset,primitive)||
       !ReadScene(scene,L".TEX","SCENES/C06-2/C06-2_MAIN.TEX",textureName-32,texture))return result;
    const auto u32=[](const unsigned char* data){std::uint32_t value;std::memcpy(&value,data,sizeof(value));return value;};
    const auto u16=[](const unsigned char* data){std::uint16_t value;std::memcpy(&value,data,sizeof(value));return value;};
    const auto* clip=primitive.data()+clipOffset-vertexOffset;
    if(u32(clip)!=0x181||u32(clip+4)!=0x19F||u16(clip+14)!=result.vertices.size()||
       u32(clip+20)!=vertexOffset||u32(clip+52)!=indexOffset||u32(clip+56)!=result.strip.size()+2||
       std::memcmp(texture.data(),"1TXD1TXD",8)||u16(texture.data()+12)!=32||u16(texture.data()+14)!=32||
       std::memcmp(texture.data()+32,assetName,sizeof(assetName))||
       u32(texture.data()+32+sizeof(assetName))!=result.texture.size())return result;
    std::memcpy(result.vertices.data(),primitive.data(),sizeof(result.vertices));
    std::memcpy(result.strip.data(),primitive.data()+indexOffset-vertexOffset+4,sizeof(result.strip));
    std::memcpy(result.texture.data(),texture.data()+36+sizeof(assetName),sizeof(result.texture));
    for(const auto index:result.strip)if(index>=result.vertices.size())return result;
    for(const auto& vertex:result.vertices){
        if(!NativeCameraMath::Finite(vertex.point)||!NativeCameraMath::Finite(vertex.normal)||
           !std::isfinite(vertex.u)||!std::isfinite(vertex.v)||
           NativeCameraMath::Dot(vertex.point,vertex.point)>80.f)return result;
    }
    result.valid=true;
    return result;
}
struct UziClip {
    static constexpr unsigned Width=128,Height=256;
    std::array<Vertex,16> vertices{};
    std::array<std::uint16_t,28> strip{};
    std::array<unsigned char,Width*Height/2> texture{};
    bool valid=false;
};
inline UziClip LoadUziClip(const std::wstring& folder){
    UziClip result;
    if(folder.empty())return result;
    const auto scene=folder+L"Scenes\\C00-1\\C00-1_MAIN";
    // The native detachable Clip and its Micro Uzi texture in the range.
    constexpr long vertexOffset=0x1A3612,indexOffset=0x1A3852,clipOffset=0x1A38C6,textureHeader=0x3FF8C6;
    constexpr char textureName[]="HMC_WPN_Smg_MicroUzi_02a";
    std::array<unsigned char,clipOffset+60-vertexOffset> primitive{};
    std::array<unsigned char,32+sizeof(textureName)+4+UziClip::Width*UziClip::Height/2> texture{};
    if(!ReadScene(scene,L".PRM","SCENES/C00-1/C00-1_MAIN.PRM",vertexOffset,primitive)||
       !ReadScene(scene,L".TEX","SCENES/C00-1/C00-1_MAIN.TEX",textureHeader,texture))return result;
    const auto u32=[](const unsigned char* bytes){std::uint32_t value;std::memcpy(&value,bytes,sizeof(value));return value;};
    const auto u16=[](const unsigned char* bytes){std::uint16_t value;std::memcpy(&value,bytes,sizeof(value));return value;};
    const auto* clip=primitive.data()+clipOffset-vertexOffset;
    if(u32(clip)!=0x181||u16(clip+14)!=result.vertices.size()||
       u32(clip+20)!=vertexOffset||u32(clip+52)!=indexOffset||u32(clip+56)!=result.strip.size()+2||
       std::memcmp(texture.data(),"1TXD1TXD",8)||u16(texture.data()+12)!=UziClip::Width||
       u16(texture.data()+14)!=UziClip::Height||std::memcmp(texture.data()+32,textureName,sizeof(textureName))||
       u32(texture.data()+32+sizeof(textureName))!=result.texture.size())return result;
    std::memcpy(result.vertices.data(),primitive.data(),sizeof(result.vertices));
    std::memcpy(result.strip.data(),primitive.data()+indexOffset-vertexOffset+4,sizeof(result.strip));
    std::memcpy(result.texture.data(),texture.data()+36+sizeof(textureName),result.texture.size());
    for(const auto index:result.strip)if(index>=result.vertices.size())return result;
    for(const auto& vertex:result.vertices){
        if(!NativeCameraMath::Finite(vertex.point)||!NativeCameraMath::Finite(vertex.normal)||
           !std::isfinite(vertex.u)||!std::isfinite(vertex.v))return result;
    }
    result.valid=true;
    return result;
}
inline const UziClip& StockUziClip(){
    static const auto clip=LoadUziClip(GameDirectory());
    return clip;
}

inline const Asset& Stock(){
    static const auto asset=Load(GameDirectory());
    return asset;
}

struct CartridgeMesh {
    std::array<Vertex,12> vertices{};
    std::array<std::uint16_t,27> strip{};
    unsigned count=0;
};
struct CartridgeAssets {
    CartridgeMesh meshes[3]{};
    std::array<unsigned char,512> texture{};
    bool valid=false;
};
inline CartridgeAssets LoadCartridges(const std::wstring& folder){
    CartridgeAssets result;
    if(folder.empty())return result;
    const auto scene=folder+L"Scenes\\C06-2\\C06-2_MAIN";
    // Stock 7.62, 9mm and .50 casing models share the same original atlas.
    struct Record { long mesh,vertices,strip; unsigned count; };
    constexpr Record records[]={{0x6B6D39,0x6B6B51,0x4FA4C9,22},
        {0x6B6F95,0x6B6DAD,0x4FA4C9,22},{0x6B75B3,0x6B7391,0x6B7541,27}};
    constexpr long first=0x4FA4C9,last=0x6B75B3+60,textureName=0xBAA40A;
    constexpr char assetName[]="HMC_WPN_Ammo_09a";
    auto primitive=std::make_unique<std::array<unsigned char,last-first>>();
    std::array<unsigned char,32+sizeof(assetName)+4+512> texture;
    if(!ReadScene(scene,L".PRM","SCENES/C06-2/C06-2_MAIN.PRM",first,*primitive)||
       !ReadScene(scene,L".TEX","SCENES/C06-2/C06-2_MAIN.TEX",textureName-32,texture))return result;
    const auto u32=[](const unsigned char* data){std::uint32_t value;std::memcpy(&value,data,sizeof(value));return value;};
    const auto u16=[](const unsigned char* data){std::uint16_t value;std::memcpy(&value,data,sizeof(value));return value;};
    if(std::memcmp(texture.data(),"1TXD1TXD",8)||u32(texture.data()+8)!=0x1D3||
       u16(texture.data()+12)!=32||u16(texture.data()+14)!=32||u32(texture.data()+16)!=6||
       std::memcmp(texture.data()+32,assetName,sizeof(assetName))||
       u32(texture.data()+32+sizeof(assetName))!=result.texture.size())return result;
    for(unsigned i=0;i<std::size(records);++i){
        const auto& record=records[i];
        auto& mesh=result.meshes[i];
        const auto* header=primitive->data()+record.mesh-first;
        if(u32(header)!=0x181||u32(header+4)!=0x1D3||u16(header+14)!=mesh.vertices.size()||
           u32(header+20)!=static_cast<std::uint32_t>(record.vertices)||
           u32(header+52)!=static_cast<std::uint32_t>(record.strip)||u32(header+56)!=record.count+2)return result;
        const auto* strip=primitive->data()+record.strip-first;
        if(u16(strip)!=1||u16(strip+2)!=record.count)return result;
        std::memcpy(mesh.vertices.data(),primitive->data()+record.vertices-first,sizeof(mesh.vertices));
        std::memcpy(mesh.strip.data(),strip+4,record.count*sizeof(mesh.strip[0]));
        mesh.count=record.count;
        for(unsigned n=0;n<mesh.count;++n)if(mesh.strip[n]>=mesh.vertices.size())return result;
        for(const auto& vertex:mesh.vertices)if(!NativeCameraMath::Finite(vertex.point)||
            !NativeCameraMath::Finite(vertex.normal)||!std::isfinite(vertex.u)||!std::isfinite(vertex.v)||
            NativeCameraMath::Dot(vertex.point,vertex.point)>80.f)return result;
    }
    std::memcpy(result.texture.data(),texture.data()+36+sizeof(assetName),sizeof(result.texture));
    result.valid=true;
    return result;
}
inline const CartridgeAssets& StockCartridges(){
    static const auto assets=LoadCartridges(GameDirectory());
    return assets;
}

struct SlugAsset {
    std::array<Vertex,24> vertices{};
    std::array<std::uint16_t,158> strip{};
    std::array<unsigned char,4096> texture{};
    bool valid=false;
};
inline SlugAsset LoadSlug(const std::wstring& folder){
    SlugAsset result;
    if(folder.empty())return result;
    const auto scene=folder+L"Scenes\\C00-1\\C00-1_MAIN";
    // One round from the original Magnum Slugs mesh, with its weapon atlas.
    constexpr long vertexOffset=0x18CC66,indexOffset=0x18D9E6,meshOffset=0x18DF82;
    constexpr long textureHeader=0x3F21B2;
    constexpr char assetName[]="HMC_WPN_500Magnum_02a";
    std::array<unsigned char,meshOffset+60-vertexOffset> primitive;
    std::array<unsigned char,32+sizeof(assetName)+4+4096> texture;
    if(!ReadScene(scene,L".PRM","SCENES/C00-1/C00-1_MAIN.PRM",vertexOffset,primitive)||
       !ReadScene(scene,L".TEX","SCENES/C00-1/C00-1_MAIN.TEX",textureHeader,texture))return result;
    const auto u32=[](const unsigned char* data){std::uint32_t value;std::memcpy(&value,data,sizeof(value));return value;};
    const auto u16=[](const unsigned char* data){std::uint16_t value;std::memcpy(&value,data,sizeof(value));return value;};
    const auto* header=primitive.data()+meshOffset-vertexOffset;
    if(u32(header)!=0x181||u32(header+4)!=0xF0||u16(header+14)!=96||u32(header+20)!=vertexOffset||
       u32(header+52)!=indexOffset||u32(header+56)!=result.strip.size()+2||
       std::memcmp(texture.data(),"1TXD1TXD",8)||u32(texture.data()+8)!=0xF0||
       u16(texture.data()+12)!=64||u16(texture.data()+14)!=128||u32(texture.data()+16)!=8||
       std::memcmp(texture.data()+32,assetName,sizeof(assetName))||
       u32(texture.data()+32+sizeof(assetName))!=result.texture.size())return result;
    std::memcpy(result.vertices.data(),primitive.data(),sizeof(result.vertices));
    std::memcpy(result.strip.data(),primitive.data()+indexOffset-vertexOffset+4,sizeof(result.strip));
    std::memcpy(result.texture.data(),texture.data()+36+sizeof(assetName),sizeof(result.texture));
    for(const auto index:result.strip)if(index>=96)return result;
    for(const auto& vertex:result.vertices)if(!NativeCameraMath::Finite(vertex.point)||
        !NativeCameraMath::Finite(vertex.normal)||!std::isfinite(vertex.u)||!std::isfinite(vertex.v)||
        NativeCameraMath::Dot(vertex.point,vertex.point)>16.f)return result;
    result.valid=true;
    return result;
}
inline const SlugAsset& StockSlug(){
    static const auto asset=LoadSlug(GameDirectory());
    return asset;
}

inline std::vector<std::uint32_t> OpaqueTexture(const unsigned char* texture,unsigned width,unsigned height,bool dxt5){
    std::vector<std::uint32_t> pixels(width*height);
    const auto expand=[](unsigned rgb){
        return std::array<unsigned,3>{((rgb>>11)&31u)*255u/31u,((rgb>>5)&63u)*255u/63u,(rgb&31u)*255u/31u};
    };
    for(unsigned y=0;y<height/4;++y)for(unsigned x=0;x<width/4;++x){
        const auto* block=texture+(dxt5?16u:8u)*(y*(width/4)+x)+(dxt5?8u:0u);
        const unsigned first=block[0]+256u*block[1],second=block[2]+256u*block[3];
        std::array<std::array<unsigned,3>,4> colors{expand(first),expand(second),{},{}};
        for(unsigned channel=0;channel<3;++channel){
            const auto a=colors[0][channel],b=colors[1][channel];
            colors[2][channel]=dxt5||first>second?(2*a+b)/3:(a+b)/2;
            colors[3][channel]=dxt5||first>second?(a+2*b)/3:0;
        }
        for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col){
            const auto& color=colors[(block[4+row]>>(col*2))&3u];
            pixels[(4*y+row)*width+4*x+col]=0xff000000u|(color[0]<<16)|(color[1]<<8)|color[2];
        }
    }
    return pixels;
}
inline std::vector<std::uint32_t> OpaqueTexture(const Asset& asset){return OpaqueTexture(asset.texture.data(),32,32,false);}
} // namespace NativeShotgunShell
