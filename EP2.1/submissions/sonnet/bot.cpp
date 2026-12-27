#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace arena;

namespace {

constexpr int N=2500;
constexpr short FAR_=30000;
using Dist=std::array<short,N>;
using Grid=std::array<char,N>;

struct Foe{int id,team,pos,kind,hp,seen,stationary;int mask=0,rng=1,reach=2;};
struct FoeB{int id,team,pos,kind,hp,seen,left;};

struct Memo{
    std::map<int,Foe> units;
    std::map<int,FoeB> builds;
    std::map<int,int> sentinel;   // unit id -> site index
    std::map<int,int> engaged;    // unit id -> last round engaging
    bool attacking=false;
    int scoutsMade=0;
    int attackTeam=-1;
    std::vector<std::pair<int,int>> lastBuilds; // order index, cell
    std::map<int,int> badSite;                  // cell -> round rejected
    int ageSeen[8]={1,1,1,1,1,1,1,1};
    int powder[8]={0,0,0,0,0,0,0,0};
    int vet[8]={0,0,0,0,0,0,0,0};
} M;

inline bool isLandT(char t){return t=='.'||t=='^';}
inline bool rough(char t){return t=='~'||t=='T';}
inline bool isShooter(int k){return k==Archer||k==Rider||k==Gunner;}
inline bool isSiege(int k){return k==Ballista||k==Trebuchet;}
inline bool isMelee(int k){return k==Spear||k==Shield||k==Scout||k==Sapper||k==Knight;}
inline bool isFighter(int k){return k<=Trebuchet&&k!=Medic;}
inline bool isTowerK(int k){return k==Tower||k==Castle||k==Cannon;}

void bfs(const Grid& block,const std::vector<int>& src,Dist& d){
    d.fill(FAR_);
    static int q[N+10];
    int h=0,t=0;
    for(int s:src) if(valid(s)&&d[s]!=0){d[s]=0;q[t++]=s;}
    while(h<t){
        int p=q[h++];
        for(int n:neighbors(p)){
            if(d[n]!=FAR_||block[n])continue;
            d[n]=short(d[p]+1);
            q[t++]=n;
        }
    }
}

// call f(cell) for every cell within r of p
template<class F> void disk(int p,int r,F f){
    int y0=p/50,x0=p%50;
    for(int y=std::max(0,y0-r);y<=std::min(49,y0+r);y++)
        for(int x=std::max(0,x0-r-1);x<=std::min(49,x0+r+1);x++){
            int q=y*50+x;
            if(distance(p,q)<=r)f(q);
        }
}

double unitPower(int kind,int hp,int mask){
    static const double dps[]={14,11,12,5,9,8,34,20,13,30,20};
    static const double rf[]={1.0,1.1,1.35,0.7,1.0,0.8,1.15,1.2,1.45,1.55,1.1};
    if(kind<0||kind>Trebuchet)return 0;
    double d=dps[kind];
    if((mask&(1<<Veterans))&&kind<=Rider)d*=1.25;
    return std::sqrt(double(std::max(0,hp))*d)*rf[kind];
}

double staticPower(int kind,int hp,int age){
    if(kind==Tower)return std::sqrt(hp*20.0)*1.1;
    if(kind==Castle)return std::sqrt(hp*56.0)*0.9;
    if(kind==Cannon)return std::sqrt(hp*37.0)*1.1;
    if(kind==Base&&age>=2)return 90;
    return 0;
}

double targetValue(int k){
    static const double v[]={1.0,0.75,1.3,0.5,1.7,1.0,1.6,1.9,1.3,1.9,2.3};
    return k<=Trebuchet?v[k]:0.3;
}

struct Turn{
    const Obs& o; Commands& c;
    int me=0,money=0,base=0,round=0;
    std::vector<Unit> mine,foes;
    std::vector<Building> myB,foeB;
    std::vector<int> enemyTeams;
    Grid terr{},block{},occ{},seen{},oreAdj{};
    Dist home{},foeDist{};
    std::map<int,Dist> cache;
    std::vector<int> planK,planP;
    std::vector<Foe> threats;
    int enemyBase=-1,centroid=0;
    double myArmy=0,foeArmy=0,homeThreat=0;
    bool wrathBehind=false,wrathAhead=false;

    Turn(const Obs& ob,Commands& cm):o(ob),c(cm){}

    void prepare(){
        me=o.me;money=o.money;round=o.round;
        base=o.bases[me];
        for(int p=0;p<N;p++)terr[p]=!walkableTerrain(o.tiles[p]);
        for(int p:o.visible)if(valid(p))seen[p]=1;
        const int teams=int(std::min(o.alive.size(),o.bases.size()));
        for(auto& u:o.units){
            if(u.team==me)mine.push_back(u);
            else if(u.team>=0&&u.team<teams&&valid(u.pos))foes.push_back(u);
        }
        for(auto& b:o.buildings){
            if(b.team==me)myB.push_back(b);
            else if(b.team>=0&&b.team<teams&&valid(b.pos))foeB.push_back(b);
        }
        for(size_t i=0;i<o.bases.size();i++)if(int(i)!=me&&i<o.alive.size()&&o.alive[i])enemyTeams.push_back(int(i));
        remember();
        block=terr;
        for(size_t i=0;i<o.bases.size()&&i<o.alive.size();i++)
            if(o.alive[i]){block[o.bases[i]]=1;for(int n:neighbors(o.bases[i]))block[n]=1;}
        for(auto& b:myB){
            if(b.kind==Wall&&b.left==0)continue;
            block[b.pos]=1;
            if(radius(b.kind))for(int n:neighbors(b.pos))block[n]=1;
        }
        for(auto& kv:M.builds){
            auto& b=kv.second;
            block[b.pos]=1;
            if(radius(b.kind))for(int n:neighbors(b.pos))block[n]=1;
        }
        for(auto& u:mine)occ[u.pos]=1;
        for(auto& u:foes)occ[u.pos]=2;
        std::vector<int> src{base};
        for(int n:neighbors(base))src.push_back(n);
        bfs(terr,src,home);
        int best=INT_MAX;
        for(int t:enemyTeams){
            int d=distance(base,o.bases[t]);
            if(d<best){best=d;enemyBase=o.bases[t];}
        }
        std::vector<int> es;
        for(int t:enemyTeams){es.push_back(o.bases[t]);for(int n:neighbors(o.bases[t]))es.push_back(n);}
        bfs(terr,es,foeDist);
        for(auto& m:o.ores)for(int n:neighbors(m.pos))oreAdj[n]=1;
    }

    void remember(){
        for(auto& u:foes){
            M.units[u.id]={u.id,u.team,u.pos,u.kind,u.hp,round,u.stationary};
            if(u.team>=0&&u.team<8){
                if(u.kind<=Rider&&u.hp>health[u.kind])M.vet[u.team]=1;
                if(u.kind==Knight||u.kind==Rider||u.kind==Ballista)M.ageSeen[u.team]=std::max(M.ageSeen[u.team],2);
                if(u.kind==Gunner||u.kind==Trebuchet){M.ageSeen[u.team]=3;if(u.kind==Gunner)M.powder[u.team]=1;}
            }
        }
        for(auto& b:foeB){
            M.builds[b.id]={b.id,b.team,b.pos,b.kind,b.hp,round,b.left};
            if(b.team>=0&&b.team<8){
                if(b.kind==Castle||b.kind==Wall)M.ageSeen[b.team]=std::max(M.ageSeen[b.team],2);
                if(b.kind==Academy||b.kind==Cannon)M.ageSeen[b.team]=3;
                if(b.kind==Base&&b.hp>2400)M.ageSeen[b.team]=3;
                else if(b.kind==Base&&b.hp>1800)M.ageSeen[b.team]=std::max(M.ageSeen[b.team],2);
            }
        }
        for(auto it=M.units.begin();it!=M.units.end();){
            auto& f=it->second;
            bool drop=round-f.seen>90||!o.alive[f.team]||(round-f.seen>2&&seen[f.pos]);
            if(drop)it=M.units.erase(it);else ++it;
        }
        for(auto it=M.builds.begin();it!=M.builds.end();){
            auto& f=it->second;
            bool drop=!o.alive[f.team]||(f.seen<round&&seen[f.pos]);
            if(drop)it=M.builds.erase(it);else ++it;
        }
    }

    int countB(int kind,bool done=false){
        int n=0;for(auto& b:myB)if(b.kind==kind&&(!done||b.left==0))n++;return n;
    }
    int countU(int kind){
        int n=0;for(auto& u:mine)if(u.kind==kind)n++;
        for(auto& b:myB)if(b.training==kind)n+=std::max(1,b.queue);
        return n;
    }

