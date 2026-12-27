#include "arena_sdk.hpp"
using namespace arena;
namespace {
constexpr int N=2500;
constexpr int MAXORD=512;
constexpr int MAXU=1024;
struct Plan { int role; int site; int eIdx; int bIdx; int mode; bool stay; };
struct SiteData { int pos,second,owner,claim,progress; int st[64]; int nst; bool target; int need; int pri; int eNear; };
struct LastOrder { int op,a,b,c,actorKind; };
struct Bot {
    bool pass[N];
    bool extra[N];
    int seen[N], bdist[N], prevNode[N], que[N], stamp;
    int pathBuf[N];
    bool banTrain[21][21];
    bool badBuild[21][N];
    int trainCycle;
    LastOrder lastOrd[MAXORD];
    int lastLen;
    Plan plans[256];
    int ownIdx[MAXU], nOwn;
    int enemyIdx[MAXU], nEnemy;
    int enemyBIdx[MAXU], nEnemyB;
    int enemyBasePos[8], nEnemyBase;
    SiteData sd[3];
    int nSites;
    int myBase;
    int armyCount;
    bool baseThreat;
    int threatCount;
    int dbgReach, dbgCand, dbgStep;
    bool attacking;
    int rallySite;
    int rallyPos;
    int savedPot;

    Bot() : stamp(0), trainCycle(0), lastLen(0), nOwn(0), nEnemy(0), nEnemyB(0), nEnemyBase(0), nSites(0), myBase(0), armyCount(0), baseThreat(false), threatCount(0), attacking(false), rallySite(-1), rallyPos(0), savedPot(0) {
        for(int i=0;i<N;i++){ pass[i]=false; extra[i]=false; seen[i]=0; bdist[i]=0; prevNode[i]=-1; }
        for(int i=0;i<21;i++) for(int j=0;j<21;j++) banTrain[i][j]=false;
        for(int i=0;i<21;i++) for(int j=0;j<N;j++) badBuild[i][j]=false;
        for(int i=0;i<MAXORD;i++) lastOrd[i]={0,0,0,0,0};
    }

    static int terrainBonus(char t){
        if(t=='^') return 5;
        if(t=='T') return 4;
        if(t=='.') return 2;
        return 0;
    }
    static int maxHpOf(int kind,int mask){
        if(kind<Spear||kind>Rider) return health[kind];
        return veteranStat(kind,health[kind],mask);
    }
    static int effRangeOf(int kind,int mask){
        int r=ranges[kind];
        if((mask&(1<<Powder))&&(kind==Archer||kind==Rider||kind==Gunner)) r++;
        return r;
    }
    static int kindValue(int k){
        if(k==Trebuchet) return 80;
        if(k==Medic) return 65;
        if(k==Gunner) return 60;
        if(k==Sapper) return 55;
        if(k==Knight) return 50;
        if(k==Ballista) return 50;
        if(k==Archer||k==Rider) return 38;
        if(k==Shield) return 32;
        if(k==Spear) return 26;
        if(k==Scout) return 22;
        return 10;
    }
    static int siteDist(const SiteData& s,int p){
        int d=distance(p,s.pos);
        if(s.second>=0){ int d2=distance(p,s.second); if(d2<d) d=d2; }
        return d;
    }
    static bool setupReady(const Unit& u){
        if(u.kind==Ballista) return u.stationary>=1;
        if(u.kind==Trebuchet) return u.stationary>=2;
        return true;
    }
    bool canHitUnit(const Unit& u,const Unit& e) const {
        int d=distance(u.pos,e.pos);
        if(d>effRangeOf(u.kind,curMask)) return false;
        if(u.kind==Trebuchet&&d<4) return false;
        return true;
    }
    bool canHitBuilding(const Unit& u,const Building& b) const {
        int d=distance(u.pos,b.pos);
        int mr=effRangeOf(u.kind,curMask)+radius(b.kind);
        if(d>mr) return false;
        if(u.kind==Trebuchet&&d<4) return false;
        return true;
    }
    int curMask;

    void fillPass(const Obs& o){
        for(int p=0;p<N;p++){
            pass[p]=valid(p)&&p<(int)o.tiles.size()&&walkableTerrain(o.tiles[p]);
        }
        for(size_t i=0;i<o.bases.size()&&i<o.alive.size();i++){
            if(!o.alive[i]) continue;
            int bp=o.bases[i];
            if(valid(bp)){
                pass[bp]=false;
                for(int q:neighbors(bp)) pass[q]=false;
            }
        }
        for(const auto& b:o.buildings){
            int r=radius(b.kind);
            if(r==0){ if(valid(b.pos)) pass[b.pos]=false; }
            else {
                for(int q=0;q<N;q++) if(distance(q,b.pos)<=r) pass[q]=false;
            }
        }
    }

    void collectLists(const Obs& o){
        nOwn=0; nEnemy=0; nEnemyB=0; nEnemyBase=0; nSites=(int)o.sites.size();
        if(nSites>3) nSites=3;
        if((int)o.bases.size()>o.me) myBase=o.bases[o.me]; else myBase=0;
        for(int i=0;i<(int)o.units.size()&&i<MAXU;i++){
            if(o.units[i].hp<=0) continue;
            if(o.units[i].team==o.me){ if(nOwn<256) ownIdx[nOwn++]=i; }
            else if(nEnemy<MAXU) enemyIdx[nEnemy++]=i;
        }
        for(int i=0;i<(int)o.buildings.size()&&i<MAXU;i++){
            if(o.buildings[i].hp<=0) continue;
            if(o.buildings[i].team!=o.me && nEnemyB<MAXU) enemyBIdx[nEnemyB++]=i;
        }
        for(int i=0;i<(int)o.bases.size()&&i<(int)o.alive.size()&&i<8;i++){
            if(i!=o.me&&o.alive[i]&&nEnemyBase<8) enemyBasePos[nEnemyBase++]=o.bases[i];
        }
        armyCount=0;
        for(int k=0;k<nOwn;k++){
            const Unit& u=o.units[ownIdx[k]];
            if(u.kind!=Medic) armyCount++;
        }
        baseThreat=false; threatCount=0;
        for(int i=0;i<nEnemy;i++){
            const Unit& e=o.units[enemyIdx[i]];
            if(distance(e.pos,myBase)<=12){ baseThreat=true; threatCount++; }
        }
    }

