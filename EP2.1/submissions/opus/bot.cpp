#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
using namespace arena;

// ============================================================ shared static tables
constexpr int NN=2500, INF=9999;
static int AX[NN],RY[NN];
static int16_t NB[NN][6];
static uint8_t NC[NN],wterr[NN],slowc[NN];
static std::string TL;
using Field=std::array<int16_t,NN>;
static bool tablesReady=false;

static inline int dst(int a,int b){
    int x=AX[a]-AX[b],z=RY[a]-RY[b],y=x+z;
    return (std::abs(x)+std::abs(z)+std::abs(y))/2;
}
static inline bool isHigh(int p){return TL[p]=='^';}
static void initTables(const std::string&tiles){
    if(tablesReady)return; tablesReady=true; TL=tiles;
    for(int p=0;p<NN;p++){
        AX[p]=axial(p);RY[p]=p/50;
        NC[p]=0; for(int n:neighbors(p))NB[p][NC[p]++]=(int16_t)n;
        char t=tiles[p];
        wterr[p]=walkableTerrain(t); slowc[p]=(t=='T'||t=='~');
    }
}
static int16_t qbuf[3][NN*7];
static void flood(Field& f,const std::vector<int>& src,bool fast,const uint8_t* b,int maxd=INF){
    f.fill(INF);
    int cnt[3]={0,0,0};
    for(int s:src)if(valid(s)&&f[s]!=0){f[s]=0;qbuf[0][cnt[0]++]=(int16_t)s;}
    int empty=0;
    for(int d=0;empty<3&&d<=maxd;d++){
        int k=d%3;
        if(!cnt[k]){empty++;continue;}
        empty=0;
        for(int i=0;i<cnt[k];i++){
            int p=qbuf[k][i]; if(f[p]!=d)continue;
            int w=(fast&&slowc[p])?2:1,nd=d+w,kk=nd%3;
            for(int j=0;j<NC[p];j++){
                int n=NB[p][j];
                if(b[n]||f[n]<=nd)continue;
                f[n]=(int16_t)nd; qbuf[kk][cnt[kk]++]=(int16_t)n;
            }
        }
        cnt[k]=0;
    }
}
static bool isCombat(int k){return k<Base&&k!=Scout&&k!=Medic;}
static bool isRanged(int k){return k==Archer||k==Rider||k==Gunner||k==Ballista||k==Trebuchet;}
static int rng(int k,int mask){
    int r=ranges[k];
    if((mask&(1<<Powder))&&(k==Archer||k==Rider||k==Gunner||k==Tower||k==Castle))r++;
    return r;
}
static double atkEff(int k,int mask){
    double a=combatPower(k,mask);
    switch(k){
        case Gunner:return a/2; case Trebuchet:return a/2; case Ballista:return a+18;
        case Cannon:return a/2+16; case Castle:return a*2; case Base:return 30; default:return a;
    }
}
static int maxHp(int k,int mask){return veteranStat(k,health[k],mask);}
static int dmgTo(int k,int pos,int vk,int vpos,int mask){
    int a=combatPower(k,mask);
    if(vk>=Base){
        switch(k){
            case Sapper:return veteranStat(k,54,mask);
            case Ballista:return (mask&(1<<Powder))?veteranStat(k,84,mask)*6/5:veteranStat(k,84,mask);
            case Trebuchet:return (mask&(1<<Powder))?252:210;
            case Archer:case Rider:return a/2;
            case Gunner:return a*3/4;
            default:return a;
        }
    }
    a=counterDamage(k,vk,a);
    if(vk==Shield&&(k==Archer||k==Rider||k==Castle||k==Tower))a/=2;
    if(isHigh(pos)&&!isHigh(vpos))a=a*5/4;
    if(TL[vpos]=='T'&&(k==Archer||k==Rider||k==Castle||k==Tower))a=a*4/5;
    return a;
}
static double points(int k,int hp,int mask){
    double a=atkEff(k,mask);
    double rb=isRanged(k)?1.45:1.0;
    if(k==Medic)return 14;
    if(k==Scout)return 9;
    if(k==Trebuchet)return 40;
    return std::sqrt(std::max(1,hp)*a)*rb;
}
static double valPerHp(int k){
    if(k>=Base)return k==Base?0.25:double(prices[k])/health[k]*0.5;
    return double(prices[k]+15)/health[k];
}
// line of sight approximation for direct fire
static bool los(int a,int b){
    int d=dst(a,b); if(d<=1)return true;
    bool ha=isHigh(a);
    double ax=AX[a],az=RY[a],bx=AX[b],bz=RY[b];
    for(int i=1;i<d;i++){
        double t=double(i)/d;
        double x=ax+(bx-ax)*t+1e-6,z=az+(bz-az)*t+2e-6,y=-x-z;
        int rx=(int)std::lround(x),ry=(int)std::lround(y),rz=(int)std::lround(z);
        double dx=std::fabs(rx-x),dy=std::fabs(ry-y),dz=std::fabs(rz-z);
        if(dx>dy&&dx>dz)rx=-ry-rz; else if(dy<=dz)rz=-rx-ry;
        int col=rx+rz/2; if(rz<0||rz>=50||col<0||col>=50)continue;
        char c=TL[rz*50+col];
        if(c=='#')return false;
        if(!ha&&(c=='T'||(c=='^'&&!isHigh(b))))return false;
    }
    return true;
}
static int midCell(int a,int b){
    int z=(RY[a]+RY[b])/2; int x=(AX[a]+AX[b])/2; int col=x+z/2; col=std::max(0,std::min(49,col)); return z*50+col;
}
struct Force{
    double hp=0,byHp[21]={0},cnt[21]={0};
    void add(int k,double h,double w=1){hp+=h*w;byHp[k]+=h*w;cnt[k]+=w;}
};
static double forceDps(const Force&a,const Force&b,int mask){
    double tot=0;
    for(int k=0;k<=Cannon;k++)if(a.cnt[k]>0){
        double base=atkEff(k,mask); if(base<=0)continue;
        double m=1;
        if(b.hp>0){
            m=0;
            for(int v=0;v<Base;v++)if(b.byHp[v]>0){
                double x=counterDamage(k,v,100)/100.0;
                if(v==Shield&&(k==Archer||k==Rider||k==Castle||k==Tower))x*=0.5;
                m+=x*b.byHp[v];
            }
            for(int v=Base;v<=Cannon;v++)if(b.byHp[v]>0)m+=b.byHp[v];
            m/=b.hp;
        }
        tot+=a.cnt[k]*base*m*(isRanged(k)?1.35:1.0);
    }
    return tot;
}
struct Params{
    int colGoal=20;          // collectors before the first age
    int ageRound=110;        // latest round to start the first age
    double floorMul=1.25;    // army floor scale
    double floorEarly=1.8;   // floor scale before round 100
    double attackNeed=1.15;  // global advantage to march
    int minAtk=8;
    double thrIn=0.85,thrKeep=0.45;
    int barDiv=22;           // income per barracks
    double age3Floor=1.3;    // army share needed before saving for age 3
    int castleFwd=1;
    int rush=0;              // sparring only
    double lamAdd=0;         // slot value in unit choice
    double knightMul=1.5;
    int workshop=0;
    int medDiv=1000;
    double homeThr=0.5;
    int bar1=2;              // barracks cap in age 1
    int barAt=1;             // collectors before the first barracks
    int age3Late=320;        // round after which age 3 is saved for regardless of army
    int harass=0;
    double richW=12;         // distance bonus for rich ore
    int spy=1;               // idle scout watches enemy bases
    int a3fix=1;
    double chDanger=0.012,killBonus=1.6,stayBonus=1.5; // charge scoring
    int standoff=0;          // do not walk into charge range without hitting first
    double hurt=0;           // health share below which a unit steps back
    int flow2=1,rad=7;       // flanking field, ratio radius
    int a3Col=20;            // collectors wanted before age 3
    int raid=4,raidMin=7;    // raiding party size and knights needed first
    int stepFast=1,stepCd=3,stepReach=9,ageHard=100,barStep=1,stepPar=0; double parGain=38,enFloor=1.15,contW=0.7,deny=0,contPen=14,strAdv=8,strSafe=10,defMul=1.8; int coh=4,strIn=-6,a3R=190,dangerNew=1; double spM=1,arM=1,shM=1,shareP=0.1,killMul=1e9; double stepMin=6; // network expansion
    double ffaAdd=0.7;       // extra advantage wanted in free for all
    int reactBar=0;          // extra barracks when short of army
    int noAge=0;             // sparring: stay in the first age and push
    double siegeMul=1.1;     // expected damage over base health needed to ignore the army
    double rushMul=1e9;      // same estimate for launching the march
};

struct U{
    int id,pos,kind,hp,ready,stat;
    int mode=0;           // 0 march,1 fight,2 flee,3 hold,4 defend task
    const Field* f=nullptr;
    int a=-1,b=-1,tgt=-1; // steps and target
    bool done=false,visiting=false,det=false,flank=false;
    int ne=99,nei=-1;     // nearest enemy distance / index in eus
    double r=9;           // local ratio
};
struct EU{int id,team,pos,kind,hp,ready,stat,seen;bool v;int rem;};
struct EB{int id,team,pos,kind,hp,left,seen;bool v;int rem;};
struct Threat{int pos;double pw;int n;int d;bool base;};
struct OreInfo{int pos,dh,de;bool rich;};
struct Pick{double v=0;int id=-1;int eu=-1,eb=-1;int dm=0;};

