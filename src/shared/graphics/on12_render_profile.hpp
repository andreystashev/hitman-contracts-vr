#pragma once
// Only the private renderer profiling build enables this implementation.
// Normal builds compile these hooks away; no draw suppression is shipped.
#include "shared/ipc/on12_profile_ipc.hpp"
#ifdef CONTRACTS_RENDER_PROFILE
#include <d3d9.h>
#include <array>
namespace On12Profile {
inline Shared* shared=nullptr;inline HANDLE mapping=nullptr;
inline Totals totals;inline LONG flags=0;inline bool alpha=false,alphaKnown=false;
inline std::uint64_t Clock(){LARGE_INTEGER n{};QueryPerformanceCounter(&n);return n.QuadPart;}
inline void Initialize(){
    if(shared)return;wchar_t name[100];Name(name,100,GetCurrentProcessId());
    mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name);
    if(!mapping)return;
    shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
    if(shared){shared->magic=Magic;shared->pid=GetCurrentProcessId();LARGE_INTEGER f{};QueryPerformanceFrequency(&f);shared->frequency=f.QuadPart;}
}
struct Scope {
    Category category;std::uint64_t start=0;
    explicit Scope(Category c):category(c){if(flags&Count)++totals.calls[c];if(flags&Time)start=Clock();}
    ~Scope(){if(start)totals.ticks[category]+=Clock()-start;}
};
struct LockScope:Scope {
    LockGroup key;DWORD& lockFlags;unsigned bytes=0;bool full=false,valid=false;
    LockScope(IDirect3DVertexBuffer9* buffer,unsigned offset,unsigned size,DWORD& f,bool):Scope(BufferLock),lockFlags(f){
        D3DVERTEXBUFFER_DESC desc{};if((flags&Count)&&SUCCEEDED(buffer->GetDesc(&desc))){key.usage=desc.Usage;key.pool=desc.Pool;key.length=desc.Size;valid=true;}
        bytes=size?size:key.length-offset;full=!offset&&bytes==key.length;
    }
    LockScope(IDirect3DIndexBuffer9* buffer,unsigned offset,unsigned size,DWORD& f,bool):Scope(BufferLock),lockFlags(f){
        D3DINDEXBUFFER_DESC desc{};if((flags&Count)&&SUCCEEDED(buffer->GetDesc(&desc))){key.usage=desc.Usage;key.pool=desc.Pool;key.length=desc.Size;key.index=1;valid=true;}
        bytes=size?size:key.length-offset;full=!offset&&bytes==key.length;
    }
    ~LockScope(){
        if(!valid)return;key.flags=lockFlags;
        for(auto& group:totals.locks){
            if(group.calls&&(group.usage!=key.usage||group.pool!=key.pool||group.flags!=key.flags||group.length!=key.length||group.index!=key.index))continue;
            if(!group.calls)group=key;++group.calls;group.bytes+=bytes;group.full+=full;if(start)group.ticks+=Clock()-start;break;
        }
    }
};
inline void InvalidateAlpha(){alphaKnown=false;}
inline bool StreamingAllowed(){return !(flags&16);}
inline bool Drawing(IDirect3DDevice9* device,unsigned primitives){
    if(!(flags&Count))return true;
    if(!alphaKnown){DWORD enabled=0;device->GetRenderState(D3DRS_ALPHABLENDENABLE,&enabled);alpha=enabled!=0;alphaKnown=true;}
    ++(alpha?totals.alphaDraws:totals.opaqueDraws);totals.primitives+=primitives;
    return !(flags&DropAll)&&!(alpha&&(flags&DropAlpha));
}
struct Queries {
    IDirect3DQuery9 *begin=nullptr,*end=nullptr,*frequency=nullptr,*disjoint=nullptr;
    bool submitted=false,started=false;
    void Clear(){for(auto* q:{begin,end,frequency,disjoint})if(q)q->Release();*this=Queries{};}
};
inline Queries queries[8];inline unsigned cursor=0;inline bool unavailable=false;
inline void Reset(){for(auto& q:queries)q.Clear();unavailable=false;alphaKnown=false;}
inline void EndFrame(IDirect3DDevice9*){
    auto& q=queries[cursor];
    if(q.started){q.end->Issue(D3DISSUE_END);q.frequency->Issue(D3DISSUE_END);q.disjoint->Issue(D3DISSUE_END);q.started=false;q.submitted=true;}
    if(flags&Count){++totals.frames;
        InterlockedIncrement(&shared->sequence);shared->totals=totals;shared->tick=GetTickCount();MemoryBarrier();InterlockedIncrement(&shared->sequence);}
}
inline void BeginFrame(IDirect3DDevice9* device){
    Initialize();if(!shared)return;
    flags=InterlockedCompareExchange(&shared->flags,0,0);alphaKnown=false;
    if(!(flags&Count)||unavailable)return;
    cursor=(cursor+1)%8;auto& q=queries[cursor];
    if(q.submitted){UINT64 a=0,b=0,f=0;BOOL disjoint=TRUE;
        if(q.disjoint->GetData(&disjoint,sizeof(disjoint),0)!=S_OK||q.end->GetData(&b,sizeof(b),0)!=S_OK||
           q.begin->GetData(&a,sizeof(a),0)!=S_OK||q.frequency->GetData(&f,sizeof(f),0)!=S_OK)return;
        if(!disjoint&&f&&b>=a){++totals.gpuSamples;totals.gpuMs+=1000.*double(b-a)/double(f);}q.submitted=false;
    }
    if(!q.begin){
        HRESULT hr=device->CreateQuery(D3DQUERYTYPE_TIMESTAMP,&q.begin);
        if(SUCCEEDED(hr))hr=device->CreateQuery(D3DQUERYTYPE_TIMESTAMP,&q.end);
        if(SUCCEEDED(hr))hr=device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ,&q.frequency);
        if(SUCCEEDED(hr))hr=device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT,&q.disjoint);
        if(FAILED(hr)){unavailable=true;++totals.gpuUnavailable;return;}
    }
    if(SUCCEEDED(q.disjoint->Issue(D3DISSUE_BEGIN))&&SUCCEEDED(q.begin->Issue(D3DISSUE_END)))q.started=true;
}
}
#else
namespace On12Profile {
struct Scope {explicit Scope(Category){}};
struct LockScope {template<class T> LockScope(T*,unsigned,unsigned,DWORD&,bool){}};
inline void InvalidateAlpha(){}
inline bool StreamingAllowed(){return true;}
template<class T> inline bool Drawing(T*,unsigned){return true;}
inline void Reset(){}
template<class T> inline void EndFrame(T*){}
template<class T> inline void BeginFrame(T*){}
}
#endif