    void buildSiteData(const Obs& o){
        for(int i=0;i<nSites;i++){
            SiteData& s=sd[i];
            s.pos=o.sites[i].pos; s.second=o.sites[i].second;
            s.owner=o.sites[i].owner; s.claim=o.sites[i].claim; s.progress=o.sites[i].progress;
            s.nst=0; s.target=false; s.need=0; s.pri=0; s.eNear=0;
            for(int p=0;p<N;p++){
                if(!pass[p]) continue;
                if(distance(p,s.pos)<=2 || (s.second>=0&&distance(p,s.second)<=2)){
                    if(s.nst<64) s.st[s.nst++]=p;
                }
            }
            for(int j=0;j<nEnemy;j++){
                const Unit& e=o.units[enemyIdx[j]];
                if(siteDist(s,e.pos)<=5) s.eNear++;
            }
        }
    }

    int bfs(int start){
        stamp++;
        if(stamp>=2000000000){ for(int i=0;i<N;i++) seen[i]=0; stamp=1; }
        int head=0,tail=0;
        seen[start]=stamp; bdist[start]=0; prevNode[start]=-1; que[tail++]=start;
        while(head<tail){
            int p=que[head++];
            for(int q:neighbors(p)){
                if(seen[q]==stamp) continue;
                if(!pass[q]) continue;
                if(extra[q]) continue;
                seen[q]=stamp; bdist[q]=bdist[p]+1; prevNode[q]=p; que[tail++]=q;
            }
        }
        return tail;
    }

    int pathNext(int start,int goal,int maxSteps,int out[2]){
        if(goal==start) return 0;
        if(seen[goal]!=stamp) return 0;
        int len=0,cur=goal;
        while(cur!=start&&cur!=-1&&len<N){ pathBuf[len++]=cur; cur=prevNode[cur]; }
        if(cur!=start) return 0;
        int steps=(len<maxSteps?len:maxSteps);
        for(int i=0;i<steps;i++) out[i]=pathBuf[len-1-i];
        return steps;
    }

    void processIssues(const Obs& o){
        for(const auto& it:o.issues){
            if(it.index<0||it.index>=lastLen) continue;
            if(it.reason==Problem::Superseded||it.reason==Problem::Stopped) continue;
            LastOrder l=lastOrd[it.index];
            if(l.op==5){
                if(it.reason==Problem::Locked||it.reason==Problem::BadActor) banTrain[l.actorKind][l.b]=true;
            } else if(l.op==4){
                if(valid(l.b)) badBuild[l.a][l.b]=true;
            }
        }
    }

    void recordOrders(const Obs& o,const Commands& c){
        lastLen=(int)c.orders.size();
        if(lastLen>MAXORD) lastLen=MAXORD;
        for(int i=0;i<lastLen;i++){
            const Order& q=c.orders[i];
            LastOrder l; l.op=q.op; l.a=q.a; l.b=q.b; l.c=q.c; l.actorKind=0;
            if(q.op==5){
                for(const auto& b:o.buildings){ if(b.id==q.a){ l.actorKind=b.kind; break; } }
            }
            lastOrd[i]=l;
        }
    }

    int findCollectorSite(const Obs& o,int& outOre){
        int best=-1,bestOre=-1,bsc=1000000000;
        for(const auto& ore:o.ores){
            if(ore.left==0||ore.owner>=0) continue;
            if(!valid(ore.pos)) continue;
            bool rich=o.tiles[ore.pos]=='*';
            for(int p:neighbors(ore.pos)){
                if(badBuild[Collector][p]) continue;
                if(!o.can_build(Collector,p,ore.pos)) continue;
                int sc=distance(p,myBase)*8;
                if(rich) sc-=70;
                if(ore.owner==-1) sc-=8;
                sc-=terrainBonus(o.tiles[p])*2;
                for(int j=0;j<nEnemy;j++){
                    const Unit& e=o.units[enemyIdx[j]];
                    if(distance(p,e.pos)<=7) sc+=25;
                }
                if(sc<bsc){ bsc=sc; best=p; bestOre=ore.pos; }
            }
        }
        outOre=bestOre;
        return best;
    }

    int findBigSite(const Obs& o,int kind,int preferPos){
        int best=-1,bsc=1000000000;
        int r=radius(kind);
        for(int p=0;p<N;p++){
            if(badBuild[kind][p]) continue;
            char t=o.tiles[p];
            if(t!='.'&&t!='^') continue;
            if(r){
                bool ok=true;
                for(int q:neighbors(p)){ char u=o.tiles[q]; if(u!='.'&&u!='^'){ok=false;break;} }
                if(!ok) continue;
            }
            bool nearOre=false;
            for(const auto& ore:o.ores){ if(ore.left!=0&&distance(p,ore.pos)<=2){ nearOre=true; break; } }
            if(nearOre) continue;
            if(!o.can_build(kind,p)) continue;
            int sc=distance(p,preferPos)*22;
            sc-=terrainBonus(t)*4;
            for(int i=0;i<nSites;i++){
                int ds=distance(p,sd[i].pos);
                if(sd[i].second>=0){ int d2=distance(p,sd[i].second); if(d2<ds) ds=d2; }
                if(ds<=3) sc+=120;
                else if(ds<=5) sc+=25;
            }
            for(int j=0;j<nEnemy;j++){
                const Unit& e=o.units[enemyIdx[j]];
                if(distance(p,e.pos)<=8) sc+=80;
            }
            if(sc<bsc){ bsc=sc; best=p; }
        }
        return best;
    }