// ============================================================ the player
struct Bot{
Params P;
const Obs* O=nullptr;
Commands* C=nullptr;
int me=0,R=0,home=0,money=0,nTeams=2;
bool inited=false;
uint8_t blk[NN],vis[NN],occA[NN],occB[NN],moveBlk[NN];
int16_t myAt[NN],enAt[NN];
std::vector<U> my;
std::vector<EU> eus;
std::vector<EB> ebs;
std::vector<Building> mb;
std::array<int,8> teamVet{};
Field fHome,fArmy,fArmyFast,fFoe,fFoeFast,fFoe2,fFoeFast2,fRaid;
std::unordered_map<int,int> raiders; int raidPos=-1; bool finishing=false;
int banU[NN]; std::vector<std::array<int,3>> lastB;
std::array<Field,4> fBase;
std::array<Field,3> fSite,fSiteFast,fThr,fThrFast;
std::vector<Threat> threats;
double myPts=0,enPts[8]={0},enMaxPts=0,threatPw=0,homePts=0,enPeak[8]={0};
int nArmy=0,cntMy[21]={0},popUsed=0,siteOwnMe=0,siteOwnMax=0;
std::vector<std::pair<int,int>> planned;
std::vector<OreInfo> freeOres;
std::vector<int> qlen;
int focusSite=-1,lastStep=-99,lastScout=-99,strLast=-1;
std::unordered_map<int,int> detach,lastMode;
int gMode=0,attackTeam=-1,regroupUntil=0,attackSince=0;
double rc[NN]; int rs[NN];
int nCol=0,nBar=0,nBarDone=0,nCas=0,nCasDone=0,nAcad=0,nAcadDone=0,nBeacon=0,nWork=0;
std::vector<int> candE,candB;
uint64_t blkH=0,siteH=1,armyH=1,homeH=1; int armyKey=-2;
int baseHp[4]={1800,1800,1800,1800}; int siegeBase=-1,siegeId=-1,siegeEb=-1;
uint8_t eBld[NN]; // cells of enemy buildings: passable at a price for the march

// expected damage of a force on a base while under fire
double raidDamage(const Force&f,double dpsB,const Force&e,int em,double extraDps,double delay){
    double de=forceDps(e,f,em)+extraDps; double T=f.hp/std::max(1.0,de);
    return dpsB*std::max(0.0,T-delay)*0.5;
}
double bldDps(int k){
    double d=dmgTo(k,home,Base,home,O->mask); if(k==Gunner||k==Trebuchet)d*=0.5; return d;
}
void reset(const Params&p){
    std::fill(baseHp,baseHp+4,1800);
    blkH=0;siteH=armyH=homeH=1;armyKey=-2;
    raiders.clear();raidPos=-1;siegeBase=-1;finishing=false;strLast=-1;
    std::fill(banU,banU+NN,0);lastB.clear();
    P=p; inited=false; ebs.clear(); my.clear(); eus.clear(); teamVet.fill(0);
    std::fill(enPeak,enPeak+8,0.0); focusSite=-1; lastStep=-99; lastScout=-99; detach.clear(); lastMode.clear();
    gMode=0;attackTeam=-1;regroupUntil=0;attackSince=0; std::fill(rs,rs+NN,0);
}
void initAll(){
    inited=true; initTables(O->tiles);
    nTeams=(int)O->bases.size(); me=O->me; home=O->bases[me];
    uint8_t b[NN]; for(int p=0;p<NN;p++)b[p]=!wterr[p];
    for(int t=0;t<nTeams&&t<4;t++){ std::vector<int> s{O->bases[t]}; flood(fBase[t],s,false,b); }
}
int enemyDist(int p){
    int m=INF; for(int t=0;t<nTeams&&t<4;t++)if(t!=me&&O->alive[t])m=std::min<int>(m,fBase[t][p]);
    return m;
}
void parse(){
    R=O->round; money=O->money; me=O->me;
    std::memset(vis,0,sizeof vis);
    for(int p:O->visible)if(valid(p))vis[p]=1;
    for(int p=0;p<NN;p++){blk[p]=!wterr[p];myAt[p]=-1;enAt[p]=-1;occA[p]=occB[p]=0;}
    my.clear(); eus.clear(); mb.clear();
    for(auto&u:O->units){
        if(u.team==me){
            U m; m.id=u.id;m.pos=u.pos;m.kind=u.kind;m.hp=u.hp;m.ready=u.ready;m.stat=u.stationary;
            myAt[u.pos]=(int16_t)my.size(); my.push_back(m);
        }else{
            EU e{u.id,u.team,u.pos,u.kind,u.hp,u.ready,u.stationary,R,true,u.hp};
            enAt[u.pos]=(int16_t)eus.size(); eus.push_back(e);
            if(u.kind<=Rider&&u.hp>health[u.kind]&&u.team>=0&&u.team<8)teamVet[u.team]=1;
        }
    }
    for(auto&e:ebs)e.v=false;
    for(auto&b:O->buildings){
        if(b.team==me){mb.push_back(b);continue;}
        if(b.kind==Base)continue;
        bool f=false;
        for(auto&e:ebs)if(e.id==b.id){e.hp=b.hp;e.left=b.left;e.seen=R;e.v=true;e.rem=b.hp;f=true;break;}
        if(!f)ebs.push_back({b.id,b.team,b.pos,b.kind,b.hp,b.left,R,true,b.hp});
    }
    for(auto&m:O->last_seen){
        if(m.team==me)continue;
        if(m.kind<Base){
            if(m.team>=0&&m.team<nTeams&&!O->alive[m.team])continue;
            eus.push_back({m.id,m.team,m.pos,m.kind,m.hp,0,0,m.round,false,m.hp});
        }else if(m.kind!=Base){
            bool f=false; for(auto&e:ebs)if(e.id==m.id){f=true;break;}
            if(!f)ebs.push_back({m.id,m.team,m.pos,m.kind,m.hp,0,m.round,false,m.hp});
        }
    }
    for(size_t i=0;i<ebs.size();){
        auto&e=ebs[i];
        bool dead=(!e.v&&vis[e.pos])||(e.team>=0&&e.team<nTeams&&!O->alive[e.team])||(e.kind==Base);
        if(dead){ebs[i]=ebs.back();ebs.pop_back();}else i++;
    }
    for(int t=0;t<nTeams;t++)if(O->alive[t]){
        blk[O->bases[t]]=1;for(int n:neighbors(O->bases[t]))blk[n]=1;
        if(t!=me){
            int hp=t<4?baseHp[t]:2400,id=-1; bool v=false;
            if(R==110)hp=std::max(hp,2400); if(R==260)hp=std::max(hp,3200);
            for(auto&b:O->buildings)if(b.kind==Base&&b.team==t){hp=b.hp;id=b.id;v=true;}
            if(t<4)baseHp[t]=hp;
            ebs.push_back({id,t,O->bases[t],Base,hp,0,R,v,hp});
        }
    }
    blkH=77; auto mix=[](uint64_t x){x*=0x9E3779B97F4A7C15ull;x^=x>>29;x*=0xBF58476D1CE4E5B9ull;return x^(x>>32);};
    for(int t=0;t<nTeams;t++)if(O->alive[t])blkH+=mix(900000+t);
    for(auto&b:mb)if(!(b.kind==Wall&&!b.left)){
        blkH+=mix(b.pos*64+b.kind+(b.left?0:200000));
        blk[b.pos]=1; if(radius(b.kind))for(int n:neighbors(b.pos))blk[n]=1;
    }
    std::memset(eBld,0,sizeof eBld);
    for(auto&b:ebs){blkH+=mix(b.pos*64+b.kind);blk[b.pos]=1;eBld[b.pos]=1; if(radius(b.kind))for(int n:neighbors(b.pos))blk[n]=eBld[n]=1;}
}
int enemyMask(int team){return (team>=0&&team<8&&teamVet[team])?(1<<Veterans):0;}
double ratioOf(const Force&f,const Force&e,int em){
    double df=forceDps(f,e,O->mask),de=forceDps(e,f,em);
    return (f.hp+1)*(df+0.5)/((e.hp+1)*(de+0.5));
}
double ratioAt(int mid,int rad){
    Force f,e; int em=0;
    for(auto&u:my)if(isCombat(u.kind)&&dst(u.pos,mid)<=rad)f.add(u.kind,u.hp);
    for(auto&x:eus)if(isCombat(x.kind)&&(x.v||R-x.seen<=6)&&dst(x.pos,mid)<=rad){e.add(x.kind,x.hp);em|=enemyMask(x.team);}
    for(auto&b:mb)if(!b.left&&(b.kind==Castle||b.kind==Tower||b.kind==Cannon||(b.kind==Base&&O->age>=2))&&dst(b.pos,mid)<=6)f.add(b.kind,b.hp*0.35);
    for(auto&b:ebs)if(!b.left&&(b.kind==Castle||b.kind==Tower||b.kind==Cannon||b.kind==Base)&&dst(b.pos,mid)<=6){
        if(b.kind==Base&&b.hp<=1800)continue;
        e.add(b.kind,b.hp*0.35);
    }
    if(e.hp<=0)return 99;
    return ratioOf(f,e,em);
}
void assess(){
    myPts=0;nArmy=0;std::fill(cntMy,cntMy+21,0);
    for(auto&u:my){cntMy[u.kind]++; if(isCombat(u.kind)){nArmy++;myPts+=points(u.kind,u.hp,O->mask);}}
    for(int t=0;t<8;t++)enPts[t]=0;
    for(auto&e:eus)if(isCombat(e.kind)&&e.team>=0&&e.team<8)enPts[e.team]+=points(e.kind,e.hp,enemyMask(e.team));
    enMaxPts=0;
    for(int t=0;t<nTeams;t++)if(t!=me&&O->alive[t]){enPeak[t]=std::max(enPts[t],enPeak[t]*0.995);enMaxPts=std::max(enMaxPts,enPts[t]);}
    int own[8]={0};
    for(auto&s:O->sites)if(s.owner>=0&&s.owner<8)own[s.owner]++;
    siteOwnMe=own[me];siteOwnMax=0;for(int t=0;t<nTeams;t++)if(t!=me&&O->alive[t])siteOwnMax=std::max(siteOwnMax,own[t]);
    threats.clear();threatPw=0;
    std::vector<int> near;
    for(size_t i=0;i<eus.size();i++){
        auto&e=eus[i]; if(!isCombat(e.kind)||!(e.v||R-e.seen<=4))continue;
        bool hit=false;
        for(auto&b:mb){int x=dst(b.pos,e.pos)-radius(b.kind);int lim=b.kind==Base?(e.kind==Sapper?14:11):(b.kind==Collector?5:7); if(x<=lim){hit=true;break;}}
        if(hit)near.push_back((int)i);
    }
    std::vector<char> used(near.size(),0);
    for(size_t i=0;i<near.size();i++)if(!used[i]){
        Threat t{eus[near[i]].pos,0,0,99,false};
        for(size_t j=i;j<near.size();j++)if(!used[j]&&dst(eus[near[j]].pos,t.pos)<=6){
            used[j]=1; auto&e=eus[near[j]]; t.pw+=points(e.kind,e.hp,enemyMask(e.team))*(e.kind==Sapper||e.kind==Trebuchet?2.5:1.0); t.n++;
            t.d=std::min<int>(t.d,fBase[me][e.pos]);
        }
        t.base=t.d<=11; threatPw+=t.pw; threats.push_back(t);
    }
    std::sort(threats.begin(),threats.end(),[](const Threat&a,const Threat&b){return a.d<b.d;});
    homePts=0; for(auto&u:my)if(isCombat(u.kind)&&fBase[me][u.pos]<=14)homePts+=points(u.kind,u.hp,O->mask);
    for(auto&b:mb)if(!b.left&&b.kind==Castle)homePts+=200;
}

// ============================================================ placement
bool canPlace(int k,int p,int ore=-1){
    if(banU[p]>R)return false;
    if(!O->can_build(k,p,ore))return false;
    for(auto&q:planned){int gap=dst(p,q.second)-radius(k)-radius(q.first); if(gap<=int(radius(k)||radius(q.first)))return false;}
    return true;
}
void doBuild(int k,int p,int ore=-1){ C->build(k,p,ore); lastB.push_back({(int)C->orders.size()-1,k,p}); money-=prices[k]; planned.push_back({k,p}); }
void learnRejections(){ // hidden enemy buildings make can_build optimistic: stop retrying the same ground
    for(auto&is:O->issues){
        bool bad=is.reason==Problem::BadSite; if(!bad&&is.reason!=Problem::Conflict&&is.reason!=Problem::DuplicateBuild)continue;
        for(auto&b:lastB)if(b[0]==is.index){
            int rad=bad?3:0; for(int p=0;p<NN;p++)if(dst(p,b[2])<=rad)banU[p]=std::max(banU[p],R+(bad?40:4));
        }
    }
    lastB.clear();
}
int arcs(int p,int r){ // walkable arcs around a footprint, >=2 may plug a corridor
    static const int DX[6]={1,0,-1,-1,0,1},DZ[6]={0,1,1,0,-1,-1};
    int rad=r+1; int ring[24],n=0;
    int x=AX[p]+DX[4]*rad,z=RY[p]+DZ[4]*rad;
    for(int s=0;s<6;s++)for(int i=0;i<rad;i++){
        int col=x+(z>=0?z/2:0);
        ring[n++]=(z<0||z>=50||col<0||col>=50)?-1:z*50+col; x+=DX[s];z+=DZ[s];
    }
    int a=0; bool any=false;
    for(int i=0;i<n;i++){
        int q=ring[(i+n-1)%n];
        bool w=ring[i]>=0&&!blk[ring[i]],pw=q>=0&&!blk[q];
        if(w)any=true; if(w&&!pw)a++;
    }
    return any&&a==0?1:a;
}
bool enemyNear(int p,int r){
    for(auto&e:eus)if(isCombat(e.kind)&&(e.v||R-e.seen<=15)&&dst(e.pos,p)<=r)return true;
    return false;
}
void scanOres(){
    freeOres.clear();
    for(auto&m:O->ores){
        if(m.left==0||m.owner>=0)continue;
        bool taken=false; for(auto&b:mb)if(b.kind==Collector&&b.ore==m.pos){taken=true;break;}
        if(taken)continue;
        int dh=INF,de=INF;
        for(int j=0;j<NC[m.pos];j++){int n=NB[m.pos][j]; dh=std::min<int>(dh,fBase[me][n]); de=std::min(de,enemyDist(n));}
        if(dh>=INF)continue;
        freeOres.push_back({m.pos,dh,de,TL[m.pos]=='*'});
    }
}
bool pickCollector(int&bp,int&bo,double&bs){
    bs=1e9;bp=-1;
    for(auto&m:freeOres){
        if(m.dh>m.de+std::max(2,P.stepReach)&&!(myPts>1.6*enMaxPts&&R>200))continue;
        double base=m.dh-(m.rich?P.richW:0)+(m.dh+4>m.de?P.contPen:0);
        if(base>=bs)continue;
        if(enemyNear(m.pos,6))continue;
        for(int j=0;j<NC[m.pos];j++){
            int p=NB[m.pos][j]; if(!canPlace(Collector,p,m.pos))continue;
            double s=base+fBase[me][p]*0.05;
            if(arcs(p,0)>=2)s+=4;
            for(auto&x:freeOres)if(x.pos!=m.pos&&dst(x.pos,p)==1)s+=0.4;
            if(s<bs){bs=s;bp=p;bo=m.pos;}
        }
    }
    return bp>=0;
}
double reachGain(int p,int r){
    double g=0;
    for(auto&m:freeOres){
        if(m.dh>m.de)continue;
        int d=dst(p,m.pos)-r; if(d>6)continue;
        bool already=false;
        for(auto&b:mb)if(extends(b.kind)&&dst(b.pos,m.pos)-radius(b.kind)<=6){already=true;break;}
        if(!already)g+=m.rich?1.5:1;
    }
    return g;
}
int placeBig(int k,bool forward,int focus){
    int best=-1;double bs=1e9; if(tick())return -1;
    for(int p=0;p<NN;p++){
        int dh=fBase[me][p]; if(dh>32)continue;
        int de=enemyDist(p); if(dh+4>de)continue;
        if(!canPlace(k,p))continue;
        double s=0;
        if(forward){ s=dst(p,focus)*1.6+dh*0.25; if(enemyNear(p,9))s+=30; }
        else{
            s=std::abs(dh-6)*1.0+0.12*de; s-=2.2*std::min(4.0,reachGain(p,1));
            if(enemyNear(p,8))s+=25;
            if(k==Workshop){int c=0;for(auto&b:mb)if((b.kind==Barracks||b.kind==Castle)&&dst(b.pos,p)-2<=3)c++; s-=c*6;}
            else if(nWork&&k==Barracks)for(auto&b:mb)if(b.kind==Workshop&&dst(b.pos,p)-2<=3)s-=6;
        }
        for(auto&x:freeOres)if(dst(x.pos,p)<=2)s+=2.5;
        if(arcs(p,1)>=2)s+=6;
        if(s<bs){bs=s;best=p;}
    }
    return best;
}
int placeStep(int k){ // stepping stone towards unreachable ore
    int best=-1;double bs=0.01;
    for(int p=0;p<NN;p++){
        int dh=fBase[me][p]; if(dh>40)continue;
        if(!canPlace(k,p))continue;
        double g=reachGain(p,radius(k))*10;
        if(g<=0){
            int d=99; for(auto&m:freeOres)if(m.dh<=m.de)d=std::min(d,dst(p,m.pos));
            if(d<99)g=std::max(0.0,(14-d)*0.4);
        }
        g-=dh*0.05; if(arcs(p,radius(k))>=2)g-=3; if(enemyNear(p,8))g-=30;
        if(g>bs){bs=g;best=p;}
    }
    return best;
}
// value-driven expansion step: unlock or approach the ore we do not reach yet
int placeStep2(int k,double&bestG){
    int best=-1; bestG=P.stepMin; int rk=radius(k); if(tick())return -1;
    struct T{int pos;double v;int nd;}; std::vector<T> t;
    for(auto&m:freeOres){
        if(m.dh>m.de+P.stepReach)continue;
        int nd=99; for(auto&b:mb)if(extends(b.kind))nd=std::min(nd,dst(b.pos,m.pos)-radius(b.kind)-6);
        for(auto&q:planned)if(extends(q.first))nd=std::min(nd,dst(q.second,m.pos)-radius(q.first)-6);
        if(nd<=0)continue;
        t.push_back({m.pos,(m.rich?30.0:20.0)*(m.dh+3>m.de?P.contW:1.0),nd});
    }
    std::vector<int> dn; // ore the enemy could still claim
    if(P.deny>0)for(auto&m:freeOres){ if(m.de>m.dh+8)continue; bool d=false;
        for(auto&b:mb)if(dst(b.pos,m.pos)<=8+radius(b.kind)){d=true;break;} if(!d)for(auto&q:planned)if(dst(q.second,m.pos)<=8+radius(q.first))d=true;
        if(!d)for(auto&b:ebs)if(b.kind!=Wall&&dst(b.pos,m.pos)<=5+radius(b.kind)&&m.dh>m.de+4){d=true;break;}
        if(!d)dn.push_back(m.pos);}
    if(t.empty())return -1;
    for(int p=0;p<NN;p++){
        int dh=fBase[me][p]; if(dh>50)continue;
        double g=0;
        for(auto&m:t){int nw=dst(p,m.pos)-rk-6; if(nw<=0)g+=m.v; else if(nw<m.nd-1)g+=m.v*0.45*double(m.nd-nw)/m.nd*(6.0/(5.0+nw));}
        if(P.deny>0)for(int m:dn)if(dst(p,m)<=8+rk)g+=P.deny;
        g-=dh*0.05; if(g<=bestG)continue;
        if(!canPlace(k,p))continue;
        if(arcs(p,rk)>=2)g-=4; for(auto&x:freeOres)if(dst(x.pos,p)<=rk+1)g-=3;
        if(enemyNear(p,8))g-=30;
        if(g>bestG){bestG=g;best=p;}
    }
    return best;
}
// ============================================================ production
double kindScore(int k,const Force& en,double lambda,double myShare){
    Force one; one.add(k,maxHp(k,O->mask));
    double df=forceDps(one,en,O->mask);
    double in=0,w=0;
    for(int v=0;v<Base;v++)if(en.cnt[v]>0){
        double a=en.cnt[v]*atkEff(v,0); double x=counterDamage(v,k,100)/100.0;
        if(k==Shield&&(v==Archer||v==Rider))x*=0.5;
        in+=a*x;w+=a;
    }
    double m=w>0?in/w:1;
    double hp=maxHp(k,O->mask)/std::max(0.3,m);
    double rb=isRanged(k)?1.55:1.0;
    if(k==Ballista)rb=1.15;
    if(k==Knight)rb=P.knightMul; if(k==Spear)rb*=P.spM; if(k==Archer)rb*=P.arM; if(k==Shield)rb*=P.shM;
    double s=std::sqrt(std::max(0.1,df*hp))*rb;
    return s/(prices[k]+lambda)*(1.0-P.shareP*myShare);
}
Force knownEnemy(){
    Force e;
    for(auto&x:eus)if(isCombat(x.kind))e.add(x.kind,x.hp);
    double w=O->age>=2?1.5:1.0;
    e.add(Spear,105,w);e.add(Archer,65,w);e.add(Shield,155,w*0.6);if(R>110)e.add(Knight,360,w);
    return e;
}
int chooseKind(const Force& en,bool cheap){
    double lambda=16+P.lamAdd; int capMax=O->age==1?45:O->age==2?75:110;
    if(O->pop>capMax*0.5)lambda+=14; if(O->pop>capMax*0.75)lambda+=25; if(money>500)lambda+=15; if(money>1000)lambda+=25;
    double tot=1; double share[21]={0};
    for(auto&u:my)if(isCombat(u.kind)){double p=points(u.kind,u.hp,O->mask);share[u.kind]+=p;tot+=p;}
    int bk=-1;double bs=0;
    for(int k:{Spear,Shield,Archer,Knight,Rider,Ballista,Gunner}){
        if(!O->unlocked(k))continue;
        if(cheap&&prices[k]>money)continue;
        if(k==Ballista&&(cntMy[Ballista]>=nArmy/7||nArmy<14))continue;
        if(k==Shield&&O->age==1&&cntMy[Shield]>cntMy[Spear])continue;
        double s=kindScore(k,en,lambda,share[k]/tot);
        if(s>bs){bs=s;bk=k;}
    }
    return bk;
}
double armyFloor(){
    double f;
    if(R<45)f=40; else if(R<100)f=40+(R-45)*5.0; else if(R<200)f=315+(R-100)*11.0; else f=1415+(R-200)*10.0;
    f=std::min(f,2400.0)*P.floorMul; if(R<100)f*=P.floorEarly;
    double e=0; for(int t=0;t<nTeams;t++)if(t!=me&&O->alive[t]){double x=std::max(enPts[t],enPeak[t]*0.85); e=std::max(e,x);}
    return std::max(f,e*P.enFloor);
}
bool trainAt(const Building&b,int k){
    if(k<0||prices[k]>money||popUsed+weight(k)>O->cap)return false;
    C->train(b.id,k); money-=prices[k]; popUsed+=weight(k); return true;
}
bool trainRound(const Force&en,int limitQ,bool any){
    bool did=false;
    for(size_t i=0;i<mb.size();i++){
        auto&b=mb[i]; if(b.left||(b.kind!=Barracks&&b.kind!=Castle))continue;
        int q=qlen[i]; bool slot=q==0||(q==1&&b.remaining<=2&&b.queue==1)||q<limitQ;
        if(!slot||q>=5)continue;
        int k=P.rush?(int)Spear:chooseKind(en,any);
        int med=O->age>=2?std::min(5,nArmy/std::max(1,P.medDiv)):0;
        if(cntMy[Medic]<med&&k!=-1&&!P.rush)k=Medic;
        if(trainAt(b,k)){qlen[i]++;cntMy[k]++;did=true;}
    }
    return did;
}

void economy(){
    learnRejections();
    planned.clear(); popUsed=O->pop; qlen.assign(mb.size(),0);
    nCol=nBar=nBarDone=nCas=nCasDone=nAcad=nAcadDone=nBeacon=nWork=0;
    for(size_t i=0;i<mb.size();i++){
        auto&b=mb[i]; qlen[i]=b.queue;
        if(b.kind==Collector){bool dry=false;for(auto&m:O->ores)if(m.pos==b.ore){dry=m.left==0;break;} if(!dry)nCol++;}
        if(b.kind==Barracks){nBar++;if(!b.left)nBarDone++;}
        if(b.kind==Castle){nCas++;if(!b.left)nCasDone++;}
        if(b.kind==Academy){nAcad++;if(!b.left)nAcadDone++;}
        if(b.kind==Beacon)nBeacon++; if(b.kind==Workshop)nWork++;
    }
    scanOres();
    Force en=knownEnemy();
    double floorPts=armyFloor();
    int age=O->age; bool upgrading=O->upgrade>0;
    bool danger=threatPw>homePts*0.9&&threatPw>30;
    if(P.dangerNew){ double bp=0; for(auto&t:threats)if(t.base)bp+=t.pw; danger=(bp>homePts*0.9&&bp>30)||(threatPw>myPts*0.8&&threatPw>60); }
    int cp=-1,co=-1;double cs=1e9;
    bool haveCol=O->money>=70&&pickCollector(cp,co,cs);
    auto buyCol=[&](){
        if(money>=70&&haveCol){doBuild(Collector,cp,co);nCol++;
            freeOres.erase(std::remove_if(freeOres.begin(),freeOres.end(),[&](const OreInfo&m){return m.pos==co;}),freeOres.end());
            haveCol=money>=70&&pickCollector(cp,co,cs); return true;}
        return false;
    };
    auto buyBar=[&](){ if(money<65)return false; int p=-1; double g0=0; if(P.barStep){p=placeStep2(Barracks,g0);if(p>=0)lastStep=R;} if(p<0)p=placeBig(Barracks,false,0); if(p<0)return false; doBuild(Barracks,p);nBar++; return true; };
    if(P.rush){
        while(nBar<2&&buyBar()){}
        if(nBar<2)return;
        while(nCol<P.colGoal&&buyCol()){}
        if(nCol<P.colGoal&&nBarDone==0)return;
        trainRound(en,1,true);
        if(money>120)buyBar();
        if(money>200)buyCol();
        return;
    }
    if(danger&&nBarDone+nCasDone>0){ trainRound(en,2,true); if(money<60)return; }
    int myFree=0;for(auto&m:freeOres)if(m.dh+2<=m.de)myFree++;
    if(age==1){
        while(nCol<P.barAt&&buyCol()){}
        if(nBar==0){ if(nCol<P.barAt&&haveCol&&!danger)return; if(money<65)return; buyBar(); }
        while(nCol<4&&buyCol()){}
        if(nCol<4&&haveCol)return;
    }
    if(nBarDone&&cntMy[Scout]<1&&R<260&&money>=35&&R-lastScout>45)
        for(size_t i=0;i<mb.size();i++)if(!mb[i].left&&mb[i].kind==Barracks&&qlen[i]<=1){ if(trainAt(mb[i],Scout)){qlen[i]++;cntMy[Scout]++;lastScout=R;} break;}
    double enk=0; for(int t=0;t<nTeams;t++)if(t!=me&&O->alive[t])enk=std::max(enk,std::max(enPts[t],enPeak[t]*0.85));
    if(age>=3&&nAcadDone&&O->research<0){
        int want=-1;
        if(!(O->mask&(1<<Mining))&&nCol>=7)want=Mining;
        else if(!(O->mask&(1<<Veterans)))want=Veterans;
        else if(!(O->mask&(1<<Powder)))want=Powder;
        else if(!(O->mask&(1<<Mining))&&R<850)want=Mining;
        if(want>=0){ if(money>=tech_price(want)){C->research(want);money-=tech_price(want);} else if(!danger&&(myPts>enk*0.55||money>tech_price(want)*0.6)){ return; } }
    }
    if(age==1&&!upgrading&&!danger&&!P.noAge&&R>=P.ageHard&&myPts>enk*0.7){
        if(money>=280){C->upgrade();money-=280;upgrading=true;} else return;
    }
    if(P.a3fix&&!danger){
        if(age==2&&!upgrading&&nCasDone){
            bool popHigh=O->pop>=62;
            bool eco=nCol>=P.a3Col||(O->money>=70&&!haveCol&&myFree==0)||R>P.a3R;
            if((eco&&myPts>floorPts*P.age3Floor)||(popHigh&&myPts>enk*0.7)||(R>P.age3Late&&myPts>enk*0.9)){
                if(money>=520){C->upgrade();money-=520;upgrading=true;} else return;
            }
        }
        if(age==3&&!nAcad){
            if(money>=180){int p=placeBig(Academy,false,0); if(p>=0){doBuild(Academy,p);nAcad++;}}
            else if(myPts>enk*0.7)return;
        }
    }
    bool weak=myPts<floorPts&&!(age>=2&&R<70&&nCol<10);
    if(weak)trainRound(en,1,true);
    if(weak&&P.reactBar&&nBar<5&&nBar==nBarDone&&money>=65&&R>30){
        bool busy=true; for(size_t i=0;i<mb.size();i++)if(!mb[i].left&&(mb[i].kind==Barracks||mb[i].kind==Castle)&&qlen[i]==0)busy=false;
        if(busy&&myPts<floorPts*0.8)buyBar();
    }
    int colGoal=age==1?P.colGoal:99;
    if(P.stepPar&&R<160&&money<150&&money>=65&&haveCol&&R-lastStep>P.stepCd&&!danger&&nCol>=P.stepPar){ // unlock first, fill afterwards
        bool bar=O->cap<(age==1?42:75)&&nBar-nBarDone<2; double g=0; int p=placeStep2(bar?Barracks:Beacon,g);
        if(p>=0&&g>=P.parGain){doBuild(bar?Barracks:Beacon,p);lastStep=R;if(bar)nBar++;}
    }
    while(nCol<colGoal&&buyCol()){}
    if(P.stepFast&&nCol<colGoal&&(!haveCol||P.stepPar)&&R-lastStep>P.stepCd&&money>=70&&!danger){
        bool bar=O->cap<(age==1?42:75)&&nBar-nBarDone<2; int k=bar?Barracks:Beacon; double g=0;
        int p=placeStep2(k,g);
        if(p>=0){doBuild(k,p);lastStep=R;if(bar)nBar++;} else lastStep=R-P.stepCd+2;
    }
    if(!P.stepFast&&nCol<colGoal&&!haveCol&&myFree>0&&R-lastStep>14&&money>=70&&nBarDone){
        bool bar=O->cap<(age==1?32:75);
        int k=bar?Barracks:Beacon; int p=placeStep(k);
        if(p>=0){doBuild(k,p);lastStep=R; if(bar)nBar++;}
        else lastStep=R-8;
    }
    if(P.noAge&&age==1&&nCol>=P.colGoal){
        if(nBar<P.bar1&&nBar-nBarDone<2)buyBar();
        if(O->cap<45&&popUsed+7>=O->cap&&nBar==nBarDone)buyBar();
        trainRound(en,2,true); if(R<P.ageRound)return;
    }
    if(age==1&&!upgrading&&(nCol>=P.colGoal-1||R>P.ageRound||(!haveCol&&money>=70))){
        if(money>=280){C->upgrade();money-=280;upgrading=true;}
        else return;
    }
    if(age==2&&!nCas){
        if(money>=260){int p=P.castleFwd?placeBig(Castle,true,focusSite>=0?focusSite:home):-1; if(p<0)p=placeBig(Castle,false,0); if(p>=0){doBuild(Castle,p);nCas++;}}
        else return;
    }
    if(!P.a3fix&&age==2&&!upgrading&&nCasDone&&(myPts>floorPts*P.age3Floor||R>P.age3Late)){
        if(money>=520){C->upgrade();money-=520;upgrading=true;}
        else if(myPts>floorPts){return;}
        else {trainRound(en,1,true);return;}
    }
    if(age==3&&!nAcad){
        if(money>=180){int p=placeBig(Academy,false,0); if(p>=0){doBuild(Academy,p);nAcad++;}}
        else if(!danger)return;
    }
    int inc=std::max(O->income,5+3*nCol);
    int wantBar=1+inc/P.barDiv; int capMax=age==1?45:age==2?75:110;
    if(O->cap<capMax&&popUsed+7>=O->cap)wantBar=std::max(wantBar,nBar+1-(nBar>nBarDone));
    if(age==1)wantBar=std::min(wantBar,upgrading?std::max(3,P.bar1):P.bar1);
    wantBar=std::min(wantBar,8);
    if(nBar<wantBar&&nBar-nBarDone<2)buyBar();
    if(P.workshop&&age>=2&&!nWork&&nBarDone+nCasDone>=3&&money>=120){int p=placeBig(Workshop,false,0); if(p>=0){doBuild(Workshop,p);nWork++;}}
    if(nCas<(money>900?6:2)&&nCasDone&&money>=420&&age>=3&&(nCas<2||nCas==nCasDone)){int p=placeBig(Castle,true,focusSite>=0?focusSite:home); if(p>=0){doBuild(Castle,p);nCas++;}}
    if(age==1&&!upgrading&&!weak)return;
    if(age==2&&!nCas)return;
    trainRound(en,money>700?3:money>350?2:1,false);
}
// ============================================================ movement
bool freeEnd(int c){return !moveBlk[c]&&!occA[c]&&!occB[c]&&enAt[c]<0&&(myAt[c]<0||(my[myAt[c]].done&&my[myAt[c]].a>=0));}
bool freePass(int c){return !moveBlk[c]&&!occA[c]&&enAt[c]<0&&(myAt[c]<0||(my[myAt[c]].done&&my[myAt[c]].a>=0));}
void setStay(U&u){u.done=true;u.a=u.b=-1;occA[u.pos]=occB[u.pos]=1;}
void setMove(U&u,int a,int b=-1){ u.done=true;u.a=a;u.b=b;occA[a]=1; if(b>=0)occB[b]=1; else occB[a]=1; }
void place(int i,bool side){
    U&u=my[i]; if(u.done)return;
    if(!u.f){setStay(u);return;}
    u.visiting=true;
    const Field&f=*u.f; int cur=f[u.pos];
    int cand[6],nc=0;
    for(int j=0;j<NC[u.pos];j++){int n=NB[u.pos][j]; if(moveBlk[n]||enAt[n]>=0||f[n]>=INF)continue; if(f[n]<cur||(side&&f[n]==cur))cand[nc++]=n;}
    std::sort(cand,cand+nc,[&](int a,int b){if(f[a]!=f[b])return f[a]<f[b];int ha=(a*7+R*13+u.id)&15,hb=(b*7+R*13+u.id)&15;return ha!=hb?ha<hb:a<b;});
    bool fst=fast(u.kind);
    for(int j=0;j<nc;j++){
        int n=cand[j],o=myAt[n];
        if(o>=0&&!my[o].done){ if(my[o].visiting)continue; place(o,side); }
        if(u.done)return;
        if(o>=0&&!(my[o].done&&my[o].a>=0))continue;
        if(occA[n])continue;
        if(fst&&!slowc[n]&&f[n]<cur){
            int b=-1;
            for(int q=0;q<NC[n];q++){int m=NB[n][q]; if(m==u.pos||moveBlk[m]||enAt[m]>=0||f[m]>=f[n]||occB[m]||occA[m])continue;
                int w=myAt[m]; if(w>=0&&!(my[w].done&&my[w].a>=0))continue;
                if(b<0||f[m]<f[b])b=m;}
            if(b>=0&&f[n]>0){setMove(u,n,b);u.visiting=false;return;}
        }
        if(occB[n])continue;
        setMove(u,n);u.visiting=false;return;
    }
    u.visiting=false; setStay(u);
}
bool hurry=false; // set when the turn budget runs low: skip optional searches
bool tick(){ if(!hurry&&O->remaining_us()<3300)hurry=true; return hurry; }
std::vector<int> dE,dB; // enemies near the unit being evaluated
void prepDanger(int p){
    dE.clear();dB.clear();
    for(size_t i=0;i<eus.size();i++)if(eus[i].v&&dst(eus[i].pos,p)<=8)dE.push_back((int)i);
    for(size_t i=0;i<ebs.size();i++)if(!ebs[i].left&&ebs[i].kind!=Collector&&ebs[i].kind!=Barracks&&dst(ebs[i].pos,p)<=9)dB.push_back((int)i);
}
double danger(int c,int kind){ // needs prepDanger around the unit
    double s=0;
    for(int ei:dE){
        auto&e=eus[ei]; int d=dst(e.pos,c); if(d>6)continue;
        int reach; switch(e.kind){case Spear:case Shield:case Sapper:reach=2;break;case Knight:reach=3;break;case Scout:reach=3;break;
            case Archer:case Rider:reach=4;break;case Gunner:reach=5;break;case Ballista:reach=6;break;default:reach=0;}
        if(d>reach)continue;
        double a=counterDamage(e.kind,kind,combatPower(e.kind,enemyMask(e.team)));
        if(kind==Shield&&(e.kind==Archer||e.kind==Rider))a*=0.5;
        if(e.kind==Gunner)a*=0.5;
        s+=a*(d==reach?0.6:1.0);
    }
    for(int bi:dB){
        auto&b=ebs[bi];
        int d=dst(b.pos,c);
        if(b.kind==Castle&&d<=6)s+=45; else if(b.kind==Tower&&d<=6)s+=20; else if(b.kind==Cannon&&d<=7)s+=30; else if(b.kind==Base&&b.hp>1800&&d<=5)s+=20;
    }
    return s;
}
double unitVal(const U&u,int pos,const EU&e,int&dm){
    dm=dmgTo(u.kind,pos,e.kind,e.pos,O->mask);
    if(e.rem<=0)return 0.02;
    double v=valPerHp(e.kind)*std::min(dm,e.rem);
    if(dm>=e.rem)v*=P.killBonus;
    v*=1.0+0.5*(1.0-std::min(1.0,double(e.rem)/health[e.kind]));
    return v;
}
double buildVal(const U&u,int pos,const EB&b,int&dm){
    dm=dmgTo(u.kind,pos,b.kind,b.pos,O->mask);
    if(b.rem<=0)return 0.01;
    double w=0.06;
    if(b.kind==Base)w=b.rem<1200?0.6:0.24; else if(b.kind==Castle)w=0.10; else if(b.kind==Barracks)w=0.07; else if(b.kind==Tower||b.kind==Cannon)w=0.12; else if(b.kind==Collector)w=0.09; else if(b.kind==Wall)w=0.01;
    if(b.left>0&&b.kind!=Base)w*=1.3;
    return w*dm;
}
void setCands(const U&u,int extra){
    candE.clear();candB.clear(); int g=rng(u.kind,O->mask)+extra;
    for(size_t i=0;i<eus.size();i++)if(eus[i].v&&dst(eus[i].pos,u.pos)<=g)candE.push_back((int)i);
    for(size_t i=0;i<ebs.size();i++)if(ebs[i].v&&dst(ebs[i].pos,u.pos)-radius(ebs[i].kind)<=g)candB.push_back((int)i);
}
Pick bestTarget(const U&u,int pos,bool mobile){ // needs setCands
    Pick r; int g=rng(u.kind,O->mask); if(u.kind==Medic)return r;
    for(int i:candE){
        auto&e=eus[i]; int d=dst(e.pos,pos); if(d>g)continue;
        if(u.kind==Trebuchet&&d<4)continue;
        if(d>1&&!los(pos,e.pos))continue;
        int dm; double v=unitVal(u,pos,e,dm);
        if(mobile)v*=0.85;
        if(v>r.v){r.v=v;r.id=e.id;r.eu=i;r.eb=-1;r.dm=dm;}
    }
    for(int i:candB){
        auto&b=ebs[i]; int d=dst(b.pos,pos)-radius(b.kind); if(d>g)continue;
        if(u.kind==Trebuchet&&d<4)continue;
        if(d>1&&!radius(b.kind)&&!los(pos,b.pos))continue;
        int dm; double v=buildVal(u,pos,b,dm);
        if(v>r.v){r.v=v;r.id=b.id;r.eb=i;r.eu=-1;r.dm=dm;}
    }
    return r;
}
void commit(const Pick&p){ if(p.eu>=0)eus[p.eu].rem-=p.dm; if(p.eb>=0)ebs[p.eb].rem-=p.dm; }

// ============================================================ strategy
double enemyPtsNear(int p,int r,int age){
    double s=0; for(auto&e:eus)if(isCombat(e.kind)&&(e.v||R-e.seen<=age)&&dst(e.pos,p)<=r)s+=points(e.kind,e.hp,enemyMask(e.team));
    return s;
}
void strategy(){
    int ns=std::min<int>(3,(int)O->sites.size());
    if(siteH!=blkH)for(int i=0;i<ns;i++){
        std::vector<int> s{O->sites[i].pos}; if(O->sites[i].second>=0)s.push_back(O->sites[i].second);
        flood(fSite[i],s,false,blk); flood(fSiteFast[i],s,true,blk);
    }
    siteH=blkH;
    int best=-1;double bv=1e9; int mine=0;
    for(int i=0;i<ns;i++)if(O->sites[i].owner==me)mine++;
    for(int i=0;i<ns;i++){
        auto&s=O->sites[i]; int dh=fBase[me][s.pos],de=enemyDist(s.pos);
        if(dh>=INF)continue;
        double v=dh-0.35*de; double en=enemyPtsNear(s.pos,6,40);
        bool contested=s.owner==me&&(en>0||(s.claim>=0&&s.claim!=me&&s.progress>0));
        if(s.owner==me)v+=contested?-6:14;
        if(mine==ns)v=std::abs(dh-de)+(contested?-20:0);
        if(en>myPts*(R<590?0.95:1.4))v+=45;
        if(R>=560&&s.owner!=me)v-=(s.owner>=0?22:12);
        if(focusSite==s.pos)v-=4;
        if(v<bv){bv=v;best=i;}
    }
    int fi=best<0?0:best;
    focusSite=ns?O->sites[fi].pos:home;
    int tgt=-1;double tv=1e18;
    for(int t=0;t<nTeams&&t<4;t++)if(t!=me&&O->alive[t]){
        double v=fBase[t][home]*12+std::max(enPts[t],enPeak[t]*0.7); if(t==attackTeam)v-=150;
        if(v<tv){tv=v;tgt=t;}
    }
    double e=tgt>=0?std::max(enPts[tgt],enPeak[tgt]*0.6):0;
    double adv=myPts/(e+180);
    int capMax=O->age==1?45:O->age==2?75:110;
    if(gMode==0){
        bool go=false;
        if(R>=regroupUntil&&tgt>=0&&nArmy>=P.minAtk){
            double need=nTeams>2?P.attackNeed+P.ffaAdd:P.attackNeed;
            if(adv>need)go=true;
            if(O->pop>=capMax*0.88&&adv>(money>1500?0.8:1.1))go=true;
            if(P.rushMul<1e6&&tgt<4){
                Force f,e2;double db=0;for(auto&u:my)if(isCombat(u.kind)){f.add(u.kind,u.hp);db+=bldDps(u.kind);}
                for(auto&x:eus)if(x.team==tgt&&isCombat(x.kind))e2.add(x.kind,x.hp);
                if(raidDamage(f,db,e2,enemyMask(tgt),90,2.5)>baseHp[tgt]*P.rushMul)go=true;
            }
        }
        if(go){gMode=1;attackTeam=tgt;attackSince=R;}
    }else{
        if(attackTeam<0||!O->alive[attackTeam]||tgt!=attackTeam)attackTeam=tgt;
        if(adv<(money>1500?0.5:0.8)||nArmy<P.minAtk/2||tgt<0){gMode=0;regroupUntil=R+(money>1500?12:25);}
    }
    // from round 600 on the shrine count decides who bleeds
    if(R>=565&&siteOwnMe<siteOwnMax&&gMode==1&&siegeBase<0&&!(adv>2.2&&nTeams==2)){
        int close=0; for(auto&u:my)if(isCombat(u.kind)&&attackTeam>=0&&dst(u.pos,O->bases[attackTeam])<=9)close++;
        if(close*3<nArmy){gMode=0;regroupUntil=R+6;}
    }
    std::vector<int> src;
    int strPos=-1;
    if(gMode==1&&attackTeam>=0){int b=O->bases[attackTeam];
        bool finish=false;
        if(P.killMul<1e6&&attackTeam<4){ // strong enough to end it right away
            Force f,e2;double db=0;for(auto&u:my)if(isCombat(u.kind)){f.add(u.kind,u.hp);db+=bldDps(u.kind);}
            for(auto&x:eus)if(x.team==attackTeam&&isCombat(x.kind))e2.add(x.kind,x.hp);
            finish=raidDamage(f,db,e2,enemyMask(attackTeam),100,3)>baseHp[attackTeam]*P.killMul*(finishing?0.75:1.0)&&adv>1.0;
        }
        finishing=finish;
        if(P.strAdv>0&&adv<P.strAdv&&siegeBase<0&&!finish){ // take the outer economy apart before touching the core
            double bs2=1e9;
            for(auto&x:ebs)if(x.team==attackTeam&&(x.kind==Collector||x.kind==Beacon||x.kind==Barracks||x.kind==Workshop||x.kind==Academy)){
                double s=fBase[me][x.pos]>=INF?dst(x.pos,home):0; int bd=INF; for(int n:neighbors(x.pos))bd=std::min<int>(bd,fBase[me][n]); s+=bd; if(x.pos==strLast)s-=4;
                if(P.strSafe>0){for(auto&y:ebs)if(!y.left&&((y.kind==Castle&&dst(y.pos,x.pos)<=8)||(y.kind==Tower&&dst(y.pos,x.pos)<=6)))s+=P.strSafe; s+=enemyPtsNear(x.pos,6,20)/150.0;}
                if(bd<INF&&s<bs2&&bd<fBase[me][O->bases[attackTeam]]+P.strIn){bs2=s;strPos=x.pos;b=x.pos;}}
            strLast=strPos;
            if(strPos>=0){src.push_back(strPos);int r=0;for(auto&x:ebs)if(x.pos==strPos)r=radius(x.kind);if(r)for(int n:neighbors(strPos))src.push_back(n);}
        }
        if(strPos<0){b=O->bases[attackTeam];src.push_back(b);for(int n:neighbors(b))src.push_back(n);}}
    int key=src.empty()?fi:strPos>=0?1000+strPos:10+attackTeam;
    if(key!=armyKey||armyH!=blkH){
        if(!src.empty()){flood(fArmy,src,false,blk);flood(fArmyFast,src,true,blk);
            bool ok=my.empty(); for(auto&u:my)if(fArmy[u.pos]<INF){ok=true;break;}
            if(!ok){ // walled in: plan through buildings
                uint8_t b2[NN]; for(int p=0;p<NN;p++)b2[p]=eBld[p]?0:blk[p];
                flood(fArmy,src,false,b2);flood(fArmyFast,src,true,b2);
            }}
        else{fArmy=fSite[fi];fArmyFast=fSiteFast[fi];}
        armyKey=key;armyH=blkH;
    }
    if(homeH!=blkH){
        std::vector<int> hs{home};for(int n:neighbors(home))hs.push_back(n);
        for(auto&b:mb)if(b.kind==Castle&&!b.left){hs.push_back(b.pos);for(int n:neighbors(b.pos))hs.push_back(n);}
        flood(fHome,hs,false,blk); homeH=blkH;
    }
}
void assignTasks(){
    int ns=std::min<int>(3,(int)O->sites.size());
    std::unordered_map<int,int> nd; std::array<int,3> have{0,0,0},want{0,0,0};
    for(int i=0;i<ns;i++){
        auto&s=O->sites[i]; double en=enemyPtsNear(s.pos,6,25);
        if(fBase[me][s.pos]>=INF)continue;
        if(s.pos==focusSite&&gMode==0&&nArmy>=6)continue;
        if(s.owner==me)want[i]=nArmy>=8?(R>560?std::min(4,1+nArmy/14):1):0; else want[i]=nArmy>=10?(R>560?std::min(5,2+nArmy/16):2):1;
        if(en>90&&s.owner!=me)want[i]=0;
        if(en>200)want[i]=0;
    }
    for(auto&u:my){auto it=detach.find(u.id); if(it==detach.end())continue; int i=it->second;
        if(i<0||i>=ns||have[i]>=want[i])continue; nd[u.id]=i;have[i]++;}
    detach.swap(nd);
    for(int pass=0;pass<4;pass++)for(int i=0;i<ns;i++)if(have[i]<want[i]){
        int b=-1;double bs=1e9;
        for(size_t j=0;j<my.size();j++){auto&u=my[j]; if(detach.count(u.id)||u.kind==Medic||u.kind==Ballista||u.kind==Trebuchet)continue;
            if(u.kind==Scout&&O->sites[i].owner==me)continue;
            double d=fast(u.kind)?fSiteFast[i][u.pos]*0.55:fSite[i][u.pos]; if(d>=INF*0.5)continue;
            d+=u.kind==Knight?12:u.kind==Rider?6:u.kind==Scout?-6:0;
            if(d<bs){bs=d;b=(int)j;}}
        if(b>=0&&(bs<40||nArmy>3)){detach[my[b].id]=i;have[i]++;}
    }
    for(auto&u:my){
        auto it=detach.find(u.id); bool fs=fast(u.kind);
        if(it!=detach.end()){u.det=true;u.f=fs?&fSiteFast[it->second]:&fSite[it->second];}
        else u.f=fs?&fArmyFast:&fArmy;
        if(u.kind==Scout&&it==detach.end()&&ns){
            u.f=&fSiteFast[R/40%ns];
            if(P.spy){ int al[4],na=0; for(int t=0;t<nTeams&&t<4;t++)if(t!=me&&O->alive[t])al[na++]=t; if(na)u.f=&fBase[al[(R/70)%na]]; }
        }
    }
    // raiding party: a few knights hunt exposed collectors
    if(P.raid>0){
        std::vector<int> alivers; for(auto&u:my)if(raiders.count(u.id)&&!detach.count(u.id))alivers.push_back(u.id);
        raiders.clear(); for(int id:alivers)raiders.insert({id,1});
        int kn=0; for(auto&u:my)if(u.kind==Knight&&!detach.count(u.id))kn++;
        bool on=kn>=P.raidMin&&!(threats.size()&&threats[0].base)&&siegeBase<0;
        if(!on)raiders.clear();
        else{
            int cx=-1; for(auto&u:my)if(raiders.count(u.id)){cx=u.pos;break;}
            if(cx<0)for(auto&u:my)if(u.kind==Knight&&!detach.count(u.id)){cx=u.pos;break;}
            int bt=-1;double bs=1e9;
            for(size_t j=0;j<ebs.size();j++){auto&b=ebs[j]; if(b.kind!=Collector&&!(b.left>0&&b.kind!=Wall)&&b.kind!=Barracks&&b.kind!=Academy)continue;
                double s=dst(b.pos,cx)*0.5+enemyPtsNear(b.pos,7,30)/40.0+(b.kind==Collector?0:10)-(b.pos==raidPos?5:0);
                for(auto&c:ebs)if(!c.left&&((c.kind==Castle&&dst(c.pos,b.pos)<=8)||(c.kind==Base&&baseHp[c.team&3]>1800&&dst(c.pos,b.pos)<=6)||(c.kind==Tower&&dst(c.pos,b.pos)<=6)))s+=14;
                if(s<bs){bs=s;bt=(int)j;}}
            if(bt<0||bs>40)raiders.clear();
            else{
                raidPos=ebs[bt].pos; std::vector<int> src{raidPos}; if(radius(ebs[bt].kind))for(int n:neighbors(raidPos))src.push_back(n);
                flood(fRaid,src,true,blk);
                if((int)raiders.size()<P.raid){
                    std::vector<std::pair<int,int>> q; for(auto&u:my)if(u.kind==Knight&&!detach.count(u.id)&&!raiders.count(u.id)&&fRaid[u.pos]<INF)q.push_back({fRaid[u.pos],u.id});
                    std::sort(q.begin(),q.end());
                    if((int)(q.size()+raiders.size())>=P.raid)for(auto&x:q){if((int)raiders.size()>=P.raid)break;raiders.insert({x.second,1});}
                }
                for(auto&u:my)if(raiders.count(u.id)){u.det=true;u.f=&fRaid;}
            }
        }
    }
    int nt=std::min<int>(3,(int)threats.size());
    std::vector<char> taken(my.size(),0);
    for(int t=0;t<nt;t++){
        std::vector<int> s{threats[t].pos}; flood(fThr[t],s,false,blk); flood(fThrFast[t],s,true,blk);
        std::vector<std::pair<int,int>> ord;
        for(size_t j=0;j<my.size();j++){auto&u=my[j]; if(!isCombat(u.kind)||taken[j])continue;
            int d=fast(u.kind)?fThrFast[t][u.pos]*6/10:fThr[t][u.pos]; if(d>=INF/2)continue;
            if(gMode==1&&d>22&&!threats[t].base)continue;
            if(u.det&&d>12)continue;
            ord.push_back({d,(int)j});}
        std::sort(ord.begin(),ord.end());
        double need=threats[t].pw*P.defMul+40,got=0;
        for(auto&q:ord){ if(got>=need)break; auto&u=my[q.second]; got+=points(u.kind,u.hp,O->mask); taken[q.second]=1;
            u.f=fast(u.kind)?&fThrFast[t]:&fThr[t]; u.det=false; u.mode=4; }
    }
}
// ============================================================ unit control
bool fleeMove(int i){
    U&u=my[i]; int bc=-1,bb=-1; double bs=-1e18; prepDanger(u.pos);
    auto eval=[&](int c){
        int nd=99; for(int ei:dE){auto&e=eus[ei]; if(isCombat(e.kind)){int d=dst(e.pos,c); if(d<nd)nd=d;}}
        double h=fHome[c]>=INF?60:fHome[c];
        return -h*1.0+std::min(nd,9)*1.3-danger(c,u.kind)*0.06+(isHigh(c)?0.3:0);
    };
    bs=eval(u.pos)-0.01;
    for(int j=0;j<NC[u.pos];j++){
        int n=NB[u.pos][j];
        if(freeEnd(n)){double s=eval(n); if(s>bs){bs=s;bc=n;bb=-1;}}
        if(fast(u.kind)&&!slowc[n]&&freePass(n))for(int q=0;q<NC[n];q++){int m=NB[n][q]; if(m==u.pos||!freeEnd(m))continue; double s=eval(m); if(s>bs){bs=s;bc=n;bb=m;}}
    }
    if(bc<0)return false;
    setMove(u,bc,bb); return true;
}
bool knightCharge(int i){
    U&u=my[i]; double bs=0; int ba=-1,bb=-1; Pick bp;
    setCands(u,2);
    if(candE.empty()&&candB.empty())return false;
    prepDanger(u.pos);
    Pick st=bestTarget(u,u.pos,false);
    double stay=st.v>0?st.v*P.stayBonus+(isHigh(u.pos)?0.6:0)-danger(u.pos,u.kind)*P.chDanger:0;
    int seen[24],ns=0;
    auto tryCell=[&](int a,int b){
        int c=b>=0?b:a; if(slowc[c])return;
        for(int k=0;k<ns;k++)if(seen[k]==c)return;
        if(ns<24)seen[ns++]=c;
        Pick p=bestTarget(u,c,true); if(p.v<=0.03)return;
        double s=p.v+(isHigh(c)?0.8:0)-danger(c,u.kind)*P.chDanger-(b>=0?0.05:0);
        if(s>bs){bs=s;ba=a;bb=b;bp=p;}
    };
    for(int j=0;j<NC[u.pos];j++){int n=NB[u.pos][j]; if(freeEnd(n))tryCell(n,-1);}
    for(int j=0;j<NC[u.pos];j++){
        int n=NB[u.pos][j];
        if(!slowc[n]&&freePass(n))for(int q=0;q<NC[n];q++){int m=NB[n][q]; if(m!=u.pos&&freeEnd(m))tryCell(n,m);}
    }
    if(stay>0&&stay>=bs){u.tgt=st.id;commit(st);setStay(u);return true;}
    if(bs>0&&ba>=0){u.tgt=bp.id;commit(bp);setMove(u,ba,bb);return true;}
    return false;
}
bool riderKite(int i){
    U&u=my[i]; double bs=-1e9;int ba=-1;Pick bp;
    setCands(u,1);
    if(candE.empty()&&candB.empty())return false;
    prepDanger(u.pos);
    Pick st=bestTarget(u,u.pos,false);
    if(st.v>0.03){bs=st.v*1.1-danger(u.pos,u.kind)*0.16;bp=st;ba=-1;}
    for(int j=0;j<NC[u.pos];j++){
        int n=NB[u.pos][j]; if(!freeEnd(n))continue;
        Pick p=bestTarget(u,n,true); if(p.v<=0.03)continue;
        double s=p.v-danger(n,u.kind)*0.16+(isHigh(n)?0.7:0);
        if(s>bs){bs=s;ba=n;bp=p;}
    }
    if(bs<=-1e8)return false;
    u.tgt=bp.id;commit(bp); if(ba<0)setStay(u); else setMove(u,ba); return true;
}

void control(){
    std::memcpy(moveBlk,blk,sizeof blk);
    std::vector<int> es; for(auto&e:eus)if(e.v&&(e.kind!=Scout))es.push_back(e.pos);
    if(!es.empty()){flood(fFoe,es,false,blk,14);flood(fFoeFast,es,true,blk,20);}
    std::vector<int> prog;
    for(auto&u:my)if(isCombat(u.kind)&&!u.det&&u.mode!=4&&u.f&&(u.f==&fArmy||u.f==&fArmyFast))prog.push_back(fArmy[u.pos]);
    int med=0; if(!prog.empty()){size_t k=prog.size()*6/10;std::nth_element(prog.begin(),prog.begin()+k,prog.end());med=prog[k];}
    std::unordered_map<int,int> nm;
    std::vector<int> ord;
    for(size_t i=0;i<my.size();i++){
        U&u=my[i]; ord.push_back((int)i);
        for(size_t j=0;j<eus.size();j++){auto&e=eus[j]; if(!e.v)continue; int d=dst(e.pos,u.pos); if(e.kind==Scout&&u.kind!=Scout&&d>3)continue; if(d<u.ne){u.ne=d;u.nei=(int)j;}}
        bool def=u.mode==4; u.mode=0;
        if(u.kind==Scout||u.kind==Medic){
            int ce=99; for(auto&e:eus)if(e.v&&isCombat(e.kind))ce=std::min(ce,dst(e.pos,u.pos));
            u.ne=ce; u.mode=ce<=(u.kind==Scout?5:3)?2:0; continue;
        }
        if(u.nei>=0&&u.ne<=9){
            int m=midCell(u.pos,eus[u.nei].pos);
            if(rs[m]!=R){rs[m]=R;rc[m]=ratioAt(m,P.rad);}
            u.r=rc[m];
            double thr=P.thrIn; auto it=lastMode.find(u.id); int lm=it==lastMode.end()?0:it->second;
            if(lm==1)thr=P.thrKeep;
            int dh=fBase[me][u.pos];
            if(dh<=12||def)thr=std::min(thr,P.homeThr);
            if(R>=600&&u.f&&!def)thr*=0.9;
            if(!fast(u.kind)&&u.ne<=2)thr*=0.5;
            if(dh<=5)thr=0;
            if(u.r>=thr)u.mode=1; else u.mode=u.ne<=6?2:3;
            if(P.hurt>0&&u.mode==1&&u.hp<P.hurt*maxHp(u.kind,O->mask)&&dh>5&&u.ne<=4){
                int fr=0; for(auto&w:my)if(isCombat(w.kind)&&w.id!=u.id&&dst(w.pos,u.pos)<=3)fr++;
                if(fr>=3)u.mode=2;
            }
        }
        nm[u.id]=u.mode;
    }
    lastMode.swap(nm);
    std::sort(ord.begin(),ord.end(),[&](int a,int b){ if(my[a].ne!=my[b].ne)return my[a].ne<my[b].ne; int fa=my[a].f?(*my[a].f)[my[a].pos]:0,fb=my[b].f?(*my[b].f)[my[b].pos]:0; return fa!=fb?fa<fb:a<b;});
    auto bigB=[&](const U&u,const Pick&p){return ebs[p.eb].kind==Base||ebs[p.eb].kind==Castle||(u.f&&(*u.f)[u.pos]<=2);};
    // 0. base kill: when the race is won, ignore everything else
    int prevSiege=siegeBase; siegeBase=-1;
    if(gMode==1&&attackTeam>=0&&attackTeam<4&&O->alive[attackTeam]&&P.siegeMul<1e6){
        int b=O->bases[attackTeam]; Force f,e; double db=0,del=0; int n=0;
        for(auto&u:my)if(isCombat(u.kind)&&dst(u.pos,b)<=9){f.add(u.kind,u.hp);db+=bldDps(u.kind);n++;del+=std::max(0,dst(u.pos,b)-1-rng(u.kind,O->mask))/(fast(u.kind)?2.0:1.0);}
        if(n>=3){
            for(auto&x:eus)if(isCombat(x.kind)&&R-x.seen<=12&&dst(x.pos,b)<=9)e.add(x.kind,x.hp);
            double ex=O->age>=2||baseHp[attackTeam]>1800?35:0; for(auto&x:ebs)if(!x.left&&dst(x.pos,b)<=8){if(x.kind==Castle)ex+=56;else if(x.kind==Tower)ex+=20;else if(x.kind==Cannon)ex+=40;}
            double need=baseHp[attackTeam]*P.siegeMul*(prevSiege==b?0.65:1.0);
            if(raidDamage(f,db,e,enemyMask(attackTeam),ex,del/n)>need){
                for(size_t j=0;j<ebs.size();j++)if(ebs[j].kind==Base&&ebs[j].pos==b){siegeEb=(int)j;siegeId=ebs[j].id;if(ebs[j].v)siegeBase=b;}
            }
        }
    }
    if(siegeBase>=0){
        std::vector<std::pair<int,int>> so;
        for(size_t j=0;j<my.size();j++){auto&u=my[j]; if(isCombat(u.kind)&&dst(u.pos,siegeBase)<=10)so.push_back({dst(u.pos,siegeBase),(int)j});}
        std::sort(so.begin(),so.end());
        for(auto&q:so){U&u=my[q.second]; if(q.first-1<=rng(u.kind,O->mask)&&(u.kind!=Trebuchet||q.first>=5)){u.tgt=siegeId;ebs[siegeEb].rem-=dmgTo(u.kind,u.pos,Base,siegeBase,O->mask);setStay(u);}}
        for(auto&q:so){U&u=my[q.second]; if(u.done)continue;
            if(u.kind==Knight&&q.first<=4){
                int ba=-1,bb=-1;
                for(int j=0;j<NC[u.pos]&&ba<0;j++){int n=NB[u.pos][j]; if(dst(n,siegeBase)==2&&!slowc[n]&&freeEnd(n))ba=n;}
                for(int j=0;j<NC[u.pos]&&ba<0;j++){int n=NB[u.pos][j]; if(slowc[n]||!freePass(n))continue;
                    for(int k=0;k<NC[n];k++){int m=NB[n][k]; if(m!=u.pos&&dst(m,siegeBase)==2&&!slowc[m]&&freeEnd(m)){ba=n;bb=m;break;}}}
                if(ba>=0){u.tgt=siegeId;setMove(u,ba,bb);continue;}
            }
            if(q.first>3){ u.f=fast(u.kind)?&fArmyFast:&fArmy; int p0=u.pos; place(q.second,false); if(u.a<0&&u.pos==p0){u.done=false;occA[p0]=occB[p0]=0;} }
        }
    }
    // 1. stationary attackers
    for(int i:ord){
        U&u=my[i]; if(u.done||u.kind==Scout||u.kind==Medic||u.kind==Knight||u.kind==Rider)continue;
        if(u.mode==2&&u.ne>1)continue;
        setCands(u,0); Pick p=bestTarget(u,u.pos,false);
        if(p.v<=0)continue;
        if(p.eb>=0&&!bigB(u,p))continue;
        if(u.kind==Gunner&&u.ready>0){
            prepDanger(u.pos);
            if(danger(u.pos,u.kind)>20){ if(fleeMove(i))continue; }
            setStay(u);continue;
        }
        u.tgt=p.id;commit(p);setStay(u);
    }
    // 2. knights and riders in contact
    int cnt2=0;
    for(int i:ord){
        U&u=my[i]; if(u.done||(u.kind!=Knight&&u.kind!=Rider)||u.mode==2)continue;
        if((++cnt2&7)==0)tick();
        if(hurry){ setCands(u,0); Pick p=bestTarget(u,u.pos,false); if(p.v>0){u.tgt=p.id;commit(p);setStay(u);} continue; }
        if(u.kind==Knight){
            if(u.mode==1||u.ne<=1){ if(knightCharge(i))continue; }
            else { setCands(u,0); Pick p=bestTarget(u,u.pos,false); if(p.eb>=0&&bigB(u,p)){u.tgt=p.id;commit(p);setStay(u);continue;} }
        }else{
            if(u.mode==1){ if(riderKite(i))continue; }
            else { setCands(u,0); Pick p=bestTarget(u,u.pos,false); if(p.v>0&&(p.eu>=0||ebs[p.eb].kind==Base)){u.tgt=p.id;commit(p);setStay(u);continue;} }
        }
    }
    // 3. flee
    for(int i:ord){
        U&u=my[i]; if(u.done||u.mode!=2)continue;
        if(u.kind==Rider){ if(riderKite(i))continue; }
        if(!fleeMove(i)){ setCands(u,0); Pick p=bestTarget(u,u.pos,false); if(p.v>0){u.tgt=p.id;commit(p);} setStay(u);}
    }
    // 4. everybody else; route around friends that already hold the front
    if(P.flow2&&!es.empty()){
        uint8_t b3[NN]; std::memcpy(b3,blk,sizeof blk); bool any=false;
        for(auto&u:my)if(u.done&&u.a<0){b3[u.pos]=1;any=true;}
        if(any){flood(fFoe2,es,false,b3,16);flood(fFoeFast2,es,true,b3,24);
            for(auto&u:my)if(!u.done&&fFoe2[u.pos]<INF)u.flank=true;}
    }
    for(int i:ord){
        U&u=my[i]; if(u.done)continue;
        if(u.mode==3){setStay(u);continue;}
        if(u.mode==1&&u.ne<=7&&!es.empty()){
            const Field&ff=u.flank?(fast(u.kind)?fFoeFast2:fFoe2):(fast(u.kind)?fFoeFast:fFoe);
            if(ff[u.pos]<INF){
                if(isRanged(u.kind)&&u.ne<=rng(u.kind,O->mask)&&u.nei>=0&&los(u.pos,eus[u.nei].pos)){setStay(u);continue;}
                if(P.standoff)prepDanger(u.pos);
                if(P.standoff&&!isRanged(u.kind)&&u.stat<P.standoff&&danger(u.pos,u.kind)<=0){
                    int bn=-1; for(int j=0;j<NC[u.pos];j++){int n=NB[u.pos][j]; if(!moveBlk[n]&&(bn<0||ff[n]<ff[bn]))bn=n;}
                    if(bn>=0&&fast(u.kind)&&!slowc[bn]){int b2=bn; for(int j=0;j<NC[bn];j++){int n=NB[bn][j]; if(!moveBlk[n]&&ff[n]<ff[b2])b2=n;} bn=b2;}
                    if(bn>=0&&danger(bn,u.kind)>0){setStay(u);continue;}
                }
                u.f=&ff; place(i,true); continue;
            }
        }
        if(u.f&&u.kind!=Scout&&(u.f==&fArmy||u.f==&fArmyFast)){
            int f=fArmy[u.pos];
            if(gMode==1&&f<med-P.coh&&u.kind!=Medic){setStay(u);continue;}
            if(gMode==0&&f<=1){setStay(u);continue;}
            if(u.kind==Medic&&f<med+1){setStay(u);continue;}
        }else if(u.f&&(*u.f)[u.pos]<=((u.kind==Scout&&u.f>=&fBase[0]&&u.f<=&fBase[3])?9:1)){setStay(u);continue;}
        place(i,u.stat>1&&(R+u.id)%3==0);
    }
    // 5. idle units shoot whatever is in reach
    for(int i:ord){
        U&u=my[i]; if(u.tgt>=0||u.kind==Scout||u.kind==Medic)continue;
        if(u.a<0){setCands(u,0);Pick p=bestTarget(u,u.pos,false); if(p.v>0){u.tgt=p.id;commit(p);}}
        else if(u.kind==Knight||(u.kind==Rider&&u.b<0)){setCands(u,2);Pick p=bestTarget(u,u.b>=0?u.b:u.a,true); if(p.v>0){u.tgt=p.id;commit(p);}}
    }
    for(auto&u:my){
        if(u.a>=0){ if(u.tgt>=0&&(u.kind==Knight||u.kind==Rider))C->step_attack(u.id,u.a,u.tgt,u.b); else C->step(u.id,u.a,u.b); }
        else if(u.tgt>=0)C->attack(u.id,u.tgt);
    }
    for(auto&b:mb){
        if(b.left||(b.kind!=Castle&&b.kind!=Tower&&b.kind!=Cannon&&b.kind!=Base))continue;
        if(b.kind==Base&&O->age<2)continue;
        int g=b.kind==Base?4:rng(b.kind,O->mask); double bs=0;int id=-1;
        for(auto&e:eus)if(e.v&&dst(e.pos,b.pos)-radius(b.kind)<=g){
            int d=dmgTo(b.kind==Base?Tower:b.kind,b.pos,e.kind,e.pos,O->mask);
            double v=e.rem<=0?0.01:valPerHp(e.kind)*std::min(d,e.rem)*(d>=e.rem?1.6:1); if(v>bs){bs=v;id=e.id;}}
        if(id>=0)C->attack(b.id,id);
    }
}
void act(const Obs& o,Commands& c){
    O=&o;C=&c;hurry=false;
    if(!inited)initAll();
    parse(); assess(); strategy(); economy(); assignTasks(); control();
    c.think(std::string(gMode?"ATK":"CTL")+" n"+std::to_string(nArmy)+" p"+std::to_string(int(myPts))+" e"+std::to_string(int(enMaxPts))+" t"+std::to_string(int(threatPw)));
}
}; // Bot
// ===SIM===
struct Sim{
struct SU{int id,team,pos,kind,hp,ready,stat;int op=0,a=-1,b=-1,tg=-1;int steps=0;};
struct SB{int id,team,pos,kind,hp,left,ore,ready,rem;int q[6];int qn;int pref;};
struct ST{int money=260,age=1,mask=0,up=0,res=-1,resLeft=0,pop=0,cap=12,income=5;bool alive=true;std::vector<Memory> mem,seen;std::vector<int> kl,ko;long earned=0,lostA=0;};
std::vector<SU> us;std::vector<SB> bs;ST tm[4];std::vector<Site> sites;std::vector<Ore> ores;std::vector<int> bases;
int T=2,round=0,nid=1;Obs ob[4];Commands cm[4];
uint8_t bl[NN];int16_t at[NN];uint32_t rs=1;std::vector<int> du,db;
std::vector<int8_t> aliveId;
uint32_t rnd(){rs^=rs<<13;rs^=rs>>17;rs^=rs<<5;return rs;}
void init(const Obs&o0,uint32_t seed){
    rs=seed*2654435761u+12345u; if(!rs)rs=7; for(int i=0;i<5;i++)rnd();
    noEco=false;T=(int)o0.bases.size();round=0;nid=1;us.clear();bs.clear();sites=o0.sites;ores=o0.ores;bases=o0.bases;aliveId.assign(20000,0);
    for(auto&s:sites){s.owner=-1;s.claim=-1;s.progress=0;}
    for(auto&m:ores){m.left=TL[m.pos]=='*'?1200:800;m.owner=-1;}
    int m0=255+rnd()%11;
    for(int t=0;t<T;t++){tm[t]=ST{};tm[t].money=m0;tm[t].kl.assign(ores.size(),-1);tm[t].ko.assign(ores.size(),-2);
        SB b{nid++,t,bases[t],Base,1800,0,-1,0,0,{0},0,-1};aliveId[b.id]=1;bs.push_back(b);
        ob[t].tiles=o0.tiles;ob[t].bases=bases;}
}
bool noEco=false; double val0=1;
double armyVal(int t){double s=0;for(auto&u:us)if(u.team==t)s+=prices[u.kind]*double(u.hp)/maxHp(u.kind,tm[t].mask);return s;}
void initBattle(const Obs&o0,uint32_t seed){
    init(o0,seed); noEco=true; round=150;
    std::vector<int> s0{bases[0]},s1{bases[1]}; uint8_t b[NN]; for(int p=0;p<NN;p++)b[p]=!wterr[p];
    static Field f0,f1; flood(f0,s0,false,b);flood(f1,s1,false,b);
    for(int t=0;t<2;t++){b[bases[t]]=1;for(int n:neighbors(bases[t]))b[n]=1;}
    int L=f0[bases[1]]; if(L>=INF)L=50;
    int gap=7+rnd()%4,off=int(rnd()%9)-4;
    int c[2]={-1,-1};
    for(int t=0;t<2;t++){int want=L/2+off+(t?gap:-gap),bd=1<<30;for(int k=0;k<400;k++){int p=rnd()%NN;if(b[p]||f0[p]>=INF)continue;int e=std::abs(f0[p]-want)*3+std::max(0,f0[p]+f1[p]-L)*2;if(e<bd){bd=e;c[t]=p;}}}
    int comp[11]={0}; comp[Knight]=3+rnd()%14;comp[Spear]=rnd()%10;comp[Archer]=rnd()%8;comp[Shield]=rnd()%4;if(rnd()%3==0)comp[Rider]=rnd()%6;
    int mask=(rnd()%3==0)?2:0;
    for(int t=0;t<2;t++){tm[t].money=0;tm[t].age=2;tm[t].mask=mask;std::vector<int> s{c[t]};static Field g;flood(g,s,false,b);
        std::vector<int> cells;for(int p=0;p<NN;p++)if(g[p]<9&&!b[p])cells.push_back(p);std::sort(cells.begin(),cells.end(),[&](int x,int y){return g[x]!=g[y]?g[x]<g[y]:x<y;});
        size_t ci=0;for(int k=0;k<11;k++)for(int j=0;j<comp[k];j++){while(ci<cells.size()){bool oc=false;for(auto&u:us)if(u.pos==cells[ci])oc=true;if(!oc)break;ci++;}if(ci>=cells.size())break;
            SU u;u.id=nid++;u.team=t;u.pos=cells[ci++];u.kind=k;u.hp=maxHp(k,mask);u.ready=0;u.stat=0;aliveId[u.id]=1;us.push_back(u);}}
    for(auto&x:bs)x.hp=2400;
    val0=std::max(1.0,armyVal(0));
}
void stamp(uint8_t*v,int p,int r){
    int x0=AX[p],z0=RY[p];
    for(int dz=-r;dz<=r;dz++){int z=z0+dz;if(z<0||z>=50)continue;
        int lo=std::max(-r,-r-dz),hi=std::min(r,r-dz);
        int c0=std::max(0,x0+lo+z/2),c1=std::min(49,x0+hi+z/2);
        if(c0<=c1)std::memset(v+z*50+c0,1,c1-c0+1);}
}
void rebuild(){
    std::memset(bl,0,sizeof bl);
    for(auto&b:bs){bl[b.pos]=b.team+1;if(radius(b.kind))for(int j=0;j<NC[b.pos];j++)bl[NB[b.pos][j]]=b.team+1;}
    std::fill(at,at+NN,(int16_t)-1);
    for(size_t i=0;i<us.size();i++)at[us[i].pos]=(int16_t)i;
}
void obs(int t){
    Obs&o=ob[t];ST&s=tm[t];o.start=std::chrono::steady_clock::now();
    o.me=t;o.round=round;o.money=s.money;o.age=s.age;o.mask=s.mask;o.upgrade=s.up;o.research=s.res;o.left=s.resLeft;o.income=s.income;
    int cap=12,pop=0;for(auto&b:bs)if(b.team==t){if(!b.left){if(b.kind==Barracks)cap+=10;if(b.kind==Castle)cap+=15;}for(int i=0;i<b.qn;i++)pop+=weight(b.q[i]);}
    for(auto&u:us)if(u.team==t)pop+=weight(u.kind);
    s.cap=o.cap=std::min(cap,s.age==1?45:s.age==2?75:110);s.pop=o.pop=pop;
    o.alive.clear();for(int i=0;i<T;i++)o.alive.push_back(tm[i].alive);
    uint8_t v[NN];std::memset(v,0,sizeof v);
    for(auto&u:us)if(u.team==t)stamp(v,u.pos,vision[u.kind]+(TL[u.pos]=='^'));
    for(auto&b:bs)if(b.team==t)stamp(v,b.pos,b.left?2:vision[b.kind]+(TL[b.pos]=='^'));
    o.visible.clear();for(int p=0;p<NN;p++)if(v[p])o.visible.push_back(p);
    o.units.clear();o.buildings.clear();o.last_seen.clear();
    std::vector<Memory> now;
    for(auto&u:us)if(u.team==t||v[u.pos]){o.units.push_back({u.id,u.team,u.pos,u.kind,u.hp,u.ready,u.stat});if(u.team!=t)now.push_back({u.id,u.team,u.pos,u.kind,u.hp,round});}
    for(auto&b:bs){bool vv=b.team==t||v[b.pos];if(!vv&&radius(b.kind))for(int j=0;j<NC[b.pos];j++)if(v[NB[b.pos][j]])vv=true;
        if(vv){Building x{b.id,b.team,b.pos,b.kind,b.hp,b.left,b.team==t?b.qn:0,b.ore,b.ready};if(b.team==t&&b.qn){x.training=b.q[0];x.remaining=b.rem;}o.buildings.push_back(x);
            if(b.team!=t)now.push_back({b.id,b.team,b.pos,b.kind,b.hp,round});}}
    static std::vector<int8_t> isNow; isNow.assign(nid+1,0);
    for(auto&m:now)isNow[m.id]=1;
    for(auto&m:s.seen)if(!isNow[m.id]&&aliveId[m.id])s.mem.push_back(m);
    size_t w=0;for(size_t i=0;i<s.mem.size();i++){auto&m=s.mem[i];if(isNow[m.id]||!aliveId[m.id]||round-m.round>100)continue;s.mem[w++]=m;}
    s.mem.resize(w,Memory{});s.seen=now;o.last_seen=s.mem;
    o.sites=sites;o.ores.clear();
    for(size_t i=0;i<ores.size();i++){auto&m=ores[i];bool see=v[m.pos];if(!see)for(int j=0;j<NC[m.pos];j++)if(v[NB[m.pos][j]])see=true;
        if(see){s.kl[i]=m.left;s.ko[i]=m.owner;}o.ores.push_back({m.pos,s.kl[i],s.ko[i]});}
}
int findU(int id){for(size_t i=0;i<us.size();i++)if(us[i].id==id)return (int)i;return -1;}
void hit(int team,int kind,int pos,int range,int pref,bool mobile,bool isB){
    int mask=tm[team].mask,bi=-1,bb=-1,bh=1<<30;bool pf=false;
    for(size_t i=0;i<us.size();i++){auto&e=us[i];if(e.team==team||e.hp<=0)continue;int d=dst(e.pos,pos);if(d>range||(kind==Trebuchet&&d<4))continue;if(d>1&&!los(pos,e.pos))continue;
        if(e.id==pref){bi=(int)i;pf=true;break;}if(e.hp<bh){bh=e.hp;bi=(int)i;}}
    if(!pf&&!isB){int hh=1<<30,b2=-1;bool p2=false;for(size_t i=0;i<bs.size();i++){auto&b=bs[i];if(b.team==team)continue;int d=dst(b.pos,pos)-radius(b.kind);if(d>range)continue;
            if(b.id==pref){b2=(int)i;p2=true;break;}if(b.hp<hh){hh=b.hp;b2=(int)i;}}
        if(p2||bi<0){bb=b2;if(bb>=0)bi=-1;}}
    if(bi>=0){du[bi]+=dmgTo(kind,pos,us[bi].kind,us[bi].pos,mask);
        if(kind==Ballista)for(int j=0;j<NC[us[bi].pos];j++){int k=at[NB[us[bi].pos][j]];if(k>=0&&us[k].team!=team)du[k]+=11;}}
    else if(bb>=0)db[bb]+=dmgTo(kind,pos,bs[bb].kind,bs[bb].pos,mask);
    (void)mobile;
}
void applyDmg(){
    for(size_t i=0;i<us.size();i++)if(du[i]){us[i].hp-=du[i];}
    for(size_t i=0;i<bs.size();i++)if(db[i])bs[i].hp-=db[i];
    size_t w=0;for(size_t i=0;i<us.size();i++){if(us[i].hp<=0){aliveId[us[i].id]=0;tm[us[i].team].lostA+=prices[us[i].kind];continue;}if(w!=i)us[w]=us[i];w++;}us.resize(w,SU{});
    w=0;for(size_t i=0;i<bs.size();i++){if(bs[i].hp<=0&&bs[i].kind!=Base){aliveId[bs[i].id]=0;if(bs[i].ore>=0)for(auto&m:ores)if(m.pos==bs[i].ore)m.owner=-1;continue;}if(w!=i)bs[w]=bs[i];w++;}bs.resize(w,SB{});
    du.assign(us.size(),0);db.assign(bs.size(),0);
}
void orders(int t){
    ST&s=tm[t];auto&v=cm[t].orders;std::vector<std::pair<int,int>> nb;
    if(v.size()>512)v.resize(512,Order{});
    static std::vector<int> idx;idx.assign(nid+1,-1);
    for(size_t i=0;i<us.size();i++)if(us[i].team==t)idx[us[i].id]=(int)i;
    for(auto&q:v){
        if(q.op<=3){if(q.a<0||q.a>=(int)idx.size())continue;int i=idx[q.a];
            if(i<0){if(q.op==2)for(auto&b:bs)if(b.id==q.a&&b.team==t)b.pref=q.b;continue;}
            auto&u=us[i];
            if(q.op==1){if(rnd()%200==0)continue;if(!valid(q.b)||dst(u.pos,q.b)!=1)continue;u.op=1;u.a=q.b;u.b=q.c;u.tg=-1;}
            else if(q.op==2){if(u.op==1&&(u.kind==Knight||u.kind==Rider))u.tg=q.b;else{u.op=2;u.tg=q.b;}}
            else{u.op=3;u.tg=-1;}
        }else if(q.op==4){int k=q.a;if(k<=Base||k>Cannon||s.money<prices[k])continue;if(!ob[t].can_build(k,q.b,q.c))continue;
            bool bad=false;for(auto&x:nb){int gap=dst(q.b,x.second)-radius(k)-radius(x.first);if(gap<=int(radius(k)||radius(x.first)))bad=true;}
            for(auto&b:bs){int gap=dst(q.b,b.pos)-radius(k)-radius(b.kind);if(b.team!=t&&gap<=9)bad=true;}
            for(auto&u:us)if(dst(u.pos,q.b)<=radius(k))bad=true;
            if(bad)continue;
            s.money-=prices[k];nb.push_back({k,q.b});SB b{nid++,t,q.b,k,health[k],work[k],q.c,0,0,{0},0,-1};if(b.id<20000)aliveId[b.id]=1;
            if(k==Collector){for(auto&m:ores)if(m.pos==q.c)m.owner=t;}else b.ore=-1;
            bs.push_back(b);
        }else if(q.op==5){for(auto&b:bs)if(b.id==q.a&&b.team==t&&!b.left&&(b.kind==Barracks||b.kind==Castle)&&b.qn<5){int k=q.b;if(!ob[t].unlocked(k)||s.money<prices[k]||s.pop+weight(k)>s.cap)break;
                s.money-=prices[k];s.pop+=weight(k);b.q[b.qn++]=k;if(b.qn==1)b.rem=work[k];}
        }else if(q.op==7){if(s.up>0||s.age>=3)continue;int c=s.age==1?280:520;if(s.money<c)continue;if(s.age==2){bool ok=false;for(auto&b:bs)if(b.team==t&&b.kind==Castle&&!b.left)ok=true;if(!ok)continue;}s.money-=c;s.up=s.age==1?30:45;
        }else if(q.op==8){if(ob[t].can_research(q.a)&&s.money>=tech_price(q.a)){s.money-=tech_price(q.a);s.res=q.a;s.resLeft=tech_rounds(q.a);}}
    }
    du.assign(us.size(),0);db.assign(bs.size(),0);
}
void moveSub(int k){
    static std::vector<int> want;want.assign(us.size(),-1);
    static int16_t claim[NN];std::fill(claim,claim+NN,(int16_t)0);
    for(size_t i=0;i<us.size();i++){auto&u=us[i];if(u.op!=1)continue;int c=k==0?u.a:u.b;if(k==1&&(!fast(u.kind)||u.steps!=1||slowc[u.pos]))continue;if(!valid(c)||!wterr[c]||bl[c]||dst(c,u.pos)!=1)continue;want[i]=c;claim[c]++;}
    bool ch=true;while(ch){ch=false;for(size_t i=0;i<us.size();i++)if(want[i]>=0){int c=want[i],j=at[c];
            bool bad=claim[c]>1;if(j>=0){if(want[j]<0)bad=true;else if(us[j].team!=us[i].team&&want[j]==us[i].pos)bad=true;}
            if(bad&&claim[c]>1){for(size_t q=0;q<us.size();q++)if(want[q]==c)want[q]=-1;ch=true;}
            else if(bad){want[i]=-1;ch=true;}}}
    for(size_t i=0;i<us.size();i++)if(want[i]>=0&&at[us[i].pos]==(int)i)at[us[i].pos]=-1;
    for(size_t i=0;i<us.size();i++)if(want[i]>=0){us[i].pos=want[i];us[i].steps++;}
    for(size_t i=0;i<us.size();i++)at[us[i].pos]=(int16_t)i;
}
int step(Bot**bot){ // returns -1 running, team id winner, -2 draw
    round++;rebuild();
    for(int t=0;t<T;t++)if(tm[t].alive)obs(t);
    for(auto&u:us){u.op=0;u.a=u.b=u.tg=-1;u.steps=0;} for(auto&b:bs)b.pref=-1;
    for(int t=0;t<T;t++)if(tm[t].alive){cm[t].orders.clear();ob[t].start=std::chrono::steady_clock::now();bot[t]->act(ob[t],cm[t]);}
    for(int t=0;t<T;t++)if(tm[t].alive)orders(t);
    rebuild();
    // main attacks
    for(size_t i=0;i<us.size();i++){auto&u=us[i];if(u.op==1||u.kind==Medic)continue;if(u.ready>0)continue;if(u.kind==Ballista&&u.stat<1)continue;if(u.kind==Trebuchet&&u.stat<2)continue;
        hit(u.team,u.kind,u.pos,rng(u.kind,tm[u.team].mask),u.tg,false,false);if(u.kind==Gunner||u.kind==Trebuchet)u.ready=2;}
    for(size_t i=0;i<bs.size();i++){auto&b=bs[i];if(b.left)continue;
        if(b.kind==Castle){hit(b.team,Castle,b.pos,rng(Castle,tm[b.team].mask)+1,b.pref,false,true);hit(b.team,Castle,b.pos,rng(Castle,tm[b.team].mask)+1,-1,false,true);}
        else if(b.kind==Tower)hit(b.team,Tower,b.pos,5,b.pref,false,true);
        else if(b.kind==Base&&tm[b.team].age>=2){hit(b.team,Tower,b.pos,5,b.pref,false,true);if(tm[b.team].age>=3)hit(b.team,Tower,b.pos,5,-1,false,true);}}
    applyDmg();rebuild();
    std::vector<int> op0;for(auto&u:us)op0.push_back(u.pos);
    moveSub(0);moveSub(1);
    for(size_t i=0;i<us.size();i++){us[i].stat=us[i].pos==op0[i]?us[i].stat+1:0;}
    for(size_t i=0;i<us.size();i++){auto&u=us[i];if(u.op!=1||!u.steps)continue;
        if(u.kind==Knight&&!slowc[u.pos])hit(u.team,Knight,u.pos,1,u.tg,true,false);
        else if(u.kind==Rider&&u.steps==1)hit(u.team,Rider,u.pos,rng(Rider,tm[u.team].mask),u.tg,true,false);}
    applyDmg();rebuild();
    for(size_t i=0;i<us.size();i++)if(us[i].kind==Medic&&us[i].op!=1){int b=-1,bd=0;for(size_t j=0;j<us.size();j++)if(us[j].team==us[i].team&&us[j].kind!=Ballista&&us[j].kind!=Trebuchet&&dst(us[j].pos,us[i].pos)<=2){int m=maxHp(us[j].kind,tm[us[j].team].mask)-us[j].hp;if(m>bd){bd=m;b=(int)j;}}if(b>=0)us[b].hp+=std::min(14,bd);}
    // economy
    for(int t=0;t<T;t++)if(tm[t].alive){ST&s=tm[t];int inc=s.age==1?5:s.age==2?8:12;
        for(auto&b:bs)if(b.team==t&&b.kind==Collector&&!b.left)for(auto&m:ores)if(m.pos==b.ore){if(m.left>0){int g=TL[m.pos]=='*'?3:2;m.left=std::max(0,m.left-g);inc+=g+((s.mask&1)?1:0);}break;}
        for(auto&x:sites)if(x.owner==t)inc+=round>=800?4:2;
        if(noEco)inc=0;
        s.income=inc;s.money+=inc;s.earned+=inc;}
    for(size_t i=0;i<bs.size();i++){auto&b=bs[i];if(b.left>0){b.left--;continue;}
        if(b.qn){b.rem-=b.kind==Castle?2:1;if(b.rem<=0){int c=-1,cd=99;
                for(int dz=-3;dz<=3;dz++)for(int dx=-3;dx<=3;dx++){int z=RY[b.pos]+dz,x=AX[b.pos]+dx;if(z<0||z>=50)continue;int col=x+z/2;if(col<0||col>=50)continue;int p=z*50+col,d=dst(p,b.pos);if(d>3||!wterr[p]||bl[p]||at[p]>=0)continue;if(d<cd){cd=d;c=p;}}
                if(c>=0){int k=b.q[0];SU u;u.id=nid++;u.team=b.team;u.pos=c;u.kind=k;u.hp=maxHp(k,tm[b.team].mask);u.ready=0;u.stat=0;if(u.id<20000)aliveId[u.id]=1;at[c]=(int16_t)us.size();us.push_back(u);
                    for(int j=1;j<b.qn;j++)b.q[j-1]=b.q[j];b.qn--;if(b.qn){b.rem=work[b.q[0]];bool ws=false;for(auto&w:bs)if(w.team==b.team&&w.kind==Workshop&&!w.left&&dst(w.pos,b.pos)-2<=3)ws=true;if(ws)b.rem=std::max(4,b.rem-2);}}}}}
    for(auto&u:us)if(u.ready>0)u.ready--;
    for(int t=0;t<T;t++)if(tm[t].alive){ST&s=tm[t];if(s.up>0&&--s.up==0){s.age++;for(auto&b:bs)if(b.team==t&&b.kind==Base)b.hp+=s.age==2?600:800;}
        if(s.res>=0&&--s.resLeft<=0){if(s.res==Veterans){for(auto&u:us)if(u.team==t&&u.kind<=Rider)u.hp=u.hp*(health[u.kind]*5/4)/health[u.kind];}s.mask|=1<<s.res;s.res=-1;s.resLeft=0;}}
    for(auto&x:sites){int pr=0,who=-1;for(int t=0;t<T;t++){bool in=false;for(auto&u:us)if(u.team==t&&(dst(u.pos,x.pos)<=2||(x.second>=0&&dst(u.pos,x.second)<=2))){in=true;break;}if(in){pr++;who=t;}}
        if(pr!=1)continue;if(x.owner==who){x.progress=0;x.claim=-1;continue;}
        if(x.claim!=who){x.claim=who;x.progress=0;}
        if(++x.progress>=12){x.progress=0;if(x.owner>=0)x.owner=-1;else x.owner=who;}}
    if(round>=600){int own[4]={0},mx=0;for(auto&x:sites)if(x.owner>=0)own[x.owner]++;for(int t=0;t<T;t++)if(tm[t].alive)mx=std::max(mx,own[t]);
        for(auto&b:bs)if(b.kind==Base)b.hp-=(mx-own[b.team])*(round>=800?12:6);}
    int al=0,last=-1;
    for(size_t i=0;i<bs.size();i++)if(bs[i].kind==Base&&bs[i].hp<=0&&tm[bs[i].team].alive)tm[bs[i].team].alive=false;
    size_t w=0;for(size_t i=0;i<us.size();i++){if(!tm[us[i].team].alive){aliveId[us[i].id]=0;continue;}if(w!=i)us[w]=us[i];w++;}us.resize(w,SU{});
    w=0;for(size_t i=0;i<bs.size();i++){if(!tm[bs[i].team].alive){aliveId[bs[i].id]=0;if(bs[i].ore>=0)for(auto&m:ores)if(m.pos==bs[i].ore)m.owner=-1;continue;}if(w!=i)bs[w]=bs[i];w++;}bs.resize(w,SB{});
    for(int t=0;t<T;t++)if(tm[t].alive){al++;last=t;}
    if(al==0)return -2;if(al==1)return last;
    return -1;
}
double worth(int t){double s=0;for(auto&u:us)if(u.team==t)s+=prices[u.kind];for(auto&b:bs)if(b.team==t&&b.kind!=Base)s+=prices[b.kind];return s+tm[t].money+(tm[t].age-1)*300;}
};
// ============================================================ harness
constexpr bool HARNESS=false;
constexpr bool DIAG=false;
static Bot hero;
static Sim sim;
static Bot sb[4];
constexpr int K=4; // variants
static Params variant(int v){
    Params p;
    if(v==1)p.rush=1,p.colGoal=3,p.minAtk=7,p.attackNeed=0.9;
    if(v==2)p.noAge=1,p.colGoal=8,p.bar1=4,p.minAtk=10,p.attackNeed=1.0,p.ageRound=170,p.ageHard=170;
    if(v==3)p.noAge=1,p.colGoal=5,p.bar1=3,p.minAtk=8,p.attackNeed=0.8,p.ageRound=140,p.ageHard=140;
    if(v==4)p.floorEarly=2.6;
    return p;
}
static int gameNo=0;static bool running=false;static int win[8],loss[8],drw[8],rsum[8],curV=1,curSide=0,pend[16];
static uint32_t seedBase=1;
static void simSlice(const Obs&o,int budget){
    int T=(int)o.bases.size(); static int vs=0; // seat of the variant
    while(o.elapsed_us()<budget){
        if(!running){curV=1+(gameNo/2)%K;curSide=gameNo&1;sim.init(o,seedBase+gameNo/2*7919+gameNo);
            if(T>2){curV=1+gameNo%K;vs=(gameNo/K+gameNo)%T;}else vs=1-curSide;
            for(int t=0;t<T;t++)sb[t].reset(t==vs?variant(curV):Params{}); running=true;}
        Bot*bp[4]={&sb[0],&sb[1],&sb[2],&sb[3]};
        int r=sim.step(bp);
        if(r==-1&&sim.round>=700){
            if(T==2){double a=sim.worth(vs),b=sim.worth(1-vs);r=a>b*1.25?vs:b>a*1.25?1-vs:-2;}
            else{double bw=0;for(int t=0;t<T;t++)if(sim.tm[t].alive&&sim.worth(t)>bw){bw=sim.worth(t);r=t;}}}
        if(r!=-1){int k=curV-1;static const int W[4]={1,25,625,15625};
            if(r==vs){win[k]++;if(k<3)pend[0]+=W[k];else pend[2]+=1;}
            else if(r>=0){loss[k]++;if(k<3)pend[1]+=W[k];else pend[2]+=25;}
            else {drw[k]++;pend[2]+=625;}
            rsum[k]+=sim.round;pend[3]+=sim.round/10;running=false;gameNo++;}
    }
}
static Obs first;
constexpr bool BATTLE=false;
static int nBattle=0;
static void battleSlice(const Obs&o,int budget){
    if(o.bases.size()>2)return; static int t0=0;
    while(o.elapsed_us()<budget){
        if(!running){curV=1+(gameNo/2)%K;curSide=gameNo&1;sim.initBattle(first,seedBase+gameNo/(2*K)*7919+17);t0=sim.round;
            for(int t=0;t<2;t++){sb[t].reset(t==curSide?Params{}:variant(curV));sb[t].gMode=1;sb[t].attackTeam=1-t;}running=true;}
        Bot*bp[4]={&sb[0],&sb[1],&sb[2],&sb[3]};
        int r=sim.step(bp); for(int t=0;t<2;t++){sb[t].gMode=1;sb[t].attackTeam=1-t;}
        double a=sim.armyVal(1-curSide),b=sim.armyVal(curSide);
        if(r!=-1||sim.round-t0>=60||a<=0.05*sim.val0||b<=0.05*sim.val0){
            int sc=(int)std::lround(20+20*(a-b)/sim.val0); pend[curV-1]+=std::max(0,std::min(40,sc)); nBattle++; running=false;gameNo++;}
    }
}
void act(const Obs& o,Commands& c){
    if(o.round<=1){Params hp;if(HARNESS)hp.minAtk=9999;hero.reset(hp);first=o;seedBase=o.tiles.size()>0?uint32_t(o.bases[0]*31+o.ores.size()*7+o.me):1;}
    hero.act(o,c);
    if(DIAG&&!HARNESS){
        auto rep=[&](int n,Order q){for(int i=0;i<n&&i<300;i++)c.orders.push_back(q);};
        int nr=0,ours=0,near=0; for(auto&m:hero.freeOres){if(m.dh<=m.de)ours++;if(m.dh<=m.de&&m.rich)nr++;if(m.dh<=12)near++;}
        if(o.round==1){rep(hero.enemyDist(hero.home),{1,9999999,5,-1});rep(ours,{99,0,0,0});rep(near,{4,99,1200,-1});rep(nr,{8,77,0,0});}
    }
    if(HARNESS){
        if(BATTLE)battleSlice(o,o.round<=1?400000:7600); else simSlice(o,o.round<=1?200000:7700);
        static int sentB=0; if(BATTLE&&nBattle-sentB>=8&&!hero.my.empty()&&c.orders.size()<400){int k=(nBattle-sentB)/8;sentB+=k*8;int p=hero.my[0].pos;for(int i=0;i<k;i++)c.orders.push_back({1,hero.my[0].id,p<1250?p+1200:p-1200,-1});}
        static const Order ch[4]={{1,9999999,5,-1},{99,0,0,0},{4,99,1200,-1},{8,77,0,0}};
        int room=440-(int)c.orders.size();
        for(int i=0;i<4;i++)while(pend[i]>0&&room>0){c.orders.push_back(ch[i]);pend[i]--;room--;}
    }
}
