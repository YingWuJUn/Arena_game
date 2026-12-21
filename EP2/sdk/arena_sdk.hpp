#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace arena {
enum Kind { Spear,Shield,Archer,Scout,Medic,Sapper,Knight,Ballista,Rider,Gunner,Trebuchet,
            Base,Barracks,Collector,Tower,Beacon,Workshop,Castle,Wall,Academy,Cannon };
enum Tech { Mining,Veterans,Powder };
constexpr int prices[]={25,30,35,35,55,65,85,130,65,90,220,0,65,70,110,55,120,260,25,180,220};
constexpr int tiers[]={1,1,1,1,1,1,2,2,2,3,3,1,1,1,1,1,1,2,2,3,3};
constexpr int health[]={105,155,65,70,65,140,360,95,105,100,160,1800,480,260,450,180,340,1200,420,550,650};
constexpr int work[]={5,6,6,5,8,8,7,10,7,8,14,0,12,12,12,10,16,24,6,20,18};
constexpr int vision[]={4,4,5,9,4,4,6,4,6,5,4,6,4,4,7,10,4,8,2,5,8};
constexpr int ranges[]={1,1,3,1,0,1,1,6,3,4,9,0,0,0,5,0,0,5,0,0,7};
constexpr int attackPower[]={14,10,12,6,0,8,34,28,13,50,48,0,0,0,20,0,0,28,0,0,64};
// Technology identifiers index these tables, never prices[] or work[].
inline constexpr int technologyCost[]={180,300,260}, technologyRounds[]={20,30,28};
constexpr int tech_price(int t){return t>=Mining&&t<=Powder?technologyCost[t]:-1;}
constexpr int tech_rounds(int t){return t>=Mining&&t<=Powder?technologyRounds[t]:-1;}
constexpr int shrineRegen=2, wrathEarly=6, wrathLate=12;
inline int veteranStat(int kind,int base,int mask){
    return kind>=Spear && kind<=Rider && (mask & (1<<Veterans)) ? base*5/4 : base;
}
inline int combatPower(int kind,int mask){
    if(kind<0||kind>Cannon)return 0;
    return veteranStat(kind,attackPower[kind],mask)+
           (((kind==Gunner||kind==Cannon)&&(mask&(1<<Powder)))?10:0);
}
inline int counterDamage(int k,int v,int power){
    if(k==Gunner&&v==Shield)return power*5/3;
    if((k==Spear&&(v==Knight||v==Rider||v==Scout))||
       (k==Shield&&(v==Archer||v==Rider))||
       ((k==Archer||k==Rider||k==Gunner)&&(v==Spear||v==Sapper))||
       (k==Knight&&v!=Knight&&v!=Spear&&v!=Scout&&v!=Sapper))
        return power*3/2;
    return power;
}
inline bool walkableTerrain(char t){return t!='#'&&t!='W'&&t!='$'&&t!='*';}
inline bool valid(int p){return p>=0&&p<2500;}
inline int axial(int p){return p%50-p/100;}
inline int distance(int p,int q){
    int x=axial(p)-axial(q),z=p/50-q/50;
    return (std::abs(x)+std::abs(z)+std::abs(x+z))/2;
}
inline const std::vector<int>& neighbors(int p){
    static const auto all=[]{
        std::array<std::vector<int>,2501> table;
        for(int i=0;i<2500;i++)for(int d:{-51,-50,-49,-1,1,49,50,51})
            if(valid(i+d)&&distance(i,i+d)==1)table[i].push_back(i+d);
        return table;
    }();
    return all[valid(p)?p:2500];
}
inline int radius(int k){return k==Base||k==Barracks||k==Workshop||k==Castle||k==Academy;}
inline bool extends(int k){return k!=Wall&&k!=Tower&&k!=Cannon;}
inline bool fast(int k){return k==Scout||k==Knight||k==Rider;}
inline int weight(int k){return 1+(k==Trebuchet);}
struct Unit {int id,team,pos,kind,hp,ready,stationary;};
struct Building {int id,team,pos,kind,hp,left,queue,ore,ready,training=-1,remaining=0;};
struct Site {int pos,owner=-1,claim=-1,progress=0,second=-1;};
struct Ore {int pos,left,owner=-1;};
struct Memory {int id,team,pos,kind,hp,round;};
struct Order {int op,a,b,c;};
enum class Problem:int {
    BadActor=1, BadPath, BadSite, DuplicateBuild, Conflict, Funds, Locked,
    Queue, Population, Upgrade, Research, BadCommand, Superseded, Stopped
};
struct CommandIssue {int index;Problem reason;};
struct Commands {
    std::vector<Order> orders;
    std::string note;
    void step(int id,int p,int q=-1){orders.push_back({1,id,p,q});}
    void attack(int id,int target){orders.push_back({2,id,target,0});}
    // Knight or Rider only. Keeps both movement and the mobile attack preference.
    // A pair takes two slots in the 512-order budget. Towers can use attack().
    void step_attack(int id,int first,int target,int second=-1){
        step(id,first,second); attack(id,target);
    }
    void hold(int id){orders.push_back({3,id,0,0});}
    void build(int kind,int pos,int ore=-1){orders.push_back({4,kind,pos,ore});}
    void train(int id,int kind){orders.push_back({5,id,kind,0});}
    void cancel_train(int id){orders.push_back({6,id,0,0});}
    void upgrade(){orders.push_back({7,0,0,0});}
    void research(int tech){orders.push_back({8,tech,0,0});}
    void think(std::string text){note=text.substr(0,200);}
};
struct Obs {
    int me=0,round=0,money=0,age=1,pop=0,cap=12,mask=0,upgrade=0,research=-1,left=0,income=0;
    std::vector<int> bases,alive,visible,failed;
    std::vector<CommandIssue> issues; // last turn, 0-based order indices, including superseded and stopped
    int required_tech_minerals(int tech)const{
        int price=tech_price(tech); return price<0?-1:std::max(0,price-money);
    }
    bool can_research(int tech)const{
        return age>=3 && tech_price(tech)>=0 && !(mask&(1<<tech)) && research<0 &&
            money>=tech_price(tech) && std::any_of(buildings.begin(),buildings.end(),[&](const Building& b){
                return b.team==me && b.kind==Academy && b.left==0 && b.hp>0;
            });
    }
    std::vector<Unit> units;
    std::vector<Building> buildings;
    std::vector<Site> sites;
    std::vector<Ore> ores;
    std::vector<Memory> last_seen;
    std::string tiles;
    std::chrono::steady_clock::time_point start;
    int elapsed_us()const{return int(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count());}
    int remaining_us()const{return std::max(0,(round==1?1000000:10000)-elapsed_us());}
    bool unlocked(int k)const{return k>=0&&k<=Cannon&&age>=tiers[k]&&((k!=Gunner&&k!=Cannon)||(mask&(1<<Powder)));}
    bool walk(int p)const{
        if(!valid(p)||!walkableTerrain(tiles[p]))return false;
        for(size_t i=0;i<bases.size()&&i<alive.size();++i)
            if(alive[i]&&distance(bases[i],p)<=1)return false;
        for(auto& b:buildings)if(distance(b.pos,p)<=radius(b.kind)&&!(b.team==me&&b.kind==Wall&&!b.left))return false;
        return true;
    }
    bool can_build(int k,int p,int ore=-1)const{
        if(k<=Base||!unlocked(k)||!valid(p)||money<prices[k])return false;
        const int r=radius(k);
        auto land=[&](int i){return tiles[i]=='.'||tiles[i]=='^';};
        if(!land(p)||(r&&(neighbors(p).size()!=6||!std::all_of(neighbors(p).begin(),neighbors(p).end(),land))))return false;
        for(auto& s:sites)if(distance(p,s.pos)<=1+r||(s.second>=0&&distance(p,s.second)<=1+r))return false;
        if(k==Collector){
            if(!valid(ore)||distance(p,ore)!=1)return false;
            if(std::none_of(ores.begin(),ores.end(),[&](auto& m){return m.pos==ore&&m.left!=0&&m.owner<0;}))return false;
        }else if(ore!=-1)return false;
        for(auto& u:units)if(distance(p,u.pos)<=r)return false;
        bool inRange=false;
        for(auto& b:buildings){
            const int gap=distance(p,b.pos)-r-radius(b.kind);
            if(gap<=int(r||radius(b.kind))||(k==Collector&&ore==b.ore))return false;
            if(b.team!=me){if(gap<=(b.kind==Wall?3:9))return false;}
            else if(!b.left&&extends(b.kind)&&gap<=5)inRange=true;
        }
        return inRange;
    }
};
}
void act(const arena::Obs&,arena::Commands&);