    // ---------------- economy ----------------
    bool spotOk(int kind,int p,int ore=-1){
        if(money<prices[kind])return false;
        {auto it=M.badSite.find(p);if(it!=M.badSite.end()&&round-it->second<40)return false;}
        for(size_t i=0;i<planK.size();i++){
            int r=radius(kind),r2=radius(planK[i]);
            if(distance(p,planP[i])-r-r2<=int(r||r2))return false;
        }
        return o.can_build(kind,p,ore);
    }
    void doBuild(int kind,int p,int ore=-1){
        M.lastBuilds.push_back({int(c.orders.size()),p});
        c.build(kind,p,ore);money-=prices[kind];planK.push_back(kind);planP.push_back(p);
    }
    // remember sites the judge rejected (something hidden is there)
    void noteRejections(){
        for(auto& is:o.issues){
            if(is.reason!=Problem::BadSite&&is.reason!=Problem::Conflict&&is.reason!=Problem::DuplicateBuild)continue;
            for(auto& lb:M.lastBuilds)if(lb.first==is.index)M.badSite[lb.second]=round;
        }
        M.lastBuilds.clear();
    }
    template<class F> int findSpot(int kind,int center,int maxD,F score){
        int best=-1;double bs=1e18;
        if(money<prices[kind]||!o.unlocked(kind)||(o.elapsed_us()>4500&&round>1))return -1;
        auto visit=[&](int p){
            if(!isLandT(o.tiles[p])||home[p]>=FAR_)return;
            double s=score(p);
            if(radius(kind)){
                if(oreAdj[p])s+=4;
                for(int n:neighbors(p))if(oreAdj[n])s+=2;
            }else if(oreAdj[p])s+=6;
            if(s<bs&&spotOk(kind,p)){bs=s;best=p;}
        };
        disk(center,maxD,visit);
        // cramped terrain: look further out
        if(best<0&&radius(kind)&&o.elapsed_us()<3000)disk(center,maxD+9,visit);
        return best;
    }
    bool enemyNear(int p,int r){
        for(auto& kv:M.units){auto& f=kv.second;
            if(round-f.seen<=6&&f.kind!=Scout&&distance(f.pos,p)<=r)return true;}
        return false;
    }
    bool haveOre(int pos){
        for(auto& b:myB)if(b.kind==Collector&&b.ore==pos)return true;
        return false;
    }
    bool oreSafe(int best,int bf){
        if(bf>=best*0.9)return true;
        return myArmy>foeArmy*1.6+100&&bf>=best*0.6;
    }
    void collectors(int maxNew){
        std::vector<std::pair<double,int>> cand;
        for(auto& m:o.ores){
            if(m.left==0||m.owner>=0||haveOre(m.pos))continue;
            int best=FAR_,bf=FAR_;
            for(int n:neighbors(m.pos))if(isLandT(o.tiles[n])&&home[n]<best){best=home[n];bf=foeDist[n];}
            if(best>=FAR_||best>34)continue;
            if(!oreSafe(best,bf))continue;
            if(enemyNear(m.pos,7))continue;
            bool rich=o.tiles[m.pos]=='*';
            cand.push_back({best-(rich?4:0),m.pos});
        }
        std::sort(cand.begin(),cand.end());
        for(auto& cd:cand){
            if(maxNew<=0||money<prices[Collector])break;
            int m=cd.second,sp=-1,bd=INT_MAX;
            for(int n:neighbors(m)){
                if(!isLandT(o.tiles[n])||home[n]>=FAR_)continue;
                int s=home[n]*3+foeDist[n]/10+(o.tiles[n]=='^'?2:0);
                if(s<bd&&spotOk(Collector,n,m)){bd=s;sp=n;}
            }
            if(sp>=0){doBuild(Collector,sp,m);maxNew--;}
        }
    }
    // build an extender toward the best ore that is out of building range
    void extend(){
        if(money<prices[Beacon]+prices[Collector]/2)return;
        if(o.elapsed_us()>4000&&round>1)return;
        for(auto& b:myB)if(b.left>0&&b.kind!=Collector&&b.kind!=Wall&&b.kind!=Tower)return;
        double bs=1e18;int target=-1;
        for(auto& m:o.ores){
            if(m.left==0||m.owner>=0||haveOre(m.pos))continue;
            int best=FAR_,bf=FAR_,sp=-1;
            for(int n:neighbors(m.pos))if(isLandT(o.tiles[n])&&home[n]<best){best=home[n];bf=foeDist[n];sp=n;}
            if(sp<0||best>32||bf<best*(o.tiles[m.pos]=='*'?0.92:1.05)||enemyNear(m.pos,9))continue;
            int near=INT_MAX;
            for(auto& b:myB)if(extends(b.kind))near=std::min(near,distance(b.pos,sp)-radius(b.kind));
            if(near<=5)continue;
            double s=best-(o.tiles[m.pos]=='*'?5:0)+near;
            if(s<bs){bs=s;target=sp;}
        }
        if(target<0)return;
        int cur=INT_MAX;
        for(auto& b:myB)if(extends(b.kind))cur=std::min(cur,distance(b.pos,target));
        int p=-1;double ps=1e18;
        for(auto& b:myB){
            if(b.left>0||!extends(b.kind)||distance(b.pos,target)>cur+6)continue;
            disk(b.pos,7,[&](int q){
                if(!isLandT(o.tiles[q])||oreAdj[q])return;
                int d=distance(q,target);
                if(d>cur-3)return;
                double s=d+home[q]*0.1;
                if(s<ps&&spotOk(Beacon,q)){ps=s;p=q;}
            });
        }
        if(p>=0)doBuild(Beacon,p);
    }

    double needArmy(){
        double n=std::max(0.0,std::min(420.0,(round-25)*1.4));
        return std::max(n,foeArmy*1.15+(round>40?40:0));
    }

    int chooseUnit(bool affordOnly){
        double f[11]={0},tot=0;
        for(auto& kv:M.units){
            auto& u=kv.second;
            if(u.kind<=Trebuchet){double w=unitPower(u.kind,u.hp,0);f[u.kind]+=w;tot+=w;}
        }
        auto fr=[&](int k){return tot>0?f[k]/tot:0.0;};
        double inf=fr(Spear)+fr(Sapper),sh=fr(Shield);
        double w[11]={0};
        w[Spear]=0.15+1.3*(fr(Knight)+fr(Rider))+0.4*fr(Scout);
        w[Shield]=0.15+0.9*(fr(Archer)+fr(Rider));
        w[Archer]=0.3+0.9*inf+0.3*sh;
        if(tot==0){w[Spear]=0.3;w[Archer]=0.4;w[Shield]=0.2;}
        if(o.age>=2){
            w[Knight]=std::max(0.12,0.55+0.6*(fr(Archer)+fr(Rider)+fr(Medic)+sh+fr(Gunner)+fr(Ballista)+fr(Trebuchet))-0.9*fr(Spear));
            w[Rider]=std::max(0.0,0.1+0.6*(inf+sh*0.3)-fr(Archer)*0.6-fr(Knight)*0.4);
        }
        if(o.unlocked(Gunner)){w[Gunner]=0.3+0.7*(inf+sh)+0.2*fr(Knight);w[Archer]*=0.5;}
        int n=0,have[11]={0};
        for(int k=0;k<=Trebuchet;k++){have[k]=countU(k);if(isFighter(k)&&k!=Scout)n+=have[k];}
        if(n>=7)w[Medic]=0.14;
        bool enemyForts=false;
        for(auto& kv:M.builds){int k=kv.second.kind;if(k==Castle||k==Tower||k==Cannon||k==Wall)enemyForts=true;}
        if(n>=10&&o.unlocked(Trebuchet)&&(M.attacking||enemyForts||round>450))w[Trebuchet]=0.12;
        else if(n>=10&&o.unlocked(Ballista)&&(enemyForts||foeArmy>500))w[Ballista]=0.1;
        if(n>=10&&M.attacking)w[Sapper]=o.unlocked(Trebuchet)?0.06:0.12;
        // when population is the bottleneck, prefer expensive units
        if(o.pop>o.cap*3/4&&money>400){
            w[Spear]*=0.5;w[Shield]*=0.6;w[Archer]*=0.6;w[Knight]*=1.3;w[Gunner]*=1.3;
        }
        double sum=0;for(int k=0;k<=Trebuchet;k++){if(!o.unlocked(k))w[k]=0;sum+=w[k];}
        if(sum<=0)return Spear;
        int best=-1;double bd=-1e9;
        for(int k=0;k<=Trebuchet;k++){
            if(w[k]<=0)continue;
            if(affordOnly&&money<prices[k])continue;
            double def=w[k]/sum*(n+1)-have[k];
            if(def>bd){bd=def;best=k;}
        }
        return best;
    }

    void train(bool urgent,int reserve){
        int pop=o.pop;
        std::vector<const Building*> prod;
        for(auto& b:myB)if((b.kind==Barracks||b.kind==Castle)&&b.left==0)prod.push_back(&b);
        std::sort(prod.begin(),prod.end(),[](const Building* a,const Building* b){
            if((a->kind==Castle)!=(b->kind==Castle))return a->kind==Castle;return a->queue<b->queue;});
        for(auto* b:prod){
            int limit=money>reserve+260?2:1;
            if(b->queue>=limit)continue;
            int k=chooseUnit(false);
            if(k<0)return;
            if(money<prices[k]){
                if(!urgent)continue;
                k=chooseUnit(true);
                if(k<0||money<prices[k])continue;
            }
            if(!urgent&&money-prices[k]<reserve)continue;
            if(pop+weight(k)>o.cap)continue;
            c.train(b->id,k);money-=prices[k];pop+=weight(k);
        }
    }

