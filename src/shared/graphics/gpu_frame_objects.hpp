#pragma once
#include <windows.h>
#include <utility>
namespace ContractsGPU {
template<class T> struct Object {
    T* p=nullptr;
    Object()=default;~Object(){Reset();}
    Object(const Object&)=delete;Object& operator=(const Object&)=delete;
    Object(Object&& other)noexcept:p(std::exchange(other.p,nullptr)){}
    Object& operator=(Object&& other)noexcept{if(this!=&other){Reset();p=std::exchange(other.p,nullptr);}return *this;}
    void Reset(){if(p)p->Release();p=nullptr;}
    T** Put(){Reset();return &p;}
    T* operator->()const{return p;}
    void Retain(T* value){if(value)value->AddRef();Reset();p=value;}
};
}
