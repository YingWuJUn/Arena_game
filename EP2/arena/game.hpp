#pragma once
#include "map.hpp"
#include "../sdk/wire.hpp"
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <tuple>
#include <numeric>
#include <cstring>

namespace referee {
using namespace arena;
constexpr int hpCap[]={0,1800,2400,3200},baseIncome[]={0,5,8,12},popCap[]={0,45,75,110};
constexpr auto& fee=technologyCost;
constexpr auto& duration=technologyRounds;
struct Team {
    int age=1,money=260,upgrade=0,research=-1,left=0,mask=0,out=0,income=0;
    std::vector<int> failed;
    std::vector<CommandIssue> issues;
    void reject(int idx,Problem code){failed.push_back(idx);issues.push_back({idx,code});}
    void warn(int idx,Problem code){if(idx>=0)issues.push_back({idx,code});}
    std::map<int,Memory> memory;
    std::array<uint8_t,2500> visibility{};
    bool has(int tech)const{return mask&(1<<tech);}
    int power(int k,int base)const{return veteranStat(k,base,mask);}
    int maxhp(int k)const{return power(k,health[k]);}
};
struct Task {int kind,left;};
struct Intent {int first=-1,second=-1,aim=-1,moved=0,orderIndex=-1,aimIndex=-1;bool hurt=false;};
struct Build {int team,num,kind,pos,ore;bool conflict=false;};
struct Match {
    ep2::Map map;
    int n,round=0,next=1;
    Team teams[4];
    std::vector<Unit> units;
    std::vector<Building> buildings;
    std::vector<Ore> ores;
    std::vector<Site> sites;
    std::map<int,std::pair<int,int>> towerOrders;
    std::vector<std::array<int,8>> shots;
    std::vector<std::array<int,3>> paths;
    std::array<int,4> cause{}; // 1 attack, 2 wrath, 3 both this round, 4 forfeit
    std::array<int,4> baseDamage{};
    std::array<std::array<int,21>,4> received{}; // after mitigation, before overkill cap
    std::map<int,std::deque<Task>> queues;
    std::map<int,Intent> intents;
    std::vector<std::pair<std::string,int>> events;
    std::array<int,2500> occupant,structure;
    // Actual losses by victim faction, capped before overkill. Columns:
    // field units, buildings, wrath, move orders, displaced units, rejected orders.
    // Additional columns: raw steps, superseded, mobile aim, tower aim, repeated build,
    // stopped steps, academy idle, direct base damage, mining bonus, site income.
    std::array<std::array<int,16>,4> activity{};
    std::ofstream replay;
    std::vector<std::string> names;
    // Reuse immutable sight lines for both combat phases and post-turn observations.
    std::array<std::vector<std::pair<int,int>>,2500> sight[2];
    Match(std::string terrain,uint64_t seed,const std::vector<std::string>& bots,const char* path)
        :map(terrain,seed),n(map.seats),replay(path),names(bots){
        if(!replay||int(names.size())!=n)throw std::runtime_error("invalid output or seat count");
        for(int i=0;i<2500;i++){
            if(map.tiles[i]=='$'||map.tiles[i]=='*')ores.push_back({i,map.tiles[i]=='$'?800:1200});
        }
        for(int p:map.sites)sites.push_back({p});
        sites[0].second=ep2::mirror(sites[0].pos);
        for(int t=0;t<n;t++){
            if(names[t].empty()||names[t].find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)
                throw std::runtime_error("invalid bot label");
            teams[t].age=map.siege?2:1;
            add(t,Base,map.base[t],-1,true);
        }
        if(map.siege){
            for(int t=0;t<n;t++){
                add(t,Castle,map.homeCell(t,4,0),-1,true);
                add(t,Barracks,map.homeCell(t,0,4),-1,true);
            }
            index();
            for(int t=0;t<n;t++)for(int i=0;i<12;i++)spawn(buildings[t],i%9);
        }
        index();visionUpdate();header(terrain,seed);frame();
    }
    void add(int t,int k,int p,int ore,bool done=false){
        buildings.push_back({next++,t,p,k,k==Base?hpCap[teams[t].age]:health[k],done?0:work[k],0,ore,0});
        if(ore>=0)for(auto& m:ores)if(m.pos==ore)m.owner=t;
    }
    int order(int t,int p)const{return map.base[t]<1250?p:2499-p;}
    int living()const{
        int count=0;for(int t=0;t<n;t++)count+=!teams[t].out;return count;
    }
    int hp(int t)const{return buildings[t].hp;}
    void index(){
        occupant.fill(-1);structure.fill(-1);
        for(int i=0;i<int(buildings.size());i++){
            auto& b=buildings[i];if(b.hp<=0)continue;
            structure[b.pos]=i;
            if(radius(b.kind))for(int p:neighbors(b.pos))structure[p]=i;
        }
        for(int i=0;i<int(units.size());i++)occupant[units[i].pos]=i;
    }
    bool pass(int t,int p)const{
        // Base footprints are occupied only while alive. Map::walk reserves them for generation.
        if(!valid(p)||!walkableTerrain(map.tiles[p]))return false;
        int j=structure[p];if(j<0)return true;
        auto& b=buildings[j];return b.team==t&&b.kind==Wall&&!b.left;
    }
    int cap(int t)const{
        int x=12;
        for(auto& b:buildings)if(b.team==t&&!b.left)x+=b.kind==Barracks?10:b.kind==Castle?15:0;
        return std::min(x,popCap[teams[t].age]);
    }
    int pop(int t,bool queued=true)const{
        int x=0;
        for(auto& u:units)if(u.team==t)x+=weight(u.kind);
        if(queued)for(auto& b:buildings)if(b.team==t&&queues.count(b.id))
            for(auto& job:queues.at(b.id))x+=weight(job.kind);
        return x;
    }
    bool completed(int t,int k)const{
        for(auto& b:buildings)if(b.team==t&&b.kind==k&&!b.left&&b.hp>0)return true;
        return false;
    }
    bool spawn(const Building& b,int k){
        if(pop(b.team,false)+weight(k)>cap(b.team))return false;
        int p=-1,best=4;
        for(int j=0;j<2500;j++){
            int q=order(b.team,j),d=distance(b.pos,q);
            if(d>=best||!pass(b.team,q)||occupant[q]>=0||structure[q]>=0)continue;
            best=d;p=q;
        }
        if(p<0)return false;
        occupant[p]=int(units.size());
        units.push_back({next++,b.team,p,k,teams[b.team].maxhp(k),0,0});
        return true;
    }
    // Cube-coordinate interpolation. Round ties towards the observer to preserve rotation.
    bool line(int a,int b,bool high)const{
        int d=distance(a,b);
        auto delta=[&](int v){return v<0?-((-v+d/2)/d):(v+d/2)/d;};
        for(int j=1;j<d;j++){
            int x=(axial(b)-axial(a))*j,z=(b/50-a/50)*j,y=-x-z;
            int X=delta(x),Y=delta(y),Z=delta(z);
            int ax=std::abs(X*d-x),ay=std::abs(Y*d-y),az=std::abs(Z*d-z);
            if(ax>=ay&&ax>=az)X=-Y-Z;else if(az>=ay)Z=-X-Y;
            int r=a/50+Z,col=axial(a)+X+r/2;
            if(col<0||col>=50)return false;
            char tile=map.tiles[r*50+col];
            if(tile=='#'||(!high&&(tile=='T'||(tile=='^'&&map.tiles[b]!='^'))))return false;
        }
        return true;
    }
    bool elevated(int p,int k)const{
        return map.tiles[p]=='^'||k==Beacon||k==Base||k==Tower||k==Castle||k==Cannon;
    }
    void scan(int t,int p,int k){
        auto& cache=sight[elevated(p,k)][p];
        if(cache.empty()){
            for(int j=std::max(0,p-562);j<=std::min(2499,p+562);j++){
                int d=distance(p,j);if(d<=11&&line(p,j,elevated(p,k)))cache.emplace_back(d,j);
            }
            std::sort(cache.begin(),cache.end());
        }
        int reach=vision[k]+(map.tiles[p]=='^')+(k==Base?teams[t].age-1:0);
        int detect=(k==Beacon||map.tiles[p]=='^')?4:k==Scout?3:2;
        for(auto [d,j]:cache){
            if(d>reach)break;
            auto& v=teams[t].visibility[j];
            v=std::max<uint8_t>(v,map.tiles[j]=='T'&&d>detect?1:2);
        }
    }
    void visionUpdate(){
        for(auto& s:teams)s.visibility.fill(0);
        for(auto& b:buildings)if(!b.left&&b.hp>0)scan(b.team,b.pos,b.kind);
        for(auto& u:units)scan(u.team,u.pos,u.kind);
    }
    bool seen(int t,const Building& b)const{
        if(teams[t].visibility[b.pos])return true;
        if(radius(b.kind))for(int p:neighbors(b.pos))if(teams[t].visibility[p])return true;
        return false;
    }
    Obs observe(int t,bool omniscient=false){
        Obs o;auto& s=teams[t];o.me=t;o.round=round;o.money=s.money;o.age=s.age;
        o.pop=pop(t);o.cap=cap(t);o.upgrade=s.upgrade;o.research=s.research;o.mask=s.mask;o.left=s.left;o.income=s.income;
        o.bases=map.base;o.sites=sites;o.ores=ores;o.tiles=map.tiles;o.failed=s.failed;o.issues=s.issues;
        for(int i=0;i<n;i++)o.alive.push_back(!teams[i].out);
        if(!omniscient){
            for(int j=0;j<2500;j++)if(s.visibility[j])o.visible.push_back(j);
            for(auto& m:o.ores)if(m.owner!=t&&!s.visibility[m.pos]){m.left=-1;m.owner=-2;}
            std::erase_if(s.memory,[&](const auto& pair){
                auto& v=pair.second;
                return teams[v.team].out||s.visibility[v.pos]==2||round-v.round>100;
            });
        }
        auto remember=[&](const auto& v){
            if(!omniscient&&v.team!=t)s.memory[v.id]={v.id,v.team,v.pos,v.kind,v.hp,round};
        };
        for(auto u:units)if(omniscient||u.team==t||s.visibility[u.pos]==2){
            u.ready=std::max(0,u.ready-round);
            o.units.push_back(u);remember(u);
        }
        for(auto b:buildings)if(b.hp>0&&(omniscient||b.team==t||seen(t,b))){
            if(b.team==t&&queues.count(b.id)){
                const auto& q=queues.at(b.id);b.queue=int(q.size());
                if(!q.empty()){b.training=q.front().kind;b.remaining=q.front().left;}
            }
            b.ready=std::max(0,b.ready-round);
            o.buildings.push_back(b);remember(b);
        }
        if(!omniscient)for(auto& [id,v]:s.memory)if(v.round<round)o.last_seen.push_back(v);
        return o;
    }
    void plan(std::vector<Commands>& commands){
        std::vector<Build> requests;
        intents.clear();towerOrders.clear();
        for(auto& u:units)intents.emplace(u.id,Intent{});
        for(int t=0;t<n;t++){
            auto& s=teams[t];s.failed.clear();s.issues.clear();if(s.out)continue;
            Obs o=observe(t,true);
            auto warnOld=[&](int index){
                if(index<0)return;
                s.warn(index,Problem::Superseded);++activity[t][7];
            };
            auto apply=[&](Order c,int num){
                const int a=c.a,b=c.b,d=c.c;
                auto reject=[&](Problem reason){s.reject(num,reason);};
                if(c.op>=1&&c.op<=3){
                    if(c.op==1)++activity[t][6];
                    auto it=std::find_if(units.begin(),units.end(),[&](auto& u){return u.id==a&&u.team==t;});
                    if(it==units.end()){
                        auto fort=std::find_if(buildings.begin(),buildings.end(),[&](auto& obj){
                            return obj.id==a&&obj.team==t&&obj.hp>0&&!obj.left&&
                                (obj.kind==Castle||obj.kind==Tower||obj.kind==Cannon||(obj.kind==Base&&s.age>=2));
                        });
                        if(c.op!=2||fort==buildings.end())return reject(Problem::BadActor);
                        auto prev=towerOrders.find(a);
                        if(prev!=towerOrders.end())warnOld(prev->second.second);
                        towerOrders[a]={b,num};++activity[t][9];return;
                    }
                    if(c.op==1&&(!valid(b)||distance(it->pos,b)!=1||
                       (d!=-1&&(!valid(d)||!fast(it->kind)||distance(b,d)!=1))))return reject(Problem::BadPath);
                    auto& m=intents.at(a);
                    // Legacy step + attack is also the explicit step_attack encoding.
                    if(c.op==2&&m.first>=0&&(it->kind==Knight||it->kind==Rider)){
                        if(m.aimIndex<0)++activity[t][8];
                        warnOld(m.aimIndex);m.aim=b;m.aimIndex=num;return;
                    }
                    warnOld(m.orderIndex);warnOld(m.aimIndex);
                    m=Intent{};m.orderIndex=num;
                    if(c.op==1){m.first=b;m.second=d;}
                    if(c.op==2)m.aim=b;
                    return;
                }
                if(c.op==4){
                    if(a<=Base||!o.unlocked(a))return reject(Problem::Locked);
                    if(std::any_of(requests.begin(),requests.end(),[&](const auto& req){
                        return req.team==t&&(req.pos==b||(d>=0&&req.ore==d));
                    })){++activity[t][10];return reject(Problem::DuplicateBuild);}
                    if(s.money<prices[a])return reject(Problem::Funds);
                    o.money=s.money;
                    // Do not reveal which hidden obstacle made a placement impossible.
                    if(!o.can_build(a,b,d))return reject(Problem::BadSite);
                    requests.push_back({t,num,a,b,d});s.money-=prices[a];
                    o.buildings.push_back({-1,t,b,a,health[a],work[a],0,d,0});
                    return;
                }
                if(c.op==5||c.op==6){
                    auto it=std::find_if(buildings.begin(),buildings.end(),[&](auto& x){
                        return x.id==a&&x.team==t&&!x.left&&(x.kind==Castle||x.kind==Barracks);});
                    if(it==buildings.end())return reject(Problem::BadActor);
                    auto& q=queues[a];
                    if(c.op==6){
                        if(q.empty())return reject(Problem::Queue);
                        s.money+=prices[q.back().kind];q.pop_back();return;
                    }
                    if(b<0||b>Trebuchet||!o.unlocked(b))return reject(Problem::Locked);
                    if(prices[b]>s.money)return reject(Problem::Funds);
                    if(q.size()>=5)return reject(Problem::Queue);
                    if(pop(t)+weight(b)>cap(t))return reject(Problem::Population);
                    bool forge=std::any_of(buildings.begin(),buildings.end(),[&](auto& x){
                        return x.team==t&&x.kind==Workshop&&!x.left&&distance(it->pos,x.pos)<=5;});
                    q.push_back({b,std::max(4,work[b]-(forge?2:0))});s.money-=prices[b];return;
                }
                if(c.op==7){
                    if(s.age>=3||s.upgrade||(s.age==2&&!completed(t,Castle)))return reject(Problem::Upgrade);
                    int price=s.age==1?280:520;
                    if(s.money<price)return reject(Problem::Funds);
                    s.money-=price;s.upgrade=s.age==1?30:45;return;
                }
                if(c.op==8){
                    if(tech_price(a)<0||s.age!=3||s.research>=0||s.has(a)||!completed(t,Academy))
                        return reject(Problem::Research);
                    if(s.money<fee[a])return reject(Problem::Funds);
                    s.money-=fee[a];s.research=a;s.left=duration[a];return;
                }
                reject(Problem::BadCommand);
            };
            int i=0;for(auto c:commands[t].orders)apply(c,i++);
        }
        for(auto& a:requests)for(auto& b:requests)if(a.team!=b.team){
            int gap=distance(a.pos,b.pos)-radius(a.kind)-radius(b.kind);
            // Check both exclusion radii, including a wall/non-wall pair.
            if(gap<=(a.kind==Wall&&b.kind==Wall?3:9)||(a.ore>=0&&a.ore==b.ore))a.conflict=true;
        }
        for(auto& a:requests){
            if(a.conflict){teams[a.team].money+=prices[a.kind];teams[a.team].reject(a.num,Problem::Conflict);}
            else add(a.team,a.kind,a.pos,a.ore);
        }
        index();
    }
    void move(int step){
        std::array<int,2500> claims{};
        std::vector<int> dst(units.size(),-1);
        for(size_t i=0;i<units.size();i++){
            auto& u=units[i];auto& m=intents[u.id];
            if(step&&(m.moved!=1||map.slow(u.pos)||structure[u.pos]>=0))continue;
            int p=step?m.second:m.first;
            if(!pass(u.team,p))continue;
            dst[i]=p;++claims[p];
        }
        // Repeatedly prune paths ending at a stationary unit. Friendly cycles survive.
        bool changed=true;
        while(changed){
            changed=false;
            for(size_t i=0;i<units.size();i++)if(dst[i]>=0){
                int j=occupant[dst[i]];
                if(claims[dst[i]]!=1||(j>=0&&(units[i].team!=units[j].team||dst[j]<0))){
                    dst[i]=-1;changed=true;
                }
            }
        }
        for(size_t i=0;i<units.size();i++)if(dst[i]>=0){
            auto& u=units[i];u.pos=dst[i];++intents[u.id].moved;
        }
        index();
    }
    int links(const Building& b)const{
        if(b.kind!=Wall)return 0;
        int count=0;for(int p:neighbors(b.pos)){
            int j=structure[p];if(j<0)continue;
            auto& x=buildings[j];count+=x.team==b.team&&x.kind==Wall&&!x.left;
        }
        return std::min(count,2)*12;
    }
    void cleanup(){
        for(int t=0;t<n;t++)if(!hp(t)&&!teams[t].out){
            if(!cause[t])cause[t]=1;
            auto& s=teams[t];s.out=round;s.upgrade=s.left=0;s.research=-1;
            for(auto& x:sites){
                bool released=x.owner==t;if(released)x.owner=-1;
                if(x.claim==t||released){x.claim=-1;x.progress=0;}
            }
            events.emplace_back("out",t);
        }
        for(auto& b:buildings)if(!b.hp||teams[b.team].out){
            b.hp=0;queues.erase(b.id);
            if(b.kind==Collector)for(auto& m:ores)if(m.pos==b.ore)m.owner=-1;
        }
        std::erase_if(buildings,[](auto& b){return !b.hp&&b.kind!=Base;});
        std::erase_if(units,[&](auto& u){return u.hp<=0||teams[u.team].out;});index();
    }
    void combat(bool mobile){
        std::vector<int> du(units.size()),db(buildings.size()),fortDamage(units.size());
        auto fire=[&](int t,int p,int k,int requested,int avoid,int shooter){
            const Team& s=teams[t];
            int reach=k==Base?(s.age==1?0:2+s.age):ranges[k];
            if(s.has(Powder)&&(k==Archer||k==Rider||k==Gunner||k==Tower||k==Castle))++reach;
            if(!reach)return -1;
            int minRange=k==Trebuchet?4:1;
            int target=-1,at=-1;
            bool building=false;
            std::tuple<int,int,int,int> best{3,0,0,0};
            auto consider=[&](const auto& v,int i,bool structureTarget){
                if(v.team==t||v.hp<=0||v.id==avoid)return;
                int d=distance(p,v.pos)-(structureTarget?radius(v.kind):0);
                if(d<minRange||d>reach)return;
                if(k!=Trebuchet&&k!=Ballista&&d>1&&!line(p,v.pos,elevated(p,k)))return;
                auto key=std::tuple{v.id==requested?0:1,int(structureTarget),v.hp,order(t,v.pos)};
                if(key<best){best=key;target=i;at=v.pos;building=structureTarget;}
            };
            for(int i=0;i<int(units.size());i++)if(s.visibility[units[i].pos]==2)consider(units[i],i,false);
            if(k<Base)for(int i=0;i<int(buildings.size());i++)if(seen(t,buildings[i]))consider(buildings[i],i,true);
            if(target<0)return -1;
            int power=k==Base?(s.age==2?14:18):combatPower(k,s.mask);
            const bool arrow=k==Archer||k==Rider||k==Base||k==Tower||k==Castle;
            if(building){
                if(k==Sapper)power=s.power(k,54);
                if(arrow)power/=2;
                if(k==Gunner)power=power*3/4;
                if(k==Ballista||k==Trebuchet){
                    power=s.power(k,k==Ballista?84:210);
                    if(s.has(Powder))power=power*6/5;
                }
            }else{
                int v=units[target].kind;
                power=counterDamage(k,v,power);
                if(v==Shield&&arrow)power/=2;
            }
            if(map.tiles[p]=='^'&&map.tiles[at]!='^')power=power*5/4;
            if(building){power=power*(100-links(buildings[target]))/100;db[target]+=power;}
            else{
                int v=units[target].kind;
                if(arrow&&map.tiles[at]=='T'&&v!=Ballista&&v!=Trebuchet)power=power*4/5;
                du[target]+=power;if(k>=Base)fortDamage[target]+=power;
            }
            const int victim=building?buildings[target].id:units[target].id;
            const int victimTeam=building?buildings[target].team:units[target].team;
            shots.push_back({shooter,t,k,p,victim,at,mobile?1:0,power});
            received[victimTeam][k]+=power;
            if(k==Ballista||k==Trebuchet||k==Cannon)for(int q:neighbors(at)){
                int i=occupant[q],j=structure[q];
                if(i>=0&&units[i].team!=t){
                    int hit=s.power(k,k==Ballista?11:k==Cannon?16:24);
                    du[i]+=hit;if(k>=Base)fortDamage[i]+=hit;
                    received[units[i].team][k]+=hit;
                }
                if(k==Trebuchet&&j>=0&&buildings[j].kind==Wall&&buildings[j].team!=t){
                    int hit=65*(100-links(buildings[j]))/100;
                    db[j]+=hit;received[buildings[j].team][k]+=hit;
                }
            }
            return building?buildings[target].id:units[target].id;
        };
        if(!mobile)for(auto& b:buildings)if(b.hp>0&&!b.left&&b.ready<=round){
            auto cmd=towerOrders.find(b.id);
            int requested=cmd==towerOrders.end()?-1:cmd->second.first;
            int id=fire(b.team,b.pos,b.kind,requested,-1,b.id);
            if(id<0)continue;
            if(b.kind==Cannon)b.ready=round+2;
            if(b.kind==Castle||(b.kind==Base&&teams[b.team].age==3))fire(b.team,b.pos,b.kind,-1,id,b.id);
        }
        for(auto& u:units){
            auto& m=intents[u.id];int k=u.kind;
            if(k==Medic||u.ready>round||u.stationary<(k==Trebuchet?2:k==Ballista?1:0))continue;
            if(!mobile&&m.first>=0)continue;
            if(mobile&&!(k==Knight&&m.moved&&!map.slow(u.pos)&&structure[u.pos]<0)&&!(k==Rider&&m.moved==1))continue;
            if(fire(u.team,u.pos,k,m.aim,-1,u.id)>=0)u.ready=round+(k==Gunner||k==Trebuchet?2:1);
        }
        for(size_t i=0;i<units.size();i++)if(du[i]){
            int lost=std::min(units[i].hp,du[i]);
            int fort=(lost*fortDamage[i]+du[i]/2)/du[i];
            activity[units[i].team][0]+=lost-fort;activity[units[i].team][1]+=fort;
            units[i].hp-=du[i];intents[units[i].id].hurt=true;
        }
        for(size_t i=0;i<buildings.size();i++)if(db[i]){
            activity[buildings[i].team][0]+=std::min(buildings[i].hp,db[i]);
            if(buildings[i].kind==Base)baseDamage[buildings[i].team]+=std::min(buildings[i].hp,db[i]);
            buildings[i].hp=std::max(0,buildings[i].hp-db[i]);
        }
        cleanup();
    }
    void recovery(){
        for(auto& u:units){
            auto& m=intents[u.id];auto& s=teams[u.team];
            u.stationary=m.moved?0:u.stationary+1;
            if(!m.hurt&&u.kind!=Ballista&&u.kind!=Trebuchet&&
               std::all_of(sites.begin(),sites.end(),[&](auto& x){return x.owner==u.team;})&&
               std::any_of(buildings.begin(),buildings.end(),[&](auto& b){
                   return b.team==u.team&&!b.left&&distance(b.pos,u.pos)<=4+radius(b.kind);}))
                u.hp=std::min(s.maxhp(u.kind),u.hp+shrineRegen);
        }
        for(auto& u:units)if(u.kind==Medic&&intents[u.id].first<0){
            auto& s=teams[u.team];Unit* best=nullptr;int loss=0;
            for(auto& v:units)if(v.team==u.team&&v.kind!=Ballista&&v.kind!=Trebuchet&&distance(v.pos,u.pos)<=2){
                int gap=s.maxhp(v.kind)-v.hp;
                if(gap>loss||(best&&gap==loss&&order(u.team,v.pos)<order(u.team,best->pos))){best=&v;loss=gap;}
            }
            if(best){
                const int restored=std::min(loss,s.power(Medic,14));
                best->hp+=restored;shots.push_back({u.id,u.team,Medic,u.pos,best->id,best->pos,2,restored});
            }
        }
    }
    void economy(int t){
        auto& s=teams[t];
        if(s.research>=0&&!completed(t,Academy)){
            s.money+=fee[s.research]/2;s.research=-1;s.left=0;events.emplace_back("cancel",t);
        }
        for(auto& b:buildings)if(b.team==t){
            if(b.left){--b.left;continue;}
            if(!queues.count(b.id)||queues.at(b.id).empty())continue;
            auto& q=queues.at(b.id);
            Task& job=q.front();job.left=std::max(0,job.left-(b.kind==Castle?2:1));
            if(!job.left&&spawn(b,job.kind))q.pop_front();
        }
        if(s.upgrade&&!--s.upgrade){
            ++s.age;buildings[t].hp+=hpCap[s.age]-hpCap[s.age-1];events.emplace_back("age",t);
        }
        if(s.research>=0&&!--s.left){
            const int tech=s.research;s.research=-1;s.mask|=1<<tech;
            if(tech==Veterans)for(auto& u:units)if(u.team==t&&u.kind<=Rider)u.hp=u.hp*s.maxhp(u.kind)/health[u.kind];
            events.emplace_back("tech"+std::to_string(tech),t);
        }
        int extra=s.has(Mining);s.income=baseIncome[s.age];
        for(auto& b:buildings)if(b.team==t&&b.kind==Collector&&!b.left){
            for(auto& m:ores)if(m.pos==b.ore&&m.left){
                int mined=std::min(m.left,map.tiles[m.pos]=='*'?3:2);
                m.left-=mined;s.income+=mined+extra;activity[t][14]+=extra;
            }
        }
        s.money+=s.income;
    }
    void control(){
        int held[4]{};
        for(int i=0;i<3;i++){
            auto& x=sites[i];int sole=-1;
            for(auto& u:units)if(map.siteDistance(u.pos,i)<=2){
                if(sole>=0&&sole!=u.team){sole=-2;break;}
                sole=u.team;
            }
            if(sole>=0){
                if(x.owner==sole){x.claim=-1;x.progress=0;}
                else{
                    if(x.claim!=sole){x.claim=sole;x.progress=0;}
                    if(++x.progress==12){
                        x.owner=x.owner<0?sole:-1;x.claim=-1;x.progress=0;
                        events.emplace_back("site"+std::to_string(i),x.owner);
                    }
                }
            }
            if(x.owner>=0)++held[x.owner];
        }
        int most=*std::max_element(held,held+n);
        for(int t=0;t<n;t++)if(hp(t)){
            int delta=held[t]*(round>=800?4:2);activity[t][15]=delta;
            teams[t].income+=delta;teams[t].money+=delta;
            int damage=(round>=800?wrathLate:round>=600?wrathEarly:0)*(most-held[t]);
            activity[t][2]=std::min(hp(t),damage);
            buildings[t].hp-=activity[t][2];
            if(!hp(t))cause[t]=baseDamage[t]?3:2;
        }
        if(round==600||round==800)events.emplace_back("wrath",-1);
        cleanup();
    }
    int assets(int t)const{
        auto& s=teams[t];int v=s.money+(s.age>=2?280:0)+(s.age==3?520:0);
        for(int j=0;j<3;j++)if(s.has(j))v+=fee[j];
        for(auto& b:buildings)if(b.team==t){
            v+=prices[b.kind];
            if(queues.count(b.id))for(auto& job:queues.at(b.id))v+=prices[job.kind];
        }
        for(auto& u:units)if(u.team==t)v+=prices[u.kind];
        return v;
    }
    void header(const std::string& type,uint64_t seed){
        replay<<"{\"type\":\"map\",\"format\":\"ep2.match.5\",\"terrain\":\""<<type<<"\",\"seed\":\""<<seed<<"\",\"bots\":[";
        for(int t=0;t<n;t++)replay<<(t?",\"":"\"")<<names[t]<<'"';
        replay<<"],\"tiles\":\""<<map.tiles<<"\",\"bases\":[";
        for(int t=0;t<n;t++)replay<<(t?",":"")<<map.base[t];
        replay<<"],\"anchors\":[["<<sites[0].pos<<','<<sites[0].second<<"],["<<sites[1].pos<<"],["<<sites[2].pos<<"]]}\n";
    }
    template<class Rows> void arrayRows(const Rows& rows){
        bool firstRow=true;replay<<'[';
        for(auto& row:rows){
            replay<<(firstRow?"[":",[");firstRow=false;
            for(size_t j=0;j<row.size();++j)replay<<(j?",":"")<<row[j];
            replay<<']';
        }
        replay<<']';
    }
    void frame(){
        replay<<"{\"type\":\"frame\",\"round\":"<<round<<",\"sides\":[";
        for(int t=0;t<n;t++){
            auto& s=teams[t];
            auto size=std::count_if(units.begin(),units.end(),[t](auto& u){return u.team==t;});
            replay<<(t?",[":"[")<<hp(t)<<','<<s.money<<','<<s.age<<','<<size<<','<<s.mask<<','<<s.research<<','<<s.left
                  <<','<<s.upgrade<<','<<s.out<<','<<s.income<<','<<pop(t,false)<<','<<cap(t)<<']';
        }
        replay<<"],\"activity\":[";
        for(int t=0;t<n;t++){
            activity[t][5]=int(teams[t].failed.size());
            activity[t][12]=int(hp(t)&&completed(t,Academy)&&teams[t].research<0&&teams[t].mask!=7);
            activity[t][13]=baseDamage[t];
            replay<<(t?",[":"[");
            for(size_t j=0;j<activity[t].size();++j)replay<<(j?",":"")<<activity[t][j];
            replay<<']';
        }
        replay<<"],\"buildings\":[";bool first=true;
        for(auto& b:buildings)if(b.kind!=Base){
            replay<<(first?"[":",[")<<b.team<<','<<b.kind<<','<<b.pos<<','<<b.hp<<','<<b.left<<','<<b.id<<','<<b.ore<<','<<queues[b.id].size()<<']';first=false;
        }
        replay<<"],\"ores\":[";
        for(size_t i=0;i<ores.size();i++)replay<<(i?",[":"[")<<ores[i].pos<<','<<ores[i].left<<','<<ores[i].owner<<']';
        replay<<"],\"sites\":[";
        for(int i=0;i<3;i++)replay<<(i?",[":"[")<<sites[i].owner<<','<<sites[i].progress<<','<<sites[i].claim<<']';
        replay<<"],\"units\":[";first=true;
        for(auto& u:units){
            replay<<(first?"[":",[")<<u.id<<','<<u.team<<','<<u.kind<<','<<u.pos<<','<<u.hp<<']';first=false;
        }
        replay<<"],\"shots\":";arrayRows(shots);
        replay<<",\"paths\":";arrayRows(paths);
        replay<<",\"issues\":[";
        for(int t=0;t<n;t++){
            replay<<(t?",[":"[");bool comma=false;
            for(const auto& issue:teams[t].issues){
                replay<<(comma?",[":"[")<<issue.index<<','<<static_cast<int>(issue.reason)<<']';
                comma=true;
            }
            replay<<']';
        }
        replay<<"],\"events\":[";first=true;
        for(auto& [event,t]:events){replay<<(first?"[\"":",[\"")<<event<<"\","<<t<<']';first=false;}
        replay<<"]}\n";
    }
    void finish(){
        int winner=-1;const char* why="base";
        std::vector<int> live;int top=0;
        for(int t=0;t<n;t++)if(hp(t)){live.push_back(t);top=std::max(top,hp(t));}
        if(live.size()>1){
            why="hp";
            std::erase_if(live,[&](int t){return top-hp(t)>=250;});
            if(live.size()>1){
                why="assets";int best=0;
                for(int t:live)best=std::max(best,assets(t));
                std::erase_if(live,[&](int t){return assets(t)*100<best*95;});
            }
        }
        if(live.size()==1)winner=live[0];
        replay<<"{\"type\":\"end\",\"round\":"<<round<<",\"winner\":"<<winner<<",\"reason\":\""<<why<<"\",\"assets\":[";
        for(int t=0;t<n;t++)replay<<(t?",":"")<<assets(t);
        replay<<"],\"leaders\":[";
        for(size_t i=0;i<live.size();i++)replay<<(i?",":"")<<live[i];
        replay<<"],\"elimination\":[";
        for(int t=0;t<n;t++)replay<<(t?",":"")<<cause[t];
        replay<<"],\"received\":";arrayRows(received);
        replay<<"}\n";replay.flush();
        if(!replay)throw std::runtime_error("replay write failed");
    }
    void run(){
        while(round<1000&&living()>1){
            ++round;events.clear();shots.clear();paths.clear();baseDamage={};activity={};
            std::vector<Commands> actions(n);
            for(int t=0;t<n;t++)if(!teams[t].out){
                auto obs=observe(t);wire::Buffer tx;tx.obs(obs);tx.send();
                wire::Buffer rx;if(!rx.receive())throw std::runtime_error("controller disconnected");
                int seq=0;rx.commands(seq,actions[t]);
                if(seq!=round||rx.at!=rx.data.size())throw std::runtime_error("invalid controller frame");
                if(actions[t].note=="\x01" "FORFEIT"){buildings[t].hp=0;cause[t]=4;actions[t].orders.clear();}
            }
            cleanup();plan(actions);
            for(auto& u:units)if(intents[u.id].first>=0)++activity[u.team][3];
            visionUpdate();combat(false);
            if(living()>1){
                move(0);move(1);
                for(auto& u:units){
                    auto& m=intents.at(u.id);
                    if(m.moved){
                        ++activity[u.team][4];
                        if(m.moved==2)paths.push_back({u.id,m.first,m.second});
                    }
                    if(m.first>=0&&(m.moved==0||(m.second>=0&&m.moved<2))){
                        teams[u.team].warn(m.orderIndex,Problem::Stopped);
                        ++activity[u.team][11];
                    }
                }
                visionUpdate();combat(true);recovery();
                for(int t=0;t<n;t++)if(hp(t))economy(t);
                control();
            }
            visionUpdate();frame();
        }
        finish();
    }
};
} // namespace referee