    void economy(){
        int col=countB(Collector),bar=countB(Barracks),cas=countB(Castle),aca=countB(Academy);
        bool casDone=countB(Castle,true)>0;
        double need=needArmy();
        bool weakArmy=myArmy<need;
        bool danger=homeThreat>0;

        // enemy troops on our half of the map (early warning)
        double incoming=homeThreat;
        for(auto& kv:M.units){auto& f=kv.second;
            if(isFighter(f.kind)&&f.kind!=Scout&&round-f.seen<=8&&home[f.pos]<=26&&home[f.pos]<foeDist[f.pos]){
                bool counted=false;for(auto& t:threats)if(t.id==f.id)counted=true;
                if(!counted)incoming+=unitPower(f.kind,f.hp,0);
            }
        }
        // emergency tower
        bool rush=round<220&&incoming>myArmy*0.7&&incoming>90&&countB(Tower)+cas<2;
        if(((danger&&homeThreat>myArmy*0.6&&countB(Tower)+cas<3)||rush)&&money>=prices[Tower]){
            int tp=threats.empty()?enemyBase:threats[0].pos;
            int p=findSpot(Tower,base,6,[&](int q){
                return std::abs(distance(q,base)-3)*3+distance(q,tp)+(o.tiles[q]=='^'?-3:0);});
            if(p>=0)doBuild(Tower,p);
        }
        if(rush&&incoming>myArmy)train(true,0);
        if(danger&&homeThreat>myArmy*0.8)train(true,0);
        if(bar+cas==0&&col<2)collectors(2-col);
        if(bar==0&&money>=prices[Barracks]){
            int p=findSpot(Barracks,base,8,[&](int q){
                return std::abs(distance(q,base)-4)*3+foeDist[q]*0.3;});
            if(p>=0){doBuild(Barracks,p);bar++;}
        }
        if(!danger||homeThreat<myArmy*0.4||round<15)collectors(round<10?3:2);
        col=countB(Collector);
        bool saving=o.upgrade==0&&((o.age==1&&col>=4)||(o.age==2&&casDone));
        // exhausted mines no longer count toward the expansion limit
        int spent=0;
        for(auto& b:myB)if(b.kind==Collector)for(auto& m:o.ores)if(m.pos==b.ore&&m.left==0)spent++;
        if(homeThreat<=myArmy*0.25&&col-spent<12&&round<850&&(!saving||col<4))extend();

        int reserve=0;
        if(o.age==1&&o.upgrade==0&&(col>=3||(col>=2&&round>38)||round>75)){
            if(money>=280&&(!weakArmy||homeThreat<=myArmy*0.4)){c.upgrade();money-=280;}
            else reserve=280;
        }
        if(o.age==2&&cas==0){
            if(money>=prices[Castle]){
                int p=findSpot(Castle,base,9,[&](int q){
                    double s=std::abs(distance(q,base)-5)*3+foeDist[q]*0.6+(o.tiles[q]=='^'?-3:0);
                    for(auto& st:o.sites)if(distance(q,st.pos)<=6)s-=6;
                    return s;});
                if(p>=0){doBuild(Castle,p);cas++;}
            }else reserve=prices[Castle];
        }
        if(o.age==2&&casDone&&o.upgrade==0){
            if(money>=520&&!(homeThreat>myArmy*0.4&&weakArmy)){c.upgrade();money-=520;}
            else reserve=520;
        }
        if(o.age==3&&aca==0){
            if(money>=prices[Academy]){
                int p=findSpot(Academy,base,10,[&](int q){
                    return std::abs(distance(q,base)-4)*2-foeDist[q]*0.5;});
                if(p>=0){doBuild(Academy,p);aca++;}
            }else reserve=prices[Academy];
        }
        if(o.age==3&&countB(Academy,true)>0&&o.research<0){
            int t=-1;
            bool army=int(mine.size())>=24||homeThreat>0;
            if(army&&!(o.mask&2))t=Veterans;
            else if(!(o.mask&1)&&col>=3)t=Mining;
            else if(!(o.mask&2))t=Veterans;
            else if(!(o.mask&4))t=Powder;
            if(t>=0){
                if(money>=tech_price(t)){c.research(t);money-=tech_price(t);}
                else reserve=tech_price(t);
            }
        }
        // production buildings: keep capacity ahead of population
        int maxCap=o.age==1?45:o.age==2?75:110;
        int wantBar=1;
        if(money>reserve+250)wantBar=2;
        if(money>reserve+600)wantBar=3;
        int building=0;for(auto& b:myB)if((b.kind==Barracks||b.kind==Castle)&&b.left>0)building++;
        bool needCap=o.cap<maxCap&&o.pop>=o.cap-5&&money>reserve+150&&building==0;
        if(bar>0&&(bar<wantBar||needCap)&&money>=prices[Barracks]){
            int p=findSpot(Barracks,base,14,[&](int q){
                return std::abs(distance(q,base)-6)*2+foeDist[q]*0.2;});
            if(p>=0)doBuild(Barracks,p);
        }
        if(o.age>=2&&cas>=1&&cas<3&&casDone&&money>reserve+500&&o.pop>=o.cap-12&&building==0){
            int p=findSpot(Castle,base,14,[&](int q){
                return std::abs(distance(q,base)-8)+foeDist[q]*0.6;});
            if(p>=0)doBuild(Castle,p);
        }
        // fortify shrines that our building range already covers
        if(round>220&&!danger&&countB(Tower)<5&&money>reserve+260){
            for(auto& s:o.sites){
                int sp=sitePos(s);
                if(home[sp]>foeDist[sp]*1.15&&s.owner!=me)continue;
                bool covered=false;
                for(auto& b:myB)if(isTowerK(b.kind)&&distance(b.pos,sp)<=5)covered=true;
                if(covered||enemyNear(sp,6))continue;
                int p=findSpot(Tower,sp,4,[&](int q){
                    return std::abs(distance(q,sp)-3)*2+foeDist[q]*0.05+(o.tiles[q]=='^'?-3:0);});
                if(p>=0){doBuild(Tower,p);break;}
            }
        }
        // extra static defence when rich
        if(round>150&&countB(Tower)<2&&money>reserve+350){
            int p=findSpot(Tower,base,7,[&](int q){
                return std::abs(distance(q,base)-4)*3+foeDist[q]*0.6+(o.tiles[q]=='^'?-3:0);});
            if(p>=0)doBuild(Tower,p);
        }
        if(o.unlocked(Cannon)&&countB(Cannon)<4&&money>reserve+(o.pop>=o.cap-3&&o.cap>=90?400:700)){
            int p=findSpot(Cannon,base,9,[&](int q){
                return std::abs(distance(q,base)-6)*3+foeDist[q]*0.6+(o.tiles[q]=='^'?-4:0);});
            if(p>=0)doBuild(Cannon,p);
        }
        // only a real emergency may spend money that is being saved for an upgrade or research
        double baseline=std::max(0.0,std::min(420.0,(round-25)*1.4));
        bool urgent=homeThreat>myArmy*0.4||(myArmy<baseline*0.7&&o.pop<(o.age==1?14:o.age==2?22:30))||(myArmy<foeArmy*0.45&&o.pop<(o.age==1?10:20));
        // early scout for shrines
        if(M.scoutsMade<1&&round<150){
            for(auto& b:myB)if((b.kind==Barracks||b.kind==Castle)&&b.left==0&&b.queue==0&&money>=prices[Scout]&&o.pop<o.cap){
                c.train(b.id,Scout);money-=prices[Scout];M.scoutsMade++;break;}
        }
        if(M.scoutsMade>=1||round>=150||danger)train(urgent,reserve);
    }

    // ---------------- assessment ----------------
    void assess(){
        for(auto& u:mine)if(isFighter(u.kind))myArmy+=unitPower(u.kind,u.hp,o.mask)*(u.kind==Scout?0.4:1.0);
        std::map<int,double> byTeam;
        for(auto& kv:M.units){
            auto& f=kv.second;
            if(!isFighter(f.kind))continue;
            // stale sightings count for less: they may well be dead by now
            double w=(round-f.seen<=15)?1.0:(round-f.seen<=45)?0.6:0.35;
            double pw=unitPower(f.kind,f.hp,0)*w*(f.kind==Scout?0.3:1.0);
            byTeam[f.team]+=pw;
            if(round-f.seen>5)continue;
            bool near=distance(f.pos,base)<=13;
            for(auto& b:myB)if(distance(b.pos,f.pos)<=7){near=true;break;}
            if(near){homeThreat+=pw;threats.push_back(f);}
        }
        // opponents also fight each other: the strongest one matters most
        double sum=0,mx=0;
        for(auto& kv:byTeam){sum+=kv.second;mx=std::max(mx,kv.second);}
        foeArmy=mx+0.25*(sum-mx);
        std::sort(threats.begin(),threats.end(),[&](const Foe& a,const Foe& b){return distance(a.pos,base)<distance(b.pos,base);});
    }

