#include "arena_sdk.hpp"
#include <vector>
#include <algorithm>
#include <unordered_map>
#include <cmath>

using namespace arena;

namespace {
static std::unordered_map<int,Ore>& oreStore() {
    static std::unordered_map<int,Ore> m;
    return m;
}

struct Ctx {
    const Obs* o;
    Commands* c;
    int money, pop;
    std::vector<bool> vis;
    std::vector<int> reservedCell, reservedOre;
    std::vector<int> ownBasePos, myUnits, enemyUnits, enemyBuilds, occOres;
    int nBarracks=0, nCastleAny=0, nCastleDone=0, nAcad=0, nAcadAny=0, nTower=0;
    int activeCol=0, buildingCol=0;

    void init(const Obs& obs, Commands& cmd) {
        o=&obs; c=&cmd; money=obs.money; pop=obs.pop;
        vis.assign(2500,false);
        for(int p:obs.visible) if(valid(p)) vis[p]=true;
        reservedCell.assign(2500,0);
        reservedOre.assign(2500,0);
        for(auto& m:obs.ores) oreStore()[m.pos]=m;
        occOres.clear(); ownBasePos.clear(); myUnits.clear(); enemyUnits.clear(); enemyBuilds.clear();
        nBarracks=nCastleAny=nCastleDone=nAcad=nAcadAny=nTower=activeCol=buildingCol=0;
        for(size_t i=0;i<obs.buildings.size();++i) {
            auto& b=obs.buildings[i];
            if(b.hp<=0) continue;
            if(b.team!=obs.me) { enemyBuilds.push_back((int)i); continue; }
            if(b.kind==Base) ownBasePos.push_back(b.pos);
            else if(b.kind==Barracks) nBarracks++;
            else if(b.kind==Castle){ nCastleAny++; if(b.left==0) nCastleDone++; }
            else if(b.kind==Academy){ nAcadAny++; if(b.left==0) nAcad++; }
            else if(b.kind==Tower && b.left==0) nTower++;
            if(b.kind==Collector) {
                occOres.push_back(b.ore);
                if(b.left>0) buildingCol++;
                else {
                    bool dep=false;
                    for(auto& m:obs.ores) if(m.pos==b.ore && m.left==0) dep=true;
                    auto& mp=oreStore();
                    auto it=mp.find(b.ore);
                    if(it!=mp.end() && it->second.left==0) dep=true;
                    if(!dep) activeCol++;
                }
            }
        }
        for(size_t i=0;i<obs.units.size();++i) {
            if(obs.units[i].team==obs.me) myUnits.push_back((int)i);
            else enemyUnits.push_back((int)i);
        }
    }
    bool isVis(int p) const { return valid(p)&&vis[p]; }
    bool reserveSpend(int v){ if(money<v) return false; money-=v; return true; }
};

bool passTerrain(const Obs& o,int p){ return valid(p)&&walkableTerrain(o.tiles[p]); }

void buildBlocked(const Obs& o,std::vector<bool>& blocked) {
    blocked.assign(2500,false);
    for(int p=0;p<2500;++p) if(!passTerrain(o,p)) blocked[p]=true;
    for(auto& b:o.buildings) if(b.hp>0) {
        if(b.team==o.me && b.kind==Wall && !b.left) continue;
        int r=radius(b.kind);
        if(valid(b.pos)) blocked[b.pos]=true;
        if(r>0) for(int n:neighbors(b.pos)) blocked[n]=true;
    }
    for(size_t i=0;i<o.bases.size()&&i<o.alive.size();++i) if(o.alive[i]) {
        blocked[o.bases[i]]=true;
        for(int n:neighbors(o.bases[i])) blocked[n]=true;
    }
}

void flowField(const std::vector<bool>& blocked,const std::vector<int>& goals,std::vector<int>& dist) {
    dist.assign(2500,9999);
    std::vector<int> q; q.reserve(2500);
    for(int g:goals) if(valid(g)&&!blocked[g]&&dist[g]!=0){dist[g]=0;q.push_back(g);}
    size_t h=0;
    while(h<q.size()) {
        int p=q[h++]; int nd=dist[p]+1;
        for(int n:neighbors(p)) if(dist[n]==9999 && !blocked[n]) { dist[n]=nd; q.push_back(n); }
    }
}

bool fastCanBuild(const Obs& o,int k,int p,int ore=-1) {
    if(k<=Base||!o.unlocked(k)||!valid(p)) return false;
    const int r=radius(k);
    auto land=[&](int i){return o.tiles[i]=='.'||o.tiles[i]=='^';};
    if(!land(p)) return false;
    if(r) {
        auto& nb=neighbors(p);
        if(nb.size()!=6) return false;
        for(int n:nb) if(!land(n)) return false;
    }
    for(auto& s:o.sites) if(distance(p,s.pos)<=1+r||(s.second>=0&&distance(p,s.second)<=1+r)) return false;
    if(k==Collector) {
        if(!valid(ore)||distance(p,ore)!=1) return false;
        if(o.tiles[ore]!='$' && o.tiles[ore]!='*') return false;
    }
    for(auto& u:o.units) if(distance(p,u.pos)<=r) return false;
    bool inRange=false;
    for(auto& b:o.buildings) {
        if(b.hp<=0) continue;
        int rb=radius(b.kind);
        int gap=distance(p,b.pos)-r-rb;
        int th=(r||rb)?1:0;
        if(gap<=th || (k==Collector&&ore==b.ore)) return false;
        if(b.team!=o.me) { if(gap<=(b.kind==Wall?3:9)) return false; }
        else if(!b.left && extends(b.kind) && gap<=5) inRange=true;
    }
    return inRange;
}

int findBuildSpot(const Obs& o,const std::vector<int>& reservedCell,int kind,int anchor,int maxDist,int minDist=3) {
    std::vector<std::pair<int,int>> cand;
    for(int p=0;p<2500;++p) {
        int d=distance(p,anchor);
        if(d>maxDist||d<minDist) continue;
        if(reservedCell[p]>(int)o.round) continue;
        cand.push_back({d*10,p});
    }
    std::sort(cand.begin(),cand.end());
    int checked=0;
    for(auto& pr:cand) {
        int p=pr.second;
        if(fastCanBuild(o,kind,p) && o.can_build(kind,p)) return p;
        if(++checked>1800) break;
    }
    return -1;
}

void doBuild(Ctx& ctx,int kind,int p,int ore=-1) {
    if(p<0||!ctx.reserveSpend(prices[kind])) return;
    ctx.c->build(kind,p,ore);
    int rad=radius(kind)+2;
    for(int q=0;q<2500;++q) if(distance(p,q)<=rad) ctx.reservedCell[q]=ctx.o->round+3;
    if(ore>=0) ctx.reservedOre[ore]=ctx.o->round+20;
}

int unitRange(const Obs& o,int k){
    int r=ranges[k];
    if((k==Archer||k==Rider||k==Gunner)&&(o.mask&(1<<Powder))) r++;
    return r;
}
bool shootRangeOk(int k,int d,int rng){
    if(k==Spear||k==Shield||k==Scout||k==Sapper||k==Knight) return d==1;
    if(k==Trebuchet) return d>=4 && d<=rng;
    if(rng<=0) return d==1;
    return d>=1 && d<=rng;
}

void macroOld(Ctx& ctx) {
    const Obs& o=*ctx.o; Commands& c=*ctx.c;
    int mainBase=ctx.ownBasePos.empty()?o.bases[o.me]:ctx.ownBasePos[0];
    int capAgeLimit = o.age==1?45:(o.age==2?75:110);
    int effCap=std::min(o.cap,capAgeLimit);

    // ---- Tech / structure savings envelope ----
    enum {G_NONE=0, G_UP1, G_CASTLE, G_UP3, G_ACAD, G_TECH};
    static int techFund=0;
    static int lastGoalType=-1;
    int gType=G_NONE, techPick=-1, goalCost=0, rate=10;
    if(o.age==1 && o.upgrade==0 && (o.round>=20 || ctx.activeCol>=4)) { gType=G_UP1; goalCost=280; rate=(o.round>55?14:9); }
    else if(o.age==2 && o.upgrade==0 && ctx.nCastleAny==0) { gType=G_CASTLE; goalCost=260; rate=11; }
    else if(o.age==2 && o.upgrade==0 && ctx.nCastleDone>0) { gType=G_UP3; goalCost=520; rate=14; }
    else if(o.age>=3 && ctx.nAcadAny<1) { gType=G_ACAD; goalCost=prices[Academy]; rate=10; }
    else if(o.age>=3 && o.research<0) {
        if(!(o.mask&(1<<Powder))) techPick=Powder;
        else if(!(o.mask&(1<<Veterans))) techPick=Veterans;
        if(techPick>=0) { gType=G_TECH; goalCost=tech_price(techPick); rate=11; }
    }
    if(gType!=lastGoalType) {
        // New goal: keep partial fund only if compatible (carry over is fine as general ore earmark)
        lastGoalType=gType;
    }
    if(ctx.money<techFund) techFund=ctx.money;
    techFund = goalCost>0 ? std::min(goalCost, techFund+rate) : 0;

    // ---- Economic expansion envelope (Collectors + bridging Barracks) ----
    static std::unordered_map<int,int> lastOreTry;
    static int ecoFund=0;
    int targetCol=std::min(14, 4 + o.round/22);
    bool wantEco = (ctx.activeCol + ctx.buildingCol) < targetCol;

    std::vector<int> freeOres;
    for(auto& kv:oreStore()) {
        const Ore& m=kv.second;
        if(m.left==0 || m.owner>=0) continue;
        bool occ=false; for(int oo:ctx.occOres) if(oo==m.pos) {occ=true;break;}
        if(occ) continue;
        auto it=lastOreTry.find(m.pos);
        if(it!=lastOreTry.end() && o.round-it->second<20) continue;
        if(distance(m.pos,mainBase)>38) continue;
        freeOres.push_back(m.pos);
    }
    std::sort(freeOres.begin(),freeOres.end(),[&](int a,int b){
        int da=distance(a,mainBase), db=distance(b,mainBase);
        int ra=o.tiles[a]=='*', rb=o.tiles[b]=='*';
        return (da*5-(ra?35:0)) < (db*5-(rb?35:0));
    });
    int bestColPos=-1, bestColOre=-1, bestColD=99999;
    for(int ore:freeOres) {
        int best=-1,bd=99999;
        for(int n:neighbors(ore)) {
            if(ctx.reservedCell[n]>(int)o.round) continue;
            if(fastCanBuild(o,Collector,n,ore)) {
                int d=distance(n,mainBase);
                if(d<bd){bd=d;best=n;}
            }
        }
        if(best>=0 && bd<bestColD) {bestColD=bd;bestColPos=best;bestColOre=ore;}
    }
    static int lastBridgeBuilt=-100;
    bool needBridge = wantEco && !freeOres.empty() && (bestColPos<0 || (o.round-lastBridgeBuilt>=22));
    int bridgePos=-1;
    if(needBridge) {
        // Beacon bridge: cheap 55, 1-cell footprint, vision 10, unlocks collector sites within dist 5.
        int bestScore=-1e9;
        for(int p=0;p<2500;++p) {
            int db=distance(p,mainBase);
            if(db<5||db>24||ctx.reservedCell[p]>(int)o.round) continue;
            if(!fastCanBuild(o,Beacon,p)) continue;
            int unlock=0;
            for(int ore:freeOres) {
                for(int n:neighbors(ore)) if(distance(n,p)<=5) {unlock++;break;}
            }
            if(unlock==0 && o.round-lastBridgeBuilt<40) continue;
            // if far ores only, still push a step closer to nearest free ore
            int nearD=999; for(int ore:freeOres) nearD=std::min(nearD,distance(ore,p));
            int sc=unlock*40 - nearD*5 - db*1;
            if(sc>bestScore){bestScore=sc;bridgePos=p;}
        }
        if(bridgePos<0) needBridge=false;
    }
    int ecoCost = (wantEco && bestColPos>=0) ? prices[Collector] : ((wantEco && needBridge && bridgePos>=0)?prices[Beacon]:0);
    if(ecoCost>0) ecoFund=std::min(ecoCost, ecoFund+6); else ecoFund=0;

    // Spend expansion fund (never eats techFund)
    if(ecoCost>0 && ecoFund>=ecoCost && ctx.money-ecoCost>=techFund) {
        if(bestColPos>=0) {
            doBuild(ctx,Collector,bestColPos,bestColOre);
            lastOreTry[bestColOre]=o.round;
        } else {
            doBuild(ctx,Beacon,bridgePos);
            lastBridgeBuilt=o.round;
        }
        ecoFund=0;
    }

    // Spend tech goal (never eats ecoFund)
    bool goalDone=false;
    if(gType==G_UP1 && ctx.money>=280 && ctx.money-tech_price(0)>=0) {
        // upgrade cost 280 (tech_price(0)=180 so avoid misuse)
    }
    if(gType==G_UP1 && ctx.money>=280) { ctx.money-=280; c.upgrade(); goalDone=true; }
    else if(gType==G_UP3 && o.upgrade==0 && ctx.money>=520) { ctx.money-=520; c.upgrade(); goalDone=true; }
    else if(gType==G_TECH && techPick>=0 && o.can_research(techPick) && ctx.money>=goalCost) {
        ctx.money-=goalCost; c.research(techPick); goalDone=true;
    }
    else if(gType==G_CASTLE && ctx.money>=prices[Castle]) {
        int p=findBuildSpot(o,ctx.reservedCell,Castle,mainBase,8,4);
        if(p>=0) { doBuild(ctx,Castle,p); goalDone=true; }
    }
    else if(gType==G_ACAD && ctx.money>=prices[Academy]) {
        int p=findBuildSpot(o,ctx.reservedCell,Academy,mainBase,11,4);
        if(p>=0) { doBuild(ctx,Academy,p); goalDone=true; }
    }
    if(goalDone) techFund=0;
    int reserve = techFund + ecoFund;

    // First Barracks immediately, further Barracks from surplus
    int wantB = o.round<18?1:(o.age==1?3:(o.age==2?4:5));
    if(ctx.nBarracks<wantB) {
        int allow = (ctx.nBarracks==0) ? 0 : reserve+40;
        if(ctx.money>=prices[Barracks]+allow) {
            int p=findBuildSpot(o,ctx.reservedCell,Barracks,mainBase,12,4);
            if(p>=0) doBuild(ctx,Barracks,p);
        }
    }
    if(o.age>=2 && ctx.nCastleDone>=1 && ctx.nCastleAny<2 && ctx.money>=prices[Castle]+reserve+200) {
        int p=findBuildSpot(o,ctx.reservedCell,Castle,mainBase,12,4);
        if(p>=0) doBuild(ctx,Castle,p);
    }
    if(ctx.nTower<2 && ctx.money>=prices[Tower]+reserve+140) {
        int p=findBuildSpot(o,ctx.reservedCell,Tower,mainBase,9,3);
        if(p>=0) doBuild(ctx,Tower,p);
    }

    // fallback cost preference handled below
    int homeThreat=0;
    for(int j:ctx.enemyUnits) if(distance(o.units[j].pos,mainBase)<=14) homeThreat++;
    int effReserve = homeThreat>=5 ? (techFund/2 + ecoFund/2) : reserve;

    int scouts=0, medics=0;
    for(int i:ctx.myUnits){ if(o.units[i].kind==Scout)scouts++; if(o.units[i].kind==Medic)medics++; }

    for(auto& b:o.buildings) {
        if(b.team!=o.me || b.hp<=0 || b.left>0) continue;
        if(b.kind!=Barracks && b.kind!=Castle) continue;
        if(b.queue>=4) continue;
        if(ctx.pop>=effCap) break;
        int k=Spear;
        if(b.kind==Castle) k=Knight;
        else {
            int pick=(o.round*3 + b.id*3 + b.queue*5)%14;
            if(o.age>=3 && (o.mask&(1<<Powder))) {
                if(pick<4) k=Gunner;
                else if(pick<8) k=Spear;
                else if(pick<11) k=Archer;
                else if(pick<13) k=Ballista;
                else k=Shield;
            } else if(o.age>=2) {
                if(pick<6) k=Shield;
                else if(pick<10) k=Archer;
                else if(pick<11) k=Ballista;
                else if(pick<13) k=Spear;
                else k=Medic;
            } else {
                if(pick<6) k=Shield;
                else if(pick<10) k=Archer;
                else k=Spear;
            }
        }
        if(!o.unlocked(k)) k=Spear;
        if(k==Medic && medics>=4) k=Archer;
        if(b.kind==Barracks && b.queue==0 && scouts<2 && o.round<120) { k=Scout; }
        int cost=prices[k];
        // Fallback to cheaper unit if preferred one can't fit above reserve
        if(ctx.money-cost < effReserve || ctx.pop+weight(k)>effCap) {
            k=Spear; cost=prices[k];
        }
        if(ctx.money-cost < effReserve || ctx.pop+weight(k)>effCap) continue;
        c.train(b.id,k);
        ctx.money-=cost; ctx.pop+=weight(k);
        if(k==Scout) scouts++;
        if(k==Medic) medics++;
    }
}

void microOld(Ctx& ctx) {
    const Obs& o=*ctx.o; Commands& c=*ctx.c;
    std::vector<bool> blocked;
    buildBlocked(o,blocked);
    int mainBase=ctx.ownBasePos.empty()?o.bases[o.me]:ctx.ownBasePos[0];

    int defBase=mainBase, homeEnemies=0;
    for(int bp:ctx.ownBasePos) {
        int n=0; for(int j:ctx.enemyUnits) if(distance(o.units[j].pos,bp)<=13) n++;
        if(n>homeEnemies){homeEnemies=n;defBase=bp;}
    }

    int S=(int)o.sites.size();
    std::vector<std::vector<int>> sField(S);
    std::vector<int> sEn(S,0), sFr(S,0), sEnAll(S,0);
    for(int si=0;si<S;++si) {
        auto& s=o.sites[si];
        std::vector<int> goals;
        for(int p=0;p<2500;++p) {
            int d=distance(p,s.pos), d2=s.second>=0?distance(p,s.second):999;
            if(std::min(d,d2)<=2 && !blocked[p]) goals.push_back(p);
        }
        flowField(blocked,goals,sField[si]);
        for(int j:ctx.enemyUnits) {
            int d=std::min(distance(o.units[j].pos,s.pos), s.second>=0?distance(o.units[j].pos,s.second):999);
            if(d<=3) sEn[si]++;
            if(d<=8) sEnAll[si]++;
        }
        for(int j:ctx.myUnits) {
            int d=std::min(distance(o.units[j].pos,s.pos), s.second>=0?distance(o.units[j].pos,s.second):999);
            if(d<=2) sFr[si]++;
        }
    }
    int focusS=-1; double bestFs=1e18;
    for(int si=0;si<S;++si) {
        auto& s=o.sites[si];
        double sc=distance(mainBase,s.pos)*0.5 + sEnAll[si]*5.0 + sFr[si]*0.8;
        if(s.owner==o.me) sc += (sEn[si]>0? -45 : 70);
        else if(s.owner>=0) sc -= 25;
        if(sc<bestFs){bestFs=sc;focusS=si;}
    }
    bool allOwned=S>0;
    for(auto& s:o.sites) if(s.owner!=o.me) allOwned=false;

    int eBase=-1, ebd=99999;
    std::vector<int> baseFld;
    for(size_t i=0;i<o.bases.size();++i) {
        if(i<o.alive.size()&&!o.alive[i]) continue;
        bool mine=false; for(int bp:ctx.ownBasePos) if(bp==o.bases[i]) mine=true;
        if(mine) continue;
        int d=distance(mainBase,o.bases[i]);
        if(d<ebd){ebd=d;eBase=o.bases[i];}
    }
    if(eBase>=0) {
        std::vector<int> goals;
        for(int p=0;p<2500;++p) if(!blocked[p]&&distance(p,eBase)>=2&&distance(p,eBase)<=3) goals.push_back(p);
        flowField(blocked,goals,baseFld);
    }

    std::vector<int> occ(2500,0);
    for(auto& u:o.units) if(valid(u.pos)) occ[u.pos]=1;

    auto doStep1=[&](const Unit& u,int n)->bool{
        if(n<0||blocked[n]||occ[n]||n==u.pos) return false;
        c.step(u.id,n); occ[u.pos]=0; occ[n]=1; return true;
    };
    auto followField=[&](const Unit& u,const std::vector<int>& fld,int steps)->bool{
        int cur=u.pos, p1=-1, p2=-1;
        for(int s=0;s<steps;++s) {
            if(fld[cur]<=0||fld[cur]>=9999) break;
            int best=-1,bp=1e9;
            for(int n:neighbors(cur)) {
                if(blocked[n]||occ[n]||fld[n]>=fld[cur]) continue;
                int pen=fld[n]*20 + (o.tiles[n]=='~'?40:(o.tiles[n]=='T'?8:0)) + (n*5+u.id)%5;
                if(pen<bp){bp=pen;best=n;}
            }
            if(best<0) break;
            if(s==0) p1=best; else p2=best;
            cur=best;
            if(o.tiles[cur]=='~'||o.tiles[cur]=='T') break;
        }
        if(p1<0||occ[p1]||blocked[p1]) return false;
        if(p2>=0 && (occ[p2]||blocked[p2]||o.tiles[p1]=='~'||o.tiles[p1]=='T')) p2=-1;
        c.step(u.id,p1,p2);
        occ[u.pos]=0; occ[p1]=1; if(p2>=0) occ[p2]=1;
        return true;
    };

    static std::vector<int> waypoints;
    if(waypoints.empty()) {
        for(int gy:{4,13,22,31,40,46}) for(int gx:{4,13,22,31,40,46}) {
            int best=-1,bd=999;
            for(int dy=-3;dy<=3;++dy) for(int dx=-3;dx<=3;++dx) {
                int x=gx+dx,y=gy+dy; if(x<0||x>=50||y<0||y>=50) continue;
                int p=y*50+x; if(!blocked[p] && distance(p,gy*50+gx)<bd){bd=distance(p,gy*50+gx);best=p;}
            }
            if(best>=0) waypoints.push_back(best);
        }
    }

    for(int idx:ctx.myUnits) {
        const Unit& u=o.units[idx];
        int k=u.kind, rng=unitRange(o,k);
        bool melee=(k==Spear||k==Shield||k==Scout||k==Sapper||k==Knight);

        if(k==Scout) {
            int nearE=-1, neD=999;
            for(int j:ctx.enemyUnits){int d=distance(u.pos,o.units[j].pos); if(d<neD){neD=d;nearE=j;}}
            if(nearE>=0 && neD<=5) {
                int bn=-1,bs=-1;
                for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]) {
                    int dd=distance(n,o.units[nearE].pos); if(dd>bs){bs=dd;bn=n;}
                }
                if(bn>=0 && bs>neD) { doStep1(u,bn); continue; }
            }
            if(!waypoints.empty()) {
                int wi=(int)((u.id*7 + o.round/25)%waypoints.size());
                int wp=waypoints[wi];
                if(distance(u.pos,wp)<=4){wi=(wi+7)%waypoints.size();wp=waypoints[wi];}
                std::vector<int> wf; flowField(blocked,{wp},wf);
                if(followField(u,wf,2)) continue;
            }
            continue;
        }

