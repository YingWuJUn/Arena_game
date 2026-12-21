#include "game.hpp"
#include <memory>
#include <charconv>
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
int main(int argc,char** argv){
    if((argc!=7&&argc!=9)||std::string_view(argv[1])!="host"){
        std::cerr<<"Usage: arena_cli host MAP SEED OUTPUT LABEL LABEL [LABEL LABEL]\n";
        return 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);_setmode(_fileno(stdout),_O_BINARY);
#endif
    try{
        uint64_t seed{};
        auto end=argv[3]+std::strlen(argv[3]);
        auto result=std::from_chars(argv[3],end,seed);
        if(result.ec!=std::errc{}||result.ptr!=end)throw std::runtime_error("Invalid unsigned seed");
        auto match=std::make_unique<referee::Match>(argv[2],seed,std::vector<std::string>(argv+5,argv+argc),argv[4]);
        match->run();
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