    // ---------------- combat helpers ----------------
    int rangeOf(int kind,int mask){
        int r=ranges[kind];
        if((mask&(1<<Powder))&&(kind==Archer||kind==Rider||kind==Gunner||kind==Tower||kind==Castle))r++;
        return r;
    }
    int foeMask(int team){
        if(team<0||team>=8)return 0;
        return (M.powder[team]?(1<<Powder):0)|(M.vet[team]?(1<<Veterans):0);
    }
    double dmg(int ak,int apos,int amask,int tk,int tpos){
        int pw=combatPower(ak,amask);
        if(tk<=Trebuchet){
            pw=counterDamage(ak,tk,pw);
        }else{
            if(ak==Archer||ak==Rider)pw/=2;
            else if(ak==Gunner)pw=pw*3/4;
            else if(ak==Sapper)pw=54;
            else if(ak==Ballista)pw=84;
            else if(ak==Trebuchet)pw=210;
        }
        if(o.tiles[apos]=='^'&&o.tiles[tpos]!='^')pw=pw*5/4;
        bool nr=ak==Archer||ak==Rider||ak==Gunner||ak==Tower||ak==Castle||ak==Base;
        if(nr&&tk<=Trebuchet){
            if(o.tiles[tpos]=='T')pw=pw*4/5;
            if(tk==Shield)pw/=2;
        }
        return pw;
    }

    struct Node{int kind,pos,hp,id;bool mine,stat;};
    std::map<int,double> battle; // my unit id -> strength ratio of the fight it is in
    std::map<int,double> battleFoe; // enemy strength in that fight
    double totalPow=0;
    void computeBattles(){
        std::vector<Node> nd;
        for(auto& u:mine)nd.push_back({u.kind,u.pos,u.hp,u.id,true,false});
        for(auto& b:myB)if(b.left==0&&(isTowerK(b.kind)||(b.kind==Base&&o.age>=2)))nd.push_back({b.kind,b.pos,b.hp,b.id,true,true});
        for(auto& kv:M.units){auto& f=kv.second;
            if(round-f.seen<=3)nd.push_back({f.kind,f.pos,f.hp,f.id,false,false});}
        for(auto& kv:M.builds){auto& b=kv.second;
            if(b.left==0&&isTowerK(b.kind))nd.push_back({b.kind,b.pos,b.hp,b.id,false,true});}
        int n=int(nd.size());
        std::vector<int> par(n);
        for(int i=0;i<n;i++)par[i]=i;
        auto find=[&](int x){while(par[x]!=x){par[x]=par[par[x]];x=par[x];}return x;};
        for(int i=0;i<n;i++)for(int j=i+1;j<n;j++){
            if(nd[i].mine!=nd[j].mine){
                int reach=8;
                if(nd[i].stat)reach=rangeOf(nd[i].kind,o.mask)+2;
                if(nd[j].stat)reach=std::min(reach,rangeOf(nd[j].kind,o.mask)+2);
                if(distance(nd[i].pos,nd[j].pos)<=reach)par[find(i)]=find(j);
            }else if(!nd[i].stat&&!nd[j].stat&&distance(nd[i].pos,nd[j].pos)<=3)par[find(i)]=find(j);
        }
        std::map<int,std::pair<std::vector<int>,std::vector<int>>> cl;
        for(int i=0;i<n;i++){auto& p=cl[find(i)];(nd[i].mine?p.first:p.second).push_back(i);}
        for(auto& kv:cl){
            auto& A=kv.second.first;auto& B=kv.second.second;
            if(A.empty()||B.empty())continue;
            auto side=[&](const std::vector<int>& S,const std::vector<int>& T,double& D,double& H){
                for(int i:S){
                    const Node& a=nd[i];
                    int md=99;double sum=0;int cnt=0;
                    for(int j:T){
                        const Node& b=nd[j];
                        md=std::min(md,distance(a.pos,b.pos));
                        if(b.stat)continue;
                        sum+=dmg(a.kind,a.pos,a.mine?o.mask:0,b.kind,b.pos);cnt++;
                    }
                    double w=a.mine?(md<=4?1.0:md<=7?0.65:0.3):(md<=8?1.0:0.6);
                    if(a.stat)w=md<=rangeOf(a.kind,o.mask)+(a.mine?1:3)?1.0:0.0;
                    double d=cnt?sum/cnt:combatPower(a.kind,0);
                    if(a.kind==Gunner||a.kind==Trebuchet||a.kind==Cannon)d*=0.5;
                    if(a.kind==Castle)d*=2;
                    if(rangeOf(a.kind,0)>=3&&!a.stat)d*=1.2;
                    if(a.kind==Knight)d*=1.1;
                    double h=a.hp+(a.kind==Medic?90:0);
                    if(a.stat)h*=0.6;
                    D+=w*d;H+=w*h;
                }
            };
            double Dm=0,Hm=0,De=0,He=0;
            side(A,B,Dm,Hm);side(B,A,De,He);
            double R=(Dm*Hm+1)/(De*He+1);
            double fp=0;
            for(int j:B)fp+=nd[j].stat?staticPower(nd[j].kind,nd[j].hp,2):unitPower(nd[j].kind,nd[j].hp,0)*(nd[j].kind==Scout?0.4:1.0);
            for(int i:A)if(!nd[i].stat){battle[nd[i].id]=R;battleFoe[nd[i].id]=fp;}
        }
    }

    std::vector<const Foe*> live;      // enemy units seen very recently
    std::vector<const FoeB*> forts;    // enemy defensive buildings
    void gather(){
        for(auto& kv:M.units)if(round-kv.second.seen<=2){
            Foe& f=kv.second;
            f.mask=foeMask(f.team);
            f.rng=f.kind<=Trebuchet?rangeOf(f.kind,f.mask):1;
            f.reach=f.kind==Knight||f.kind==Scout?3:isSiege(f.kind)?f.rng:f.rng+1;
            live.push_back(&f);
        }
        for(auto& kv:M.builds)if(kv.second.left==0&&isTowerK(kv.second.kind))forts.push_back(&kv.second);
    }
    std::vector<const Foe*> foesAround(int p){
        std::vector<const Foe*> v;
        for(auto* f:live)if(isFighter(f->kind)&&distance(f->pos,p)<=(isSiege(f->kind)?11:8))v.push_back(f);
        // cap the work in huge battles
        if(v.size()>40){
            std::nth_element(v.begin(),v.begin()+40,v.end(),[&](const Foe* a,const Foe* b){return distance(a->pos,p)<distance(b->pos,p);});
            v.resize(40);
        }
        return v;
    }
    double threatAt(int q,int myKind,const std::vector<const Foe*>& nf){
        double s=0;
        for(auto* f:nf){
            int d=distance(f->pos,q);
            if(d>f->reach||(f->kind==Trebuchet&&d<3))continue;
            double x=dmg(f->kind,f->pos,f->mask,myKind,q);
            if(f->kind==Gunner||f->kind==Trebuchet)x*=0.5;
            s+=d<=f->rng?x:x*0.65;
        }
        for(auto* b:forts){
            int d=distance(b->pos,q);
            int r=rangeOf(b->kind,foeMask(b->team))+radius(b->kind);
            if(d<=r)s+=b->kind==Castle?56:b->kind==Cannon?37:20;
        }
        return s;
    }

    const Dist& field(int target){
        auto it=cache.find(target);
        if(it!=cache.end())return it->second;
        if(cache.size()>=24||(cache.size()>=4&&round>1&&o.elapsed_us()>4000)){
            auto best=cache.begin();int bd=INT_MAX;
            for(auto i=cache.begin();i!=cache.end();++i){int d=distance(i->first,target);if(d<bd){bd=d;best=i;}}
            if(best!=cache.end())return best->second;
        }
        Dist& d=cache[target];
        std::vector<int> src;
        if(!block[target])src.push_back(target);
        else{
            for(int r=1;r<=3&&src.empty();r++)
                disk(target,r,[&](int q){if(!block[q])src.push_back(q);});
        }
        bfs(block,src,d);
        return d;
    }

    // distance field that may go through enemy buildings, for when they wall off the target
    std::map<int,Dist> ghost;
    const Dist& nav(int target,int from){
        const Dist& d=field(target);
        if(d[from]<FAR_||M.builds.empty()||(ghost.size()>=4&&!ghost.count(target)))return d;
        auto it=ghost.find(target);
        if(it!=ghost.end())return it->second;
        Grid g=block;
        for(auto& kv:M.builds){auto& b=kv.second;
            g[b.pos]=terr[b.pos];
            if(radius(b.kind))for(int n:neighbors(b.pos))g[n]=terr[n];
        }
        Dist& r=ghost[target];
        std::vector<int> src;
        if(!g[target])src.push_back(target);
        else for(int n:neighbors(target))if(!g[n])src.push_back(n);
        bfs(g,src,r);
        return r;
    }