    int chooseUnitKind(const Obs& o,const Building& b,int spendable,int tempPop,int cap){
        int w[21]; for(int i=0;i<21;i++) w[i]=0;
        int total=0;
        int cnt[21]; for(int i=0;i<21;i++) cnt[i]=0;
        for(int k=0;k<nOwn;k++){ int kd=o.units[ownIdx[k]].kind; if(kd<21) cnt[kd]++; }
        total=nOwn;
        int eSpear=0,eShield=0,eArcher=0,eKnight=0,eRider=0,eGunner=0,eMedic=0,eSiege=0,eSapper=0;
        for(int j=0;j<nEnemy;j++){
            int kd=o.units[enemyIdx[j]].kind;
            if(kd==Spear) eSpear++; else if(kd==Shield) eShield++; else if(kd==Archer) eArcher++;
            else if(kd==Knight) eKnight++; else if(kd==Rider) eRider++; else if(kd==Gunner) eGunner++;
            else if(kd==Medic) eMedic++; else if(kd==Ballista||kd==Trebuchet) eSiege++; else if(kd==Sapper) eSapper++;
        }
        if(o.age==1){
            w[Spear]=30; w[Shield]=25; w[Archer]=25;
        } else if(o.age==2){
            w[Spear]=22; w[Shield]=22; w[Archer]=16; w[Knight]=20; w[Rider]=10; w[Medic]=6; w[Sapper]=4;
        } else {
            w[Spear]=12; w[Shield]=16; w[Archer]=10; w[Knight]=16; w[Rider]=8; w[Medic]=6;
            w[Sapper]=6; w[Gunner]=16; w[Ballista]=4; w[Trebuchet]=6;
        }
        if(eSpear){ w[Archer]+=eSpear*8; w[Rider]+=eSpear*6; w[Gunner]+=eSpear*5; }
        if(eShield){ w[Knight]+=eShield*8; w[Gunner]+=eShield*7; }
        if(eArcher){ w[Shield]+=eArcher*8; w[Knight]+=eArcher*5; }
        if(eKnight){ w[Spear]+=eKnight*9; }
        if(eRider){ w[Spear]+=eRider*6; w[Shield]+=eRider*6; }
        if(eGunner){ w[Knight]+=eGunner*10; }
        if(eMedic){ w[Knight]+=eMedic*4; w[Rider]+=eMedic*4; }
        if(eSiege){ w[Knight]+=eSiege*8; w[Rider]+=eSiege*6; }
        if(eSapper){ w[Archer]+=eSapper*6; w[Gunner]+=eSapper*4; }
        if(eMedic*8>total+2) w[Medic]=0;
        if(cnt[Medic]*10>total+5) w[Medic]=0;
        if(cnt[Trebuchet]>=2&&total<24) w[Trebuchet]=0;
        if(cnt[Trebuchet]>=4) w[Trebuchet]=0;
        if(cnt[Ballista]>=3) w[Ballista]=0;
        int best=-1,bestScore=-1000000000;
        for(int k=0;k<=Trebuchet;k++){
            if(w[k]<=0) continue;
            if(!o.unlocked(k)) continue;
            if(banTrain[b.kind][k]) continue;
            if(prices[k]>spendable) continue;
            if(tempPop+weight(k)>cap) continue;
            int sc=w[k]*100/(cnt[k]+1);
            if(sc>bestScore){ bestScore=sc; best=k; }
        }
        return best;
    }

    int chooseTech(const Obs& o,int nColl){
        if(o.age<3) return -1;
        bool mine=o.mask&(1<<Mining);
        bool vet=o.mask&(1<<Veterans);
        bool pow=o.mask&(1<<Powder);
        if(!mine&&nColl>=4) return Mining;
        if(!pow) return Powder;
        if(!vet) return Veterans;
        if(!mine) return Mining;
        return -1;
    }

