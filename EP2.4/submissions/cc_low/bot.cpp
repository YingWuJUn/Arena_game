#include "arena_sdk.hpp"
#include <queue>
#include <algorithm>
using namespace arena;

static bool combatKind(int k){return k>=Spear&&k<=Trebuchet;}
static int adj[2500][6],adjN[2500];
static bool adjInit=false;
static int walkOk[2500];

static void buildAdj(){
    if(adjInit)return;adjInit=true;
    for(int p=0;p<2500;p++){adjN[p]=0;for(int q:neighbors(p)){adj[p][adjN[p]++]=q;}}
}
static int mainHome(const Obs&o){
    for(auto&b:o.buildings)if(b.team==o.me&&b.kind==Base)return b.pos;
    if(o.me<(int)o.bases.size())return o.bases[o.me];
    return o.bases.empty()?1250:o.bases[0];
}
static void makeWalk(const Obs&o){
    for(int p=0;p<2500;p++)walkOk[p]=walkableTerrain(o.tiles[p])?1:0;
    for(size_t i=0;i<o.bases.size()&&i<o.alive.size();++i)if(o.alive[i]){
        int b=o.bases[i];walkOk[b]=0;for(int v:neighbors(b))walkOk[v]=0;
    }
    for(auto&b:o.buildings){int r=radius(b.kind);walkOk[b.pos]=0;if(r)for(int v:neighbors(b.pos))walkOk[v]=0;}
}
// Multi-source distance field: units head to an open ring next to goal.
static std::vector<int> fieldFor(int goal){
    std::vector<int>d(2500,30000);std::queue<int>q;
    if(goal<0||goal>=2500)return d;
    auto seed=[&](int p){if(walkOk[p]&&d[p]!=0){d[p]=0;q.push(p);}};
    seed(goal);for(int p:neighbors(goal))seed(p);
    if(q.empty()){int best=-1,bd=999;for(int p=0;p<2500;p++)if(walkOk[p]){int z=distance(p,goal);if(z<bd){bd=z;best=p;}}if(best>=0)seed(best);}
    while(!q.empty()){int u=q.front();q.pop();for(int i=0;i<adjN[u];++i){int v=adj[u][i];if(d[v]==30000){d[v]=d[u]+1;q.push(v);}}}
    return d;
}
static int chooseStep(int pos,int skip,const std::vector<int>&d,const int*occ,int selfId){
    if(d[pos]>=30000)return -1;
    int best=-1,bscore=1000000;
    for(int i=0;i<adjN[pos];++i){
        int v=adj[pos][i];if(v==skip||!walkOk[v]||occ[v]>0)continue;
        int sc=d[v]*100+((v*31+selfId*17)%23);
        if(sc<bscore){bscore=sc;best=v;}
    }
    return best;
}

