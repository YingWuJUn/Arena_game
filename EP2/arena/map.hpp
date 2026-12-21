#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <queue>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ep2 {
constexpr int W = 50, N = W * W, INF = 100000;
using Field = std::array<int, N>;
constexpr int cell(int x, int y) { return y * W + x; }
constexpr int mirror(int i) { return N - 1 - i; }
constexpr int q(int i) { return i % W - i / W / 2; }
inline int distance(int i, int j) {
    int a = q(i) - q(j), b = i / W - j / W;
    return (std::abs(a) + std::abs(b) + std::abs(a+b)) / 2;
}

struct Map {
    std::string tiles = std::string(N, '.');
    std::array<std::vector<int>, N> neighbors;
    std::vector<int> base;
    int seats;
    int homeCell(int t,int dx,int dy) const {
        const int b=base[t];
        return cell(b%W+(b%W<25?dx:-dx), b/W+(b/W<25?dy:-dy));
    }
    std::array<int, 3> sites{cell(25,24), cell(10,24), cell(39,25)};
    std::array<Field, 7> routes{};
    int attempts=0;
    bool siege = false;

    int siteDistance(int i, int site) const {
        int d = distance(i, sites[site]);
        return site ? d : std::min(d, distance(i, mirror(sites[0])));
    }
    bool walk(int i) const {
        return tiles[i] != '#' && tiles[i] != 'W' && tiles[i] != '$' && tiles[i] != '*'
            && std::none_of(base.begin(),base.end(),[i](int b){return distance(i,b)<=1;});
    }
    bool slow(int i) const { return tiles[i] == '~' || tiles[i] == 'T'; }

    // Reverse path costs to either the outer base ring or the site's anchors.
    void route(int target) {
        auto& costs = routes[target];
        costs.fill(INF);
        using Node = std::pair<int,int>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        for (int i=0; i<N; ++i) {
            if (!walk(i)) continue;
            if (target < seats ? distance(i,base[target]) == 2 : siteDistance(i,target-seats) == 0) {
                costs[i] = 0;
                open.emplace(0,i);
            }
        }
        while (!open.empty()) {
            auto [cost, i] = open.top();
            open.pop();
            if (cost != costs[i]) continue;
            int next = cost + 1 + slow(i);
            for (int j : neighbors[i]) if (walk(j) && next < costs[j]) {
                costs[j] = next;
                open.emplace(next,j);
            }
        }
    }