        if(k==Medic) {
            bool heal=false;
            for(int j:ctx.myUnits) {
                const Unit& v=o.units[j];
                if(v.kind==Medic||distance(v.pos,u.pos)>2) continue;
                if(veteranStat(v.kind,health[v.kind],o.mask)-v.hp>5) heal=true;
            }
            if(heal) continue;
            int tp=-1,nd=999;
            for(int j:ctx.myUnits) {
                if(o.units[j].kind==Medic) continue;
                int d=distance(u.pos,o.units[j].pos);
                if(d>2&&d<nd){nd=d;tp=o.units[j].pos;}
            }
            if(tp>=0) {
                int bn=-1,bd=distance(u.pos,tp);
                for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]&&distance(n,tp)<bd){bd=distance(n,tp);bn=n;}
                doStep1(u,bn);
            }
            continue;
        }

        // Knights actively hunt enemy siege (Trebuchet/Ballista/Gunner) to break bombardment
        if(k==Knight) {
            int siegeT=-1, sd=999;
            for(int j:ctx.enemyUnits) {
                const Unit& e=o.units[j];
                if(!ctx.isVis(e.pos)) continue;
                if(e.kind!=Trebuchet && e.kind!=Ballista && e.kind!=Gunner) continue;
                int d=distance(u.pos,e.pos);
                if(d<sd){sd=d;siegeT=j;}
            }
            if(siegeT>=0 && sd<=20) {
                const Unit& e=o.units[siegeT];
                int p1=-1,p2=-1,bestD=sd;
                for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n] && distance(n,e.pos)<bestD){bestD=distance(n,e.pos);p1=n;}
                if(p1>=0) {
                    if(o.tiles[p1]!='~'&&o.tiles[p1]!='T') {
                        int bestD2=bestD;
                        for(int m:neighbors(p1)) if(!blocked[m]&&!occ[m]) {int d2=distance(m,e.pos); if(d2<bestD2){bestD2=d2;p2=m;}}
                    }
                    occ[u.pos]=0; occ[p1]=1; if(p2>=0) occ[p2]=1;
                    c.step_attack(u.id,p1,e.id,p2); continue;
                }
            }
        }

        // Best target in weapon range
        int shootTarget=-1; double bestS=1e18;
        for(int j:ctx.enemyUnits) {
            const Unit& e=o.units[j];
            if(!ctx.isVis(e.pos)) continue;
            int d=distance(u.pos,e.pos);
            if(!shootRangeOk(k,d,rng)) continue;
            int cd=counterDamage(k,e.kind,combatPower(k,o.mask));
            double sc=e.hp*0.2 + d*3 - (cd>=attackPower[k]*1.4?25:0) - (e.kind==Gunner||e.kind==Archer||e.kind==Ballista?10:0);
            if(k==Sapper||k==Ballista||k==Trebuchet) sc+=30; // prefer buildings below
            if(sc<bestS){bestS=sc;shootTarget=j;}
        }
        bool readyToShoot = !(k==Gunner&&u.ready>0) && !(k==Trebuchet&&u.ready>0);
        if(shootTarget>=0 && readyToShoot && (k!=Sapper && k!=Ballista && k!=Trebuchet)) {
            c.attack(u.id,o.units[shootTarget].id); continue;
        }

        // Building in range: siege & melee prefer, archers if no enemy units nearby
        int shootB=-1; double bestBS=1e18;
        for(int bi:ctx.enemyBuilds) {
            const Building& b=o.buildings[bi];
            if(b.team==o.me||b.hp<=0) continue;
            int d=distance(u.pos,b.pos);
            bool ok = melee ? (d==1) : shootRangeOk(k,d,rng);
            if(!ok) continue;
            if(b.kind==Wall && k!=Sapper && k!=Trebuchet) continue;
            double sc = b.hp*0.002 + (b.kind==Castle||b.kind==Tower?0:5);
            if(sc<bestBS){bestBS=sc;shootB=bi;}
        }
        if(shootB>=0) {
            bool siegePrio=(k==Sapper||k==Ballista||k==Trebuchet||k==Knight);
            if(siegePrio || shootTarget<0 || readyToShoot) {
                if(shootTarget>=0 && !siegePrio && readyToShoot) { c.attack(u.id,o.units[shootTarget].id); continue; }
                c.attack(u.id,o.buildings[shootB].id); continue;
            }
        }
        if(shootTarget>=0 && readyToShoot) { c.attack(u.id,o.units[shootTarget].id); continue; }

        // Choose closest threat for chase/defense
        int nearE=-1, neD=999;
        for(int j:ctx.enemyUnits) {
            if(!ctx.isVis(o.units[j].pos)) continue;
            int d=distance(u.pos,o.units[j].pos);
            if(d<neD){neD=d;nearE=j;}
        }

        bool homeUrgent = (homeEnemies>0 && (distance(u.pos,defBase)<=20 || (nearE>=0 && distance(o.units[nearE].pos,defBase)<=14)));
        int totalFight=0; for(int j:ctx.myUnits) if(o.units[j].kind!=Medic&&o.units[j].kind!=Scout) totalFight++;
        bool readyPush = (totalFight>=24 || (o.round>320 && totalFight>=16));
        bool chase = (nearE>=0 && (homeUrgent || (neD<=(readyPush?8:5) && (readyPush || distance(u.pos,mainBase)<16))));
        if(chase) {
            const Unit& e=o.units[nearE];
            if(k==Knight||k==Rider) {
                // pick best p1,p2 approach up to 2 steps
                int p1=-1,p2=-1,bestD=neD;
                for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]) {
                    int d1=distance(n,e.pos);
                    if(d1<bestD){bestD=d1;p1=n;}
                }
                if(p1>=0) {
                    int cur=p1;
                    if(o.tiles[p1]!='~'&&o.tiles[p1]!='T') {
                        int bestD2=bestD;
                        for(int m:neighbors(p1)) if(!blocked[m]&&!occ[m]) {
                            int d2=distance(m,e.pos); if(d2<bestD2){bestD2=d2;p2=m;}
                        }
                        if(p2>=0) bestD=distance(p2,e.pos);
                    }
                    occ[u.pos]=0; occ[p1]=1; if(p2>=0) occ[p2]=1;
                    if(u.kind==Rider && bestD<=rng && p2<0) c.step_attack(u.id,p1,e.id);
                    else c.step_attack(u.id,p1,e.id,p2);
                    continue;
                }
            }
            int bn=-1,bs=1e9;
            for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]) {
                int dd=distance(n,e.pos);
                int sc=dd*10+(o.tiles[n]=='~'?25:0);
                if(dd<=neD+1 && sc<bs){bs=sc;bn=n;}
            }
            if(bn>=0 && doStep1(u,bn)) continue;
            continue;
        }

        // Before critical mass, guard home perimeter rather than walking across map piecemeal
        int totalFight2=0; for(int j:ctx.myUnits) if(o.units[j].kind!=Medic&&o.units[j].kind!=Scout) totalFight2++;
        if((totalFight2<24 && o.round<=320) && homeEnemies==0) {
            int dHome=distance(u.pos,mainBase);
            if(dHome<=11) continue;
            int bn=-1,bd=dHome;
            for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]&&distance(n,mainBase)<bd){bd=distance(n,mainBase);bn=n;}
            doStep1(u,bn); continue;
        }
        if(!allOwned && focusS>=0) {
            if(sField[focusS][u.pos]>0) { followField(u,sField[focusS],fast(k)?2:1); continue; }
            // inside focus zone, hunt enemies close to site
            if(o.sites[focusS].owner!=o.me && nearE>=0 && neD<=6) {
                int bn=-1,bd=neD;
                for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]&&sField[focusS][n]==0&&distance(n,o.units[nearE].pos)<bd){bd=distance(n,o.units[nearE].pos);bn=n;}
                if(bn>=0){doStep1(u,bn);continue;}
            }
            continue;
        }
        if(!baseFld.empty() && eBase>=0) followField(u,baseFld,fast(k)?2:1);
    }
}