    void economy(const Obs& o,Commands& c,int& budget){
        int nBarr=0,nBarrDone=0,nColl=0,nCastle=0,nCastleDone=0,nAcad=0,nAcadDone=0,nWork=0;
        int firstBarrPos=-1,firstBarrDonePos=-1;
        for(const auto& b:o.buildings){
            if(b.team!=o.me||b.hp<=0) continue;
            if(b.kind==Barracks){ nBarr++; if(b.left==0){ nBarrDone++; if(firstBarrDonePos<0) firstBarrDonePos=b.pos; } if(firstBarrPos<0) firstBarrPos=b.pos; }
            else if(b.kind==Collector) nColl++;
            else if(b.kind==Castle){ nCastle++; if(b.left==0) nCastleDone++; }
            else if(b.kind==Academy){ nAcad++; if(b.left==0) nAcadDone++; }
            else if(b.kind==Workshop) nWork++;
        }
        int tech=chooseTech(o,nColl);
        int strategicNeed=0;
        bool orderedBig=false;
        bool pressed=baseThreat&&(threatCount>=3||armyCount<6);
        if(!pressed){
            if(o.age==1&&o.upgrade==0){
                if(o.pop>=5&&nColl>=2&&budget>=280){ c.upgrade(); budget-=280; orderedBig=true; }
                else if(o.pop>=5&&nColl>=2) strategicNeed=280;
            } else if(o.age==2&&o.upgrade==0){
                if(nCastleDone>0&&o.pop>=10&&budget>=520){ c.upgrade(); budget-=520; orderedBig=true; }
                else if(nCastleDone>0&&o.pop>=10) strategicNeed=520;
                else if(nCastle==0&&o.pop>=7) strategicNeed=260;
            } else if(o.age>=3){
                if(o.research<0&&nAcadDone>0&&tech>=0&&o.pop>=10){
                    int tc=tech_price(tech);
                    if(budget>=tc){ c.research(tech); budget-=tc; orderedBig=true; }
                    else strategicNeed=tc;
                } else if(nAcad==0&&o.pop>=8) strategicNeed=180;
            }
        }
        if(orderedBig) strategicNeed=0;
        if(pressed&&o.age>=3&&o.research<0&&nAcadDone>0&&tech>=0){
            int tc=tech_price(tech);
            if(budget>=tc){ c.research(tech); budget-=tc; orderedBig=true; strategicNeed=0; }
            else strategicNeed=std::max(strategicNeed,tc);
        }
        int desiredColl=(o.age==1?3:(o.age==2?5:7));
        int wantPop;
        if(o.age==1) wantPop=(o.round<30?3:(o.round<75?5:7));
        else if(o.age==2) wantPop=(o.round<140?8:(o.round<230?12:16));
        else wantPop=(o.round<300?18:(o.round<450?26:(o.round<680?34:44)));
        if(baseThreat) wantPop=std::max(wantPop,std::min(o.cap,o.pop+6));

        bool built=false;
        if(nBarr==0&&budget>=65){
            int pos=findBigSite(o,Barracks,myBase);
            if(pos>=0){ c.build(Barracks,pos); budget-=65; nBarr++; built=true; }
        }
        if(!built&&nColl<2&&budget>=70){
            int oreP=-1; int pos=findCollectorSite(o,oreP);
            if(pos>=0){ c.build(Collector,pos,oreP); budget-=70; nColl++; built=true; }
        }
        if(!pressed&&!built&&o.age>=2&&nCastle==0&&budget>=260&&o.pop>=7){
            int pos=findBigSite(o,Castle,myBase);
            if(pos>=0){ c.build(Castle,pos); budget-=260; nCastle++; built=true; strategicNeed=0; }
        }
        if(!pressed&&!built&&o.age>=3&&nAcad==0&&budget>=180&&o.pop>=8){
            int pos=findBigSite(o,Academy,myBase);
            if(pos>=0){ c.build(Academy,pos); budget-=180; nAcad++; nAcadDone++; built=true; strategicNeed=0; }
        }
        if(!built&&nColl<desiredColl&&budget>=70&&budget-70>=strategicNeed){
            int oreP=-1; int pos=findCollectorSite(o,oreP);
            if(pos>=0){ c.build(Collector,pos,oreP); budget-=70; nColl++; built=true; }
            else if(!pressed&&nBarr<5&&budget-65>=strategicNeed){
                int bestOre=-1,bd=1000000000;
                for(const auto& ore:o.ores){
                    if(ore.left==0||ore.owner>=0) continue;
                    int d=distance(ore.pos,myBase);
                    if(d<bd){ bd=d; bestOre=ore.pos; }
                }
                if(bestOre>=0){
                    int bp=findBigSite(o,Barracks,bestOre);
                    if(bp>=0){ c.build(Barracks,bp); budget-=65; nBarr++; built=true; }
                }
            }
        }
        if(!built&&!pressed&&o.age>=2&&nWork==0&&nBarrDone>=1&&budget>=120&&budget-120>=strategicNeed){
            int pref=(firstBarrDonePos>=0?firstBarrDonePos:firstBarrPos);
            int pos=findBigSite(o,Workshop,pref);
            if(pos>=0){ c.build(Workshop,pos); budget-=120; nWork++; built=true; }
        }
        int desiredBarr=1;
        if(o.age==2) desiredBarr=2;
        if(o.age>=3) desiredBarr=3;
        if(wantPop>o.cap&&desiredBarr<5) desiredBarr++;
        if(!built&&!pressed&&nBarr<desiredBarr&&budget>=65&&budget-65>=strategicNeed){
            int pos=findBigSite(o,Barracks,myBase);
            if(pos>=0){ c.build(Barracks,pos); budget-=65; nBarr++; built=true; }
        }

        if(pressed&&strategicNeed>0&&o.age>=3){
            int reserve=std::min(strategicNeed,budget/2);
            int spendable=budget-reserve;
            if(spendable<0) spendable=0;
            int tempPop=o.pop;
            for(const auto& b:o.buildings){
                if(b.team!=o.me||b.hp<=0||b.left>0) continue;
                if(b.kind!=Barracks&&b.kind!=Castle) continue;
                int used=b.queue;
                if(b.training>=0&&used==0) used=1;
                int slots=5-used;
                if(slots<0) slots=0;
                for(int s=0;s<slots;s++){
                    if(tempPop>=wantPop||tempPop>=o.cap) break;
                    if(spendable<=0) break;
                    int k=chooseUnitKind(o,b,spendable,tempPop,o.cap);
                    if(k<0) break;
                    c.train(b.id,k);
                    spendable-=prices[k]; budget-=prices[k]; tempPop+=weight(k); trainCycle++;
                }
            }
            return;
        }
        if(pressed) strategicNeed=0;
        int spendable=budget-strategicNeed;
        if(spendable<0) spendable=0;
        int tempPop=o.pop;
        for(const auto& b:o.buildings){
            if(b.team!=o.me||b.hp<=0||b.left>0) continue;
            if(b.kind!=Barracks&&b.kind!=Castle) continue;
            int used=b.queue;
            if(b.training>=0&&used==0) used=1;
            int slots=5-used;
            if(slots<0) slots=0;
            for(int s=0;s<slots;s++){
                if(tempPop>=wantPop||tempPop>=o.cap) break;
                if(spendable<=0) break;
                int k=chooseUnitKind(o,b,spendable,tempPop,o.cap);
                if(k<0) break;
                c.train(b.id,k);
                spendable-=prices[k]; budget-=prices[k]; tempPop+=weight(k); trainCycle++;
            }
        }
    }