    // candidate destinations reachable this turn (first step, final)
    void reachable(const Unit& u,std::vector<std::pair<int,int>>& out){
        out.clear();
        out.push_back({-1,u.pos});
        for(int n:neighbors(u.pos)){
            if(block[n]||occ[n])continue;
            out.push_back({-1,n});
            if(fast(u.kind)&&!rough(o.tiles[n])){
                for(int m:neighbors(n)){
                    if(block[m]||occ[m]||m==u.pos||distance(m,u.pos)<2)continue;
                    out.push_back({n,m});
                }
            }
        }
    }
    void commit(const Unit& u,std::pair<int,int> mv){
        if(mv.second==u.pos){occ[u.pos]=1;return;}
        occ[u.pos]=0;occ[mv.second]=1;
        // also reserve the intermediate tile so a friendly one-step move cannot collide there
        if(mv.first>=0)occ[mv.first]=1;
        if(mv.first>=0)c.step(u.id,mv.first,mv.second);
        else c.step(u.id,mv.second);
    }
    int friendsNear(int q,int self){
        int n=0;
        for(auto& v:mine)if(v.id!=self&&isFighter(v.kind)&&distance(v.pos,q)<=2)n++;
        return n;
    }
    // move along a distance field, weighing threat and friendly support
    std::pair<int,int> pick(const Unit& u,const Dist& d,double thw,int stop,const std::vector<const Foe*>& nf,double sup=0){
        std::vector<std::pair<int,int>> cand;
        reachable(u,cand);
        std::pair<int,int> best{-1,u.pos};
        double bs=1e18;
        for(auto& mv:cand){
            int q=mv.second;
            double dq=d[q];
            if(dq<stop)dq=stop;
            double s=dq*10;
            if(thw>0&&!nf.empty())s+=threatAt(q,u.kind,nf)*thw;
            if(sup>0)s-=std::min(friendsNear(q,u.id),4)*sup;
            if(q==u.pos)s-=0.5;
            if(o.tiles[q]=='^')s-=0.8;
            if(mv.first>=0)s+=0.2;
            s+=((q*7+u.id*13)%11)*0.01;
            if(s<bs){bs=s;best=mv;}
        }
        return best;
    }

    // ---------------- military ----------------
    double powerOfFoesNear(int p,int r){
        double s=0;
        for(auto& kv:M.units){auto& f=kv.second;
            if(isFighter(f.kind)&&round-f.seen<=12&&distance(f.pos,p)<=r)s+=unitPower(f.kind,f.hp,0);}
        for(auto& kv:M.builds){auto& b=kv.second;
            if(b.left==0&&distance(b.pos,p)<=r)s+=staticPower(b.kind,b.hp,2);}
        return s;
    }
    double powerOfMineNear(int p,int r){
        double s=0;
        for(auto& u:mine)if(isFighter(u.kind)&&distance(u.pos,p)<=r)s+=unitPower(u.kind,u.hp,o.mask);
        for(auto& b:myB)if(b.left==0&&distance(b.pos,p)<=r)s+=staticPower(b.kind,b.hp,o.age);
        return s;
    }
    int sitePos(const Site& s){
        int a=s.pos,b=s.second;
        if(b>=0&&home[b]<home[a])a=b;
        return a;
    }

    struct Shooter{int id,pos,kind;std::vector<int> t;bool used=false;};
    struct Mobile{int id,dest,kind;};
    std::vector<Mobile> mobiles;          // knights/riders that attack after moving
    std::map<int,double> planned,hp;      // damage bookkeeping per enemy unit
    // mobile attacks resolve after the main volley, so assign them with what is left
    void mobileAttacks(){
        for(auto& mb:mobiles){
            const Unit* best=nullptr;double bs=-1;
            const int rg=rangeOf(mb.kind,o.mask);
            for(auto& f:foes){
                if(distance(mb.dest,f.pos)>rg)continue;
                double d=dmg(mb.kind,mb.dest,o.mask,f.kind,f.pos),rem=hp[f.id];
                double sc=rem<=0?0.001:targetValue(f.kind)*std::min(1.0,d/rem)*(d>=rem?2.0:1.0)+d*0.005;
                if(sc>bs){bs=sc;best=&f;}
            }
            if(best){c.attack(mb.id,best->id);hp[best->id]-=dmg(mb.kind,mb.dest,o.mask,best->kind,best->pos);}
        }
    }
    void focusFire(std::vector<Shooter>& sh){
        std::map<int,const Unit*> fm;
        for(auto& f:foes){hp[f.id]=f.hp;fm[f.id]=&f;}
        for(int iter=0;iter<60;iter++){
            if(o.elapsed_us()>6000&&round>1)break;
            std::map<int,double> pot;
            for(auto& s:sh)if(!s.used)for(int t:s.t)if(hp[t]>0)
                pot[t]+=dmg(s.kind,s.pos,o.mask,fm[t]->kind,fm[t]->pos);
            int bt=-1;double bs=0;
            for(auto& kv:pot){
                double h=hp[kv.first],v=targetValue(fm[kv.first]->kind);
                double sc=v*std::min(1.0,kv.second/h)*(kv.second>=h?2.0:1.0)/(0.6+h/150.0);
                if(sc>bs){bs=sc;bt=kv.first;}
            }
            if(bt<0)break;
            std::vector<std::pair<double,Shooter*>> a;
            for(auto& s:sh)if(!s.used&&std::find(s.t.begin(),s.t.end(),bt)!=s.t.end()){
                double d=dmg(s.kind,s.pos,o.mask,fm[bt]->kind,fm[bt]->pos);
                a.push_back({d*10-double(s.t.size()),&s});
            }
            std::sort(a.begin(),a.end(),[](auto& x,auto& y){return x.first>y.first;});
            for(auto& pr:a){
                if(hp[bt]<=0)break;
                Shooter* s=pr.second;s->used=true;
                hp[bt]-=dmg(s->kind,s->pos,o.mask,fm[bt]->kind,fm[bt]->pos);
                c.attack(s->id,bt);
            }
        }
        for(auto& s:sh)if(!s.used&&!s.t.empty()){
            int bt=s.t[0];double bs=-1;
            for(int t:s.t){double sc=targetValue(fm[t]->kind)*dmg(s.kind,s.pos,o.mask,fm[t]->kind,fm[t]->pos);
                if(sc>bs){bs=sc;bt=t;}}
            c.attack(s.id,bt);
        }
    }
    bool inRange(int kind,int from,int to,int extraR){
        int d=distance(from,to)-extraR;
        if(kind==Trebuchet&&distance(from,to)<4)return false;
        return d<=rangeOf(kind,o.mask);
    }
    int bestBuildingTarget(int kind,int from){
        int best=-1;double bv=0;
        for(auto& b:foeB){
            if(!inRange(kind,from,b.pos,radius(b.kind)))continue;
            double v=b.kind==Castle?10:b.kind==Cannon?9:b.kind==Tower?7:b.kind==Base?8:b.kind==Barracks?5:b.kind==Wall?1:4;
            if(b.hp<=combatPower(kind,o.mask)*2)v+=3;
            if(v>bv){bv=v;best=b.id;}
        }
        return best;
    }
    bool buildingInRange(int kind,int from){
        for(auto& b:foeB)if(inRange(kind,from,b.pos,radius(b.kind)))return true;
        for(size_t i=0;i<o.bases.size();i++)
            if(int(i)!=me&&i<o.alive.size()&&o.alive[i]&&inRange(kind,from,o.bases[i],1))return true;
        return false;
    }
    void shoot(Shooter& s,std::vector<Shooter>& shooters){
        occ[s.pos]=1;
        // siege always prefers buildings; others pick the important building when assaulting
        if(s.kind==Trebuchet||(s.t.empty()&&(isSiege(s.kind)||s.kind==Sapper||M.attacking))){
            int b=bestBuildingTarget(s.kind,s.pos);
            if(b>=0){c.attack(s.id,b);return;}
        }
        if(!s.t.empty())shooters.push_back(s);
    }

    struct Orders{int goal,stop;bool defender,sentinel;int lead;};