void macro(Ctx& ctx) {
    const Obs& o=*ctx.o; Commands& c=*ctx.c;
    int mainBase=ctx.ownBasePos.empty()?o.bases[o.me]:ctx.ownBasePos[0];
    int capAgeLimit = o.age==1?45:(o.age==2?75:110);
    int effCap=std::min(o.cap,capAgeLimit);

    enum {G_NONE=0, G_UP1, G_CASTLE, G_UP3, G_ACAD, G_TECH};
    static int techFund=0;
    int gType=G_NONE, techPick=-1, goalCost=0, rate=10;
    if(o.age==1 && o.upgrade==0 && o.round>=18) { gType=G_UP1; goalCost=280; rate=(o.round>55?13:10); }
    else if(o.age==2 && o.upgrade==0 && ctx.nCastleAny==0) { gType=G_CASTLE; goalCost=260; rate=12; }
    else if(o.age==2 && o.upgrade==0 && ctx.nCastleDone>0) { gType=G_UP3; goalCost=520; rate=14; }
    else if(o.age>=3 && ctx.nAcadAny<1) { gType=G_ACAD; goalCost=prices[Academy]; rate=10; }
    else if(o.age>=3 && o.research<0) {
        if(!(o.mask&(1<<Powder))) techPick=Powder;
        else if(!(o.mask&(1<<Veterans))) techPick=Veterans;
        if(techPick>=0) { gType=G_TECH; goalCost=tech_price(techPick); rate=11; }
    }
    bool brawler = (o.bases.size()<4);
    if(brawler && o.round<85 && o.pop<34) { gType=G_NONE; goalCost=0; }
    if(ctx.money<techFund) techFund=ctx.money;
    rate = std::max(5, std::min(rate, std::max(6,o.income)*35/100));
    techFund = goalCost>0 ? std::min(goalCost, techFund+rate) : 0;
    if(techFund>ctx.money) techFund=ctx.money;
    int reserve=techFund;

    // Single reserve floor shared by collectors/bridges and training: no cross-fund deadlock.
    // Goal actions spend from their own fund first.
    bool goalDone=false;
    if(gType==G_UP1 && ctx.money>=280) { ctx.money-=280; c.upgrade(); goalDone=true; }
    else if(gType==G_UP3 && o.upgrade==0 && ctx.money>=520) { ctx.money-=520; c.upgrade(); goalDone=true; }
    else if(gType==G_TECH && techPick>=0 && o.can_research(techPick) && ctx.money>=goalCost) { ctx.money-=goalCost; c.research(techPick); goalDone=true; }
    else if(gType==G_CASTLE && ctx.money>=prices[Castle]) {
        int p=findBuildSpot(o,ctx.reservedCell,Castle,mainBase,8,4);
        if(p>=0) { doBuild(ctx,Castle,p); goalDone=true; }
    }
    else if(gType==G_ACAD && ctx.money>=prices[Academy]) {
        int p=findBuildSpot(o,ctx.reservedCell,Academy,mainBase,11,4);
        if(p>=0) { doBuild(ctx,Academy,p); goalDone=true; }
    }
    if(goalDone) techFund=0;
    reserve=techFund;

    // First two Barracks early (production lines before heavy tech saving)
    if(ctx.nBarracks<1 && ctx.money>=prices[Barracks]) {
        int p=findBuildSpot(o,ctx.reservedCell,Barracks,mainBase,9,4);
        if(p>=0) doBuild(ctx,Barracks,p);
    } else if(ctx.nBarracks<2 && o.pop<14 && o.round<35 && ctx.money>=prices[Barracks]+techFund) {
        int p=findBuildSpot(o,ctx.reservedCell,Barracks,mainBase,9,4);
        if(p>=0) doBuild(ctx,Barracks,p);
    }

    // Collectors & Beacon bridges from surplus above techFund
    int targetCol=std::min(14, 4 + o.round/20);
    bool wantEco = (ctx.activeCol + ctx.buildingCol) < targetCol;
    static std::unordered_map<int,int> lastOreTry;
    static int lastBridgeR=-100;
    std::vector<int> freeOres;
    for(auto& kv:oreStore()) {
        const Ore& m=kv.second;
        if(m.left==0 || m.owner>=0) continue;
        bool occ=false; for(int oo:ctx.occOres) if(oo==m.pos) occ=true;
        if(occ) continue;
        auto it=lastOreTry.find(m.pos);
        if(it!=lastOreTry.end() && o.round-it->second<20) continue;
        if(distance(m.pos,mainBase)>34) continue;
        freeOres.push_back(m.pos);
    }
    std::sort(freeOres.begin(),freeOres.end(),[&](int a,int b){
        int da=distance(a,mainBase), db=distance(b,mainBase);
        int ra=o.tiles[a]=='*', rb=o.tiles[b]=='*';
        return (da*5-(ra?40:0)) < (db*5-(rb?40:0));
    });
    int bestColPos=-1,bestColOre=-1,bestColD=99999;
    for(int ore:freeOres) {
        int best=-1,bd=99999;
        for(int n:neighbors(ore)) if(ctx.reservedCell[n]<=(int)o.round && fastCanBuild(o,Collector,n,ore)) {
            int d=distance(n,mainBase); if(d<bd){bd=d;best=n;}
        }
        if(best>=0 && bd<bestColD){bestColD=bd;bestColPos=best;bestColOre=ore;}
    }
    int bridgeBPos=-1;
    if(wantEco && bestColPos<0 && !freeOres.empty() && o.round-lastBridgeR>=11) {
        int bestSc=-1e9;
        for(int p=0;p<2500;++p) {
            int db=distance(p,mainBase);
            if(db<4||db>22||ctx.reservedCell[p]>(int)o.round) continue;
            if(!fastCanBuild(o,Beacon,p)) continue;
            int unlock=0;
            for(int ore:freeOres) for(int n:neighbors(ore)) if(distance(n,p)<=5){unlock++;break;}
            int nearD=999; for(int ore:freeOres) nearD=std::min(nearD,distance(ore,p));
            int sc=unlock*40-nearD*6-db;
            if(sc>bestSc){bestSc=sc;bridgeBPos=p;}
        }
    }
    if(wantEco && bestColPos>=0 && (brawler ? (o.round%3==0 && ctx.money>=110) : (o.round%2==0)) && ctx.money-prices[Collector]>=reserve) {
        doBuild(ctx,Collector,bestColPos,bestColOre); lastOreTry[bestColOre]=o.round;
    } else if(wantEco && bestColPos<0 && bridgeBPos>=0 && o.round-lastBridgeR>=16 && ctx.money-prices[Beacon]>=reserve) {
        doBuild(ctx,Beacon,bridgeBPos); lastBridgeR=o.round;
    }

    // Additional barracks/castles/towers from surplus above reserve
    int wantB=brawler?(o.round<20?3:4):(o.round<25?1:(o.age==1?2:(o.age==2?4:(ctx.money>300?7:5))));
    if(brawler && ctx.nBarracks<3 && ctx.money>=prices[Barracks]) {
        int p=findBuildSpot(o,ctx.reservedCell,Barracks,mainBase,11,4);
        if(p>=0) doBuild(ctx,Barracks,p);
    }
    if(ctx.nBarracks<wantB && ctx.money>=prices[Barracks]+reserve+60) {
        int p=findBuildSpot(o,ctx.reservedCell,Barracks,mainBase,(ctx.money>500?15:9),4);
        if(p>=0) doBuild(ctx,Barracks,p);
    }
    if(o.age>=2 && ctx.nCastleDone>=1 && ctx.nCastleAny<(o.age>=3?4:2) && ctx.money>=prices[Castle]+reserve+(o.age>=3?120:80)) {
        int p=findBuildSpot(o,ctx.reservedCell,Castle,mainBase,13,4);
        if(p>=0) doBuild(ctx,Castle,p);
    }
    if(ctx.nTower<1 && ctx.money>=prices[Tower]+reserve+160) {
        int p=findBuildSpot(o,ctx.reservedCell,Tower,mainBase,8,3);
        if(p>=0) doBuild(ctx,Tower,p);
    }

    int homeThreat=0;
    for(int j:ctx.enemyUnits) if(distance(o.units[j].pos,mainBase)<=14) homeThreat++;
    int trainFloor = homeThreat>=4 ? (techFund/2) : reserve;
    int scouts=0; for(int i:ctx.myUnits) if(o.units[i].kind==Scout) scouts++;

    std::vector<int> prodOrder;
    for(size_t bi=0;bi<o.buildings.size();++bi) { auto& b=o.buildings[bi]; if(b.team==o.me&&b.hp>0&&b.left==0&&b.kind==Castle) prodOrder.push_back((int)bi); }
    for(size_t bi=0;bi<o.buildings.size();++bi) { auto& b=o.buildings[bi]; if(b.team==o.me&&b.hp>0&&b.left==0&&b.kind==Barracks) prodOrder.push_back((int)bi); }
    for(int bIdx:prodOrder) {
        auto& b=o.buildings[bIdx];
        if(b.queue>=3) continue;
        if(ctx.pop>=effCap) break;
        int k=Shield;
        if(b.kind==Castle) k=Knight;
        else {
            int ekKnight=0, ekArcher=0, ekInf=0;
            for(size_t i=0;i<o.units.size();++i) if(o.units[i].team!=o.me) {
                int kk=o.units[i].kind;
                if(kk==Knight||kk==Rider) ekKnight++;
                else if(kk==Archer||kk==Gunner) ekArcher++;
            }
            for(auto& ms:o.last_seen) if(o.round-ms.round<50) {
                if(ms.kind==Knight||ms.kind==Rider) ekKnight++;
                else if(ms.kind==Archer||ms.kind==Gunner) ekArcher++;
            }
            int pick=(o.round*5 + b.id*3 + b.queue*7)%12;
            if(ekKnight>=3 && ekKnight>=ekArcher/2) {
                // Spear-heavy anti-cavalry mix
                if(pick<8) k=Spear; else if(pick<11) k=Archer; else k=Shield;
            } else if(ekArcher>=4 && ekArcher>ekKnight) {
                // anti-archer: shields + ballistas sniping from range 6
                if(o.age>=2) { if(pick<4) k=Ballista; else if(pick<9) k=Shield; else k=Spear; }
                else { if(pick<7) k=Shield; else k=Archer; }
            } else if(o.age>=3 && (o.mask&(1<<Powder))) {
                if(pick<4) k=Gunner; else if(pick<7) k=Spear; else if(pick<10) k=Shield; else k=Archer;
            } else if(o.age>=2) {
                if(pick<3) k=Ballista; else if(pick<6) k=Shield; else if(pick<9) k=Archer; else k=Spear;
            } else {
                if(pick<5) k=Spear; else if(pick<9) k=Archer; else k=Shield;
            }
        }
        if(!o.unlocked(k)) k=Shield;
        if(b.kind==Barracks && b.queue==0 && scouts<2 && o.round<100) k=Scout;
        int cost=prices[k];
        if(b.kind==Castle) {
            if(ctx.money-cost<trainFloor || ctx.pop+weight(k)>effCap) continue; // Castle only trains Knights, never fallback to Spear
        } else if(ctx.money-cost < trainFloor) {
            k=Spear; cost=prices[k];
        }
        if(!o.unlocked(k)) k=Spear,cost=prices[k];
        if(ctx.money-cost < trainFloor || ctx.pop+weight(k)>effCap) continue;
        c.train(b.id,k); ctx.money-=cost; ctx.pop+=weight(k);
        if(k==Scout) scouts++;
    }
}