    int chooseGoalInRange(const Obs& o,int targetPos,int maxRange,int minD,int pathLimit){
        int best=-1; long long bestSc=1000000000000000LL;
        for(int p=0;p<N;p++){
            if(seen[p]!=stamp) continue;
            if(pathLimit>=0&&bdist[p]>pathLimit) continue;
            int d=distance(p,targetPos);
            if(d>maxRange||d<minD) continue;
            long long sc=(long long)bdist[p]*1000 - terrainBonus(o.tiles[p])*4;
            if(sc<bestSc){ bestSc=sc; best=p; }
        }
        return best;
    }
    int chooseFallbackGoal(const Obs& o,int targetPos){
        int best=-1; long long bestSc=1000000000000000LL;
        for(int p=0;p<N;p++){
            if(seen[p]!=stamp) continue;
            long long sc=(long long)distance(p,targetPos)*10000 + bdist[p]*2 - terrainBonus(o.tiles[p])*3;
            if(sc<bestSc){ bestSc=sc; best=p; }
        }
        return best;
    }
    static int buildingValue(int k){
        if(k==Base) return 120;
        if(k==Castle) return 100;
        if(k==Barracks) return 80;
        if(k==Collector) return 72;
        if(k==Workshop||k==Academy) return 68;
        if(k==Cannon) return 66;
        if(k==Tower) return 58;
        if(k==Beacon) return 35;
        if(k==Wall) return 8;
        return 30;
    }

