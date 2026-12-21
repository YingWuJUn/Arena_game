#include "arena_sdk.hpp"
#include <vector>
#include <algorithm>
#include <cstring>
#include <array>
#include <cstdint>
#include <string>

using namespace arena;

namespace {

constexpr int NC=2500;
constexpr int INF=1<<29;

bool inited=false;
int ME=0,HOME=-1;
unsigned rs=2463534242u;
unsigned rnd(){rs^=rs<<13;rs^=rs>>17;rs^=rs<<5;return rs;}

bool passT[NC];
bool blk[NC];
bool eWall[NC];
bool vis[NC];
int qb[NC];
int fObj[NC],fEn[NC],fHomeT[NC],fDef[NC],fEnR[NC],fObjT[NC];
int ownAt[NC];
int enAt[NC];
bool claimed[NC];
bool movedOut[NC];
std::vector<int> shrineOrder;
int rallyCell=-1;
int lastMode=-1,lastTarget=-1,modeSince=0;
int failUntil[24];
int retreatUntil=0;
int peakArmy=0;

void bfs(const std::vector<int>& src,int* d,int maxd=INF,bool useBlk=true){
  std::fill(d,d+NC,INF);
  int h=0,t=0;
  for(int s:src) if(valid(s)&&d[s]==INF){d[s]=0;qb[t++]=s;}
  while(h<t){
    int p=qb[h++]; int nd=d[p]+1; if(nd>maxd) continue;
    for(int q:neighbors(p)){
      if(d[q]!=INF||!passT[q]||(useBlk&&blk[q]&&!eWall[q])) continue;
      d[q]=nd; qb[t++]=q;
    }
  }
}

int urange(int k,int mask){
  int r=ranges[k];
  if((mask&(1<<Powder))&&(k==Archer||k==Rider||k==Gunner))r++;
  return r;
}
bool stopTile(char t){return t=='~'||t=='T';}
int maxHp(int k,int mask){return veteranStat(k,health[k],mask);}

}