void micro(Ctx& ctx) {
    const Obs& o=*ctx.o; Commands& c=*ctx.c;
    std::vector<bool> blocked;
    buildBlocked(o,blocked);
    int mainBase=ctx.ownBasePos.empty()?o.bases[o.me]:ctx.ownBasePos[0];

    int defBase=mainBase, homeEnemies=0;
    for(int bp:ctx.ownBasePos) {
        int n=0; for(int j:ctx.enemyUnits) if(distance(o.units[j].pos,bp)<=14) n++;
        if(n>homeEnemies){homeEnemies=n;defBase=bp;}
    }
    int S=(int)o.sites.size();
    std::vector<std::vector<int>> sField(S);
    std::vector<int> sEn(S,0), sEnAll(S,0), sFr(S,0);
    for(int si=0;si<S;++si) {
        auto& s=o.sites[si];
        std::vector<int> goals;
        for(int p=0;p<2500;++p) {
            int d=std::min(distance(p,s.pos), s.second>=0?distance(p,s.second):999);
            if(d<=2 && !blocked[p]) goals.push_back(p);
        }
        flowField(blocked,goals,sField[si]);
        for(int j:ctx.enemyUnits) {
            int d=std::min(distance(o.units[j].pos,s.pos), s.second>=0?distance(o.units[j].pos,s.second):999);
            if(d<=3)sEn[si]++; if(d<=9)sEnAll[si]++;
        }
        for(int j:ctx.myUnits) {
            int d=std::min(distance(o.units[j].pos,s.pos), s.second>=0?distance(o.units[j].pos,s.second):999);
            if(d<=2)sFr[si]++;
        }
    }
    int focusS=-1; double bestFs=1e18;
    int secondS=-1; double secondSc=1e18;
    for(int si=0;si<S;++si) {
        auto& s=o.sites[si];
        int dSite=distance(mainBase,s.pos);
        double sc=dSite*1.0 + sEnAll[si]*7 + sFr[si];
        if(s.owner==o.me) sc+=(sEn[si]>0?-45:(dSite<20?10:50)); else if(s.owner>=0) sc-=10;
        if(sc<bestFs){secondS=focusS;secondSc=bestFs;focusS=si;bestFs=sc;}
        else if(sc<secondSc){secondS=si;secondSc=sc;}
    }
    // FFA (4+ players or multiple enemy teams) favor nearest shrines heavily
    int enemyTeams=0; { bool seen[8]={false,false,false,false,false,false,false,false}; for(auto& b:o.buildings) if(b.team!=o.me && b.team>=0 && b.team<8 && !seen[b.team]){seen[b.team]=true;enemyTeams++;} }
    bool allOwned=S>0; for(auto& s:o.sites) if(s.owner!=o.me) allOwned=false;
    int eBase=-1,ebd=99999;
    for(size_t i=0;i<o.bases.size();++i) {
        if(i<o.alive.size()&&!o.alive[i]) continue;
        bool mine=false; for(int bp:ctx.ownBasePos) if(bp==o.bases[i]) mine=true;
        if(mine)continue;
        int d=distance(mainBase,o.bases[i]); if(d<ebd){ebd=d;eBase=o.bases[i];}
    }
    std::vector<int> baseFld;
    if(eBase>=0) {
        std::vector<int> goals;
        for(int p=0;p<2500;++p) if(!blocked[p]&&distance(p,eBase)>=2&&distance(p,eBase)<=3) goals.push_back(p);
        flowField(blocked,goals,baseFld);
    }

    std::vector<int> occ(2500,0);
    for(auto& u:o.units) if(valid(u.pos)) occ[u.pos]=1;
    auto step1=[&](const Unit& u,int n)->bool{
        if(n<0||blocked[n]||occ[n]) return false;
        c.step(u.id,n); occ[n]=1; return true;
    };
    auto flowStep=[&](const Unit& u,const std::vector<int>& fld,int steps)->bool{
        int cur=u.pos,p1=-1,p2=-1;
        for(int s=0;s<steps;++s) {
            if(fld[cur]<=0||fld[cur]>=9999) break;
            int best=-1,bp=1e9;
            for(int n:neighbors(cur)) {
                if(blocked[n]||occ[n]||fld[n]>=fld[cur]) continue;
                int pen=fld[n]*20+(o.tiles[n]=='~'?40:(o.tiles[n]=='T'?6:0))+(n*5+u.id)%5;
                if(pen<bp){bp=pen;best=n;}
            }
            if(best<0) break;
            if(s==0)p1=best;else p2=best;
            cur=best;
            if(o.tiles[cur]=='~'||o.tiles[cur]=='T') break;
        }
        if(p1<0||occ[p1]||blocked[p1]) return false;
        if(p2>=0&&(occ[p2]||blocked[p2]||o.tiles[p1]=='~'||o.tiles[p1]=='T')) p2=-1;
        c.step(u.id,p1,p2); occ[p1]=1; if(p2>=0) occ[p2]=1;
        return true;
    };
    auto stepTowardUnit=[&](const Unit& u,int tp,bool allow2)->bool{
        int cur=u.pos,p1=-1,p2=-1;
        for(int s=0;s<(allow2?2:1);++s) {
            int best=-1,bd=distance(cur,tp);
            for(int n:neighbors(cur)) {
                if(blocked[n]||occ[n]) continue;
                int d=distance(n,tp);
                if(d>=distance(cur,tp)) continue;
                if(d<bd || best<0){bd=d;best=n;}
            }
            if(best<0) break;
            if(s==0)p1=best;else p2=best;
            cur=best;
            if(o.tiles[cur]=='~'||o.tiles[cur]=='T') break;
        }
        if(p1<0) return false;
        if(p2>=0&&(occ[p2]||o.tiles[p1]=='~'||o.tiles[p1]=='T')) p2=-1;
        c.step(u.id,p1,p2); occ[p1]=1; if(p2>=0) occ[p2]=1;
        return true;
    };

    static std::vector<int> waypoints;
    if(waypoints.empty()) {
        for(int gy:{4,13,22,31,40,46}) for(int gx:{4,13,22,31,40,46}) {
            int best=-1,bd=999;
            for(int dy=-3;dy<=3;++dy) for(int dx=-3;dx<=3;++dx) {
                int x=gx+dx,y=gy+dy; if(x<0||x>=50||y<0||y>=50) continue;
                int p=y*50+x; if(!blocked[p]&&distance(p,gy*50+gx)<bd){bd=distance(p,gy*50+gx);best=p;}
            }
            if(best>=0) waypoints.push_back(best);
        }
    }

    for(int idx:ctx.myUnits) {
        const Unit& u=o.units[idx];
        int k=u.kind, rng=unitRange(o,k);
        bool melee=(k==Spear||k==Shield||k==Scout||k==Sapper||k==Knight);
        bool backline=(k==Archer||k==Ballista||k==Gunner||k==Rider||k==Trebuchet);

        if(k==Scout) {
            int ne=-1,nd=999; for(int j:ctx.enemyUnits){int d=distance(u.pos,o.units[j].pos);if(d<nd){nd=d;ne=j;}}
            if(ne>=0 && nd<=5) {
                int bn=-1,bs=nd; for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]&&distance(n,o.units[ne].pos)>bs){bs=distance(n,o.units[ne].pos);bn=n;}
                if(bn>=0){step1(u,bn);continue;}
            }
            if(!waypoints.empty()) {
                int wi=(int)((u.id*7+o.round/25)%waypoints.size());
                std::vector<int> wf; flowField(blocked,{waypoints[wi]},wf);
                if(flowStep(u,wf,2)) continue;
            }
            continue;
        }
        if(k==Medic) {
            bool heal=false;
            for(int j:ctx.myUnits){const Unit& v=o.units[j]; if(v.kind!=Medic&&distance(v.pos,u.pos)<=2&&veteranStat(v.kind,health[v.kind],o.mask)-v.hp>5) heal=true;}
            if(heal) continue;
            continue; // stay with army, auto-heal
        }

        // Early home defense priority on significant raids
        if(homeEnemies>=6 && distance(u.pos,defBase)<=22) {
            int threat=-1, tScore=1e9;
            for(int j:ctx.enemyUnits) if(ctx.isVis(o.units[j].pos)) {
                int db=distance(o.units[j].pos,defBase); if(db>16) continue;
                int sc=db*10 + distance(u.pos,o.units[j].pos);
                if(sc<tScore){tScore=sc;threat=j;}
            }
            if(threat>=0) {
                const Unit& e=o.units[threat];
                int d=distance(u.pos,e.pos), ur=unitRange(o,u.kind);
                bool rShoot=!(u.kind==Gunner&&u.ready>0)&&!(u.kind==Trebuchet&&u.ready>0);
                if(shootRangeOk(u.kind,d,ur) && rShoot) { c.attack(u.id,e.id); continue; }
                if(u.kind==Knight||u.kind==Rider) {
                    int p1=-1,p2=-1,cur=u.pos;
                    for(int s=0;s<2;++s){int best=-1,bd=distance(cur,e.pos);for(int n:neighbors(cur)) if(!blocked[n]&&!occ[n]&&distance(n,e.pos)<bd){bd=distance(n,e.pos);best=n;} if(best<0)break; if(s==0)p1=best;else p2=best;cur=best;}
                    if(p1>=0) {
                        if(p2>=0&&(occ[p2]||o.tiles[p1]=='~'||o.tiles[p1]=='T'))p2=-1;
                        occ[u.pos]=0;occ[p1]=1;if(p2>=0)occ[p2]=1;
                        c.step_attack(u.id,p1,e.id,p2); continue;
                    }
                }
                // Ballistas stay at range and shoot; others advance
                if(u.kind==Ballista && shootRangeOk(u.kind,d,ur)) continue;
                if(stepTowardUnit(u,e.pos,false)) continue;
                continue;
            }
        }

        // Nearest enemy to me
        int nearE=-1,neD=999;
        for(int j:ctx.enemyUnits) if(ctx.isVis(o.units[j].pos)) {
            int d=distance(u.pos,o.units[j].pos); if(d<neD){neD=d;nearE=j;}
        }

        // Ballistas prefer enemy units/siege in range 6 (they outrange archers)
        int shootT=-1; double bs=1e18;
        for(int j:ctx.enemyUnits) {
            const Unit& e=o.units[j];
            if(!ctx.isVis(e.pos)) continue;
            int d=distance(u.pos,e.pos);
            if(!shootRangeOk(k,d,rng)) continue;
            int cd=counterDamage(k,e.kind,combatPower(k,o.mask));
            double sc=e.hp*0.15 + d*4 - (cd>=attackPower[k]*1.4?25:0);
            if(k==Ballista||k==Trebuchet) { sc=d*6+e.hp*0.1 - (e.kind==Ballista||e.kind==Trebuchet||e.kind==Gunner?30:0); }
            if(sc<bs){bs=sc;shootT=j;}
        }
        bool readyShoot = !(k==Gunner&&u.ready>0) && !(k==Trebuchet&&u.ready>0);
        bool siegeB = (k==Sapper||k==Ballista||k==Trebuchet);

        // Choose building in range
        int shootB=-1;
        double bbs=1e18;
        for(int bi:ctx.enemyBuilds) {
            const Building& b=o.buildings[bi];
            if(b.team==o.me||b.hp<=0) continue;
            int dRaw=distance(u.pos,b.pos);
            int dEff=std::max(0, dRaw - radius(b.kind));
            bool ok = melee ? (dEff<=1) : (k==Trebuchet ? (dRaw>=4 && dEff<=rng) : (dEff>=1 && dEff<=rng));
            if(!ok||b.kind==Wall) continue;
            double v=b.hp*0.001 - (b.kind==Base?0.5:0);
            if(v<bbs){bbs=v;shootB=bi;}
        }

        // Backline stand-off & kiting rules
        if(backline) {
            if(shootT>=0 && readyShoot && neD>=(k==Ballista?3:2)) { c.attack(u.id,o.units[shootT].id); continue; }
            if(shootT>=0 && readyShoot && (k==Archer||k==Gunner)) { c.attack(u.id,o.units[shootT].id); continue; }
            int dangerR = k==Ballista?4:(k==Gunner?3:2);
            if(nearE>=0 && neD<dangerR) {
                int bn=-1,bestScore=-1e9;
                for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]) {
                    int dd=distance(n,o.units[nearE].pos);
                    int sc=dd*10 - distance(n,mainBase);
                    if(sc>bestScore){bestScore=sc;bn=n;}
                }
                if(bn>=0 && step1(u,bn)) continue;
            }
            if(shootT>=0 && readyShoot) { c.attack(u.id,o.units[shootT].id); continue; }
            if(shootB>=0 && readyShoot) { c.attack(u.id,o.buildings[shootB].id); continue; }
            if(nearE>=0 && neD<=12) {
                int ideal = k==Ballista?5:(k==Trebuchet?7:rng);
                if(neD>ideal) { if(stepTowardUnit(u,o.units[nearE].pos,fast(k))) continue; }
                else continue;
            }
        }

        bool inCaptureZone=false;
        for(int si=0;si<S;++si) if(sField[si][u.pos]==0) {
            if(o.sites[si].owner!=o.me || sEn[si]>0) inCaptureZone=true;
        }
        if(inCaptureZone) {
            if(shootB>=0 && (k==Sapper||k==Ballista||k==Trebuchet||k==Knight) && readyShoot) c.attack(u.id,o.buildings[shootB].id);
            continue;
        }

        // Frontline & melee logic
        if(shootB>=0 && shootT<0 && (k==Sapper||k==Knight||k==Spear||k==Shield)) {
            c.attack(u.id,o.buildings[shootB].id); continue;
        }
        if(shootT>=0 && readyShoot) { c.attack(u.id,o.units[shootT].id); continue; }

        // Knight siege hunting
        if(k==Knight) {
            int st=-1,sd=999;
            for(int j:ctx.enemyUnits) if(ctx.isVis(o.units[j].pos)) {
                auto& e=o.units[j];
                if(e.kind==Ballista||e.kind==Trebuchet||e.kind==Gunner) {int d=distance(u.pos,e.pos); if(d<sd){sd=d;st=j;}}
            }
            if(st>=0 && sd<=20) {
                int p1=-1,p2=-1,cur=u.pos;
                for(int s=0;s<2;++s){int best=-1,bd=distance(cur,o.units[st].pos);for(int n:neighbors(cur)) if(!blocked[n]&&!occ[n]&&distance(n,o.units[st].pos)<bd){bd=distance(n,o.units[st].pos);best=n;} if(best<0)break; if(s==0)p1=best;else p2=best;cur=best;}
                if(p1>=0) {
                    if(p2>=0&&(occ[p2]||o.tiles[p1]=='~'||o.tiles[p1]=='T'))p2=-1;
                    occ[u.pos]=0;occ[p1]=1;if(p2>=0)occ[p2]=1;
                    c.step_attack(u.id,p1,o.units[st].id,p2); continue;
                }
            }
        }

        // Home urgent defense: intercept the enemy closest to our base, not closest to self
        if(homeEnemies>0) {
            int threat=-1, bestD=999;
            for(int j:ctx.enemyUnits) if(ctx.isVis(o.units[j].pos)) {
                int db=distance(o.units[j].pos,defBase);
                if(db>16) continue;
                int sc=db*10 + distance(u.pos,o.units[j].pos);
                if(sc<bestD){bestD=sc;threat=j;}
            }
            if(threat>=0) {
                const Unit& e=o.units[threat];
                int d=distance(u.pos,e.pos);
                if(shootRangeOk(k,d,rng) && readyShoot) { c.attack(u.id,e.id); continue; }
                if(k==Knight||k==Rider) {
                    int p1=-1,p2=-1,cur=u.pos;
                    for(int s=0;s<2;++s){int best=-1,bd=distance(cur,e.pos);for(int n:neighbors(cur)) if(!blocked[n]&&!occ[n]&&distance(n,e.pos)<bd){bd=distance(n,e.pos);best=n;} if(best<0)break; if(s==0)p1=best;else p2=best;cur=best;}
                    if(p1>=0) {
                        if(p2>=0&&(occ[p2]||o.tiles[p1]=='~'||o.tiles[p1]=='T'))p2=-1;
                        occ[u.pos]=0;occ[p1]=1;if(p2>=0)occ[p2]=1;
                        c.step_attack(u.id,p1,e.id,p2); continue;
                    }
                }
                if(stepTowardUnit(u,e.pos,false)) continue;
                continue;
            }
        }
        // Knights prioritize hunting enemy Archers/Gunners with 2-step mobile attacks
        if(k==Knight && nearE>=0 && neD<=7) {
            int kt=-1; double ksc=1e9;
            for(int j:ctx.enemyUnits) if(ctx.isVis(o.units[j].pos)) {
                const Unit& e=o.units[j];
                int d=distance(u.pos,e.pos); if(d>14) continue;
                double sc=d*5;
                if(e.kind==Archer||e.kind==Gunner||e.kind==Medic||e.kind==Rider||e.kind==Ballista||e.kind==Trebuchet) sc-=45;
                if(e.kind==Spear) sc+=20;
                if(sc<ksc){ksc=sc;kt=j;}
            }
            if(kt>=0) {
                const Unit& e=o.units[kt];
                if(distance(u.pos,e.pos)==1) { c.attack(u.id,e.id); continue; }
                int p1=-1,p2=-1,cur=u.pos;
                for(int s=0;s<2;++s){int best=-1,bd=distance(cur,e.pos);for(int n:neighbors(cur)) if(!blocked[n]&&!occ[n]&&distance(n,e.pos)<bd){bd=distance(n,e.pos);best=n;} if(best<0)break; if(s==0)p1=best;else p2=best;cur=best;}
                if(p1>=0) {
                    if(p2>=0&&(occ[p2]||o.tiles[p1]=='~'||o.tiles[p1]=='T'))p2=-1;
                    occ[p1]=1;if(p2>=0)occ[p2]=1;
                    c.step_attack(u.id,p1,e.id,p2); continue;
                }
            }
        }

        // Engage close enemies for melee
        if(nearE>=0 && neD<=4 && melee) {
            if(k==Knight && stepTowardUnit(u,o.units[nearE].pos,true)) {
                // last command was step; keep as is for reliability
                continue;
            }
            if(stepTowardUnit(u,o.units[nearE].pos,false)) continue;
            continue;
        }

        // Group advance to objective once massed or later game
        int fighters=0; for(int j:ctx.myUnits) if(o.units[j].kind!=Medic&&o.units[j].kind!=Scout) fighters++;
        // One-third home guard until midgame; rest contest shrines early to deny enemy shrine snowball
        int enemyBaseHp=-1;
        for(int bi:ctx.enemyBuilds) { auto& bb=o.buildings[bi]; if(bb.kind==Base && bb.hp>0) enemyBaseHp = enemyBaseHp<0?bb.hp:std::min(enemyBaseHp,bb.hp); }
        bool lowEnemyBase = (enemyBaseHp>=0 && enemyBaseHp<1200);
        bool pushDetach = (eBase>=0 && !baseFld.empty() && fighters>=20 && (allOwned || lowEnemyBase) && (allOwned ? (u.id%2==0) : (u.id%10)<8));
        if(pushDetach) {
            if(baseFld[u.pos]>0) flowStep(u,baseFld,fast(k)?2:1);
            continue;
        }
        bool guardHome = (u.id%3==0 && fighters<20 && o.round<240);
        if(guardHome) {
            int dh=distance(u.pos,mainBase);
            if(dh<=12) continue;
            int bn=-1,bd=dh; for(int n:neighbors(u.pos)) if(!blocked[n]&&!occ[n]&&distance(n,mainBase)<bd){bd=distance(n,mainBase);bn=n;}
            if(bn>=0){step1(u,bn);}
            continue;
        }
        // Garrison safe owned shrines (up to 5 inside zone); remaining units capture next or push base
        bool guarding=false;
        for(int si=0;si<S;++si) if(sField[si][u.pos]==0 && o.sites[si].owner==o.me && sEn[si]==0 && sFr[si]<=5) guarding=true;
        if(guarding) continue;
        if(S>0) {
            int useS=-1; double bs=1e18;
            for(int si=0;si<S;++si) {
                if(sField[si][u.pos]>=9999) continue;
                double sc=distance(u.pos,o.sites[si].pos) + sEnAll[si]*9 + (o.sites[si].owner==o.me?40:0) + sFr[si]*4;
                if(sc<bs){bs=sc;useS=si;}
            }
            if(useS>=0 && sField[useS][u.pos]>0) {
                if(flowStep(u,sField[useS],fast(k)?2:1)) continue;
                continue;
            }
            if(useS>=0 && sField[useS][u.pos]==0) {
                // inside an enemy/unowned zone: stay inside and fight to clear/capture
                continue;
            }
        }
        if(!baseFld.empty() && eBase>=0) {
            if(baseFld[u.pos]>0) flowStep(u,baseFld,fast(k)?2:1);
        }
    }

}