    void combat(const Obs& o,Commands& c){
        int n=nOwn;
        if(n==0) return;
        int attackNeed=10+std::min(5,o.round/140);
        int mySites=0;
        for(int i=0;i<nSites;i++) if(sd[i].owner==o.me) mySites++;
        int needSites=(nSites>=2?2:nSites);
        if(mySites<needSites){
            attacking=false;
        } else {
            if(!attacking&&n>=attackNeed) attacking=true;
            if(attacking&&n<attackNeed-3) attacking=false;
        }
        rallySite=-1; rallyPos=myBase;
        int bestRd=1000000000;
        for(int i=0;i<nSites;i++){
            if(sd[i].owner!=o.me){
                int d=distance(myBase,sd[i].pos);
                if(d<bestRd){ bestRd=d; rallySite=i; rallyPos=sd[i].pos; }
            }
        }
        if(rallySite<0){
            for(int i=0;i<nSites;i++){
                if(sd[i].owner==o.me){
                    int d=distance(myBase,sd[i].pos);
                    if(d<bestRd){ bestRd=d; rallySite=i; rallyPos=sd[i].pos; }
                }
            }
        }
        int mySiteCount=0;
        for(int i=0;i<nSites;i++) if(sd[i].owner==o.me) mySiteCount++;
        attacking=(mySiteCount>=(nSites>=2?2:nSites));
        for(int k=0;k<n;k++){
            plans[k].role=2; plans[k].site=-1; plans[k].eIdx=-1; plans[k].bIdx=-1; plans[k].mode=2; plans[k].stay=true;
        }
        int ownerCnt[8]; for(int i=0;i<8;i++) ownerCnt[i]=0;
        int highest=0;
        for(int i=0;i<nSites;i++){
            int ow=sd[i].owner;
            if(ow>=0&&ow<8){ ownerCnt[ow]++; if(ownerCnt[ow]>highest) highest=ownerCnt[ow]; }
        }
        int targetCnt=std::max(2,highest);
        if(targetCnt>nSites) targetCnt=nSites;
        if(targetCnt<0) targetCnt=0;
        for(int i=0;i<nSites;i++){
            int pri=0;
            if(sd[i].owner==o.me) pri+=1000;
            else if(sd[i].owner==-1) pri+=300;
            else pri+=100;
            pri-=distance(myBase,sd[i].pos)*6;
            if(sd[i].eNear>0&&sd[i].owner==o.me) pri+=250;
            pri+=sd[i].eNear*12;
            sd[i].pri=pri;
        }
        int ord[3]; for(int i=0;i<3;i++) ord[i]=i;
        for(int a=0;a<nSites;a++) for(int b=a+1;b<nSites;b++){
            if(sd[ord[b]].pri>sd[ord[a]].pri){ int t=ord[a]; ord[a]=ord[b]; ord[b]=t; }
        }
        for(int i=0;i<nSites;i++){
            int ow=sd[i].owner;
            bool want=(i==ord[0]||(targetCnt>=2&&i==ord[1])||(targetCnt>=3&&i==ord[2]));
            if(!want&&ow!=o.me){ sd[i].need=0; continue; }
            int nd=1;
            if(ow!=o.me&&ow!=-1) nd=2;
            if(sd[i].eNear>0) nd+=1+(sd[i].eNear>=2?1:0);
            if(o.round>=550) nd++;
            if(nd>4) nd=4;
            sd[i].need=nd;
        }
        bool assigned[256]; for(int i=0;i<256;i++) assigned[i]=false;
        int defNeed=0;
        if(baseThreat) defNeed=std::min(4,threatCount+1);
        else {
            if(o.round>=70||o.pop>=8) defNeed=1;
            if(o.age>=3&&o.pop>=20) defNeed=2;
        }
        if(defNeed>n) defNeed=n;
        for(int d=0;d<defNeed;d++){
            int bi=-1,bs=1000000000;
            for(int k=0;k<n;k++){
                if(assigned[k]) continue;
                const Unit& u=o.units[ownIdx[k]];
                int sc=distance(u.pos,myBase)*10;
                if(u.kind==Medic) sc+=35;
                if(u.kind==Ballista||u.kind==Trebuchet) sc+=45;
                if(sc<bs){ bs=sc; bi=k; }
            }
            if(bi<0) break;
            assigned[bi]=true; plans[bi].role=0;
        }
        for(int oi=0;oi<nSites;oi++){
            int si=ord[oi];
            (void)si;
        }
        for(int oi=0;oi<nSites;oi++){
            int si=-1;
            for(int a=0;a<nSites;a++){ if(ord[a]>=0){ si=ord[a]; break; } }
            // process in priority order using a separate pass below
            break;
        }
        for(int oi=0;oi<nSites;oi++){
            int si=ord[oi];
            int nd=sd[si].need;
            for(int slot=0;slot<nd;slot++){
                int bi=-1,bs=1000000000;
                for(int k=0;k<n;k++){
                    if(assigned[k]) continue;
                    const Unit& u=o.units[ownIdx[k]];
                    int sc=siteDist(sd[si],u.pos)*10;
                    if(u.kind==Medic) sc+=30;
                    if(u.kind==Ballista||u.kind==Trebuchet) sc+=50;
                    if(sc<bs){ bs=sc; bi=k; }
                }
                if(bi<0) break;
                assigned[bi]=true; plans[bi].role=1; plans[bi].site=si;
            }
        }
        for(int k=0;k<n;k++) if(!assigned[k]) plans[k].role=2;

        for(int p=0;p<N;p++) extra[p]=false;
        for(int i=0;i<nEnemy;i++) extra[o.units[enemyIdx[i]].pos]=true;

        for(int k=0;k<n;k++){
            const Unit& u=o.units[ownIdx[k]];
            Plan& pl=plans[k];
            int role=pl.role;
            int site=pl.site;
            int bestE=-1; int bestESc=-1000000000;
            for(int j=0;j<nEnemy;j++){
                const Unit& e=o.units[enemyIdx[j]];
                int d=distance(u.pos,e.pos);
                bool elig=false;
                if(role==2){
                    if(attacking) elig=true;
                    else if(distance(e.pos,myBase)<=12||d<=8) elig=true;
                    else if(rallySite>=0&&siteDist(sd[rallySite],e.pos)<=8) elig=true;
                    else {
                        for(int s=0;s<nSites;s++) if(sd[s].owner==o.me&&siteDist(sd[s],e.pos)<=8){ elig=true; break; }
                    }
                }
                else if(role==1){
                    if(siteDist(sd[site],e.pos)<=8||d<=6) elig=true;
                } else {
                    int bd=distance(myBase,e.pos);
                    if(bd<=15||d<=7) elig=true;
                }
                if(!elig) continue;
                int dmg=counterDamage(u.kind,e.kind,combatPower(u.kind,curMask));
                int maxhp=maxHpOf(e.kind,curMask);
                int sc=kindValue(e.kind)*9 - e.hp*2 + dmg*2;
                if(dmg>=e.hp) sc+=350;
                if(e.hp*2<maxhp) sc+=40;
                int hit=canHitUnit(u,e)?100000:0;
                int dw=(role==2?28:18);
                sc=sc+hit-d*dw;
                if(sc>bestESc){ bestESc=sc; bestE=j; }
            }
            int atkE=-1;
            if(bestE>=0&&canHitUnit(u,o.units[enemyIdx[bestE]])) atkE=bestE;
            int bestB=-1; int bestBSc=-1000000000;
            for(int j=0;j<nEnemyB;j++){
                const Building& b=o.buildings[enemyBIdx[j]];
                if(!canHitBuilding(u,b)) continue;
                int sc=buildingValue(b.kind)*10 - distance(u.pos,b.pos)*6;
                if(b.hp*3<health[b.kind]) sc+=25;
                if(sc>bestBSc){ bestBSc=sc; bestB=-1; bestB=j; }
            }
            bool setup=setupReady(u);
            bool canFire=(u.ready<=0)&&setup;
            bool special=(u.kind==Sapper||u.kind==Trebuchet||u.kind==Ballista);
            bool hasHeal=false;
            if(u.kind==Medic){
                for(int j=0;j<n;j++){
                    if(j==k) continue;
                    const Unit& a=o.units[ownIdx[j]];
                    if(a.hp>0&&a.hp<maxHpOf(a.kind,curMask)&&distance(u.pos,a.pos)<=2){ hasHeal=true; break; }
                }
            }
            bool atSite=(role==1&&site>=0&&site<nSites&&siteDist(sd[site],u.pos)<=2);
            bool atBase=(role==0&&distance(u.pos,myBase)<=6);
            int mode=2;
            if(u.kind==Medic){
                if(hasHeal) mode=2;
                else if(role==1){
                    if(atSite&&bestE<0) mode=2;
                    else if(bestE>=0) mode=3;
                    else if(!atSite) mode=6;
                    else mode=2;
                } else if(role==0){
                    if(atBase&&bestE<0) mode=2;
                    else if(bestE>=0) mode=3;
                    else if(!atBase) mode=7;
                    else mode=2;
                } else {
                    if(bestE>=0) mode=3;
                    else if(bestB>=0&&canHitBuilding(u,o.buildings[enemyBIdx[bestB]])) mode=1;
                    else if(nEnemyBase>0) mode=5;
                    else mode=2;
                }
                pl.eIdx=bestE; pl.bIdx=bestB; pl.mode=mode;
                if(mode<=2) extra[u.pos]=true;
                continue;
            }
            if(atkE>=0){
                if(canFire){ mode=0; pl.eIdx=bestE; }
                else { mode=2; pl.eIdx=bestE; }
            } else if(special&&role==2&&bestB>=0){
                if(canFire){ mode=1; pl.bIdx=bestB; }
                else { mode=2; pl.bIdx=bestB; }
            } else if(bestE>=0){
                mode=3; pl.eIdx=bestE;
            } else if(bestB>=0){
                if(canFire){ mode=1; pl.bIdx=bestB; }
                else { mode=2; pl.bIdx=bestB; }
            } else if(role==1){
                if(atSite){ mode=2; }
                else { mode=6; }
            } else if(role==0){
                if(atBase){ mode=2; }
                else { mode=7; }
            } else {
                if(!attacking){
                    bool atRally=false;
                    if(rallySite>=0) atRally=(siteDist(sd[rallySite],u.pos)<=2);
                    else atRally=(distance(u.pos,myBase)<=6);
                    mode=atRally?2:8;
                } else {
                    bool visibleB=false;
                    int vb=-1; int vbSc=-1000000000;
                    for(int j=0;j<nEnemyB;j++){
                        const Building& b=o.buildings[enemyBIdx[j]];
                        int sc=buildingValue(b.kind)*10 - distance(u.pos,b.pos)*10;
                        if(b.left>0) sc-=10;
                        if(sc>vbSc){ vbSc=sc; vb=j; visibleB=true; }
                    }
                    if(visibleB){ mode=4; pl.bIdx=vb; }
                    else if(nEnemyBase>0) mode=5;
                    else mode=2;
                }
            }
            pl.mode=mode;
            if(mode<=2) extra[u.pos]=true;
        }

        for(int k=0;k<n;k++){
            const Unit& u=o.units[ownIdx[k]];
            Plan& pl=plans[k];
            if(pl.mode==0){
                if(pl.eIdx>=0&&pl.eIdx<nEnemy) c.attack(u.id,o.units[enemyIdx[pl.eIdx]].id);
                continue;
            }
            if(pl.mode==1){
                if(pl.bIdx>=0&&pl.bIdx<nEnemyB) c.attack(u.id,o.buildings[enemyBIdx[pl.bIdx]].id);
                continue;
            }
            if(pl.mode==2) continue;
            if(pl.mode>=2) continue;
            bfs(u.pos);
            int out[2]; out[0]=-1; out[1]=-1;
            int steps=0;
            int moveMax=fast(u.kind)?2:1;
            if(pl.mode==3){
                if(pl.eIdx<0||pl.eIdx>=nEnemy){ extra[u.pos]=true; continue; }
                const Unit& e=o.units[enemyIdx[pl.eIdx]];
                bool did=false;
                if(u.kind==Knight||u.kind==Rider){
                    int mobLim=(u.kind==Knight?2:1);
                    int mobR=(u.kind==Knight?1:effRangeOf(u.kind,curMask));
                    int goal=chooseGoalInRange(o,e.pos,mobR,1,mobLim);
                    if(goal>=0){
                        int st=pathNext(u.pos,goal,mobLim,out);
                        if(st>0){
                            if(st==2) c.step_attack(u.id,out[0],e.id,out[1]);
                            else c.step_attack(u.id,out[0],e.id);
                            extra[out[st-1]]=true;
                            did=true;
                        }
                    }
                }
                if(did) continue;
                int mr=effRangeOf(u.kind,curMask);
                int minD=(u.kind==Trebuchet?4:1);
                int goal=chooseGoalInRange(o,e.pos,mr,minD,-1);
                if(goal<0) goal=chooseFallbackGoal(o,e.pos);
                steps=pathNext(u.pos,goal,moveMax,out);
                if(steps>0){
                    if(steps==2) c.step(u.id,out[0],out[1]);
                    else c.step(u.id,out[0]);
                    extra[out[steps-1]]=true;
                } else extra[u.pos]=true;
                continue;
            }
            if(pl.mode==4||pl.mode==5){
                int targetPos=-1; int targetRad=0;
                if(pl.mode==4&&pl.bIdx>=0&&pl.bIdx<nEnemyB){
                    const Building& b=o.buildings[enemyBIdx[pl.bIdx]];
                    targetPos=b.pos; targetRad=radius(b.kind);
                } else {
                    int bd=1000000000;
                    for(int i=0;i<nEnemyBase;i++){
                        int d=distance(u.pos,enemyBasePos[i]);
                        if(d<bd){ bd=d; targetPos=enemyBasePos[i]; }
                    }
                    targetRad=1;
                }
                if(targetPos<0){ extra[u.pos]=true; continue; }
                int mr=effRangeOf(u.kind,curMask)+targetRad;
                int minD=(u.kind==Trebuchet?4:1);
                int goal=chooseGoalInRange(o,targetPos,mr,minD,-1);
                if(goal<0) goal=chooseFallbackGoal(o,targetPos);
                steps=pathNext(u.pos,goal,moveMax,out);
                if(steps>0){
                    if(steps==2) c.step(u.id,out[0],out[1]);
                    else c.step(u.id,out[0]);
                    extra[out[steps-1]]=true;
                } else extra[u.pos]=true;
                continue;
            }
            if(pl.mode==6&&pl.site>=0&&pl.site<nSites){
                SiteData& s=sd[pl.site];
                int best=-1; long long bs=1000000000000000LL;
                for(int i=0;i<s.nst;i++){
                    int p=s.st[i];
                    if(seen[p]!=stamp) continue;
                    long long sc=(long long)bdist[p]*1000 - terrainBonus(o.tiles[p])*4;
                    if(sc<bs){ bs=sc; best=p; }
                }
                if(best<0){
                    for(int p=0;p<N;p++){
                        if(seen[p]!=stamp) continue;
                        int sdv=siteDist(s,p);
                        long long sc=(long long)std::max(0,sdv-2)*100000 + (long long)sdv*1000 + bdist[p]*2;
                        if(sc<bs){ bs=sc; best=p; }
                    }
                }
                steps=pathNext(u.pos,best,moveMax,out);
                if(steps>0){
                    if(steps==2) c.step(u.id,out[0],out[1]);
                    else c.step(u.id,out[0]);
                    extra[out[steps-1]]=true;
                } else extra[u.pos]=true;
                continue;
            }
            if(pl.mode==7){
                int best=-1; long long bs=1000000000000000LL;
                for(int p=0;p<N;p++){
                    if(seen[p]!=stamp) continue;
                    int d=distance(p,myBase);
                    if(d>=3&&d<=6){
                        long long sc=(long long)bdist[p]*1000 - terrainBonus(o.tiles[p])*4;
                        if(sc<bs){ bs=sc; best=p; }
                    }
                }
                if(best<0){
                    for(int p=0;p<N;p++){
                        if(seen[p]!=stamp) continue;
                        long long sc=(long long)distance(p,myBase)*10000 + bdist[p]*2;
                        if(sc<bs){ bs=sc; best=p; }
                    }
                }
                steps=pathNext(u.pos,best,moveMax,out);
                if(steps>0){
                    if(steps==2) c.step(u.id,out[0],out[1]);
                    else c.step(u.id,out[0]);
                    extra[out[steps-1]]=true;
                } else extra[u.pos]=true;
                continue;
            }
            extra[u.pos]=true;
        }
    }