    void microUnit(const Unit& u,const Orders& od,int rally,std::vector<Shooter>& shooters){
        const int k=u.kind;
        const int g=od.goal,stop=od.stop;
        Shooter s{u.id,u.pos,k,{},false};
        std::vector<const Unit*> near;
        for(auto& f:foes){
            int d=distance(f.pos,u.pos);
            if(d<=9)near.push_back(&f);
            if(u.ready==0&&inRange(k,u.pos,f.pos,0))s.t.push_back(f.id);
        }
        const std::vector<const Foe*> nf=foesAround(u.pos);
        auto bit=battle.find(u.id);
        const double R=bit==battle.end()?-1.0:bit->second;
        occ[u.pos]=0;
        // siege engines lose their setup when they move: hold while something is in range, even mid-reload
        if(isSiege(k)){
            bool any=!s.t.empty()||bestBuildingTarget(k,u.pos)>=0;
            for(auto* f:near)if(inRange(k,u.pos,f->pos,0))any=true;
            int md=99;for(auto* f:near)if(isMelee(f->kind)&&f->kind!=Scout)md=std::min(md,distance(f->pos,u.pos));
            if(any&&md>1){shoot(s,shooters);return;}
        }
        if(R<0){
            if(!s.t.empty()){shoot(s,shooters);return;}
            const Dist& d=nav(g,u.pos);
            bool bir=buildingInRange(k,u.pos);
            if(bir&&(M.attacking||d[u.pos]<=3||isSiege(k)||distance(u.pos,g)<=4)){shoot(s,shooters);return;}
            if(stop>0&&d[u.pos]<=stop){occ[u.pos]=1;return;}
            // keep the army together on long marches
            if(od.lead>=0&&d[u.pos]<od.lead-4&&d[u.pos]>6){occ[u.pos]=1;return;}
            // when assaulting, walk through tower fire instead of hovering at its edge
            auto mv=pick(u,d,M.attacking&&!od.sentinel?0.08:0.3,stop,nf);
            commit(u,mv);
            return;
        }
        double thr=1.05;
        auto it=M.engaged.find(u.id);
        if(it!=M.engaged.end()&&round-it->second<=3)thr=0.8;
        if(wrathBehind&&round>=600)thr*=0.85;
        if(distance(u.pos,base)<=7)thr*=0.55;
        else if(od.defender)thr*=0.85;
        bool engage=R>=thr;

        int meleeD=99;
        for(auto* f:near)if(isMelee(f->kind)&&f->kind!=Scout)meleeD=std::min(meleeD,distance(f->pos,u.pos));

        if(!engage){
            if(!s.t.empty()){
                if(isShooter(k)&&(meleeD>2||(meleeD==2&&R>0.65&&!fast(k)))){shoot(s,shooters);return;}
                if(!fast(k)&&meleeD<=1){shoot(s,shooters);return;}
            }
            std::vector<std::pair<int,int>> cand;reachable(u,cand);
            const Dist& rd=field(home[u.pos]<=home[rally]+1?base:rally);
            std::pair<int,int> best{-1,u.pos};double bs=1e18,cur=0;
            for(auto& mv:cand){
                int q=mv.second;
                double sc=threatAt(q,k,nf)*3.0+std::min<int>(rd[q],60)*6.0-(o.tiles[q]=='^'?4:0);
                if(q==u.pos)cur=sc;
                if(sc<bs){bs=sc;best=mv;}
            }
            if(best.second==u.pos||(!s.t.empty()&&cur-bs<10)){shoot(s,shooters);return;}
            commit(u,best);
            if(u.ready==0&&(k==Rider&&best.first<0)){
                for(auto* f:near)if(inRange(k,best.second,f->pos,0)){c.attack(u.id,f->id);break;}
            }
            if(k==Knight&&!rough(o.tiles[best.second])){
                for(auto* f:near)if(distance(f->pos,best.second)<=1){c.attack(u.id,f->id);break;}
            }
            return;
        }
        M.engaged[u.id]=round;
        const int rng=rangeOf(k,o.mask);
        // pull a unit that is about to die out of reach when that actually saves it
        if((fast(k)||isShooter(k))&&u.hp*3<=veteranStat(k,health[k],o.mask)*2){
            double here=threatAt(u.pos,k,nf);
            if(here>=u.hp){
                bool kill=false;
                for(int t:s.t)for(auto* f:near)if(f->id==t&&targetValue(f->kind)>=1.6&&f->hp<=dmg(k,u.pos,o.mask,f->kind,f->pos))kill=true;
                if(!kill){
                    std::vector<std::pair<int,int>> cand;reachable(u,cand);
                    std::pair<int,int> best{-1,u.pos};double bs=here,bsc=1e18;
                    for(auto& mv:cand){
                        double th=threatAt(mv.second,k,nf),sc=th*10+distance(mv.second,base);
                        if(sc<bsc){bsc=sc;bs=th;best=mv;}
                    }
                    if(best.second!=u.pos&&bs<u.hp*0.6){
                        commit(u,best);
                        if(k==Rider&&best.first<0&&u.ready==0)
                            for(auto* f:near)if(inRange(k,best.second,f->pos,0)){c.attack(u.id,f->id);break;}
                        return;
                    }
                }
            }
        }
        // preferred target to approach
        const Unit* tgt=nullptr;double ts=1e18;
        for(auto* f:near){
            double sc=distance(f->pos,u.pos);
            if(counterDamage(k,f->kind,12)>12)sc-=2.5;
            if(f->kind==Medic||isSiege(f->kind))sc-=1.5;
            if(f->kind==Scout&&k!=Spear)sc+=3;
            if((k==Spear||k==Archer||k==Rider)&&f->kind==Shield)sc+=1.5;
            if(k==Knight&&f->kind==Spear)sc+=3;
            if(sc<ts){ts=sc;tgt=f;}
        }
        if(k==Knight){
            std::vector<std::pair<int,int>> cand;reachable(u,cand);
            std::pair<int,int> best{-1,u.pos};double bs=-1e18;int bt=-1;
            for(auto& mv:cand){
                int q=mv.second;
                bool moved=q!=u.pos;
                if(moved&&rough(o.tiles[q]))continue;
                double val=-1;int tid=-1;
                for(auto* f:near)if(distance(f->pos,q)<=1){
                    double d=dmg(k,q,o.mask,f->kind,f->pos),rem=f->hp-planned[f->id];
                    if(rem<=0)continue;
                    double v=targetValue(f->kind)*std::min(1.0,d/rem)*(d>=rem?2.0:1.0)+d*0.005;
                    if(v>val){val=v;tid=f->id;}
                }
                if(tid<0)continue;
                double sc=val*100-threatAt(q,k,nf)*0.3+(moved?0:8);
                if(sc>bs){bs=sc;best=mv;bt=tid;}
            }
            if(bt>=0){
                for(auto* f:near)if(f->id==bt)planned[bt]+=dmg(k,best.second,o.mask,f->kind,f->pos);
                if(best.second==u.pos){shoot(s,shooters);return;}
                commit(u,best);mobiles.push_back({u.id,best.second,k});return;
            }
        }
        if(isMelee(k)){
            if(!s.t.empty()){shoot(s,shooters);return;}
            if(k==Scout&&!od.defender){
                auto mv=pick(u,field(g),2.0,stop,nf);commit(u,mv);return;
            }
        }else if(k==Rider){
            std::vector<std::pair<int,int>> cand;reachable(u,cand);
            std::pair<int,int> best{-1,u.pos};double bs=-1e18;int bt=-1;
            for(auto& mv:cand){
                if(mv.first>=0)continue;
                int q=mv.second;
                int md=6;int tid=-1;double tv=-1;
                for(auto* f:near){
                    if(isMelee(f->kind))md=std::min(md,distance(f->pos,q));
                    if(inRange(k,q,f->pos,0)){
                        double v=dmg(k,q,o.mask,f->kind,f->pos)*targetValue(f->kind)/(f->hp+20.0);
                        if(v>tv){tv=v;tid=f->id;}
                    }
                }
                if(tid<0)continue;
                double sc=md*20+tv*30-threatAt(q,k,nf)*0.2;
                if(sc>bs){bs=sc;best=mv;bt=tid;}
            }
            if(bt>=0){
                if(best.second==u.pos){shoot(s,shooters);return;}
                commit(u,best);if(u.ready==0)mobiles.push_back({u.id,best.second,k});return;
            }
        }else if(isShooter(k)){
            if(u.ready>0&&meleeD<=2){
                std::vector<std::pair<int,int>> cand;reachable(u,cand);
                std::pair<int,int> best{-1,u.pos};double bs=1e18;
                for(auto& mv:cand){double sc=threatAt(mv.second,k,nf);if(sc<bs){bs=sc;best=mv;}}
                commit(u,best);return;
            }
            if(!s.t.empty()){shoot(s,shooters);return;}
            // let approaching melee walk into range
            if(tgt&&isMelee(tgt->kind)&&tgt->stationary==0&&distance(tgt->pos,u.pos)<=rng+1&&R<1.6&&threatAt(u.pos,k,nf)<1){occ[u.pos]=1;return;}
        }else if(isSiege(k)){
            if(meleeD<=3){
                auto mv=pick(u,field(rally),2.0,0,nf);commit(u,mv);return;
            }
        }
        // a lone straggler is not worth dragging the whole army after it
        bool trivial=battleFoe[u.id]<std::min(70.0,totalPow*0.12)&&!(tgt&&isSiege(tgt->kind));
        if(tgt&&distance(tgt->pos,u.pos)<=(od.sentinel?5:trivial?3:9)){
            int st=isMelee(k)?0:std::max(1,isSiege(k)?rng-1:rng);
            auto mv=pick(u,field(tgt->pos),isMelee(k)?0.1:0.7,st,nf,isMelee(k)?2.0:1.0);
            commit(u,mv);return;
        }
        // only buildings or far enemies around
        const Dist& d=nav(g,u.pos);
        if(buildingInRange(k,u.pos)){shoot(s,shooters);return;}
        if(!s.t.empty()){shoot(s,shooters);return;}
        if(stop>0&&d[u.pos]<=stop){occ[u.pos]=1;return;}
        auto mv=pick(u,d,0.05,stop,nf,1.0);commit(u,mv);
    }

