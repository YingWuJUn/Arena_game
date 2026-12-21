#pragma once
#include "arena_sdk.hpp"
#include <cstdio>
#include <type_traits>

namespace wire {
using namespace arena;
// All supported engines and wasm32 use little endian 32-bit signed integers.
// Length-prefixed vectors contain only contiguous integer records or bytes.
static_assert(sizeof(CommandIssue)==8);
static_assert(sizeof(int)==4 && sizeof(Unit)==28 && sizeof(Building)==44 && sizeof(Site)==20 && sizeof(Order)==16);
struct Buffer {
    std::string data;
    size_t at=0;
    bool reading=false;
    void bytes(void* p,size_t n){
        if(!n)return;
        if(!reading)data.append(static_cast<const char*>(p),n);
        else{
            if(n>data.size()-at)std::abort();
            std::copy_n(data.data()+at,n,static_cast<char*>(p));at+=n;
        }
    }
    void number(int& v){bytes(&v,4);}
    template<class V>void list(V& v){
        static_assert(std::is_trivially_copyable_v<typename V::value_type>);
        int n=int(v.size());number(n);
        if(n<0||n>65536)std::abort();
        if(reading)v.resize(n);
        bytes(v.data(),v.size()*sizeof(typename V::value_type));
    }
    void obs(Obs& o){
        number(o.round);number(o.me);number(o.money);number(o.age);number(o.pop);number(o.cap);
        number(o.mask);number(o.upgrade);number(o.research);number(o.left);number(o.income);
        list(o.bases);list(o.alive);list(o.tiles);list(o.units);list(o.buildings);list(o.sites);
        list(o.ores);list(o.visible);list(o.last_seen);list(o.failed);
        if(!reading||at<data.size())list(o.issues);
    }
    void commands(int& round,Commands& c){
        number(round);list(c.orders);list(c.note);
    }
    bool receive(){
        int n;
        if(std::fread(&n,4,1,stdin)!=1)return false;
        if(n<4||n>1048576)std::abort();
        data.resize(n);reading=true;at=0;
        return std::fread(data.data(),1,n,stdin)==size_t(n);
    }
    void send(){
        int n=int(data.size());
        std::fwrite(&n,4,1,stdout);std::fwrite(data.data(),1,n,stdout);std::fflush(stdout);
    }
};
}