    Map(const std::string& type, uint64_t seed) {
        auto random = [&]() {
            uint64_t z = (seed += 0x9e3779b97f4a7c15ULL);
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
            return z ^ (z >> 31);
        };
        const bool flip = random() % 2 != 0;
        auto pos = [&](int x, int y) { return cell(flip ? 49-x : x, y); };
        const bool four=type=="four_winds";
        if (four) base={cell(5,5),cell(44,5),cell(44,44),cell(5,44)};
        else base={pos(5,5),mirror(pos(5,5))};
        seats=int(base.size());
        siege = type == "imperial_siege";
        bool gold = type == "gold_rush";

        if (!four && !siege && !gold && type != "highland" && type != "black_forest"
            && type != "wetlands" && type != "arabia") throw std::invalid_argument("Unknown map");
        for (int i=0; i<N; ++i) {
            for (int j=std::max(i-W-1,0); j<=std::min(i+W+1,N-1); ++j)
                if (distance(i,j)==1) neighbors[i].push_back(j);
        }
        auto pairTile = [&](int i, char t) { tiles[i] = tiles[mirror(i)] = t; };
        // Integer multi-scale fields keep forests, hills and wetland pockets coherent.
        for(attempts=1;attempts<=64;attempts++){
        std::array<int,N> noise{};
        for(int& h:noise)h=int(random()%100);
        for (int i=0; i<N/2; ++i) {
            int x=i%W,y=i/W;
            int p=(noise[i]+noise[cell(x/3,y/3)]*2+noise[cell(25+x/7,y/7)])/4;
            p=std::clamp(50+(p-50)*2,0,99);
            char t = p<12 ? '^' : p<22 ? 'T' : p<25 ? '#' : '.';
            if (type=="highland" && y>=20) {
                bool ford = std::abs(x-10)<=2 || std::abs(x-39)<=2 || (x>=22 && x<=27);
                t = y>=23 ? (ford ? '.' : 'W') : p<58 ? '^' : '.';
            }
            if (type=="black_forest" && std::abs(x-24)>3 && x>9 && x<40)
                t = p<22 ? '#' : p<82 ? 'T' : '.';
            if (type=="wetlands" && (x/5+y/6)%2 && p<65) t='~';
            if (gold && siteDistance(i,0)>=8 && siteDistance(i,0)<=11) t='^';
            if (siege && y>=22 && x>8 && x<41 && std::abs(x-24)>3) t='#';
            if (four && (std::abs(x-24)<=2 || y>=22)) t=p<16?'^':'.';
            // Two alternative corridors traverse the central ridge, outside the mine belt.
            if(((x>=8&&x<=12)||(x>=37&&x<=41)||(y>=4&&y<=10)) && (t=='#'||t=='W'))t='.';
            if (std::any_of(base.begin(),base.end(),[i](int b){return distance(i,b)<=8;})) t='.';
            for (int s=0; s<3; ++s) if (siteDistance(i,s)<=1) t='.';
            pairTile(i,t);
        }
        // Reserve the inward axes for the castle and the academy.
        for(int t=0;t<seats;++t){
            tiles[homeCell(t,0,-3)]='$';
            tiles[homeCell(t,-3,2)]='$';
            if(!gold)tiles[homeCell(t,3,-3)]='$';
        }
        if(four){
            pairTile(cell(13,14),'$');pairTile(cell(36,14),'$');
        }else{
            for(int i:{pos(16,9),pos(5,32),pos(14,38),pos(36,10)})pairTile(i,'$');
            pairTile(gold?pos(6,14):pos(7,17),'$');
            if(gold)pairTile(pos(28,21),'*');
        }
        pairTile(pos(20,28),'*');
        pairTile(pos(23,22),'*');
        for(int i=0;i<N;i++)if(tiles[i]=='$'||tiles[i]=='*')
            for(int j:neighbors[i])if(tiles[j]!='*'&&tiles[j]!='$'&&tiles[j]!='^')tiles[j]='.';
        // A rough belt outside each home prevents an unobstructed sub-56-turn rush.
        if(!four)for(int i=0;i<N;i++)if((distance(i,base[0])==9||distance(i,base[1])==9)
           &&open(i))tiles[i]=tiles[i]=='^'?'T':'~';
        for(int s=0;s<seats+3;++s)route(s);
        if(acceptable())return;
        }
        throw std::runtime_error("map failed after 64 deterministic attempts");
    }
    bool open(int p)const{return tiles[p]=='.'||tiles[p]=='^';}
    bool startingSpace(int b)const{
        std::vector<int> candidates;
        for(int p=0;p<N;p++)if(distance(b,p)>=4&&distance(b,p)<=6&&open(p)&&neighbors[p].size()==6&&
            std::all_of(neighbors[p].begin(),neighbors[p].end(),[&](int j){return open(j);})){
            for(int u:candidates)if(distance(u,p)>=4)
                for(int v:candidates)if(distance(u,v)>=4&&distance(p,v)>=4)return true;
            candidates.push_back(p);
        }
        return false;
    }
    bool wideRoute(int a,int b)const{
        // A radius-two walkable tube contains multiple vertex-disjoint lanes.
        Field blocked{},seen{};
        for(int i=0;i<N;++i){
            int x=i%50,y=i/50;
            if(x<2||x>=48||y<2||y>=48)blocked[i]=1;
            if(!walk(i)){
                blocked[i]=1;
                for(int j:neighbors[i]){
                    blocked[j]=1;
                    for(int k:neighbors[j])blocked[k]=1;
                }
            }
        }
        std::queue<int> todo;
        for(int i=0;i<N;++i)if(!blocked[i]&&distance(i,a)<=7){todo.push(i);seen[i]=1;}
        while(!todo.empty()){
            int i=todo.front();todo.pop();
            if(distance(i,b)<=7)return true;
            for(int j:neighbors[i])if(!blocked[j]&&!seen[j]){seen[j]=1;todo.push(j);}
        }
        return false;
    }
    bool acceptable()const{
        // Central reflection is an isometry for all paired mines, hills, sites and travel costs.
        int oreCount=0;
        for(int i=0;i<N;i++){
            if(tiles[i]!=tiles[mirror(i)])return false;
            if(tiles[i]=='$'||tiles[i]=='*'){
                int places=0;
                for(int j:neighbors[i])if(open(j)&&routes[0][j]!=INF&&
                   std::none_of(base.begin(),base.end(),[j](int b){return distance(b,j)<3;})&&
                   siteDistance(j,0)>1&&siteDistance(j,1)>1&&siteDistance(j,2)>1)++places;
                if(places<2)return false;
                ++oreCount;
            }
        }
        if(oreCount!=20)return false;
        for(int t=0;t<seats;t++){
            const int b=base[t];
            if(!startingSpace(b)||tiles[b]!='.')return false;
            for(int s=0;s<seats+3;s++)if(routes[s][b+2]==INF)return false;
            if(t<seats/2&&!wideRoute(b,base[(t+1)%seats]))return false;
        }
        if(seats==2){
            int cost=INF;
            for(int i=0;i<N;i++)if(distance(i,base[0])==2)cost=std::min(cost,routes[1][i]);
            if(cost<56||cost>82)return false;
        }
        return true;
    }
};
} // namespace ep2