    void military(){
        gather();
        computeBattles();
        std::vector<Unit> fighters,medics;
        for(auto& u:mine)(u.kind==Medic?medics:fighters).push_back(u);
        {
            std::map<int,int> keep;
            for(auto& u:fighters){auto it=M.sentinel.find(u.id);if(it!=M.sentinel.end())keep[u.id]=it->second;}
            M.sentinel.swap(keep);
        }
        int ns=int(o.sites.size());
        std::vector<int> cnt(o.bases.size(),0);
        for(auto& s:o.sites)if(s.owner>=0&&s.owner<int(cnt.size()))cnt[s.owner]++;
        int myCnt=cnt[me],maxOther=0;
        for(int t:enemyTeams)maxOther=std::max(maxOther,cnt[t]);
        wrathBehind=round>=470&&maxOther>0&&maxOther>=myCnt;
        wrathAhead=round>=540&&myCnt>maxOther;

        std::map<int,int> goal,stopAt;
        std::map<int,bool> defender;
        // defenders
        if(homeThreat>0&&!threats.empty()){
            std::vector<char> used(threats.size(),0);
            for(size_t a=0;a<threats.size();a++){
                if(used[a])continue;
                double tpw=0;bool onlyScouts=true;
                for(size_t b=a;b<threats.size();b++)
                    if(!used[b]&&distance(threats[a].pos,threats[b].pos)<=7){
                        used[b]=1;tpw+=unitPower(threats[b].kind,threats[b].hp,0)*(threats[b].kind==Scout?0.4:1.0);
                        if(threats[b].kind!=Scout)onlyScouts=false;}
                int tp=threats[a].pos;
                std::vector<std::pair<int,const Unit*>> ord;
                for(auto& u:fighters){
                    if(goal.count(u.id))continue;
                    int d=distance(u.pos,tp);
                    if(M.sentinel.count(u.id)&&d>14&&homeThreat<myArmy*0.55)continue;
                    ord.push_back({d,&u});
                }
                std::sort(ord.begin(),ord.end(),[](auto& x,auto& y){return x.first<y.first;});
                double need=onlyScouts?tpw:tpw*2.0+50,got=0; // one unit is enough against scouts
                // heavily outnumbered: hold close to base/towers instead of meeting them outside
                if(tpw>myArmy&&distance(tp,base)>7){
                    int hold=base;double hs=1e18;
                    int anchor=base;
                    for(auto& b:myB)if(b.left==0&&(b.kind==Tower||b.kind==Castle)&&distance(b.pos,tp)<distance(anchor,tp))anchor=b.pos;
                    disk(anchor,3,[&](int q){if(block[q])return;double s=distance(q,tp)*0.3+distance(q,anchor);
                        if(distance(q,anchor)>=2&&s<hs){hs=s;hold=q;}});
                    tp=hold;
                }
                for(auto& pr:ord){
                    if(got>=need)break;
                    got+=unitPower(pr.second->kind,pr.second->hp,o.mask);
                    goal[pr.second->id]=tp;defender[pr.second->id]=true;
                    M.sentinel.erase(pr.second->id);
                }
            }
        }
        // sentinels
        if(homeThreat>myArmy*0.55)M.sentinel.clear();
        int nf=homeThreat>myArmy*0.55?0:int(fighters.size());
        std::vector<int> assigned(ns,0);
        for(auto& kv:M.sentinel)if(kv.second<ns)assigned[kv.second]++;
        // early on a single scout can collect several shrines one after another
        if(round<300)for(auto& kv:M.sentinel){
            if(kv.second>=ns)continue;
            const Site& s=o.sites[kv.second];
            if(s.owner!=me||s.progress!=0||powerOfFoesNear(sitePos(s),12)>0)continue;
            int best=-1,bd=INT_MAX;
            for(int i=0;i<ns;i++){
                const Site& t=o.sites[i];int p=sitePos(t);
                if(t.owner==me||assigned[i]>0||foeDist[p]<home[p]*0.85||powerOfFoesNear(p,7)>0)continue;
                int d=distance(sitePos(s),p);
                if(d<bd){bd=d;best=i;}
            }
            if(best>=0){assigned[kv.second]--;kv.second=best;assigned[best]++;}
        }
        std::vector<std::pair<int,int>> so;
        for(int i=0;i<ns;i++)so.push_back({home[sitePos(o.sites[i])],i});
        std::sort(so.begin(),so.end());
        int perSite=(round>=500&&nf>=20)?2:1;
        for(int layer=0;layer<perSite;layer++)for(auto& pr:so){
            int i=pr.second;
            if(assigned[i]>layer)continue;
            const Site& s=o.sites[i];int p=sitePos(s);
            if(!nf||int(M.sentinel.size())>=std::max(1,nf/2))break;
            if(s.owner!=me&&foeDist[p]<home[p]*0.6&&myArmy<foeArmy*1.2)continue;
            if(layer>0&&s.owner!=me)continue;
            double fp=powerOfFoesNear(p,7);
            const Unit* best=nullptr;double bs=1e18;
            for(auto& u:fighters){
                if(M.sentinel.count(u.id)||goal.count(u.id))continue;
                if(isSiege(u.kind))continue;
                if(fp>unitPower(u.kind,u.hp,o.mask)*0.8)continue;
                double sc=distance(u.pos,p);
                if(u.kind==Knight)sc+=25;
                if(u.kind==Scout)sc-=8;
                if(u.kind==Archer||u.kind==Gunner)sc+=6;
                if(u.kind==Shield)sc-=3;
                if(sc<bs){bs=sc;best=&u;}
            }
            if(best){M.sentinel[best->id]=i;assigned[i]++;}
        }
        // release sentinels that walk into danger
        for(auto it=M.sentinel.begin();it!=M.sentinel.end();){
            bool rel=false;
            if(it->second>=ns)rel=true;
            else{
                int p=sitePos(o.sites[it->second]);
                for(auto& u:fighters)if(u.id==it->first){
                    if(distance(u.pos,p)>4&&powerOfFoesNear(p,7)>powerOfMineNear(p,7)*1.6)rel=true;
                }
            }
            if(rel)it=M.sentinel.erase(it);else ++it;
        }
        for(auto& kv:M.sentinel){goal[kv.first]=sitePos(o.sites[kv.second]);stopAt[kv.first]=1;}

        // main army objective
        std::vector<const Unit*> army;
        for(auto& u:fighters)if(!goal.count(u.id))army.push_back(&u);
        int fn=int(army.size());
        double armyPow=0;for(auto* u:army)armyPow+=unitPower(u->kind,u->hp,o.mask);
        totalPow=armyPow;
        // endgame position by base health
        int myHp=0,foeHp=0;
        for(auto& b:myB)if(b.kind==Base)myHp=b.hp;
        for(int t:enemyTeams){
            int hp=M.ageSeen[t&7]>=3?3200:M.ageSeen[t&7]==2?2400:3200; // unseen: assume healthy
            for(auto& kv:M.builds)if(kv.second.kind==Base&&kv.second.team==t)hp=kv.second.hp;
            foeHp=std::max(foeHp,hp);
        }
        bool safeLead=myHp>0&&round>=850&&!wrathBehind&&myHp>=foeHp+250;
        bool mustStrike=myHp>0&&round>=780&&myHp+250<=foeHp;
        if(!M.attacking){
            double need=wrathAhead?2.2:1.35;
            if((myArmy>foeArmy*need+180&&fn>=14)||(!wrathAhead&&myArmy>foeArmy*1.15+120&&o.cap>=40&&o.pop>=o.cap-4)||(round>650&&!wrathAhead&&myArmy>foeArmy*1.3+150)||(mustStrike&&fn>=8))
                M.attacking=true;
        }else if((myArmy<foeArmy*0.9+60&&!mustStrike)||fn<6)M.attacking=false;
        if(safeLead&&myArmy<foeArmy*2+200)M.attacking=false;

        int cx=0,cy=0;for(auto* u:army){cx+=u->pos%50;cy+=u->pos/50;}
        centroid=fn?(cy/fn)*50+cx/fn:base;

        int rally=base;double rs=1e18;
        int castle=-1;for(auto& b:myB)if(b.kind==Castle&&b.left==0)castle=b.pos;
        disk(base,11,[&](int q){
            if(block[q]||home[q]>=FAR_)return;
            double s=foeDist[q]+std::abs(distance(q,base)-7)*3.0;
            if(castle>=0)s+=std::abs(distance(q,castle)-3)*2.0;
            // keep the waiting army off the spawn tiles
            for(auto& b:myB)if((b.kind==Barracks||b.kind==Castle)&&distance(q,b.pos)<=2)s+=6;
            if(s<rs){rs=s;rally=q;}
        });
        int gp=rally,gstop=1;
        // best shrine to take or protect
        int want=-1;double ws=1e18;bool wantContested=false;
        for(int i=0;i<ns;i++){
            const Site& s=o.sites[i];
            int p=sitePos(s);
            bool contested=false;
            for(auto* f:live)if(isFighter(f->kind)&&distance(f->pos,p)<=4){contested=true;break;}
            if(s.owner==me&&s.progress==0&&!contested)continue;
            double sc=home[p]-foeDist[p]*0.3+distance(centroid,p)*0.5;
            if(s.owner>=0&&s.owner!=me)sc-=wrathBehind?14:8;
            if(s.owner==me)sc-=15;
            sc+=powerOfFoesNear(p,7)*0.05;
            double fp=powerOfFoesNear(p,8);
            bool feasible=(wrathBehind&&armyPow>fp*(round>=700?0.75:0.9))||armyPow>fp*1.1+30;
            if(feasible&&sc<ws){ws=sc;want=i;wantContested=contested;}
        }
        if(want>=0){
            gp=sitePos(o.sites[want]);gstop=1;
        }else if(ns>0&&myCnt==ns){
            // defend the owned shrine nearest to the enemy
            double bs=1e18;
            for(int i=0;i<ns;i++){int p=sitePos(o.sites[i]);
                double sc=foeDist[p]-powerOfFoesNear(p,10)*0.3;
                if(sc<bs&&(armyPow>=foeArmy*0.8||home[p]<foeDist[p])){bs=sc;gp=p;}}
        }
        // weakest reachable opponent, with some inertia
        {
            double bs=1e18;int bt=-1;
            for(int t:enemyTeams){
                int b=o.bases[t];
                double sc=distance(centroid,b)+distance(base,b)*0.5+powerOfFoesNear(b,12)*0.04;
                if(t==M.attackTeam&&M.attacking)sc-=12;
                if(sc<bs){bs=sc;bt=t;}
            }
            if(bt>=0){M.attackTeam=bt;enemyBase=o.bases[bt];}
        }
        // forward enemy buildings in our half: clear them out
        if(!wrathBehind&&!(wantContested&&want>=0)){
            int proxy=-1,pd=INT_MAX;
            for(auto& kv:M.builds){auto& b=kv.second;
                if(b.kind==Wall||b.kind==Base||b.team<0||b.team>=int(o.bases.size()))continue;
                int d=distance(b.pos,base);
                if(d<=20&&d*5<distance(b.pos,o.bases[b.team])*4&&d<pd){pd=d;proxy=b.pos;}
            }
            if(proxy>=0&&armyPow>powerOfFoesNear(proxy,8)*1.2+50){gp=proxy;gstop=0;}
        }
        // shrines come first while the wrath is hurting us and one can actually be taken
        if(M.attacking&&(!wrathBehind||(mustStrike&&want<0))&&!(wantContested&&want>=0)&&enemyBase>=0){gp=enemyBase;gstop=0;}
        // losing the shrine race and unable to contest it: strike an undefended base instead
        if(wrathBehind&&round>=520&&want<0&&!safeLead){
            double bs=1e18;
            for(int t:enemyTeams){
                int b=o.bases[t];
                double fp=powerOfFoesNear(b,11),sc=fp+distance(centroid,b)*3;
                if(armyPow>fp*1.2+80&&sc<bs){bs=sc;gp=b;gstop=0;M.attacking=true;}
            }
        }
        if(myArmy<foeArmy*0.6&&!wrathBehind&&gp!=rally){
            if(distance(gp,base)>distance(gp,enemyBase)*0.8)gp=rally;
        }
        // group the army: the strongest cluster acts, stragglers join it
        int lead=-1;
        {
            int m=fn;
            std::vector<int> par(m);
            for(int i=0;i<m;i++)par[i]=i;
            auto find=[&](int x){while(par[x]!=x){par[x]=par[par[x]];x=par[x];}return x;};
            for(int i=0;i<m;i++)for(int j=i+1;j<m;j++)
                if(distance(army[i]->pos,army[j]->pos)<=4)par[find(i)]=find(j);
            std::vector<double> pw(m,0);
            for(int i=0;i<m;i++)pw[find(i)]+=unitPower(army[i]->kind,army[i]->hp,o.mask);
            int main=-1;double mp=0;
            for(int i=0;i<m;i++)if(pw[i]>mp){mp=pw[i];main=i;}
            int anchor=base;
            if(main>=0){
                int sx=0,sy=0,sn=0;
                for(int i=0;i<m;i++)if(find(i)==main){sx+=army[i]->pos%50;sy+=army[i]->pos/50;sn++;}
                int cp=(sy/sn)*50+sx/sn,bd=INT_MAX;
                for(int i=0;i<m;i++)if(find(i)==main){int dd=distance(army[i]->pos,cp);if(dd<bd){bd=dd;anchor=army[i]->pos;}}
            }
            double fp=gp==rally?0:powerOfFoesNear(gp,gstop==0?9:8);
            bool strong=mp>=std::min(armyPow*0.55,400.0)&&mp>=fp*(wrathBehind?(round>=700?0.75:0.9):1.1);
            if(gp!=rally&&!strong&&!(distance(anchor,gp)<=6&&mp>=fp*0.8)){
                // not concentrated enough: gather first
                int gather=rally;
                if(mp>armyPow*0.45&&main>=0&&home[anchor]<foeDist[anchor])gather=anchor;
                for(auto* u:army){goal[u->id]=gather;stopAt[u->id]=1;}
            }else{
                const Dist* d=gp!=rally?&field(gp):nullptr;
                if(d&&main>=0&&fn>=4){
                    std::vector<int> ds;
                    for(int i=0;i<m;i++)if(find(i)==main&&(*d)[army[i]->pos]<FAR_)ds.push_back((*d)[army[i]->pos]);
                    if(!ds.empty()){std::sort(ds.begin(),ds.end());lead=ds[ds.size()/2];}
                }
                for(int i=0;i<m;i++){
                    const Unit* u=army[i];
                    int tg=gp,st=gstop;
                    // stragglers head for the main body when it is between them and the goal
                    if(d&&find(i)!=main&&(*d)[anchor]<(*d)[u->pos]&&distance(u->pos,anchor)>4&&!fast(u->kind)){tg=anchor;st=2;}
                    goal[u->id]=tg;stopAt[u->id]=st;
                }
            }
        }

        // movement order: engaged melee first, then nearest to goal
        std::vector<std::pair<int,const Unit*>> order;
        for(auto& u:fighters){
            int g=goal.count(u.id)?goal[u.id]:rally;
            int key=field(g)[u.pos];
            bool engagedNear=false;int md=99;
            for(auto* f:live)md=std::min(md,distance(f->pos,u.pos));
            if(md<=7){engagedNear=true;key=md;}
            if(!engagedNear)key+=1000;
            if(isShooter(u.kind))key+=2;
            if(isSiege(u.kind))key+=4;
            order.push_back({key,&u});
        }
        std::sort(order.begin(),order.end(),[](auto& a,auto& b){return a.first<b.first;});
        std::vector<Shooter> shooters;
        for(auto& pr:order){
            const Unit& u=*pr.second;
            bool sen=M.sentinel.count(u.id)>0,def=defender.count(u.id)>0;
            Orders od{goal.count(u.id)?goal[u.id]:rally,stopAt.count(u.id)?stopAt[u.id]:0,def,sen,(!sen&&!def)?lead:-1};
            if(o.elapsed_us()>5000&&round>1){occ[u.pos]=1;continue;}
            microUnit(u,od,rally,shooters);
        }
        // medics
        for(auto& m:medics){
            int target=-1;double bs=0;bool heal=false;
            for(auto& u:fighters){
                if(isSiege(u.kind))continue;
                int mh=veteranStat(u.kind,health[u.kind],o.mask);
                double miss=mh-u.hp;int d=distance(u.pos,m.pos);
                if(miss>0&&d<=2)heal=true;
                double sc=(miss+5)/(d+3.0);
                if(sc>bs){bs=sc;target=u.pos;}
            }
            if(o.elapsed_us()>5500&&round>1)break;
            const std::vector<const Foe*> nf2=foesAround(m.pos);
            if(heal&&threatAt(m.pos,m.kind,nf2)<1){occ[m.pos]=1;continue;}
            if(target<0)target=rally;
            occ[m.pos]=0;
            auto mv=pick(m,field(target),1.5,1,nf2);
            commit(m,mv);
        }
        // static defences
        for(auto& b:myB){
            if(b.left>0||!(isTowerK(b.kind)||(b.kind==Base&&o.age>=2)))continue;
            if(b.ready>0)continue;
            int r=b.kind==Base?5:rangeOf(b.kind,o.mask);
            Shooter s{b.id,b.pos,b.kind,{},false};
            for(auto& f:foes)if(distance(b.pos,f.pos)-radius(b.kind)<=r)s.t.push_back(f.id);
            if(!s.t.empty())shooters.push_back(s);
        }
        focusFire(shooters);
        mobileAttacks();
    }
};

}

void act(const Obs& o,Commands& c){
    Turn t(o,c);
    t.prepare();
    t.noteRejections();
    t.assess();
    t.economy();
    t.military();
}