void act(const Obs&o,Commands&c){
    buildAdj();makeWalk(o);
    int home=mainHome(o);
    int barr=0,col=0,acad=0,cast=0,work=0,acadDone=0,colDone=0,cann=0;
    for(auto&b:o.buildings)if(b.team==o.me){
        if(b.kind==Barracks)barr++;if(b.kind==Collector){col++;if(b.left==0)colDone++;}if(b.kind==Academy){acad++;if(b.left==0)acadDone++;}if(b.kind==Castle)cast++;if(b.kind==Workshop)work++;if(b.kind==Cannon)cann++;
    }
    int colActive=0;for(auto&b:o.buildings)if(b.team==o.me&&b.kind==Collector&&b.left==0){for(auto&m:o.ores)if(m.pos==b.ore&&m.left!=0){colActive++;break;}}
    int ourUnits=0;for(auto&u:o.units)if(u.team==o.me&&combatKind(u.kind))ourUnits++;

    bool dangerHome=false;for(auto&u:o.units)if(u.team!=o.me&&distance(u.pos,home)<22)dangerHome=true;
    static bool kingdomStart=false;if(o.round==1)kingdomStart=(o.age>=2);
    bool imperialStart=kingdomStart;
    bool wantAge2=(o.age==1&&o.upgrade==0&&barr>=1&&col>=2);
    bool canCastle=(o.age==2&&cast==0&&(ourUnits>=14||o.round>115));
    bool wantAge3=(o.age==2&&o.upgrade==0&&cast>0);
    int econReserve=0;
    if(wantAge2)econReserve=280;
    else if(canCastle)econReserve=260;
    else if(wantAge3&&(imperialStart||ourUnits>=20||o.round>155))econReserve=520;
    else if(o.age==3&&acad==0)econReserve=180;
    else if(o.age==3&&acadDone>0&&o.research<0){
        if(!(o.mask&(1<<Powder)))econReserve=260;
        else if(!(o.mask&(1<<Veterans))&&(colActive>=3||ourUnits>=25))econReserve=300;
        else if(!(o.mask&(1<<Mining))&&colDone>=2)econReserve=180;
    }
    if(o.can_research(Powder))c.research(Powder);
    else if(o.can_research(Veterans)&&(colActive>=3||ourUnits>=25))c.research(Veterans);
    else if(o.can_research(Mining)&&col>=2)c.research(Mining);
    if(wantAge2&&o.money>=280)c.upgrade();
    if(wantAge3&&o.money>=520)c.upgrade();

    int reserved=0;
    struct Planned{int kind,pos;};std::vector<Planned>planned;
    static std::vector<int> offsets;static bool offInit=false;
    if(!offInit){offInit=true;for(int y=-12;y<=12;y++)for(int x=-12;x<=12;x++){int p=1250+y*50+x;if(valid(p)&&distance(1250,p)>=3&&distance(1250,p)<=12)offsets.push_back(p-1250);}std::sort(offsets.begin(),offsets.end(),[](int a,int b){return std::abs(a)%50+std::abs(a)/50<std::abs(b)%50+std::abs(b)/50;});}
    auto freePlan=[&](int p,int r){for(auto&q:planned)if(distance(p,q.pos)<=r+radius(q.kind)+1)return false;return true;};
    auto buildAt=[&](int kind,int fixedOre,bool crit=false)->bool{
        if(!o.unlocked(kind))return false;int cost=prices[kind];if(o.money-reserved<cost+(crit?0:econReserve))return false;
        int best=-1,bestSc=-1000000,r=radius(kind);
        auto consider=[&](int p,int ore){
            if(!freePlan(p,r)||!o.can_build(kind,p,ore))return;
            int dh=distance(p,home);
            int sc=-std::abs(dh-6)*6-dh;
            if(kind==Collector)sc=-distance(p,ore)*30+std::max(0,30-distance(p,home));
            else {int near=0;for(auto&b:o.buildings)if(b.team==o.me&&distance(p,b.pos)<4)near++;sc-=near*15;}
            if(sc>bestSc){bestSc=sc;best=p;}
        };
        if(kind==Collector&&fixedOre>=0){for(int p:neighbors(fixedOre))consider(p,fixedOre);}
        else {
            for(int off:offsets){int p=home+off;if(valid(p)&&distance(p,home)<=12)consider(p,-1);}
            for(auto&b:o.buildings)if(b.team==o.me&&b.left==0&&extends(b.kind)&&distance(b.pos,home)<28){
                for(int off:offsets){int p=b.pos+off;if(valid(p)&&distance(p,home)<=24)consider(p,-1);}
            }
        }
        if(best>=0){c.build(kind,best,fixedOre);reserved+=cost;planned.push_back({kind,best});return true;}return false;
    };
    auto oreWanted=[&](){
        int bo=-1,bsc=100000;
        for(auto&m:o.ores)if(m.left!=0&&m.owner<0){
            bool used=false;for(auto&b:o.buildings)if(b.kind==Collector&&b.ore==m.pos)used=true;if(used)continue;
            int d=distance(m.pos,home);if(d>25)continue;int sc=d*12-(m.left>1000?30:0);if(sc<bsc){bsc=sc;bo=m.pos;}
        }return bo;
    };
    if(o.age>=3&&acad<1)buildAt(Academy,-1,true);
    if(barr<1||(barr<2&&o.round>25&&o.money-reserved>=65+(wantAge2?econReserve:0)))buildAt(Barracks,-1,barr<1);
    int towers=0;for(auto&b:o.buildings)if(b.team==o.me&&b.kind==Tower)towers++;
    if(o.age>=2&&cast<1&&canCastle){buildAt(Castle,-1,true);}

    int colTarget=std::min(11,5+(o.age>=2?6:0));
    int colReserve=(wantAge2?econReserve:(colActive<4?0:(econReserve>0?std::min(econReserve,70):0)));
    if(colActive<colTarget&&col<22&&o.money-reserved>=70+colReserve){
        std::vector<int>ors;for(auto&m:o.ores)if(m.left>0&&m.owner==-1){bool used=false;for(auto&b:o.buildings)if(b.kind==Collector&&b.ore==m.pos)used=true;if(!used)ors.push_back(m.pos);}
        std::sort(ors.begin(),ors.end(),[&](int a,int b){int sa=distance(a,home)*12;int sb=distance(b,home)*12;for(auto&m:o.ores){if(m.pos==a&&m.left>1000)sa-=30;if(m.pos==b&&m.left>1000)sb-=30;}return sa<sb;});
        for(int op:ors){if(buildAt(Collector,op))break;}
    }
    bool oneVone=o.bases.size()<=2;
    int towersMax=(oneVone?3:2);
    if(towers<towersMax&&(dangerHome||o.round>65)&&o.money-reserved>=110+std::min(econReserve,100))buildAt(Tower,-1);
    if(!dangerHome&&(o.mask&(1<<Powder))&&cann<(oneVone?4:2)&&o.money-reserved>=220+econReserve)buildAt(Cannon,-1);
    if(o.age>=2&&work<1&&cast>0&&o.money-reserved>=120+econReserve)buildAt(Workshop,-1);
    bool oneVoneBuild=o.bases.size()<=2;
    int desiredBarr=o.age>=2?4:2;
    if((barr<desiredBarr||(o.pop>o.cap-6&&barr<8))&&o.money-reserved>=65+econReserve)buildAt(Barracks,-1);

    // Training: preserve savings for key timings.
    int popSim=o.pop;int eSpear2=0,eShield2=0,eArchN=0,eKnightN=0;for(auto&u:o.units)if(u.team!=o.me){if(u.kind==Spear)eSpear2++;if(u.kind==Shield)eShield2++;if(u.kind==Archer||u.kind==Rider)eArchN++;if(u.kind==Knight)eKnightN++;}
    int eSpear=0,eShield=0,eArch=0,eKnight=0;
    for(auto&u:o.units)if(u.team!=o.me){if(u.kind==Spear)eSpear++;if(u.kind==Shield)eShield++;if(u.kind==Archer||u.kind==Rider)eArch++;if(u.kind==Knight)eKnight++;}
    for(auto&b:o.buildings)if(b.team==o.me&&b.left==0&&(b.kind==Barracks||b.kind==Castle)&&b.queue<2){
        int avail=o.money-reserved;int save=econReserve;
        int k=Spear;int r=(b.id*5+o.round/2)%12;
        static int medCount=0,siegeCount=0,trebCount=0;
        if(o.round%20==1){medCount=0;siegeCount=0;trebCount=0;for(auto&u:o.units)if(u.team==o.me){if(u.kind==Medic)medCount++;if(u.kind==Ballista)siegeCount++;if(u.kind==Trebuchet)trebCount++;}}
        if(b.kind==Castle)k=(eArchN>=5?Shield:(o.money-reserved>=85?Knight:Archer));
        else if(o.age>=3&&(o.mask&(1<<Powder))){
            if(eKnightN>=8)k=(r<6?Spear:(r<9?Gunner:Archer));
            else if(eShield>=8)k=(r<5?Gunner:(r<8?Knight:(r<11?Archer:Shield)));
            else k=(r<5?Archer:(r<8?Gunner:(r<10?Shield:Knight)));
        } else if(o.age>=2){
            if(eKnightN>=3)k=(r<6?Spear:(r<9?Archer:Shield));
            else if(eArchN>=6)k=(r<5?Shield:(r<8?Knight:Archer));
            else if(eShield>=5)k=(r<4?Knight:(r<10?Archer:Spear));
            else k=(r<5?Archer:(r<8?Shield:Spear));
        } else k=(r<2?Shield:(r<8?Archer:Spear));
        if(medCount>=7&&k==Medic)k=Spear;
        if(trebCount>=4&&k==Trebuchet)k=Gunner;
        if(!o.unlocked(k))k=Shield;
        bool emergency=false;for(auto&u:o.units)if(u.team!=o.me&&distance(u.pos,home)<16)emergency=true;
        if(avail>=prices[k]+save+15){
            if(popSim<o.cap){c.train(b.id,k);reserved+=prices[k];popSim+=weight(k);if(k==Medic)medCount++;if(k==Trebuchet)trebCount++;}}
    }

    std::vector<const Unit*>foes;for(auto&u:o.units)if(u.team!=o.me)foes.push_back(&u);
    std::vector<const Building*>fb;for(auto&b:o.buildings)if(b.team!=o.me)fb.push_back(&b);
    int enemyBase=-1;int bestEb=100000;
    for(size_t i=0;i<o.bases.size();++i)if(i!=o.me&&(i>=o.alive.size()||o.alive[i])){int d=distance(o.bases[i],home);if(d<bestEb){bestEb=d;enemyBase=o.bases[i];}}
    if(enemyBase<0)for(auto&m:o.last_seen)if(m.kind==Base){enemyBase=m.pos;break;}

    bool oneVoneAgg=o.bases.size()<=2;
    bool agg=(ourUnits>=34||(o.age>=3&&ourUnits>=28&&(o.mask&(1<<Powder)))||o.round>880);
    int nearThreat=-1;int threatD=999;
    for(auto u:foes){int d=distance(u->pos,home);if(d<18&&d<threatD){threatD=d;nearThreat=u->pos;}}
    for(auto b:fb){int d=distance(b->pos,home);if(d<18&&d<threatD){threatD=d;nearThreat=b->pos;}}

    // Goals: 0..sites-1 shrines, then enemyBase, threat, home
    std::vector<int>goals;for(auto&s:o.sites)goals.push_back(s.pos);
    int egIdx=goals.size();if(enemyBase>=0)goals.push_back(enemyBase);
    int thIdx=goals.size();if(nearThreat>=0)goals.push_back(nearThreat);
    int homeIdx=goals.size();goals.push_back(home);
    std::vector<std::vector<int>>fields;for(int g:goals)fields.push_back(fieldFor(g));
    std::unordered_map<int,int> dynCache;
    auto getField=[&](int gp)->const std::vector<int>*{
        auto it=dynCache.find(gp);if(it!=dynCache.end())return &fields[it->second];
        if(fields.size()>40)return nullptr;
        int idx=fields.size();fields.push_back(fieldFor(gp));dynCache[gp]=idx;return &fields[idx];
    };

    int occ[2500]={0};for(auto&u:o.units)if(u.team==o.me)occ[u.pos]++;

    auto unitTarget=[&](int pos,int rng,int kind)->const Unit*{
        const Unit*best=nullptr;double bs=-1e9;
        for(auto u:foes){int d=distance(pos,u->pos);if(d>rng)continue;
            int dmg=counterDamage(kind,u->kind,combatPower(kind,o.mask));
            double sc=dmg*5.0/(u->hp+30)-d*0.25+(u->kind==Trebuchet?10:(u->kind==Ballista?8:0));
            if(sc>bs){bs=sc;best=u;}}
        return best;
    };
    auto bldTarget=[&](int pos,int rng)->const Building*{
        const Building*best=nullptr;int bs=-100000;
        for(auto b:fb){int d=distance(pos,b->pos);if(d>rng)continue;int sc=(b->kind==Base?150:(b->kind==Collector?70:100))-d*10+(b->hp<250?50:0);if(sc>bs){bs=sc;best=b;}}
        return best;
    };

    // Give each non-frontliner an assigned shrine so army spreads over map.
    std::vector<const Unit*>my;for(auto&u:o.units)if(u.team==o.me&&combatKind(u.kind))my.push_back(&u);
    std::sort(my.begin(),my.end(),[](const Unit*a,const Unit*b){return a->id<b->id;});
    int focusSite=-1,defendSite=-1,bestDef=0;double focusCost=1e9;
    for(int si=0;si<(int)o.sites.size();++si){auto&s=o.sites[si];int en=0;for(auto f:foes)if(distance(f->pos,s.pos)<=6)en++;
        if(s.owner==o.me&&en>bestDef){bestDef=en;defendSite=si;}
        if(s.owner!=o.me){double sc=distance(s.pos,home)*1.2+en*3+(s.owner>=0?12:0);if(sc<focusCost){focusCost=sc;focusSite=si;}}}
    int cmdCount=0;
    for(auto up:my){const Unit&u=*up;int k=u.kind,rng=ranges[k]+(((o.mask&(1<<Powder))&&(k==Archer||k==Rider||k==Gunner))?1:0),pos=u.pos;occ[pos]--;
        if(k==Medic){
            int bestP=-1,bestMiss=0;for(auto&v:o.units)if(v.team==o.me&&v.hp<health[v.kind]&&distance(pos,v.pos)<=2){int m=health[v.kind]-v.hp;if(m>bestMiss){bestMiss=m;bestP=v.pos;}}
            if(bestP>=0){occ[pos]++;continue;}
        }
        const Unit*ut=unitTarget(pos,rng,k);
        const Building*bt=bldTarget(pos,rng>1?rng:1);
        bool mech=(k==Ballista||k==Trebuchet);
        bool setupOk=!mech||u.stationary>=(k==Trebuchet?2:1);
        if(k==Trebuchet){
            // Prioritize enemy fortifications/buildings from safe 4-9 range.
            const Building*bestB=nullptr;int bs=-10000;
            for(auto b:fb){int d=distance(pos,b->pos);if(d>=4&&d<=9){int sc=(b->kind==Tower||b->kind==Cannon?200:(b->kind==Castle?180:100))-d*3;if(sc>bs){bs=sc;bestB=b;}}}
            if(bestB&&setupOk){c.attack(u.id,bestB->id);occ[pos]++;continue;}
            if(ut&&setupOk){int bd=distance(pos,ut->pos);if(bd>=4){c.attack(u.id,ut->id);occ[pos]++;continue;}}
            // If enemy building in range<4, step back instead of standing useless.
            const Building*closeB=nullptr;for(auto b:fb)if(distance(pos,b->pos)<4)closeB=b;
            if(closeB){int bp=-1,bd=-1;for(int j=0;j<adjN[pos];++j){int v=adj[pos][j];if(walkOk[v]&&occ[v]==0){int d=distance(v,closeB->pos);if(d>bd){bd=d;bp=v;}}}if(bp>=0){occ[bp]++;c.step(u.id,bp,-1);continue;}}
        }
        if(ut&&setupOk){if(u.ready==0)c.attack(u.id,ut->id);else c.hold(u.id);occ[pos]++;continue;}
        if(ut&&mech){occ[pos]++;continue;}
        if(bt&&k!=Trebuchet){int bd=distance(pos,bt->pos);bool okRange=!(k==Ballista);if(setupOk&&(agg||distance(bt->pos,home)<20)){if(bt&&okRange){c.attack(u.id,bt->id);occ[pos]++;continue;}}}

        // Personal engagement target: nearby foes or foes threatening home/economy.
        const Unit*nearU=nullptr;int bestScore=1000000;
        for(auto f:foes){
            int dh=distance(f->pos,home),du=distance(f->pos,pos);
            bool threat=(dh<(agg?26:13)||du<6);if(!threat)continue;
            int sc=du+(dh<16?-12:0);
            if(sc<bestScore){bestScore=sc;nearU=f;}
        }
        const std::vector<int>*fld=nullptr;int stopDist=4;
        if(nearU&&(k!=Trebuchet||distance(nearU->pos,pos)<=12)){
            // Advance until we personally have a target in range (handled above by continue).
            fld=getField(nearU->pos);stopDist=0;
        } else if(k==Trebuchet){bool bNear=false;for(auto b:fb)if(distance(pos,b->pos)<=9)bNear=true;if(bNear){occ[pos]++;continue;}fld=getField(enemyBase>=0?enemyBase:home);stopDist=8;}
        else if(defendSite>=0&&distance(pos,goals[defendSite])<32){fld=getField(goals[defendSite]);stopDist=(rng>1?2:1);}
        else if(agg&&(focusSite>=0||enemyBase>=0)){
            int gp=(focusSite>=0?goals[focusSite]:enemyBase);
            if(enemyBase>=0&&(o.bases.size()<=2&&(u.id%3!=0)||focusSite<0))gp=enemyBase;
            fld=getField(gp);stopDist=(k==Trebuchet?8:(rng>1?std::min(rng,5):1));
        } else if(ourUnits>=24&&(u.id%5==0)&&focusSite>=0&&threatD>18){
            fld=getField(goals[focusSite]);stopDist=(rng>1?2:1);
        } else {fld=&fields[homeIdx];stopDist=4;}
        if(!fld){occ[pos]++;continue;}
        int goal=fld->size()?0:0;(void)goal;int dummy=0;(void)dummy;
        int p1=chooseStep(pos,-1,*fld,occ,u.id);
        if(stopDist>0){
            // check proximity to field source via field distance
            int dHere=(*fld)[pos];if(dHere<=stopDist){occ[pos]++;continue;}
        }
        if(p1<0){occ[pos]++;continue;}
        int p2=-1;if(fast(k)&&o.tiles[p1]!='T'&&o.tiles[p1]!='~')p2=chooseStep(p1,-1,*fld,occ,u.id);
        // avoid overlapping enemy-occupied destination
        bool enemyAt=false;for(auto e:foes)if(e->pos==p1)enemyAt=true;
        if(enemyAt){occ[pos]++;continue;}
        occ[p1]++;
        if(p2>=0)occ[p2]++;
        if(k==Knight){const Unit*nt=unitTarget(p1,1,k);if(nt){c.step_attack(u.id,p1,nt->id,-1);continue;}c.step(u.id,p1,p2);}
        else if(k==Rider){const Unit*nt=unitTarget(p1,3,k);if(nt){c.step_attack(u.id,p1,nt->id,-1);continue;}c.step(u.id,p1,-1);}
        else c.step(u.id,p1,p2);
        cmdCount+=2;if(cmdCount>480)break;
    }
}