void macroF(Ctx& ctx) {
    const Obs& o=*ctx.o; Commands& c=*ctx.c;
    int mainBase=ctx.ownBasePos.empty()?o.bases[o.me]:ctx.ownBasePos[0];
    int effCap=std::min(o.cap,o.age==1?45:(o.age==2?75:110));
    enum {G_NONE=0,G_UP1,G_CASTLE,G_UP3,G_ACAD,G_TECH};
    static int techFund=0;
    int gType=G_NONE, techPick=-1, goalCost=0, rate=10;
    if(o.age==1&&o.upgrade==0&&o.round>=18){gType=G_UP1;goalCost=280;rate=(o.round>55?13:10);}
    else if(o.age==2&&o.upgrade==0&&ctx.nCastleAny==0){gType=G_CASTLE;goalCost=260;rate=12;}
    else if(o.age==2&&o.upgrade==0&&ctx.nCastleDone>0){gType=G_UP3;goalCost=520;rate=14;}
    else if(o.age>=3&&ctx.nAcadAny<1){gType=G_ACAD;goalCost=prices[Academy];rate=10;}
    else if(o.age>=3&&o.research<0){
        if(!(o.mask&(1<<Powder)))techPick=Powder;
        else if(!(o.mask&(1<<Veterans)))techPick=Veterans;
        if(techPick>=0){gType=G_TECH;goalCost=tech_price(techPick);rate=11;}
    }
    if(ctx.money<techFund)techFund=ctx.money;
    rate=std::max(5,std::min(rate,std::max(6,o.income)*35/100));
    techFund=goalCost>0?std::min(goalCost,techFund+rate):0;
    int reserve=techFund;
    bool goalDone=false;
    if(gType==G_UP1&&ctx.money>=280){ctx.money-=280;c.upgrade();goalDone=true;}
    else if(gType==G_UP3&&o.upgrade==0&&ctx.money>=520){ctx.money-=520;c.upgrade();goalDone=true;}
    else if(gType==G_TECH&&techPick>=0&&o.can_research(techPick)&&ctx.money>=goalCost){ctx.money-=goalCost;c.research(techPick);goalDone=true;}
    else if(gType==G_CASTLE&&ctx.money>=prices[Castle]){int p=findBuildSpot(o,ctx.reservedCell,Castle,mainBase,9,4);if(p>=0){doBuild(ctx,Castle,p);goalDone=true;}}
    else if(gType==G_ACAD&&ctx.money>=prices[Academy]){int p=findBuildSpot(o,ctx.reservedCell,Academy,mainBase,11,4);if(p>=0){doBuild(ctx,Academy,p);goalDone=true;}}
    if(goalDone)techFund=0;
    reserve=techFund;
    if(ctx.nBarracks<1&&ctx.money>=prices[Barracks]){int p=findBuildSpot(o,ctx.reservedCell,Barracks,mainBase,9,4);if(p>=0)doBuild(ctx,Barracks,p);}
    int wantB=o.round<14?2:(o.age==1?2:(o.age==2?4:(ctx.money>300?7:5)));
    if(ctx.nBarracks<wantB&&ctx.money>=prices[Barracks]+(ctx.nBarracks<2&&o.round<14?0:reserve+40)){int p=findBuildSpot(o,ctx.reservedCell,Barracks,mainBase,ctx.money>500?15:9,4);if(p>=0)doBuild(ctx,Barracks,p);}

    int targetCol=std::min(14,4+o.round/20);
    bool wantEco=(ctx.activeCol+ctx.buildingCol)<targetCol;
    static std::unordered_map<int,int> lastOreTry;
    static int lastBridgeR=-100, expReadyAt=0;
    std::vector<int> freeOres;
    for(auto& kv:oreStore()){
        const Ore& m=kv.second;
        if(m.left==0||m.owner>=0)continue;
        bool occ=false;for(int oo:ctx.occOres)if(oo==m.pos)occ=true;
        if(occ)continue;
        auto it=lastOreTry.find(m.pos);
        if(it!=lastOreTry.end()&&o.round-it->second<20)continue;
        if(distance(m.pos,mainBase)>34)continue;
        freeOres.push_back(m.pos);
    }
    std::sort(freeOres.begin(),freeOres.end(),[&](int a,int b){
        int da=distance(a,mainBase),db=distance(b,mainBase);
        int ra=o.tiles[a]=='*',rb=o.tiles[b]=='*';
        return da*5-(ra?40:0)<db*5-(rb?40:0);
    });
    int bestColPos=-1,bestColOre=-1,bestColD=99999;
    for(int ore:freeOres){
        int best=-1,bd=99999;
        for(int n:neighbors(ore))if(ctx.reservedCell[n]<=(int)o.round&&fastCanBuild(o,Collector,n,ore)){int d=distance(n,mainBase);if(d<bd){bd=d;best=n;}}
        if(best>=0&&bd<bestColD){bestColD=bd;bestColPos=best;bestColOre=ore;}
    }
    int bridgeBPos=-1;
    if(wantEco&&bestColPos<0&&!freeOres.empty()&&o.round-lastBridgeR>=16){
        int bestSc=-1e9;
        for(int p=0;p<2500;++p){
            int db=distance(p,mainBase);
            if(db<4||db>22||ctx.reservedCell[p]>(int)o.round)continue;
            if(!fastCanBuild(o,Beacon,p))continue;
            int unlock=0;for(int ore:freeOres)for(int n:neighbors(ore))if(distance(n,p)<=5){unlock++;break;}
            int nearD=999;for(int ore:freeOres)nearD=std::min(nearD,distance(ore,p));
            int sc=unlock*40-nearD*6-db;
            if(sc>bestSc){bestSc=sc;bridgeBPos=p;}
        }
    }
    int expCost=(wantEco&&bestColPos>=0)?prices[Collector]:(bridgeBPos>=0?prices[Beacon]:0);
    bool expPending=(expCost>0&&o.round>=expReadyAt);
    if(expPending){
        if(ctx.money-expCost>=techFund){
            if(bestColPos>=0){doBuild(ctx,Collector,bestColPos,bestColOre);lastOreTry[bestColOre]=o.round;}
            else{doBuild(ctx,Beacon,bridgeBPos);lastBridgeR=o.round;}
            expReadyAt=o.round+12;expPending=false;
        }
    }
    if(o.age>=2&&ctx.nCastleDone>=1&&ctx.nCastleAny<(o.age>=3?3:2)&&ctx.money>=prices[Castle]+reserve+(o.age>=3?130:250)){int p=findBuildSpot(o,ctx.reservedCell,Castle,mainBase,12,4);if(p>=0)doBuild(ctx,Castle,p);}
    if(ctx.nTower<1&&ctx.money>=prices[Tower]+reserve+160){int p=findBuildSpot(o,ctx.reservedCell,Tower,mainBase,8,3);if(p>=0)doBuild(ctx,Tower,p);}

    int homeThreat=0;for(int j:ctx.enemyUnits)if(distance(o.units[j].pos,mainBase)<=14)homeThreat++;
    int trainFloor = reserve;
    int scouts=0;for(int i:ctx.myUnits)if(o.units[i].kind==Scout)scouts++;
    std::vector<int> prodOrder;
    for(size_t bi=0;bi<o.buildings.size();++bi){auto& b=o.buildings[bi];if(b.team==o.me&&b.hp>0&&b.left==0&&b.kind==Castle)prodOrder.push_back((int)bi);}
    for(size_t bi=0;bi<o.buildings.size();++bi){auto& b=o.buildings[bi];if(b.team==o.me&&b.hp>0&&b.left==0&&b.kind==Barracks)prodOrder.push_back((int)bi);}
    for(int bIdx:prodOrder){
        auto& b=o.buildings[bIdx];
        if(b.queue>=3||ctx.pop>=effCap)continue;
        int k=Shield;
        if(b.kind==Castle)k=Knight;
        else{
            int ekK=0,ekA=0;
            for(auto& u:o.units)if(u.team!=o.me){if(u.kind==Knight||u.kind==Rider)ekK++;else if(u.kind==Archer||u.kind==Gunner)ekA++;}
            for(auto& ms:o.last_seen)if(o.round-ms.round<50){if(ms.kind==Knight||ms.kind==Rider)ekK++;else if(ms.kind==Archer||ms.kind==Gunner)ekA++;}
            int pick=(o.round*5+b.id*3+b.queue*7)%12;
            if(ekK>=4&&ekK>=ekA/2){if(pick<8)k=Spear;else if(pick<11)k=Archer;else k=Shield;}
            else if(ekA>=4&&ekA>ekK){
                if(o.age>=2){if(pick<4)k=Ballista;else if(pick<9)k=Shield;else k=Spear;}
                else{if(pick<7)k=Shield;else k=Archer;}
            }
            else if(o.age>=3&&(o.mask&(1<<Powder))){if(pick<4)k=Gunner;else if(pick<7)k=Spear;else if(pick<10)k=Shield;else k=Archer;}
            else if(o.age>=2){if(pick<3)k=Ballista;else if(pick<6)k=Shield;else if(pick<9)k=Archer;else k=Spear;}
            else{if(pick<5)k=Spear;else if(pick<9)k=Archer;else k=Shield;}
            if(b.queue==0&&scouts<2&&o.round<100)k=Scout;
        }
        if(!o.unlocked(k))k=Spear;
        int cost=prices[k];
        if(b.kind==Castle || k==Ballista || k==Gunner){if(ctx.money-cost<trainFloor)continue;}
        else if(ctx.money-cost<trainFloor){k=Spear;cost=prices[k];}
        if(ctx.money-cost<trainFloor||ctx.pop+weight(k)>effCap)continue;
        c.train(b.id,k);ctx.money-=cost;ctx.pop+=weight(k);
        if(k==Scout)scouts++;
    }
}

} // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    Ctx ctx;
    ctx.init(o,c);
    macroF(ctx);
    micro(ctx);


}
