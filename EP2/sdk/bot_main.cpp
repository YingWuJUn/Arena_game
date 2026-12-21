#include "wire.hpp"
int main(){
    for(;;){
        wire::Buffer input,output;
        if(!input.receive())return 0;
        arena::Obs o;
        o.start=std::chrono::steady_clock::now();
        input.obs(o);
        arena::Commands c;
        act(o,c);
        if(c.orders.size()>512)c.orders.resize(512);
        if(c.note.size()>200)c.note.resize(200);
        output.commands(o.round,c);
        output.send();
    }
}
