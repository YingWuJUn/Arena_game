#include "arena_sdk.hpp"

namespace {
using namespace arena;
constexpr int cells=2500, inf=10000;
int adj[cells][6], degree[cells], hx[cells], hy[cells], shrineGap[cells];
int solidLand[cells], blockedUntil[cells], homeGap[cells];
int home, lastBuild[512], lastOrderCount, difficultGround;
int economyRetry[21], prospectRetry;
int rememberedRanged, lastEnemy=-1;
int lastOrigin[8192], lastMoveRound[8192];
int raidRound[8192], raidBase[8192];
int lastCampaign=-1, lastOwnershipRound;
int previousOwner[3]{-2,-2,-2}, anchorStalled[3]{};
int previousRaidSite=-1, previousRaidTurn;
std::vector<int> homeRing;
char terrain[cells];
bool initialized, choseOpening, forwardScout;

int gap(int p,int q){
    int x=hx[p]-hx[q], y=hy[p]-hy[q];
    return std::max({std::abs(x),std::abs(y),std::abs(x+y)});
}
void initialize(const Obs& o){
    home=o.bases[o.me];
    for(int p=0;p<cells;++p){
        hx[p]=axial(p); hy[p]=p/50;
        terrain[p]=o.tiles[p];
        for(int q:neighbors(p)) adj[p][degree[p]++]=q;
    }
    for(int p=0;p<cells;++p){
        shrineGap[p]=inf;
        for(const Site& s:o.sites){
            shrineGap[p]=std::min(shrineGap[p],gap(p,s.pos));
            if(valid(s.second)) shrineGap[p]=std::min(shrineGap[p],gap(p,s.second));
        }
        homeGap[p]=gap(home,p);
        if(homeGap[p]>=2&&homeGap[p]<=4) homeRing.push_back(p);
        solidLand[p]=(terrain[p]=='.'||terrain[p]=='^');
        if(solidLand[p]){
            solidLand[p]=degree[p]==6?2:1;
            for(int i=0;i<degree[p];++i){
                char t=terrain[adj[p][i]];
                if(t!='.'&&t!='^') solidLand[p]=1;
            }
        }
    }
    int rough=0, land=0, water=0;
    for(int p=0;p<cells;++p) if(shrineGap[p]<=7){
        if(walkableTerrain(terrain[p])){
            ++land;
            if(terrain[p]=='T'||terrain[p]=='~') ++rough;
        }else if(terrain[p]=='W'||terrain[p]=='#') ++water;
    }
    difficultGround=(rough*3>land)||(water*4>land);
    std::fill(lastBuild,lastBuild+512,-1);
    initialized=true;
}

template<class F> void visitDisk(int center,int ring,F visit){
    int x=center%50, y=center/50;
    for(int cy=std::max(0,y-ring);cy<=std::min(49,y+ring);++cy)
        for(int cx=std::max(0,x-ring);cx<=std::min(49,x+ring);++cx){
            int p=cy*50+cx;
            if(gap(p,center)<=ring) visit(p);
        }
}

struct Field{
    short d[cells];
    int scale=1;
    int length(int p)const{return d[p]==inf?inf:d[p]/scale;}
    void fill(const unsigned char* pass,int goal,int other,int ring){
        std::fill(d,d+cells,short(inf));
        int fifo[cells], count=0;
        auto seed=[&](int p){
            if(pass[p]&&d[p]==inf){d[p]=0;fifo[count++]=p;}
        };
        visitDisk(goal,ring,seed);
        if(valid(other)) visitDisk(other,ring,seed);
        for(int i=0;i<count;++i){
            int p=fifo[i];
            for(int j=0;j<degree[p];++j){
                int q=adj[p][j];
                if(pass[q]&&d[q]==inf){
                    d[q]=d[p]+1; fifo[count++]=q;
                }
            }
        }
    }
    void weighted(const unsigned char* pass,const unsigned char* penalty,int goal,int ring){
        constexpr int buckets=10;
        int heads[buckets], at=0, active=0;
        short previous[cells], next[cells];
        scale=2;
        std::fill(heads,heads+buckets,-1);
        std::fill(d,d+cells,short(inf));
        auto add=[&](int p,int dist){
            int i=dist%buckets;
            d[p]=dist;
            previous[p]=-1;
            next[p]=heads[i];
            if(heads[i]>=0) previous[heads[i]]=p;
            heads[i]=p;
            ++active;
        };
        auto remove=[&](int p){
            int a=previous[p], b=next[p];
            if(a>=0) next[a]=b;
            else heads[d[p]%buckets]=b;
            if(b>=0) previous[b]=a;
            --active;
        };
        visitDisk(goal,ring,[&](int p){if(pass[p]) add(p,0);});
        while(active){
            while(heads[at%buckets]<0) ++at;
            int p=heads[at%buckets];
            remove(p);
            int cost=at+2+penalty[p];
            for(int j=0;j<degree[p];++j){
                int q=adj[p][j];
                if(!pass[q]||d[q]<=cost) continue;
                if(d[q]!=inf) remove(q);
                add(q,cost);
            }
        }
    }
};

struct Turn{
    const Obs& o;
    Commands& c;
    int cash, pop, center;
    int buildings[21]{}, complete[21]{}, army[11]{}, enemyArmy[11]{};
    int miners=0, danger=0, troops=0, baseHealth=1800, rangedThreat=0;
    std::vector<const Unit*> ours, foes, medics;
    std::vector<const Building*> structures, production, enemyBuildings, forts;
    std::vector<Building> additions;
    int unitAt[cells], stageAt[cells], reserved[cells]{}, firstUsed[cells]{};
    const Unit* enemyAt[cells]{};
    const Unit* allyAt[cells]{};
    unsigned char handled[cells]{};
    const Building* enemyBuildingAt[cells]{};
    short arrowThreat[cells]{}, otherThreat[cells]{}, fortThreat[cells]{};
    short spearBonus[cells]{}, knightBonus[cells]{}, bowBonus[cells]{}, gunBonus[cells]{};
    short knightMarked[cells]{}, pursuitDistance[cells];
    const Unit* pursuitTarget[cells]{};
    bool pursuitReady=false;
    unsigned char pass[cells], present[cells]{};
    Field goals[7];
    int taskAt[cells]{};
    unsigned char staying[cells]{};