void act(const Obs& o, Commands& c){
  const int me=o.me;
  if(!inited){
    inited=true; ME=me;
    HOME=(me>=0&&me<(int)o.bases.size())?o.bases[me]:1275;
    for(int i=0;i<NC;i++) passT[i]=i<(int)o.tiles.size()&&walkableTerrain(o.tiles[i]);
    rs^=(unsigned)(me*7919+17);
    std::vector<int> src{HOME}; for(int q:neighbors(HOME)) src.push_back(q);
    bfs(src,fHomeT,INF,false);
    std::vector<std::pair<int,int>> so;
    for(int i=0;i<(int)o.sites.size();i++){
      auto&s=o.sites[i]; int d=valid(s.pos)?fHomeT[s.pos]:INF;
      if(s.second>=0&&valid(s.second)) d=std::min(d,fHomeT[s.second]);
      so.push_back({d,i});
    }
    std::sort(so.begin(),so.end());
    for(auto&pr:so) shrineOrder.push_back(pr.second);
    // rally cell: 7-8 steps from home toward nearest shrine
    if(!shrineOrder.empty()){
      auto&s=o.sites[shrineOrder[0]];
      static int fs[NC];
      std::vector<int> ss{s.pos}; if(s.second>=0) ss.push_back(s.second);
      bfs(ss,fs,INF,false);
      int best=-1,bv=INF;
      for(int p=0;p<NC;p++){ if(fHomeT[p]<8||fHomeT[p]>10) continue; if(fs[p]<bv){bv=fs[p];best=p;} }
      if(best<0) for(int p=0;p<NC;p++){ if(fHomeT[p]<4||fHomeT[p]>8) continue; if(fs[p]<bv){bv=fs[p];best=p;} }
      rallyCell=best;
    }
    if(rallyCell<0) rallyCell=HOME;
  }
  if(!valid(HOME)) return;

  // ---------- world state ----------
  std::memset(blk,0,sizeof blk);
  std::memset(eWall,0,sizeof eWall);
  std::memset(vis,0,sizeof vis);
  for(auto& b:o.buildings) if(b.team!=me&&b.kind==Wall&&valid(b.pos)) eWall[b.pos]=1;
  for(int v:o.visible) if(valid(v)) vis[v]=1;
  for(size_t i=0;i<o.bases.size()&&i<o.alive.size();i++) if(o.alive[i]){int b=o.bases[i]; if(valid(b)){blk[b]=1; for(int q:neighbors(b)) blk[q]=1;}}
  for(auto& b:o.buildings){
    if(!valid(b.pos)) continue;
    if(b.team==me&&b.kind==Wall&&b.left==0) continue;
    blk[b.pos]=1; if(radius(b.kind)) for(int q:neighbors(b.pos)) blk[q]=1;
  }
  for(auto& m:o.last_seen){
    if(m.kind>=Base&&valid(m.pos)&&!vis[m.pos]&&o.round-m.round<=80){blk[m.pos]=1; if(radius(m.kind)) for(int q:neighbors(m.pos)) blk[q]=1;}
  }
  std::memset(ownAt,0,sizeof ownAt);
  std::memset(enAt,0,sizeof enAt);
  std::memset(claimed,0,sizeof claimed);
  std::memset(movedOut,0,sizeof movedOut);
  std::vector<int> my,en;
  for(int i=0;i<(int)o.units.size();i++){
    auto&u=o.units[i]; if(!valid(u.pos)) continue;
    if(u.team==me){my.push_back(i);ownAt[u.pos]=i+1;}
    else{en.push_back(i);enAt[u.pos]=i+1;}
  }
  int cnt[21]={0},done[21]={0};
  std::vector<const Building*> myB,enB;
  for(auto&b:o.buildings){
    if(b.kind<0||b.kind>20) continue;
    if(b.team==me){cnt[b.kind]++; if(b.left==0) done[b.kind]++; myB.push_back(&b);}
    else enB.push_back(&b);
  }
  std::vector<int> enemyBases;
  for(size_t i=0;i<o.bases.size()&&i<o.alive.size();i++) if((int)i!=me&&o.alive[i]&&valid(o.bases[i])) enemyBases.push_back(o.bases[i]);
  {
    static int oreLeft[NC];
    for(int i=0;i<NC;i++) oreLeft[i]=-1;
    for(auto&m:o.ores) if(valid(m.pos)) oreLeft[m.pos]=m.left;
    for(auto*b:myB) if(b->kind==Collector&&valid(b->ore)&&oreLeft[b->ore]==0){cnt[Collector]--; if(b->left==0) done[Collector]--;}
  }

  // threats
  std::vector<int> threats;
  for(int ei:en){
    auto&e=o.units[ei]; bool t=distance(e.pos,HOME)<=9;
    int tr=(e.kind==Trebuchet||e.kind==Ballista)?10:4;
    if(!t) for(auto*b:myB) if(distance(e.pos,b->pos)<=tr+radius(b->kind)){t=true;break;}
    if(t) threats.push_back(ei);
  }
  double myVal=0,enVal=0,thVal=0;
  int armyN=0; int kc[11]={0}; int ekc[11]={0};
  for(int i:my){auto&u=o.units[i]; if(u.kind<0||u.kind>10) continue; armyN++; kc[u.kind]++; myVal+=prices[u.kind]*(double)u.hp/std::max(1,maxHp(u.kind,o.mask));}
  const bool ffaG=o.bases.size()>2;
  auto relevant=[&](int p)->bool{
    if(!ffaG) return true;
    if(distance(p,HOME)<=22) return true;
    for(int i:my) if(distance(o.units[i].pos,p)<=10) return true;
    return false;
  };
  for(int i:en){auto&u=o.units[i]; if(u.kind<0||u.kind>10) continue; ekc[u.kind]++; if(relevant(u.pos)) enVal+=prices[u.kind]*(double)u.hp/std::max(1,health[u.kind]);}
  for(int i:threats){auto&u=o.units[i]; if(u.kind<0||u.kind>10) continue; thVal+=prices[u.kind];}
  for(auto&m:o.last_seen) if(m.kind>=0&&m.kind<=10&&o.round-m.round<40) ekc[m.kind]++;
  {
    std::vector<int> seenIds; seenIds.reserve(en.size()); for(int i:en) seenIds.push_back(o.units[i].id);
    std::sort(seenIds.begin(),seenIds.end());
    double memVal=0;
    for(auto&m:o.last_seen){
      if(m.kind<0||m.kind>10||o.round-m.round>=60||std::binary_search(seenIds.begin(),seenIds.end(),m.id)) continue;
      if(m.team==me) continue;
      if(!relevant(m.pos)) continue;
      memVal+=prices[m.kind]*(double)std::max(1,m.hp)/std::max(1,health[m.kind]);
    }
    enVal+=memVal*(o.bases.size()>2?0.5:0.85);
  }

  // ---------- economy ----------
  int money=o.money, pop=o.pop, cap=o.cap;
  struct PB{int pos,r,ore;};
  std::vector<PB> planned;
  auto conflict=[&](int p,int r,int ore){
    for(auto&q:planned){int gap=distance(p,q.pos)-r-q.r; if(gap<=((r||q.r)?1:0)) return true; if(ore>=0&&ore==q.ore) return true;}
    return false;
  };
  int focus=1275;
  if(!shrineOrder.empty()&&shrineOrder[0]<(int)o.sites.size()) focus=o.sites[shrineOrder[0]].pos;
  if(!valid(focus)) focus=1275;
  auto tryBig=[&](int kind)->bool{
    if(money<prices[kind]||!o.unlocked(kind)) return false;
    if(o.round<failUntil[kind]||o.elapsed_us()>3000) return false;
    int best=-1,bs=INF;
    for(int p=0;p<NC;p++){
      if((p&127)==0&&o.elapsed_us()>4000) break;
      int dh=distance(p,HOME); if(dh<4||dh>18) continue;
      char t=o.tiles[p]; if(t!='.'&&t!='^') continue;
      if(conflict(p,1,-1)) continue;
      bool reach=false; for(auto*b:myB) if(b->left==0&&extends(b->kind)&&distance(b->pos,p)<=6+radius(b->kind)){reach=true;break;}
      if(!reach) continue;
      if(!o.can_build(kind,p)) continue;
      int s=dh*4+distance(p,focus);
      for(int q:neighbors(p)) for(int r2:neighbors(q)){char tt=o.tiles[r2]; if(tt=='$'||tt=='*') s+=1;}
      if(s<bs){bs=s;best=p;}
    }
    if(best<0){failUntil[kind]=o.round+8; return false;}
    c.build(kind,best); money-=prices[kind]; planned.push_back({best,1,-1}); return true;
  };
  auto tryCollector=[&]()->bool{
    if(money<prices[Collector]) return false;
    if(o.round<failUntil[21]||o.elapsed_us()>3000) return false;
    int best=-1,bo=-1,bs=INF;
    for(auto&m:o.ores){
      if(m.left==0||m.owner>=0||!valid(m.pos)) continue;
      if(o.elapsed_us()>4000) break;
      int dh=distance(m.pos,HOME); if(dh>26) continue;
      int de=INF; for(int eb:enemyBases) de=std::min(de,distance(m.pos,eb));
      if(de<dh-3||de<9) continue;
      bool reach=false; for(auto*b:myB) if(b->left==0&&extends(b->kind)&&distance(b->pos,m.pos)<=6+radius(b->kind)){reach=true;break;}
      if(!reach) continue;
      for(int p:neighbors(m.pos)){
        char t=o.tiles[p]; if(t!='.'&&t!='^') continue;
        if(conflict(p,0,m.pos)) continue;
        if(!o.can_build(Collector,p,m.pos)) continue;
        int s=dh*10-(o.tiles[m.pos]=='*'?25:0)+(m.owner==-2?5:0);
        if(s<bs){bs=s;best=p;bo=m.pos;}
      }
    }
    if(best<0){failUntil[21]=o.round+5; return false;}
    c.build(Collector,best,bo); money-=prices[Collector]; planned.push_back({best,0,bo}); return true;
  };
  auto tryExpand=[&]()->bool{
    if(money<prices[Beacon]||cnt[Beacon]>done[Beacon]) return false;
    if(o.round<failUntil[22]||o.elapsed_us()>2500) return false;
    failUntil[22]=o.round+10;
    std::vector<std::pair<int,int>> cands;
    for(auto&m:o.ores){
      if(m.left==0||m.owner>=0||!valid(m.pos)) continue;
      int dh=distance(m.pos,HOME); if(dh>25) continue;
      int de=INF; for(int eb:enemyBases) de=std::min(de,distance(m.pos,eb));
      if(de<dh-2||de<10) continue;
      bool landN=false; for(int q:neighbors(m.pos)){char t=o.tiles[q]; if(t=='.'||t=='^'){landN=true;break;}}
      if(!landN) continue;
      cands.push_back({dh*2-(o.tiles[m.pos]=='*'?3:0),m.pos});
    }
    std::sort(cands.begin(),cands.end());
    int best=-1;
    for(int ci=0;ci<(int)cands.size()&&ci<6&&best<0;ci++){
      int tOre=cands[ci].second;
      int cur=INF; for(auto*b:myB) if(b->left==0&&extends(b->kind)) cur=std::min(cur,distance(b->pos,tOre)-radius(b->kind));
      if(cur<=6) continue;
      int bs=INF;
      if(o.elapsed_us()>3500) break;
      for(int p=0;p<NC;p++){
        if((p&127)==0&&o.elapsed_us()>4000) break;
        int d=distance(p,tOre); if(d<2||d>=cur||d>12) continue;
        if(distance(p,HOME)>25) continue;
        char t=o.tiles[p]; if(t!='.'&&t!='^') continue;
        if(conflict(p,0,-1)) continue;
        bool reach=false; for(auto*b:myB) if(b->left==0&&extends(b->kind)&&distance(b->pos,p)<=5+radius(b->kind)){reach=true;break;}
        if(!reach) continue;
        if(!o.can_build(Beacon,p)) continue;
        int s=d*3+distance(p,HOME);
        if(s<bs){bs=s;best=p;}
      }
    }
    if(best<0) return false;
    c.build(Beacon,best); money-=prices[Beacon]; planned.push_back({best,0,-1}); return true;
  };
  bool threatened=!threats.empty();
  int ageMax=o.age==1?45:(o.age==2?75:110);
  int income=(o.age==1?5:(o.age==2?8:12))+2*done[Collector];
  int desiredArmy=std::min(ageMax,4+o.round/10);
  int reserve=0;
  auto chooseKind=[&]()->int{
    double w[11]={0};
    if(o.age==1){w[Spear]=0.3;w[Archer]=0.4;w[Shield]=0.3;}
    else if(o.age==2){w[Knight]=0.42;w[Archer]=0.28;w[Spear]=0.12;w[Shield]=0.18;}
    else {w[Knight]=0.4;w[Archer]=0.22;w[Spear]=0.12;w[Shield]=0.12; if(o.unlocked(Gunner)){w[Gunner]=0.2;w[Archer]=0.12;}}
    int eTot=0; for(int k=0;k<11;k++) eTot+=ekc[k];
    if(eTot>=4){
      double cav=(ekc[Knight]+ekc[Rider]+ekc[Scout])/(double)eTot;
      double arc=(ekc[Archer]+ekc[Rider]+ekc[Gunner])/(double)eTot;
      double spr=(ekc[Spear]+ekc[Sapper])/(double)eTot;
      double arcOnly=(ekc[Archer]+ekc[Rider])/(double)eTot, gun=ekc[Gunner]/(double)eTot;
      w[Spear]+=cav*0.7; w[Shield]+=arcOnly*0.5; if(o.age>=2) w[Knight]+=arcOnly*0.15+gun*0.6; w[Archer]+=spr*0.5;
      (void)arc;
    }
    int tot=0; for(int k=0;k<11;k++) tot+=kc[k];
    int best=Spear; double bd=-1e9; double ws=0; for(int k=0;k<11;k++) ws+=w[k];
    for(int k=0;k<11;k++){ if(w[k]<=0||!o.unlocked(k)) continue; double d=w[k]/ws*(tot+1)-kc[k]; if(d>bd){bd=d;best=k;} }
    return best;
  };
  auto doTrain=[&](int lim,bool urgent){
    for(auto*b:myB){
      if(b->left!=0) continue;
      if(b->kind!=Barracks&&b->kind!=Castle) continue;
      int maxQ=(b->kind==Castle)?3:2;
      int q=b->queue;
      for(int rep=0;rep<2&&q<maxQ;rep++){
        int k=chooseKind();
        if(money-prices[k]<lim){ if(urgent&&money-prices[Spear]>=lim) k=(o.age==1?Spear:Spear); else break; }
        if(pop+weight(k)>cap) break;
        c.train(b->id,k); money-=prices[k]; pop+=weight(k); kc[k]++; q++;
      }
    }
  };

  if(cnt[Barracks]==0) tryBig(Barracks);
  if(o.round<=2) { tryCollector(); tryCollector(); }
  bool upgrading=o.upgrade!=0;
  bool researched=false;
  double homeTh=0; for(int ei:threats){auto&e=o.units[ei]; if(e.kind>=0&&e.kind<=10&&distance(e.pos,HOME)<=8) homeTh+=prices[e.kind];}
  bool bigThreat=threatened&&(armyN<3||thVal>myVal*0.6||(homeTh>=150&&homeTh>myVal*0.3));
  int wantArmy=std::min(ageMax-3,5+o.round/8);
  bool armyFirst=bigThreat||armyN<wantArmy*2/3||myVal<enVal*1.2;
  if(!bigThreat&&cnt[Collector]<4) tryCollector();
  {
    int collTarget=std::min(30,5+o.round/7);
    bool saveAge=o.age==1&&o.round>=60&&cnt[Collector]>=8&&!upgrading&&money<prices[Collector]+280;
    if(saveAge){}
    else if(!threatened&&cnt[Collector]<collTarget) tryCollector();
    else if(!bigThreat&&cnt[Collector]<collTarget&&(myVal>=enVal*0.8||cnt[Collector]<5)) tryCollector();
  }
  if(o.age==1&&o.round>=30&&!bigThreat&&!upgrading&&done[Barracks]>=1&&armyN>=4&&money>=280){c.upgrade(); money-=280; upgrading=true;}
  if(o.age>=3&&o.research<0&&done[Academy]>0&&armyN>=15&&!bigThreat){
    int order[3]={Mining,Veterans,Powder};
    if(done[Collector]<6){order[0]=Veterans;order[1]=Mining;}
    for(int t:order){ if(o.mask&(1<<t)) continue; if(money>=tech_price(t)){c.research(t); money-=tech_price(t); researched=true;} break; }
  }
  int ageRes=(o.age==1&&o.round>=40&&armyN>=6&&!bigThreat&&!upgrading&&done[Barracks]>=1)?280:0;
  if(!bigThreat&&o.age>=2&&cnt[Castle]==0&&armyN>=8&&(myVal>=enVal*0.7||o.round>=180)) ageRes=std::max(ageRes,prices[Castle]);
  if(!bigThreat&&o.age>=3&&cnt[Academy]==0&&armyN>=8) ageRes=std::max(ageRes,prices[Academy]);
  if(!bigThreat&&!upgrading&&o.age==2&&done[Castle]>=1&&armyN>=12&&(myVal>=enVal*0.9||o.round>=400)) ageRes=std::max(ageRes,520);
  if(o.age>=3&&o.research<0&&!researched&&done[Academy]>0&&armyN>=12&&!bigThreat){
    for(int t:{Veterans,Mining,Powder}){ if(o.mask&(1<<t)) continue; if(t==Mining&&done[Collector]<5) continue; ageRes=std::max(ageRes,tech_price(t)); break; }
  }
  if(armyFirst) doTrain(ageRes,bigThreat);
  // age ups
  if(!bigThreat&&!upgrading){
    if(o.age==1&&o.round>=30&&done[Barracks]>=1&&armyN>=4){
      if(money>=280){c.upgrade(); money-=280; upgrading=true;} else reserve=280;
    } else if(o.age==2&&done[Castle]>=1&&armyN>=12){
      if(money>=520){c.upgrade(); money-=520; upgrading=true;} else reserve=520;
    }
  }
  if(o.age>=2&&cnt[Castle]==0&&!bigThreat&&armyN>=6){
    if(money>=prices[Castle]) tryBig(Castle); else reserve=std::max(reserve,prices[Castle]);
  }
  if(o.age>=3&&cnt[Academy]==0&&!bigThreat){
    if(money>=prices[Academy]) tryBig(Academy); else reserve=std::max(reserve,prices[Academy]);
  }
  // research
  if(o.age>=3&&o.research<0&&!researched&&done[Academy]>0){
    int order[3]={Mining,Veterans,Powder};
    if(done[Collector]<6){order[0]=Veterans;order[1]=Mining;}
    for(int t:order){ if(o.mask&(1<<t)) continue; if(money>=tech_price(t)){c.research(t); money-=tech_price(t);} else reserve=std::max(reserve,tech_price(t)); break; }
  }
  // collectors
  if(!bigThreat){
    int lim=(cnt[Collector]<4)?0:reserve;
    int tries=0;
    while(tries<2&&money-prices[Collector]>=lim&&(armyN>=std::min(desiredArmy/2,3+cnt[Collector]/2)||cnt[Collector]<3)){
      if(!tryCollector()){ if(o.round>=15&&money-prices[Beacon]>=lim) tryExpand(); break; } tries++;
    }
  }
  // more barracks
  if(cnt[Barracks]>=1&&cnt[Barracks]==done[Barracks]){
    int prodAll=cnt[Barracks]+2*cnt[Castle];
    bool needCap=(pop>=cap-3&&cap<ageMax);
    bool needProd=(prodAll*6<income&&pop<ageMax-4)||(money>220&&pop<ageMax-4);
    if((needCap||needProd)&&cnt[Barracks]<7&&money-prices[Barracks]>=reserve/2) tryBig(Barracks);
    else if(needCap&&cnt[Barracks]>=7&&o.age>=2&&cnt[Castle]<3&&cnt[Castle]==done[Castle]&&money>=prices[Castle]+reserve/2) tryBig(Castle);
  }
  // training
  doTrain(armyFirst?0:reserve,false);
  // leftover collectors
  if(!bigThreat&&money-prices[Collector]>=reserve){ if(!tryCollector()&&money-prices[Beacon]>=reserve+40) tryExpand(); }

  // ---------- military ----------
  bool ffa=o.bases.size()>2;
  double locEn=0;
  for(int ei:en){
    auto&e=o.units[ei]; if(e.kind<0||e.kind>10) continue;
    bool near=false; for(int i:my){ if(distance(o.units[i].pos,e.pos)<=9){near=true;break;} }
    if(near) locEn+=prices[e.kind]*(double)e.hp/std::max(1,health[e.kind]);
  }
  for(auto*b:enB){
    if(b->kind!=Tower&&b->kind!=Castle&&b->kind!=Cannon) continue;
    bool near=false; for(int i:my){ if(distance(o.units[i].pos,b->pos)<=8){near=true;break;} }
    if(near) locEn+=(b->kind==Castle?200:(b->kind==Cannon?160:90));
  }
  int mode=0,target=-1; int arrive=2;
  std::vector<int> src;
  bool minorThreat=threatened&&thVal*1.8<myVal&&armyN>=6;
  if(threatened&&!minorThreat){
    mode=1; for(int ei:threats) src.push_back(o.units[ei].pos); arrive=0;
  } else if(o.round<retreatUntil||locEn>myVal*(ffa?0.95:1.15)){
    if(locEn>myVal*(ffa?0.95:1.15)) retreatUntil=o.round+12;
    mode=4; src.push_back(rallyCell); arrive=2;
  } else {
    int pick=-1;
    peakArmy=std::max(peakArmy,armyN);
    int minGroup=std::max(5,std::min(14,peakArmy/3));
    if(o.round<120) minGroup=4;
    bool strong=myVal>=enVal*(ffa?0.85:0.9)&&armyN>=minGroup;
    int owned=0; int maxOwn=0; {int oc[8]={0}; for(auto&s:o.sites){ if(s.owner==me) owned++; if(s.owner>=0&&s.owner<8) oc[s.owner]++; } for(int t=0;t<8;t++) maxOwn=std::max(maxOwn,oc[t]);}
    bool desperate=o.round>=450&&owned<maxOwn&&armyN>=4;
    if(armyN>=4&&(strong||desperate)){
      int bs=INF;
      for(int si:shrineOrder){
        if(si>=(int)o.sites.size()) continue;
        auto&s=o.sites[si]; if(!valid(s.pos)) continue; if(!(s.owner!=me||(s.claim>=0&&s.claim!=me))) continue;
        double ev=0; for(int ei:en){auto&e=o.units[ei]; if(e.kind>10) continue; int d=distance(e.pos,s.pos); if(s.second>=0) d=std::min(d,distance(e.pos,s.second)); if(d<=7) ev+=prices[e.kind];}
        double evLim=ffa?0.6:0.9; if(desperate&&o.round>=550) evLim=1.6;
        if(ev>myVal*evLim) continue;
        int dd=fHomeT[s.pos]; if(s.second>=0&&valid(s.second)) dd=std::min(dd,fHomeT[s.second]);
        if(ffa&&myVal<enVal*1.5&&owned>0){
          int ed=INF; for(int eb:enemyBases) ed=std::min(ed,distance(eb,s.pos));
          if(ed+2<distance(HOME,s.pos)) continue;
        }
        int sc=dd+(int)(ev/20);
        if(sc<bs){bs=sc;pick=si;}
      }
    }
    int attackSize=o.age==1?18:(o.age==2?26:34);
    if(ffa) attackSize+=10;
    if(pick>=0){mode=2;target=pick;auto&s=o.sites[pick];src.push_back(s.pos);if(s.second>=0)src.push_back(s.second);arrive=1;}
    else if(!enemyBases.empty()&&(((armyN>=attackSize||pop>=ageMax-2)&&myVal>=enVal*(ffa?1.5:1.3))||(o.pop>=o.cap-2&&o.cap>=60&&myVal>=enVal*(ffa?1.1:0.9)))){
      int bb=-1,bd=INF;
      for(int eb:enemyBases){
        int hp=3200;
        for(auto*b:enB) if(b->kind==Base&&b->pos==eb) hp=b->hp;
        if(hp==3200) for(auto&m:o.last_seen) if(m.kind==Base&&m.pos==eb) hp=m.hp;
        int d=fHomeT[eb]; if(d>=INF) d=distance(HOME,eb)*2;
        int sc=d+(ffa?hp/80:0);
        if(sc<bd){bd=sc;bb=eb;}
      }
      if(lastMode==3&&lastTarget>=0) for(int eb:enemyBases) if(eb==lastTarget) bb=eb;
      mode=3;target=bb;src.push_back(bb);for(int q:neighbors(bb))src.push_back(q);arrive=0;
    } else {
      mode=0;
      if(!shrineOrder.empty()&&shrineOrder[0]<(int)o.sites.size()&&strong&&armyN>=4){auto&s=o.sites[shrineOrder[0]];src.push_back(s.pos);if(s.second>=0)src.push_back(s.second);arrive=1;}
      else {src.push_back(rallyCell);arrive=2;}
    }
  }
  if(mode!=lastMode||target!=lastTarget){lastMode=mode;lastTarget=target;modeSince=o.round;}
  bfs(src,fObj);
  {
    std::vector<int> es,er; for(int ei:en){ es.push_back(o.units[ei].pos); int k=o.units[ei].kind; if(k==Archer||k==Gunner||k==Rider||k==Ballista||k==Trebuchet||k==Medic) er.push_back(o.units[ei].pos); }
    bfs(es,fEn,8);
    bfs(er,fEnR,8);
  }
  std::vector<char> isDef(o.units.size(),0);
  if(minorThreat){
    std::vector<int> ts; for(int ei:threats) ts.push_back(o.units[ei].pos);
    bfs(ts,fDef,60);
    std::vector<std::pair<int,int>> cand;
    for(int i:my){auto&u=o.units[i]; if(u.kind<0||u.kind>10||u.kind==Medic) continue; cand.push_back({fDef[u.pos],i});}
    std::sort(cand.begin(),cand.end());
    double acc=0; int n=0;
    for(auto&pr:cand){ if(acc>=thVal*1.6&&n>=2) break; isDef[pr.second]=1; acc+=prices[o.units[pr.second].kind]; n++; }
  }
  std::vector<int> order;
  for(int i:my){auto&u=o.units[i]; if(u.kind<0||u.kind>10) continue; order.push_back(i);}
  bool needT=false;
  for(int i:order) if(fObj[o.units[i].pos]>=INF){needT=true;break;}
  if(needT) bfs(src,fObjT,INF,false);
  std::sort(order.begin(),order.end(),[&](int a,int b){return fObj[o.units[a].pos]<fObj[o.units[b].pos];});
  int medianD=INF;
  {
    std::vector<int> ds; for(int i:order){int d=fObj[o.units[i].pos]; if(d<INF&&o.units[i].kind!=Medic) ds.push_back(d);}
    if(ds.size()>=4){ std::sort(ds.begin(),ds.end()); medianD=ds[ds.size()*2/5]; }
  }
  bool cohesive=(mode==2||mode==3);
  int minMelee=INF;
  for(int i:order){int k=o.units[i].kind; if(k==Spear||k==Shield||k==Knight||k==Sapper) minMelee=std::min(minMelee,fObj[o.units[i].pos]);}
  std::vector<int> pend(o.units.size(),0);
  auto canEnter=[&](int q)->bool{
    if(!valid(q)||!passT[q]||blk[q]||claimed[q]||enAt[q]) return false;
    if(ownAt[q]&&!movedOut[q]) return false;
    return true;
  };
  auto bestStep=[&](int p,const int* F)->int{
    int best=-1,bv=F[p]; int ties=0;
    for(int q:neighbors(p)){
      if(!canEnter(q)) continue;
      int v=F[q];
      if(v<bv){bv=v;best=q;ties=1;}
      else if(v==bv&&best>=0){ties++; if(rnd()%ties==0) best=q;}
    }
    return best;
  };
  for(int i:order){
    if(o.elapsed_us()>6000) break;
    auto&u=o.units[i];
    int r=urange(u.kind,o.mask);
    bool inR=false; int bestE=-1; double bsc=-1e9; int bdmg=0;
    if(u.kind!=Medic){
      int pw=combatPower(u.kind,o.mask);
      for(int ei:en){auto&e=o.units[ei]; int d=distance(u.pos,e.pos); if(d<=r&&(u.kind!=Trebuchet||d>=4)){
        inR=true;
        int dmg=counterDamage(u.kind,e.kind,pw);
        if(e.kind==Shield&&(u.kind==Archer||u.kind==Rider||u.kind==Ballista)) dmg/=2;
        int rem=e.hp-pend[ei];
        double sc=rem<=0?-100.0:(double)std::min(dmg,rem)/std::max(1,rem)+(dmg>=rem?2.0:0.0)+prices[e.kind]/200.0;
        if(sc>bsc){bsc=sc;bestE=ei;bdmg=dmg;}
      }}
      int bestB=-1,bbs=-1;
      if(!inR){
        for(auto*b:enB){int d=distance(u.pos,b->pos)-radius(b->kind); if(d<=r&&(u.kind!=Trebuchet||d>=4)){
          int pr=1; if(b->kind==Base) pr=5; else if(b->kind==Tower||b->kind==Castle||b->kind==Cannon) pr=4; else if(b->kind==Barracks||b->kind==Academy||b->kind==Workshop) pr=3; else if(b->kind==Collector) pr=2; else if(b->kind==Wall&&u.stationary>=2) pr=3;
          if(mode==3&&pr<3&&distance(u.pos,target)>6) continue;
          if(pr>bbs){bbs=pr;bestB=b->id;}
        }}
        if(bestB>=0) inR=true;
      }
      if(!inR) for(int eb:enemyBases){int d=distance(u.pos,eb)-1; if(d<=r&&(u.kind!=Trebuchet||d>=4)){inR=true;break;}}
      if(bestE<0&&bestB>=0&&inR&&!(mode==4&&distance(u.pos,HOME)>6)) c.attack(u.id,bestB);
    }
    if(inR&&!(mode==4&&distance(u.pos,HOME)>6)){
      if(bestE>=0){ c.attack(u.id,o.units[bestE].id); if(u.ready<=0) pend[bestE]+=bdmg; }
      claimed[u.pos]=1; continue;
    }
    const int* F=fObj; int arr=arrive;
    if(needT&&fObj[u.pos]>=INF&&fObjT[u.pos]<INF) F=fObjT;
    if(isDef[i]&&fDef[u.pos]<INF){F=fDef;arr=0;}
    else if(mode!=4&&u.kind==Knight&&fEnR[u.pos]<=7&&(mode!=0||fEnR[u.pos]<=5)){F=fEnR;arr=0;}
    else if(mode!=4&&u.kind!=Medic&&fEn[u.pos]<=6&&(mode!=0||fEn[u.pos]<=4)){F=fEn;arr=0;}
    if(F[u.pos]>=INF||F[u.pos]<=arr){claimed[u.pos]=1; continue;}
    if(cohesive&&F==fObj&&medianD<INF&&F[u.pos]<medianD-3&&F[u.pos]>arr+2){claimed[u.pos]=1; continue;}
    if(cohesive&&F==fObj&&minMelee<INF&&(u.kind==Archer||u.kind==Gunner||u.kind==Ballista)&&F[u.pos]<=minMelee+1&&F[u.pos]>arr+1){claimed[u.pos]=1; continue;}
    int p1=bestStep(u.pos,F);
    if(p1<0){
      // sidestep when stuck
      if(u.stationary>=3){
        std::vector<int> cand; for(int q:neighbors(u.pos)) if(canEnter(q)&&F[q]<=F[u.pos]+1) cand.push_back(q);
        if(!cand.empty()) p1=cand[rnd()%cand.size()];
      }
      if(p1<0){claimed[u.pos]=1; continue;}
    }
    claimed[p1]=1;
    int p2=-1;
    if(fast(u.kind)&&!stopTile(o.tiles[p1])&&F[p1]>arr){
      bool riderStop=false;
      if(u.kind==Rider){ for(int ei:en){ if(distance(p1,o.units[ei].pos)<=r){riderStop=true;break;} } }
      if(!riderStop){
        int saveOwn=ownAt[u.pos]; (void)saveOwn;
        p2=bestStep(p1,F);
        if(p2==u.pos) p2=-1;
        if(p2>=0) claimed[p2]=1;
      }
    }
    int fin=p2>=0?p2:p1;
    movedOut[u.pos]=1;
    int tgt=-1;
    if(u.kind==Knight||u.kind==Rider){
      int bd=INF;
      for(int ei:en){int d=distance(fin,o.units[ei].pos); if(d<=r&&d<bd){bd=d;tgt=o.units[ei].id;}}
    }
    if(tgt>=0) c.step_attack(u.id,p1,tgt,p2); else c.step(u.id,p1,p2);
  }
}