    void moveCombat(const Obs& o,Commands& c){
        if(nOwn==0) return;
        dbgReach=0; dbgCand=0; dbgStep=0;
        for(int p=0;p<N;p++) extra[p]=false;
        for(int i=0;i<nEnemy;i++) extra[o.units[enemyIdx[i]].pos]=true;
        for(int k=0;k<nOwn;k++){
            if(plans[k].mode<=2) extra[o.units[ownIdx[k]].pos]=true;
        }
        for(int k=0;k<nOwn;k++){
            Plan& pl=plans[k];
            if(pl.mode<=2) continue;
            const Unit& u=o.units[ownIdx[k]];
            int rch=bfs(u.pos);
            if(rch>dbgReach) dbgReach=rch;
            int moveMax=fast(u.kind)?2:1;
            int targetPos=-1;
            int maxR=0,minD=1;
            int mode=pl.mode;
            if(mode==3){
                if(pl.eIdx<0||pl.eIdx>=nEnemy){ extra[u.pos]=true; continue; }
                const Unit& e=o.units[enemyIdx[pl.eIdx]];
                targetPos=e.pos; maxR=effRangeOf(u.kind,curMask); minD=(u.kind==Trebuchet?4:1);
                if(u.kind==Knight||u.kind==Rider){
                    int mobLim=(u.kind==Knight?2:1);
                    int mobR=(u.kind==Knight?1:effRangeOf(u.kind,curMask));
                    int best=-1; long long bestSc=1000000000000000LL;
                    for(int p=0;p<N;p++){
                        if(seen[p]!=stamp) continue;
                        int bd=bdist[p];
                        if(bd<1||bd>mobLim) continue;
                        int de=distance(p,e.pos);
                        if(de>mobR||de<1) continue;
                        long long sc=(long long)bd*8 - terrainBonus(o.tiles[p])*12 - de*4;
                        if(sc<bestSc){ bestSc=sc; best=p; }
                    }
                    if(best>=0){
                        int q1,q2=-1;
                        if(bdist[best]==1) q1=best;
                        else { q2=best; q1=prevNode[best]; }
                        if(q2>=0) c.step_attack(u.id,q1,e.id,q2);
                        else c.step_attack(u.id,q1,e.id);
                        extra[q1]=true; if(q2>=0) extra[q2]=true;
                        continue;
                    }
                }
            } else if(mode==4){
                if(pl.bIdx<0||pl.bIdx>=nEnemyB){ extra[u.pos]=true; continue; }
                const Building& b=o.buildings[enemyBIdx[pl.bIdx]];
                targetPos=b.pos; int rad=radius(b.kind);
                maxR=effRangeOf(u.kind,curMask)+rad; minD=(u.kind==Trebuchet?4:1);
            } else if(mode==5){
                int bd=1000000000;
                for(int i=0;i<nEnemyBase;i++){
                    int d=distance(u.pos,enemyBasePos[i]);
                    if(d<bd){ bd=d; targetPos=enemyBasePos[i]; }
                }
                if(targetPos<0){ extra[u.pos]=true; continue; }
                maxR=effRangeOf(u.kind,curMask)+1; minD=(u.kind==Trebuchet?4:1);
            }
            int best=-1; long long bestSc=1000000000000000LL;
            for(int p=0;p<N;p++){
                if(seen[p]!=stamp) continue;
                int bd=bdist[p];
                if(bd<1||bd>moveMax) continue;
                long long sc=0;
                if(mode==3||mode==4||mode==5){
                    int d=distance(p,targetPos);
                    int pen=0;
                    if(d>maxR) pen=d-maxR;
                    else if(d<minD) pen=minD-d;
                    sc=(long long)pen*100000 + (long long)d*10 - terrainBonus(o.tiles[p])*8 - bd*2;
                } else if(mode==6&&pl.site>=0&&pl.site<nSites){
                    int sdv=siteDist(sd[pl.site],p);
                    sc=(long long)std::max(0,sdv-2)*100000 + (long long)sdv*20 - terrainBonus(o.tiles[p])*8 - bd*2;
                } else if(mode==7){
                    int d=distance(p,myBase);
                    int pen=(d<3?3-d:0)+(d>6?d-6:0);
                    sc=(long long)pen*100000 + (long long)d*20 - terrainBonus(o.tiles[p])*8 - bd*2;
                } else if(mode==8){
                    if(rallySite>=0){
                        int sdv=siteDist(sd[rallySite],p);
                        sc=(long long)std::max(0,sdv-2)*100000 + (long long)sdv*20 - terrainBonus(o.tiles[p])*8 - bd*2;
                    } else {
                        int d=distance(p,myBase);
                        int pen=(d<3?3-d:0)+(d>6?d-6:0);
                        sc=(long long)pen*100000 + (long long)d*20 - terrainBonus(o.tiles[p])*8 - bd*2;
                    }
                } else {
                    continue;
                }
                if(sc<bestSc||(sc==bestSc&&(best<0||p<best))){ bestSc=sc; best=p; }
            }
            if(best>=0){
                dbgCand++;
                int q1,q2=-1;
                if(bdist[best]==1) q1=best;
                else { q2=best; q1=prevNode[best]; }
                if(q2>=0) c.step(u.id,q1,q2);
                else c.step(u.id,q1);
                dbgStep++;
                extra[q1]=true; if(q2>=0) extra[q2]=true;
            } else extra[u.pos]=true;
        }
    }

    void run(const Obs& o,Commands& c){
        curMask=o.mask;
        processIssues(o);
        fillPass(o);
        collectLists(o);
        buildSiteData(o);
        int budget=o.money;
        economy(o,c,budget);
        combat(o,c);
        moveCombat(o,c);
        recordOrders(o,c);
    }
};
}
void act(const arena::Obs& o,arena::Commands& c){
    static Bot bot;
    bot.run(o,c);
}