    Turn(const Obs& obs,Commands& cmd):o(obs),c(cmd),cash(o.money),pop(o.pop),center(o.sites.empty()?home:o.sites[0].pos){
        additions.reserve(8);
        for(int p=0;p<cells;++p){
            unitAt[p]=stageAt[p]=-1;
            pass[p]=walkableTerrain(terrain[p])?1:0;
        }
        for(int i=0;i<(int)o.bases.size();++i) if(o.alive[i]) obstacle(o.bases[i],1,0);
        for(const Building& b:o.buildings){
            structures.push_back(&b);
            if(b.team==o.me){
                ++buildings[b.kind];
                if(b.kind==Base) baseHealth=b.hp;
                if(!b.left){
                    ++complete[b.kind];
                    if(b.kind==Barracks||b.kind==Castle) production.push_back(&b);
                    if(b.kind==Castle||b.kind==Tower||b.kind==Cannon||
                       (b.kind==Base&&o.age>=2)) forts.push_back(&b);
                }
            }else{
                enemyBuildings.push_back(&b);
                enemyBuildingAt[b.pos]=&b;
                if(radius(b.kind)) for(int j=0;j<degree[b.pos];++j)
                    enemyBuildingAt[adj[b.pos][j]]=&b;
            }
            obstacle(b.pos,radius(b.kind),b.kind==Wall&&b.team==o.me&&!b.left?2:0);
        }
        for(const Unit& u:o.units){
            unitAt[u.pos]=u.team;
            stageAt[u.pos]=u.id;
            if(u.team==o.me){
                ours.push_back(&u);
                allyAt[u.pos]=&u;
                ++army[u.kind];
                if(u.kind==Medic) medics.push_back(&u);
                else if(u.kind!=Scout) ++troops;
            }else{
                foes.push_back(&u);
                enemyAt[u.pos]=&u;
                ++enemyArmy[u.kind];
                if(homeGap[u.pos]<=11) danger+=u.hp;
            }
        }
        rangedThreat=enemyArmy[Archer]+enemyArmy[Rider]+enemyArmy[Gunner];
        if(o.round%17==0) rememberedRanged=std::max(0,rememberedRanged-1);
        rememberedRanged=std::max(rememberedRanged,rangedThreat);
        for(int p:o.visible) present[p]=1;
        for(const Ore& m:o.ores) if(m.owner==o.me&&m.left!=0) ++miners;
        for(auto issue:o.issues){
            if(issue.index>=0&&issue.index<lastOrderCount&&lastBuild[issue.index]>=0&&
               (issue.reason==Problem::BadSite||issue.reason==Problem::Conflict||
                issue.reason==Problem::DuplicateBuild)){
                blockedUntil[lastBuild[issue.index]]=o.round+23;
            }
        }
        std::fill(lastBuild,lastBuild+512,-1);
        if(!choseOpening){
            choseOpening=true;
            if(o.age==1&&!o.sites.empty()){
                Field routes;
                routes.fill(pass,home,-1,2);
                int best=inf;
                for(const Site& s:o.sites) for(int p:{s.pos,s.second}) if(valid(p)){
                    int d=routes.length(p);
                    for(int j=0;j<degree[p];++j) d=std::min(d,routes.length(adj[p][j])+1);
                    int rival=inf;
                    for(int i=0;i<(int)o.bases.size();++i) if(i!=o.me){
                        rival=std::min(rival,gap(p,o.bases[i]));
                    }
                    best=std::min(best,d+2*std::max(0,homeGap[p]+1-rival));
                }
                forwardScout=best<=20;
            }
        }
        int best=inf;
        for(const Site& s:o.sites){
            int d=0, count=0;
            for(int i=0;i<(int)o.bases.size();++i) if(i!=o.me&&o.alive[i]){
                d+=gap(s.pos,o.bases[i]); ++count;
            }
            int n=homeGap[s.pos]+(d/std::max(1,count))/2;
            if(n<best){best=n;center=s.pos;}
        }
    }
    void obstacle(int p,int r,int value){
        pass[p]=value;
        if(r) for(int j=0;j<degree[p];++j) pass[adj[p][j]]=value;
    }
    bool legal(int k,int p,int ore=-1)const{
        int r=radius(k);
        if(solidLand[p]<1+r||shrineGap[p]<=1+r||blockedUntil[p]>o.round||
           unitAt[p]!=-1||!pass[p])return false;
        if(r) for(int j=0;j<degree[p];++j) if(unitAt[adj[p][j]]!=-1) return false;
        bool reach=false;
        for(const Building* b:structures){
            int br=radius(b->kind), d=gap(p,b->pos)-r-br;
            if(d<=int(r||br)||(ore>=0&&b->ore==ore)) return false;
            if(b->team==o.me){
                if(!b->left&&extends(b->kind)&&d<=5) reach=true;
            }else if(d<=(b->kind==Wall?3:9)) return false;
        }
        if(!reach) return false;
        for(int i=0;i<(int)o.bases.size();++i) if(i!=o.me&&o.alive[i]&&gap(p,o.bases[i])<=10+r) return false;
        return true;
    }
    void place(int k,int p,int ore=-1){
        lastBuild[c.orders.size()]=p;
        c.build(k,p,ore);
        cash-=prices[k];
        ++buildings[k];
        additions.push_back({-1,o.me,p,k,health[k],work[k],0,ore,0});
        structures.push_back(&additions.back());
        obstacle(p,radius(k),0);
    }
    bool mine(){
        if(cash<prices[Collector]||o.round<economyRetry[Collector]) return false;
        int best=-inf, pos=-1, ore=-1;
        for(const Ore& m:o.ores){
            if(m.owner>=0||m.left==0) continue;
            int rich=terrain[m.pos]=='*';
            for(int j=0;j<degree[m.pos];++j){
                int p=adj[m.pos][j];
                int value=rich*32-homeGap[p]*2-gap(p,center)+2*(terrain[p]=='^');
                for(int i=0;i<(int)o.bases.size();++i) if(i!=o.me&&o.alive[i]){
                    int risk=homeGap[p]-gap(p,o.bases[i])+3;
                    value-=2*std::max(0,risk);
                }
                if(value<=best||!legal(Collector,p,m.pos)) continue;
                best=value; pos=p; ore=m.pos;
            }
        }
        if(pos<0){economyRetry[Collector]=o.round+4;return false;}
        place(Collector,pos,ore);
        return true;
    }
    bool construct(int k,int goal){
        if(cash<prices[k]||!o.unlocked(k)||o.round<economyRetry[k]) return false;
        bool defensive=k==Castle||k==Tower||k==Cannon;
        std::vector<int> nearbyForts;
        if(defensive) for(auto f:structures)
            if(f->team==o.me&&(f->kind==Castle||f->kind==Tower||f->kind==Cannon)) nearbyForts.push_back(f->pos);
        int best=-inf, pos=-1;
        for(int p=0;p<cells;++p){
            if((p&255)==0&&o.remaining_us()<4400) break;
            if(!solidLand[p]||shrineGap[p]<=1+radius(k)) continue;
            int value=-inf;
            if(defensive){
                int d=gap(p,goal), reach=k==Cannon?8:7;
                if(k!=Castle&&d>reach) continue;
                value=-5*std::abs(d-4)-homeGap[p]+12*(terrain[p]=='^');
                for(int f:nearbyForts) value-=4*std::max(0,7-gap(p,f));
            }else if(k==Workshop){
                value=-2*homeGap[p]-gap(p,goal);
                for(const Building* f:production){
                    int d=gap(p,f->pos);
                    if(d<=5) value+=35;
                    else if(d<=8) value+=10;
                }
            }else{
                if(k==Barracks){
                    int preferred=buildings[Barracks]?13:7;
                    value=-2*std::abs(homeGap[p]-preferred)-3*gap(p,goal);
                }else{
                    value=-3*std::abs(homeGap[p]-7)-gap(p,goal)/2;
                }
            }
            value-=std::min(30,(arrowThreat[p]+otherThreat[p]+fortThreat[p])/3);
            if(value>best&&legal(k,p)){best=value;pos=p;}
        }
        if(pos<0){economyRetry[k]=o.round+5;return false;}
        place(k,pos);
        return true;
    }
    bool expandMining(){
        if(o.round<prospectRetry||o.remaining_us()<4800) return false;
        prospectRetry=o.round+14;
        short potential[cells]{};
        bool any=false;
        for(const Ore& m:o.ores){
            if(m.owner>=0||m.left==0) continue;
            int nearest=inf;
            for(auto b:structures) if(b->team==o.me&&!b->left&&extends(b->kind))
                nearest=std::min(nearest,gap(b->pos,m.pos)-radius(b->kind));
            if(nearest<=6||nearest>13) continue;
            int rival=inf;
            for(int i=0;i<(int)o.bases.size();++i) if(i!=o.me&&o.alive[i])
                rival=std::min(rival,gap(o.bases[i],m.pos));
            if(rival+2<homeGap[m.pos]||rival<=13) continue;
            int x=m.pos%50, y=m.pos/50, v=terrain[m.pos]=='*'?7:4;
            for(int cy=std::max(0,y-7);cy<=std::min(49,y+7);++cy)
                for(int cx=std::max(0,x-7);cx<=std::min(49,x+7);++cx){
                    int p=cy*50+cx, d=gap(p,m.pos);
                    if(solidLand[p]==2&&d>=3&&d<=7) potential[p]+=v;
                }
            any=true;
        }
        if(!any) return false;
        int best=-inf, pos=-1;
        for(int p=0;p<cells;++p) if(potential[p]>=7){
            int value=potential[p]*12-homeGap[p]*2-gap(p,center);
            value-=arrowThreat[p]+otherThreat[p]+fortThreat[p];
            if(value>best&&legal(Barracks,p)){best=value;pos=p;}
        }
        if(pos<0) return false;
        place(Barracks,pos);
        return true;
    }
    void train(const Building& b,int k){
        c.train(b.id,k);
        cash-=prices[k]; pop+=weight(k);
    }
    int frontier()const{
        int target=center, best=-inf;
        for(const Site& s:o.sites){
            int cover=inf;
            for(auto b:structures) if(b->kind==Castle&&b->team==o.me)
                cover=std::min(cover,gap(b->pos,s.pos));
            int d=homeGap[s.pos];
            int score=std::min(18,cover)*3-2*d+8*(s.owner==o.me);
            if(score>best){best=score;target=s.pos;}
        }
        return target;
    }
    bool project(int k,int goal,int& reserve){
        if(reserve||economyRetry[k]>o.round) return false;
        if(cash<prices[k]){reserve=prices[k];return false;}
        return construct(k,goal);
    }
    void productionOrders(int reserve,bool emergency){
        int planned[11];
        std::copy(army,army+11,planned);
        for(auto b:production) if(b->queue>0&&b->training>=Spear&&b->training<=Trebuchet)
            ++planned[b->training];
        int rally=emergency?home:center;
        std::sort(production.begin(),production.end(),[rally](const Building* a,const Building* b){
            if(a->kind!=b->kind)return a->kind>b->kind;
            if(a->queue!=b->queue)return a->queue<b->queue;
            return gap(a->pos,rally)<gap(b->pos,rally);
        });
        int enemyForts=0;
        for(auto b:enemyBuildings)
            if(b->kind==Castle||b->kind==Cannon||b->kind==Tower) ++enemyForts;
        int ranged=std::max(rangedThreat,rememberedRanged/2);
        int cavalry=enemyArmy[Knight], infantry=enemyArmy[Spear]+enemyArmy[Shield];
        bool siegeWar=(difficultGround&&ranged>=4)||ranged>=12;
        bool musket=o.age>=3&&(o.mask&(1<<Powder));
        for(auto b:production){
            if(b->queue>=2||pop>=o.cap) continue;
            if(b->queue>0&&(cash<400||reserve||planned[Knight]<4)) continue;
            int k=Knight;
            if(o.age==1){
                if(!emergency&&((reserve&&planned[Scout])||(o.upgrade&&troops>=2))) continue;
                if(!planned[Scout]&&o.round<58&&!emergency) k=Scout;
                else if(emergency&&enemyArmy[Sapper]+enemyArmy[Spear]>=3&&planned[Archer]<4) k=Archer;
                else if((ranged>=2||difficultGround)&&planned[Shield]<2) k=Shield;
                else k=Spear;
                if(troops>=5&&!emergency) continue;
            }else if(cavalry>=3&&cavalry*2>ranged+3&&planned[Spear]<
                      std::min(12,1+cavalry/2+planned[Knight]/7)){
                k=Spear;
            }else if(o.age==3&&planned[Knight]>=5&&pop+2<=o.cap&&
                     planned[Trebuchet]<std::min(7,1+enemyForts/2+planned[Knight]/12+(siegeWar?2:0))){
                k=Trebuchet;
            }else if((siegeWar||(enemyForts>=2&&o.age==2))&&planned[Knight]>=3&&planned[Ballista]+planned[Trebuchet]<
                      std::min(6,2+planned[Knight]/5)){
                k=Ballista;
            }else if(planned[Medic]<std::min(8,planned[Knight]/6+(difficultGround&&planned[Knight]>=4))){
                k=Medic;
            }else if(musket&&planned[Knight]>=6&&planned[Gunner]<
                      std::min(15,planned[Knight]/(difficultGround?3:5)+std::min(5,infantry/4))){
                k=Gunner;
            }else if(siegeWar&&planned[Shield]<std::min(7,1+planned[Knight]/3)&&cavalry*3<ranged*2){
                k=Shield;
            }
            int held=reserve;
            if(k==Scout&&forwardScout&&o.round<42) held=0;
            if(cash<prices[k]+held){
                if(emergency&&held){
                    if(cash<85||o.age==1) k=enemyArmy[Knight]>0?Spear:Shield;
                    else k=Knight;
                }else{
                    if(held||k==Trebuchet||k==Ballista||k==Gunner) continue;
                    if(o.age>=2&&cash>=85) k=Knight;
                    else continue;
                }
            }
            if(cash>=prices[k]){
                train(*b,k);
                ++planned[k];
            }
        }
    }
    void economy(){
        int reserve=0;
        int mining=miners+buildings[Collector]-complete[Collector];
        int attackingKnights=0;
        for(auto v:foes) if(v->kind==Knight&&homeGap[v->pos]<=17) ++attackingKnights;
        int screen=army[Knight]+army[Spear]/2+2*std::min(2,complete[Castle]);
        bool cavalryAttack=attackingKnights>=5&&attackingKnights*4>screen*5+5;
        bool emergency=danger>std::max(340,army[Knight]*220+army[Spear]*50+army[Shield]*60)||
                       (baseHealth<1200&&danger>=600);
        if(o.age==1){
            if(o.round<5)
                while(mining<3&&mine()) ++mining;
            if(!o.upgrade&&cash>=280){
                c.upgrade(); cash-=280;
            }else if(!o.upgrade&&!emergency) reserve=280;
            bool earlyBarracks=forwardScout&&o.round<25;
            if(!buildings[Barracks]&&!buildings[Castle]&&
                (o.upgrade||!reserve||emergency||earlyBarracks||(mining<2&&o.round>=14))){
                if(emergency||mining<2||earlyBarracks) reserve=0;
                project(Barracks,center,reserve);
            }
            if(!reserve&&!emergency&&o.round<85&&mining<4&&
                (buildings[Barracks]||buildings[Castle])) mine();
            productionOrders(reserve,emergency);
            return;
        }
        if(!buildings[Castle]&&(!emergency||army[Knight]>=3))
            project(Castle,center,reserve);
        if(!reserve&&!buildings[Barracks]&&!buildings[Castle]) project(Barracks,center,reserve);

        int held=0, enemyForts=0;
        for(const Site& s:o.sites) if(s.owner==o.me) ++held;
        for(auto b:enemyBuildings)
            if(b->kind==Castle||b->kind==Cannon||b->kind==Tower) ++enemyForts;
        int target=o.round<155?7:12;
        if(o.round<112&&army[Knight]<4) target=6;
        if(o.round>=520) target=11;
        bool builtMine=false;
        if(o.round<830&&!reserve&&!emergency&&!cavalryAttack&&mining<target&&
           (o.round<150||o.income<30)) builtMine=mine();

        int muster=o.bases.size()>2?10:9;
        if(held>=2) --muster;
        if(enemyForts>=2) muster-=2;
        int mountedForce=army[Knight]+(army[Ballista]+army[Spear]+army[Shield])/3;
        bool spareForUpgrade=cash>=520+prices[Knight]||
            mountedForce>=muster||(o.round>=175&&mountedForce>=4)||o.round>=208;
        if(o.age==2&&complete[Castle]&&!o.upgrade&&o.round<805&&!reserve&&!cavalryAttack&&
           (!emergency||army[Knight]>=12)&&spareForUpgrade){
            if(cash>=520){c.upgrade();cash-=520;}
            else reserve=520;
        }
        if(o.age==3&&o.round<900&&!emergency&&!cavalryAttack){
            if(!buildings[Academy]) project(Academy,home,reserve);
            if(!reserve&&complete[Academy]&&o.research<0){
                int tech=-1;
                if(!(o.mask&(1<<Veterans))) tech=Veterans;
                else if(!(o.mask&(1<<Powder))&&
                        (enemyForts>=3||army[Trebuchet]+army[Ballista]>=4)) tech=Powder;
                else if(!(o.mask&(1<<Mining))&&miners>=5&&o.round<685) tech=Mining;
                else if(!(o.mask&(1<<Powder))) tech=Powder;
                else if(!(o.mask&(1<<Mining))&&o.round<725) tech=Mining;
                if(tech>=0){
                    if(cash>=tech_price(tech)&&o.can_research(tech)){
                        c.research(tech); cash-=tech_price(tech);
                    }else reserve=tech_price(tech);
                }
            }
        }
        int plannedCap=std::min(o.age==2?75:110,12+10*buildings[Barracks]+15*buildings[Castle]);
        if(!reserve&&pop+5>=plannedCap&&plannedCap<(o.age==2?75:110)){
            if(buildings[Castle]<4&&o.income>=18&&!emergency)
                project(Castle,frontier(),reserve);
            else project(Barracks,frontier(),reserve);
        }
        if(!reserve&&!emergency&&complete[Castle]&&o.income>=19&&o.round<780){
            if(buildings[Castle]<2&&army[Knight]>=7&&
               (o.age>=3||o.upgrade||army[Knight]>=10||cash>=260)) project(Castle,frontier(),reserve);
            if(!buildings[Workshop]&&production.size()>=2&&o.round>=155)
                project(Workshop,frontier(),reserve);
        }
        if(!reserve&&!emergency&&!cavalryAttack&&cash>=100&&!builtMine&&mining<target&&
           o.round>=145&&o.round<690&&buildings[Barracks]<4&&o.income<30)
            expandMining();
        int staticDefense=buildings[Castle]+buildings[Cannon]+buildings[Tower];
        if(!reserve&&emergency&&danger>=800&&staticDefense<=2&&cash>=110&&o.round<740)
            construct(Tower,home);
        if(!reserve&&!emergency&&o.round>210&&o.round<950&&
           (cash>=550||(pop+5>=o.cap&&cash>=320))&&staticDefense<12){
            int goal=frontier();
            if(o.mask&(1<<Powder)) construct(Cannon,goal);
            else construct(Castle,goal);
        }
        productionOrders(reserve,emergency);
    }
    bool direct(int p,int q,int d,bool tall=false)const{
        if(d<=1) return true;
        int a=hx[p], b=hy[p], x=hx[q]-a, y=hy[q]-b;
        for(int j=1;j<d;++j){
            int X=a*d+x*j, Y=b*d+y*j, Z=-X-Y;
            int px=(X+100*d+d/2)/d-100;
            int py=(Y+100*d+d/2)/d-100;
            int pz=(Z+100*d+d/2)/d-100;
            int ex=std::abs(px*d-X),ey=std::abs(py*d-Y),ez=std::abs(pz*d-Z);
            if(ex>=ey&&ex>=ez) px=-py-pz;
            else if(ey>=ez) py=-px-pz;
            int r=py*50+px+py/2;
            if(!valid(r)||terrain[r]=='#') return false;
            if(!tall&&terrain[p]!='^'&&(terrain[r]=='T'||(terrain[r]=='^'&&terrain[q]!='^')))return false;
        }
        return true;
    }
    int power(const Unit& u,const Unit& v,int from)const{
        int k=u.kind;
        int a=counterDamage(k,v.kind,combatPower(k,o.mask));
        if(terrain[from]=='^'&&terrain[v.pos]!='^') a=a*5/4;
        if(k==Archer||k==Rider){
            if(terrain[v.pos]=='T') a=a*4/5;
            if(v.kind==Shield) a/=2;
        }
        return a*(100-12*walls(v))/100;
    }
    int shotRange(int k)const{
        return ranges[k]+((o.mask&(1<<Powder))&&(k==Archer||k==Rider||k==Gunner)?1:0);
    }
    int predicted[cells]{}, mobilePredicted[cells]{};
    int walls(const Unit& v)const{
        int n=0;
        for(int j=0;j<degree[v.pos];++j){
            int q=adj[v.pos][j];
            const Building* b=enemyBuildingAt[q];
            if(b&&b->kind==Wall&&b->left==0&&b->team==v.team) ++n;
        }
        return std::min(2,n);
    }
    void fortInfluence(int kind,int from,int r,int damage){
        int y=from/50, x=from%50;
        for(int cy=std::max(0,y-r);cy<=std::min(49,y+r);++cy)
            for(int cx=std::max(0,x-r);cx<=std::min(49,x+r);++cx){
                int p=cy*50+cx, d=gap(from,p);
                if(!pass[p]||d>r||!direct(from,p,d,true)) continue;
                int a=d==r?damage*2/3:damage;
                if(terrain[from]=='^'&&terrain[p]!='^') a=a*5/4;
                if(kind==Cannon) otherThreat[p]+=a;
                else fortThreat[p]+=terrain[p]=='T'?a*4/5:a;
            }
    }
    void knightInfluence(const Unit& u,int mark){
        int damage=u.ready?19:38;
        auto strike=[&](int from,int amount){
            for(int j=0;j<degree[from];++j){
                int p=adj[from][j];
                if(!pass[p]||knightMarked[p]==mark) continue;
                knightMarked[p]=mark;
                int a=terrain[from]=='^'&&terrain[p]!='^'?amount*5/4:amount;
                otherThreat[p]+=a;
                knightBonus[p]+=a/2;
            }
        };
        strike(u.pos,damage);
        if(stopped(u.pos)||(enemyBuildingAt[u.pos]&&enemyBuildingAt[u.pos]->kind==Wall)) return;
        int mobile=damage*2/3;
        for(int j=0;j<degree[u.pos];++j){
            int p=adj[u.pos][j];
            if(!pass[p]||stopped(p)) continue;
            strike(p,mobile);
            for(int i=0;i<degree[p];++i){
                int q=adj[p][i];
                if(q!=u.pos&&pass[q]&&!stopped(q)) strike(q,mobile);
            }
        }
    }
    void threats(){
        int evaluated=0;
        for(auto u:foes){
            if((evaluated++%24)==0&&o.remaining_us()<4900) break;
            int k=u->kind;
            if(k==Medic) continue;
            if(k==Knight){knightInfluence(*u,evaluated);continue;}
            bool arrow=k==Archer||k==Rider;
            int r=ranges[k]+(k==Gunner||arrow);
            int damage=k==Gunner?60:attackPower[k];
            if(u->ready) damage=(damage+1)/2;
            int y=u->pos/50, x=u->pos%50;
            for(int cy=std::max(0,y-r);cy<=std::min(49,y+r);++cy)
                for(int cx=std::max(0,x-r);cx<=std::min(49,x+r);++cx){
                    int p=cy*50+cx, d=gap(u->pos,p);
                    if(!pass[p]||d>r||(k==Trebuchet&&d<4)) continue;
                    if(d>1&&k!=Trebuchet&&!direct(u->pos,p,d)) continue;
                    int a=damage;
                    if((arrow||k==Gunner)&&d==r) a=a*2/3;
                    if(terrain[u->pos]=='^'&&terrain[p]!='^') a=a*5/4;
                    if(arrow){
                        if(terrain[p]=='T') a=a*4/5;
                        arrowThreat[p]+=a;
                    }else otherThreat[p]+=a;
                    if(k==Spear) spearBonus[p]+=a/2;
                    if(arrow||k==Gunner) bowBonus[p]+=a/2;
                    if(k==Gunner) gunBonus[p]+=a*2/3;
                }
        }
        for(auto b:enemyBuildings){
            int k=b->kind;
            if(b->left||!(k==Base||k==Castle||k==Tower||k==Cannon)) continue;
            if(k==Base&&b->hp<=1800&&o.round<55) continue;
            int r=(k==Base?4:ranges[k])+(k==Tower||k==Castle);
            int damage=k==Castle?47:k==Base?21:attackPower[k];
            if(b->ready) damage/=2;
            fortInfluence(k,b->pos,r,damage);
        }
        for(const Memory& m:o.last_seen){
            int k=m.kind;
            if(o.round-m.round>36||!o.alive[m.team]||present[m.pos]||enemyBuildingAt[m.pos]) continue;
            if(k==Castle||k==Tower||k==Cannon){
                int damage=k==Castle?32:k==Cannon?37:15;
                fortInfluence(k,m.pos,ranges[k]+(k!=Cannon),damage);
            }
        }
    }
    void tracePursuit(){
        if(foes.empty()||!troops||o.remaining_us()<3700) return;
        pursuitReady=true;
        std::fill(pursuitDistance,pursuitDistance+cells,short(8));
        int fifo[cells], count=0;
        for(auto u:foes){
            if(pursuitTarget[u->pos]) continue;
            pursuitDistance[u->pos]=0;
            pursuitTarget[u->pos]=u;
            fifo[count++]=u->pos;
        }
        for(int i=0;i<count;++i){
            int p=fifo[i], d=pursuitDistance[p];
            if(d>=7) continue;
            for(int j=0;j<degree[p];++j){
                int q=adj[p][j];
                if(!pass[q]||pursuitTarget[q]) continue;
                pursuitDistance[q]=d+1;
                pursuitTarget[q]=pursuitTarget[p];
                fifo[count++]=q;
            }
        }
    }
    int risk(const Unit& u,int p)const{
        int k=u.kind, d=arrowThreat[p]+fortThreat[p];
        if(k==Shield) d=d/2+gunBonus[p];
        if(fast(k)) d+=spearBonus[p];
        if(k==Spear||k==Sapper) d+=bowBonus[p];
        else if(k!=Knight&&k!=Scout) d+=knightBonus[p];
        return d+otherThreat[p];
    }
    int exposure(const Unit& u,int p)const{
        int d=risk(u,p);
        if(!d) return 0;
        int escort=0, strong=0;
        for(int j=0;j<degree[p];++j){
            int q=adj[p][j];
            if(q!=u.pos&&unitAt[q]==o.me) ++escort;
            if(otherThreat[q]+arrowThreat[q]+fortThreat[q]>d/2&&unitAt[q]==o.me) ++strong;
        }
        int estimate=d*(8-std::min(4,strong))/8;
        int k=u.kind;
        int caution=k==Medic||k==Trebuchet||k==Ballista?8:k==Scout?7:u.hp>200?2:4;
        int penalty=estimate*caution/8+std::max(0,estimate-u.hp/2);
        if(estimate>=u.hp&&strong==0) penalty+=std::min(65,u.hp/2+15);
        return penalty-std::min(escort,2)*(k==Medic||k==Trebuchet?2:0);
    }
    int splash(int k)const{
        if(k==Ballista) return veteranStat(k,11,o.mask);
        if(k==Trebuchet) return 24;
        if(k==Cannon) return 16;
        return 0;
    }
    int unitValue(const Unit& v,int damage,int already)const{
        int hp=v.hp-already;
        if(hp<=0) return 0;
        int ratio=32+prices[v.kind]*60/health[v.kind];
        int value=std::min(damage,hp)*ratio/24;
        if(damage>=hp) value+=20+prices[v.kind]/5;
        else value+=std::max(0,24-hp/5);
        if(v.kind==Medic||v.kind==Ballista||v.kind==Trebuchet) value+=10;
        return value;
    }
    int areaValue(int p,int amount)const{
        if(!amount) return 0;
        int value=0;
        for(int j=0;j<degree[p];++j){
            int q=adj[p][j];
            if(enemyAt[q]) value+=unitValue(*enemyAt[q],amount,predicted[q])*4/5;
        }
        return value;
    }
    void account(int kind,int p,int dmg,bool mobile=false){
        if(mobile){mobilePredicted[p]+=dmg;return;}
        predicted[p]+=dmg;
        int amount=splash(kind);
        if(amount) for(int j=0;j<degree[p];++j){
            int q=adj[p][j];
            if(enemyAt[q]) predicted[q]+=amount;
        }
    }
    const Unit* aim(const Unit& u,int p,int& dmg,int& merit,bool mobile=false)const{
        const Unit* shot=nullptr;
        int best=0, r=shotRange(u.kind), amount=splash(u.kind);
        auto consider=[&](const Unit* v,int d){
            if(d>r||d<(u.kind==Trebuchet?4:1)) return;
            if(u.kind!=Trebuchet&&!direct(p,v->pos,d)) return;
            int a=power(u,*v,p);
            int used=predicted[v->pos]+(mobile?mobilePredicted[v->pos]:0);
            int value=unitValue(*v,a,used)+areaValue(v->pos,amount);
            if(value>best||(value==best&&shot&&v->id<shot->id)){
                best=value;shot=v;dmg=a;
            }
        };
        if(r==1){
            for(int i=0;i<degree[p];++i){
                const Unit* v=enemyAt[adj[p][i]];
                if(v) consider(v,1);
            }
        }else for(auto v:foes) consider(v,gap(p,v->pos));
        merit=best;
        return shot;
    }
    const Building* buildingTarget(const Unit& u,int p,int& dmg,int& merit,
                                   bool mobile=false,int priority=-1)const{
        const Building* shot=nullptr;
        int best=0, r=shotRange(u.kind), k=u.kind;
        auto consider=[&](const Building* b){
            int d=gap(p,b->pos), impact=d-radius(b->kind);
            if(impact>r||impact<(k==Trebuchet?4:1)) return;
            if(k!=Trebuchet&&r>1&&!direct(p,b->pos,d)) return;
            int a=combatPower(k,o.mask);
            if(k==Sapper) a=veteranStat(k,54,o.mask);
            if(k==Ballista) a=veteranStat(k,84,o.mask);
            if(k==Trebuchet) a=210;
            if((k==Ballista||k==Trebuchet)&&(o.mask&(1<<Powder))) a=a*6/5;
            if(k==Rider||k==Archer) a/=2;
            if(k==Gunner) a=a*3/4;
            if(terrain[p]=='^'&&terrain[b->pos]!='^') a=a*5/4;
            int hp=b->hp-predicted[b->pos]-(mobile?mobilePredicted[b->pos]:0);
            if(hp<=0) return;
            int value=std::min(a,hp)+(k==Trebuchet||k==Ballista?0:12);
            if(b->kind==Base) value=value*6/5+20;
            if(b->kind==Castle||b->kind==Cannon) value=value*6/5+14;
            if(b->kind==Tower) value+=19;
            if(hp<=a) value+=42+prices[b->kind]/7;
            if(b->pos==priority) value+=28;
            value+=areaValue(b->pos,splash(k));
            if(value>best||(value==best&&shot&&b->id<shot->id)){
                best=value;shot=b;dmg=a;
            }
        };
        if(r==1){
            for(int i=0;i<degree[p];++i){
                const Building* b=enemyBuildingAt[adj[p][i]];
                if(b&&b!=shot) consider(b);
            }
        }else for(auto b:enemyBuildings) consider(b);
        merit=best;
        return shot;
    }
    void fortOrders(){
        if(foes.empty()) return;
        for(auto b:forts){
            if(b->kind==Base||b->ready) continue;
            int r=ranges[b->kind];
            if((o.mask&(1<<Powder))&&(b->kind==Tower||b->kind==Castle)) ++r;
            int best=0, dmg=0;
            const Unit* shot=nullptr;
            for(auto v:foes){
                int d=gap(b->pos,v->pos);
                if(d>r||!direct(b->pos,v->pos,d,true)) continue;
                int a=combatPower(b->kind,o.mask);
                if(terrain[b->pos]=='^'&&terrain[v->pos]!='^') a=a*5/4;
                if(b->kind!=Cannon){
                    if(v->kind==Shield) a/=2;
                    if(terrain[v->pos]=='T') a=a*4/5;
                }
                a=a*(100-12*walls(*v))/100;
                int value=unitValue(*v,a,predicted[v->pos])+areaValue(v->pos,splash(b->kind));
                if(value>best){best=value;shot=v;dmg=a;}
            }
            if(shot){
                c.attack(b->id,shot->id);
                account(b->kind,shot->pos,dmg);
            }
        }
    }
    bool stopped(int p)const{return pass[p]==2||terrain[p]=='~'||terrain[p]=='T';}
    bool firstFree(int p)const{return pass[p]&&stageAt[p]<0&&!firstUsed[p];}
    bool finalFree(int p)const{return pass[p]&&stageAt[p]<0&&!reserved[p];}
    int localScore(const Unit& u,int p,int goal,const Field& f,const Unit* v,
                   const Unit* patient,bool mobile,bool fleeing,bool guard)const{
        int k=u.kind;
        int left=f.d[p]<inf?f.length(p):gap(p,goal)+80;
        int score=-left*(fleeing?7:16)-std::min(24,gap(p,goal));
        if(terrain[p]=='^') score+=v?12:2;
        if(stopped(p)&&fast(k)) score-=6;
        if(guard&&gap(p,goal)>2) score-=48;
        int cost=exposure(u,p);
        score-=fleeing?cost*2:cost;
        if(patient){
            int d=gap(p,patient->pos);
            score-=26*std::min(8,std::max(0,d-2));
            if(d<=2) score+=21;
        }
        if(v){
            int d=gap(p,v->pos);
            if(k==Medic||k==Scout||fleeing){
                int safe=k==Scout?3:5;
                score-=14*std::max(0,safe-d);
            }else if(k==Trebuchet||k==Ballista){
                int preferred=k==Trebuchet?7:5;
                score-=22*std::max(0,preferred-d)+9*std::max(0,d-shotRange(k));
                if(d<=shotRange(k)&&(k==Trebuchet||direct(p,v->pos,d))) score+=24;
            }else if(k==Archer||k==Rider||k==Gunner){
                int r=shotRange(k);
                score-=14*std::abs(r-d);
                if(d<=r&&direct(p,v->pos,d)) score+=28;
                if(k==Rider&&d<=r&&mobile) score+=20;
            }else{
                if(pursuitReady&&ranges[k]==1) d=pursuitDistance[p];
                score-=19*d;
                if(k==Knight&&mobile&&!stopped(p)){
                    for(int j=0;j<degree[p];++j) if(enemyAt[adj[p][j]]){
                        score+=30;break;
                    }
                }
            }
        }
        return score;
    }
    void orderMove(const Unit& u,int first,int second,int target=-1,int cell=-1,int dmg=0){
        if(target>=0){
            c.step_attack(u.id,first,target,second);
            account(u.kind,cell,dmg,true);
        }else c.step(u.id,first,second);
        int q=second<0?first:second;
        stageAt[u.pos]=-1;
        firstUsed[first]=1;reserved[q]=1;
        int uid=u.id&8191;
        lastOrigin[uid]=u.pos;lastMoveRound[uid]=o.round;
    }
    bool rotateWounded(const Unit& u,const Unit* healer,int goal,bool guard){
        if(!healer||u.kind!=Knight||!pass[u.pos]||reserved[u.pos]||firstUsed[u.pos]) return false;
        int oldExposure=exposure(u,u.pos), oldDistance=gap(u.pos,healer->pos);
        const Unit* replacement=nullptr;
        int best=inf;
        for(int j=0;j<degree[u.pos];++j){
            int p=adj[u.pos][j];
            auto v=allyAt[p];
            if(!v||v->kind!=Knight||v->hp<230||handled[p]||!pass[p]||
               reserved[p]||firstUsed[p]||taskAt[p]!=taskAt[u.pos]||staying[p]!=staying[u.pos]||
               (guard&&gap(p,goal)>2)) continue;
            int d=gap(p,healer->pos), danger=exposure(u,p);
            if(d>2||d>oldDistance||danger+7>oldExposure) continue;
            int score=d*12+danger*2-v->hp/16;
            if(score<best){best=score;replacement=v;}
        }
        if(!replacement) return false;
        int dmg=0, merit=0;
        const Unit* shot=nullptr;
        if(!replacement->ready&&!stopped(u.pos)&&!stopped(replacement->pos))
            shot=aim(*replacement,u.pos,dmg,merit,true);
        handled[replacement->pos]=1;
        orderMove(u,replacement->pos,-1);
        if(shot) orderMove(*replacement,u.pos,-1,shot->id,shot->pos,dmg);
        else orderMove(*replacement,u.pos,-1);
        return true;
    }
    bool shiftCharge(const Unit& u,int goal,const Field& f,int current,bool guard){
        if(stopped(u.pos)) return false;
        int best=current+32, a=-1, b=-1, damage=0;
        int oldRisk=exposure(u,u.pos), oldDistance=f.length(u.pos);
        const Unit* shot=nullptr;
        auto compare=[&](int first,int second){
            int p=second<0?first:second;
            if(guard&&gap(p,goal)>2) return;
            int h=terrain[p]=='^'?10:0;
            if(terrain[u.pos]=='^') h-=10;
            int distance=f.length(p);
            int advance=std::clamp(oldDistance-distance,-4,4)*4;
            for(int j=0;j<degree[p];++j){
                const Unit* v=enemyAt[adj[p][j]];
                if(!v) continue;
                int dmg=power(u,*v,p);
                int value=unitValue(*v,dmg,predicted[v->pos]+mobilePredicted[v->pos]);
                if(value<=0) continue;
                value+=h+advance-9*(v->stationary==0);
                if(value+oldRisk<=best) continue;
                value+=oldRisk-exposure(u,p);
                if(value>best){
                    best=value;shot=v;damage=dmg;a=first;b=second;
                }
            }
        };
        for(int j=0;j<degree[u.pos];++j){
            int p=adj[u.pos][j];
            if(!firstFree(p)||stopped(p)) continue;
            if(finalFree(p)) compare(p,-1);
            for(int i=0;i<degree[p];++i){
                int q=adj[p][i];
                if(finalFree(q)&&!stopped(q)) compare(p,q);
            }
        }
        if(!shot) return false;
        orderMove(u,a,b,shot->id,shot->pos,damage);
        return true;
    }
    void reloadMove(const Unit& u,const Unit& target,int goal,const Field& f,bool guard){
        int best=9, chosen=-1, r=shotRange(u.kind);
        int old=exposure(u,u.pos), before=gap(u.pos,target.pos);
        for(int j=0;j<degree[u.pos];++j){
            int p=adj[u.pos][j], d=gap(p,target.pos);
            if(!firstFree(p)||!finalFree(p)||(guard&&gap(p,goal)>2)||d>r||
               !direct(p,target.pos,d)) continue;
            int height=12*((terrain[p]=='^')-(terrain[u.pos]=='^'));
            int advance=2*std::clamp(f.length(u.pos)-f.length(p),-3,3);
            int score=old-exposure(u,p)+height+3*(d-before)+advance;
            if(score>best){best=score;chosen=p;}
        }
        if(chosen>=0) orderMove(u,chosen,-1);
    }
    bool move(const Unit& u,int goal,const Field& f,const Unit* v,
              const Unit* patient,bool fleeing,bool guard){
        int best=localScore(u,u.pos,goal,f,v,patient,false,fleeing,guard);
        int first=-1, second=-1;
        int uid=u.id&8191;
        int previous=lastMoveRound[uid]==o.round-1?lastOrigin[uid]:-1;
        bool onHorse=fast(u.kind);
        for(int j=0;j<degree[u.pos];++j){
            int p=adj[u.pos][j];
            if(!firstFree(p))continue;
            if(finalFree(p)){
                int s=localScore(u,p,goal,f,v,patient,true,fleeing,guard)-1-4*(p==previous);
                if(s>best){best=s;first=p;second=-1;}
            }
            if(!onHorse||stopped(p))continue;
            for(int i=0;i<degree[p];++i){
                int q=adj[p][i];
                if(!finalFree(q))continue;
                int s=localScore(u,q,goal,f,v,patient,u.kind==Knight,fleeing,guard)-3-4*(q==previous);
                if(s>best){best=s;first=p;second=q;}
            }
        }
        if(first<0) return false;
        int q=second<0?first:second, dmg=0, merit=0;
        const Unit* shot=nullptr;
        const Building* b=nullptr;
        if(!u.ready&&((u.kind==Knight&&!stopped(u.pos)&&!stopped(first)&&!stopped(q))||
                      (u.kind==Rider&&second<0))){
            shot=aim(u,q,dmg,merit,true);
            if(!shot) b=buildingTarget(u,q,dmg,merit,true,goal);
        }
        if(shot||b) orderMove(u,first,second,shot?shot->id:b->id,shot?shot->pos:b->pos,dmg);
        else orderMove(u,first,second);
        return true;
    }
    int chooseEnemy(const int* ownership)const{
        int score=inf, enemy=-1;
        for(int i=0;i<(int)o.bases.size();++i) if(i!=o.me&&o.alive[i]){
            int rank=homeGap[o.bases[i]]*5;
            bool seen=false;
            for(auto b:enemyBuildings) if(b->team==i){
                if(b->kind==Castle) rank+=13;
                if(b->kind==Cannon) rank+=20;
                if(b->kind==Base){rank+=b->hp/45;seen=true;}
            }
            if(!seen){
                int hp=-1;
                for(const Memory& m:o.last_seen) if(m.kind==Base&&m.team==i){
                    hp=m.hp; break;
                }
                rank+=hp>=0?hp/48:o.round<175?45:62;
            }
            if(o.bases.size()>2) rank-=13*ownership[i];
            if(o.round>=820&&ownership[i]>=ownership[o.me]){
                for(auto b:enemyBuildings) if(b->kind==Base&&b->team==i&&b->hp>=baseHealth+250)
                    rank-=45;
            }
            if(i==lastEnemy) rank-=32;
            if(rank<score){score=rank;enemy=i;}
        }
        return enemy;
    }
    void assignGuards(int ns,const int* pos,const int* other,const int* foeHp,int main){
        for(int i=0;i<ns;++i) if(o.sites[i].owner==o.me){
            int required=1;
            if(main!=4&&troops>=8) required+=std::min(8,foeHp[i]/310);
            if(troops<10&&foeHp[i]<160&&o.sites[i].claim<0) required=1;
            for(int n=0;n<required;++n){
                const Unit* best=nullptr;
                int value=inf;
                for(auto u:ours){
                    if(staying[u->pos]||u->kind==Medic||u->kind==Trebuchet||u->kind==Ballista) continue;
                    int actual=std::min(gap(u->pos,pos[i]),valid(other[i])?gap(u->pos,other[i]):inf);
                    if((main==4||troops<=4)&&actual>2) continue;
                    int d=goals[i].length(u->pos);
                    if(d==inf) continue;
                    int rank=d*8+actual*2+(actual>2?9:0);
                    if(foeHp[i]<180){
                        if(u->kind==Knight) rank+=11;
                        if(u->kind==Scout) rank-=18;
                    }else{
                        if(u->kind==Scout) rank+=22;
                        if(u->hp<=60) rank+=12;
                    }
                    if(rank<value){value=rank;best=u;}
                }
                if(!best) break;
                if(n==0||value<=95){
                    taskAt[best->pos]=i;
                    staying[best->pos]=1;
                }else break;
            }
        }
    }
    void assignScouts(int ns,const int* foeHp,int main){
        if(o.round>=155||main==4) return;
        bool sent[3]{};
        for(auto u:ours) if(u->kind==Scout&&!staying[u->pos]){
            int best=inf, site=-1;
            for(int i=0;i<ns;++i){
                const Site& s=o.sites[i];
                if(s.owner==o.me||sent[i]||foeHp[i]>275) continue;
                int d=goals[i].length(u->pos), value=d*4+foeHp[i]/8;
                if(i==main&&troops>=2) value+=13;
                if(s.claim==o.me) value-=s.progress;
                if(d<inf&&value<best){best=value;site=i;}
            }
            if(site>=0){
                taskAt[u->pos]=site;
                sent[site]=true;
            }
        }
    }
    void assignDefense(int count){
        std::vector<const Unit*> candidates;
        for(auto u:ours) if(!staying[u->pos]&&u->kind!=Medic&&u->kind!=Scout)
            candidates.push_back(u);
        auto rank=[&](const Unit* u){
            return 3*goals[4].length(u->pos)-u->hp/30-(fast(u->kind)?8:0);
        };
        std::sort(candidates.begin(),candidates.end(),[&](const Unit* a,const Unit* b){return rank(a)<rank(b);});
        for(int i=0;i<count&&i<(int)candidates.size();++i)
            if(goals[4].d[candidates[i]->pos]<inf) taskAt[candidates[i]->pos]=4;
    }
    void contestFarAnchor(int site,int ownFirst,int ownSecond,const int* enemyAtAnchor,int* goalsPos){
        const Site& s=o.sites[site];
        if(!valid(s.second)||gap(s.pos,s.second)<4||s.owner==o.me||
           anchorStalled[site]<5||troops<8||o.remaining_us()<4500) return;
        if(ownFirst+ownSecond==0) return;
        int opposite=ownFirst>=ownSecond?s.second:s.pos;
        if(ownFirst>0&&ownSecond>0&&enemyAtAnchor[0]!=enemyAtAnchor[1])
            opposite=enemyAtAnchor[0]>enemyAtAnchor[1]?s.pos:s.second;
        goalsPos[6]=opposite;
        goals[6].fill(pass,opposite,-1,1);
        std::vector<const Unit*> candidates;
        for(auto u:ours){
            if(taskAt[u->pos]!=site||staying[u->pos]||u->kind==Medic||u->kind==Scout) continue;
            if(goals[6].d[u->pos]==inf) continue;
            int near=opposite==s.pos?s.second:s.pos;
            if(gap(u->pos,near)<=2&&gap(u->pos,opposite)>2) continue;
            candidates.push_back(u);
        }
        auto rank=[&](const Unit* u){
            return goals[6].d[u->pos]*(fast(u->kind)?2:3)-u->hp/35;
        };
        std::sort(candidates.begin(),candidates.end(),[&](const Unit* a,const Unit* b){return rank(a)<rank(b);});
        int count=std::clamp(troops/5,3,12);
        for(int i=0;i<count&&i<(int)candidates.size();++i) taskAt[candidates[i]->pos]=6;
    }
    int raidObjective(int& approach)const{
        int best=33, target=-1;
        auto consider=[&](int p,int kind,int hp,int ore,int fogAge){
            int value=0;
            if(kind==Collector){
                value=126+(valid(ore)&&terrain[ore]=='*'?14:0);
                for(const Ore& m:o.ores) if(m.pos==ore&&m.left==0) value-=44;
            }else if(kind==Academy) value=112;
            else if(kind==Barracks) value=109;
            else if(kind==Workshop) value=99;
            else return;
            int d1=inf, d2=inf;
            for(auto u:ours) if(u->kind==Knight&&u->hp>=155&&
                 !staying[u->pos]&&taskAt[u->pos]!=4&&taskAt[u->pos]!=6){
                int d=gap(u->pos,p);
                if(d<d1){d2=d1;d1=d;}
                else if(d<d2) d2=d;
            }
            if(d2>23) return;
            int ring=radius(kind)+1, open=0, risk1=inf, risk2=inf;
            visitDisk(p,ring,[&](int q){
                if(!pass[q]||gap(p,q)<ring) return;
                int risk=fortThreat[q]+arrowThreat[q]+otherThreat[q];
                if(risk<=70) ++open;
                if(risk<risk1){risk2=risk1;risk1=risk;}
                else if(risk<risk2) risk2=risk;
            });
            if(open<2) return;
            value-=2*d2+d1+risk1/2+risk2+fogAge/3;
            value+=std::max(0,health[kind]-hp)*21/health[kind];
            if(p==previousRaidSite&&o.round-previousRaidTurn<=9) value+=22;
            if(value>best){best=value;target=p;approach=ring;}
        };
        for(auto b:enemyBuildings) consider(b->pos,b->kind,b->hp,b->ore,0);
        for(const Memory& m:o.last_seen){
            int age=o.round-m.round;
            if(age<=48&&o.alive[m.team]&&!present[m.pos]&&!enemyBuildingAt[m.pos])
                consider(m.pos,m.kind,m.hp,-1,age);
        }
        return target;
    }
    void assignRaid(int goal,int count,int ring=2){
        unsigned char penalty[cells];
        for(int p=0;p<cells;++p){
            int threat=fortThreat[p]/12+otherThreat[p]/30+arrowThreat[p]/31;
            int slow=terrain[p]=='~'||terrain[p]=='T'||pass[p]==2;
            penalty[p]=std::min(7,threat+slow+int(unitAt[p]==o.me));
        }
        goals[5].weighted(pass,penalty,goal,ring);
        std::vector<const Unit*> raiders;
        for(auto u:ours){
            if(u->kind==Knight&&!staying[u->pos]&&taskAt[u->pos]!=4&&taskAt[u->pos]!=6&&
               u->hp>=125&&goals[5].d[u->pos]<inf)
                raiders.push_back(u);
        }
        auto rank=[&](const Unit* u){
            int id=u->id&8191;
            bool returning=raidBase[id]==goal&&raidRound[id]==o.round-1;
            return goals[5].d[u->pos]-18*returning-u->hp/32;
        };
        std::sort(raiders.begin(),raiders.end(),[&](const Unit* a,const Unit* b){return rank(a)<rank(b);});
        for(int j=0;j<count&&j<(int)raiders.size();++j){
            const Unit& u=*raiders[j];
            taskAt[u.pos]=5;
            int id=u.id&8191;
            raidBase[id]=goal; raidRound[id]=o.round;
        }
    }
    void tactics(){
        fortOrders();
        if(o.remaining_us()<2700) return;
        tracePursuit();
        int ns=std::min(3,int(o.sites.size())), owned=0;
        int pos[7]{home,home,home,home,home,home,home}, alternate[3]{-1,-1,-1};
        int contest[3]{}, allied[3]{}, opponents[3]{}, ownership[8]{};
        int ownAtAnchor[3][2]{}, enemyAtAnchor[3][2]{};
        for(int i=0;i<ns;++i){
            const Site& s=o.sites[i];
            pos[i]=s.pos;
            alternate[i]=s.second;
            if(s.owner>=0&&s.owner<8) ++ownership[s.owner];
            if(s.owner!=previousOwner[i]){
                lastOwnershipRound=o.round;
                previousOwner[i]=s.owner;
            }
            for(auto v:foes){
                int a=gap(v->pos,s.pos), b=valid(s.second)?gap(v->pos,s.second):inf;
                if(a<=2) enemyAtAnchor[i][0]+=v->hp;
                if(b<=2) enemyAtAnchor[i][1]+=v->hp;
                int d=std::min(a,b);
                if(d<=6) opponents[i]+=v->hp;
                if(d<=2) ++contest[i];
            }
            for(auto u:ours){
                int a=gap(u->pos,s.pos), b=valid(s.second)?gap(u->pos,s.second):inf;
                if(a<=2) ++ownAtAnchor[i][0];
                if(b<=2) ++ownAtAnchor[i][1];
                if(std::min(a,b)<=6) allied[i]+=u->hp;
            }
            if(s.owner==o.me) ++owned;
            if(valid(s.second)&&s.owner!=o.me&&s.claim!=o.me&&
               ownAtAnchor[i][0]+ownAtAnchor[i][1]>0) ++anchorStalled[i];
            else anchorStalled[i]=0;
            goals[i].fill(pass,s.pos,s.second,1);
        }
        int enemy=chooseEnemy(ownership);
        lastEnemy=enemy;
        if(enemy>=0) pos[3]=pos[5]=o.bases[enemy];
        int close=inf, defenders=0, attackerScore=0, enemySiege=0;
        for(auto u:ours) if(homeGap[u->pos]<=10) defenders+=u->hp;
        for(auto b:forts) if(homeGap[b->pos]<=5&&b->kind!=Base)
            defenders+=b->kind==Castle?400:180;
        for(auto v:foes){
            int d=homeGap[v->pos];
            close=std::min(close,d);
            bool siege=v->kind==Trebuchet||v->kind==Ballista;
            if(siege&&d<=11) ++enemySiege;
            int score=45-3*d+12*(siege&&d<=11)+5*(v->kind==Knight);
            if(score>attackerScore){pos[4]=v->pos;attackerScore=score;}
        }
        int deficit=danger-defenders*4/5;
        bool defend=(close<=8&&deficit>=700)||
                    (baseHealth<1050&&close<=7&&deficit>=200)||
                    (enemySiege>=2&&deficit>=450);
        bool reinforce=!defend&&(close<=10||enemySiege)&&deficit>=260;
        if(defend||reinforce) goals[4].fill(pass,pos[4],-1,2);

        int main=3, value=-inf;
        for(int i=0;i<ns;++i){
            const Site& s=o.sites[i];
            int approach=inf;
            for(int p:homeRing) approach=std::min(approach,goals[i].length(p));
            int rank=190-4*std::min(44,approach);
            if(s.owner==o.me) rank-=contest[i]?30:135;
            else if(s.owner<0) rank+=18;
            else if(o.round>=520) rank+=18*std::max(0,ownership[s.owner]-owned);
            if(s.claim==o.me) rank+=s.progress*3;
            rank+=std::min(55,allied[i]/48);
            if(i==lastCampaign) rank+=14;
            if(owned<2) rank-=std::min(65,std::max(0,opponents[i]-allied[i])/33);
            if(approach==inf&&allied[i]==0) rank-=80;
            if(rank>value){value=rank;main=i;}
        }
        lastCampaign=main;
        if(enemy>=0&&owned==ns&&troops>=6) main=3;
        if(defend) main=4;
        if(main==3) goals[3].fill(pass,pos[3],-1,2);
        for(auto u:ours) taskAt[u->pos]=main;
        assignGuards(ns,pos,alternate,opponents,main);
        assignScouts(ns,opponents,main);
        if(reinforce) assignDefense(std::clamp(deficit/170,2,12));
        if(main<ns) contestFarAnchor(main,ownAtAnchor[main][0],ownAtAnchor[main][1],
                                    enemyAtAnchor[main],pos);
        bool stalled=o.round>=470&&o.round-lastOwnershipRound>=60&&
                     army[Knight]>=20&&danger<500;
        if(enemy>=0&&(owned>=2||stalled)&&main<3&&army[Knight]>=13&&o.remaining_us()>4200){
            int quota=owned>=2?std::clamp((army[Knight]-8)/2,3,18):
                               std::clamp((army[Knight]-12)/3,4,10);
            int localPressure=0;
            for(int i=0;i<ns;++i) if(o.sites[i].owner==o.me)
                localPressure+=std::max(0,opponents[i]-allied[i]);
            if(localPressure<1100) assignRaid(pos[5],quota);
        }else if(owned==1&&main<ns&&army[Knight]>=(o.bases.size()>2?10:7)&&
                 danger<380&&baseHealth>=1670&&o.round>=105&&o.round<395&&
                 opponents[main]<allied[main]+670&&o.remaining_us()>4600){
            int ring=1, objective=raidObjective(ring);
            if(valid(objective)){
                pos[5]=objective;
                previousRaidSite=objective;
                previousRaidTurn=o.round;
                int count=std::clamp((army[Knight]-4)/2,3,5);
                assignRaid(objective,count,ring);
            }
        }

        std::sort(ours.begin(),ours.end(),[&](const Unit* a,const Unit* b){
            if((a->kind==Medic)!=(b->kind==Medic))return b->kind==Medic;
            int da=goals[taskAt[a->pos]].length(a->pos),db=goals[taskAt[b->pos]].length(b->pos);
            if(da!=db)return da<db;
            return a->id<b->id;
        });
        int processed=0;
        for(const Unit* up:ours){
            if((processed++%8)==0&&o.remaining_us()<1750) break;
            const Unit& u=*up;
            if(handled[u.pos]) continue;
            handled[u.pos]=1;
            int g=taskAt[u.pos];
            int goal=pos[g];
            if(g<ns&&valid(alternate[g])&&gap(u.pos,alternate[g])<gap(u.pos,goal)) goal=alternate[g];
            const Unit* nearby=nullptr;
            int dist=inf;
            if(pursuitReady&&ranges[u.kind]==1&&u.kind!=Scout){
                nearby=pursuitTarget[u.pos];
                dist=pursuitDistance[u.pos];
            }else for(auto v:foes){
                int d=gap(u.pos,v->pos);
                if(d<dist||(d==dist&&nearby&&v->hp<nearby->hp)){
                    dist=d;nearby=v;
                }
            }
            bool siege=u.kind==Trebuchet||u.kind==Ballista;
            if(dist>(siege?10:7)||(u.kind==Scout&&dist>4)||(g==5&&dist>2)||
               (g==6&&!siege&&dist>3)) nearby=nullptr;
            const Unit* patient=nullptr;
            int dangerHere=risk(u,u.pos);
            bool fleeing=(u.hp<=110&&dangerHere>=std::max(25,u.hp/2))||
                         (siege&&nearby&&(dist<=2||(nearby->kind==Knight&&dist==3&&dangerHere>=32)));
            if(!siege&&u.kind!=Medic&&u.kind!=Scout&&u.hp<=105&&dangerHere>=24){
                int best=inf;
                for(auto healer:medics){
                    int d=gap(u.pos,healer->pos);
                    if(d>5) continue;
                    int threat=risk(*healer,healer->pos);
                    if(threat>=dangerHere) continue;
                    int cost=7*d+threat;
                    if(cost<best){best=cost;patient=healer;}
                }
                if(patient) fleeing=true;
            }
            bool guard=staying[u.pos];
            if(u.kind==Medic){
                bool healing=false;
                int need=0;
                for(auto v:ours) if(v!=up&&v->kind!=Trebuchet&&v->kind!=Ballista){
                    int d=gap(u.pos,v->pos);
                    if(d>8) continue;
                    int wound=veteranStat(v->kind,health[v->kind],o.mask)-v->hp;
                    if(wound<=3) continue;
                    if(d<=2) healing=true;
                    int score=std::min(70,wound)-d*7;
                    if(score>need){need=score;patient=v;}
                }
                if(healing&&!fleeing) continue;
            }else{
                int dmg=0, bdmg=0, value=0, bvalue=0;
                const Unit* shot=aim(u,u.pos,dmg,value);
                const Building* b=buildingTarget(u,u.pos,bdmg,bvalue,false,g==5?goal:-1);
                if(shot||b){
                    int setup=u.kind==Trebuchet?2:u.kind==Ballista?1:0;
                    bool canFire=!u.ready&&u.stationary>=setup;
                    if(fleeing&&(!canFire||dangerHere<u.hp)&&
                       (move(u,goal,goals[g],nearby,patient,true,guard)||
                        rotateWounded(u,patient,goal,guard))) continue;
                    if(u.kind==Knight&&canFire&&shot&&o.remaining_us()>2900&&
                       shiftCharge(u,goal,goals[g],value,guard))
                        continue;
                    if(u.kind==Gunner&&u.ready&&shot)
                        reloadMove(u,*shot,goal,goals[g],guard);
                    if(canFire){
                        if(shot&&(!b||!siege||value>=bvalue)){
                            c.attack(u.id,shot->id);
                            account(u.kind,shot->pos,dmg);
                        }else if(b){
                            c.attack(u.id,b->id);
                            account(u.kind,b->pos,bdmg);
                        }
                    }
                    continue;
                }
            }
            if(guard&&gap(u.pos,goal)<=2&&(!nearby||dist>2)) continue;
            if(!move(u,goal,goals[g],nearby,patient,fleeing,guard)&&fleeing)
                rotateWounded(u,patient,goal,guard);
        }
    }
};
}

void act(const arena::Obs& o,arena::Commands& c){
    if(!initialized) initialize(o);
    Turn turn(o,c);
    c.orders.reserve(256);
    if(o.remaining_us()>6500) turn.threats();
    turn.economy();
    turn.tactics();
    lastOrderCount=int(c.orders.size());
}
