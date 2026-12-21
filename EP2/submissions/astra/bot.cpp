#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <vector>
#include <string>
#include <utility>
using namespace arena;
using namespace std;

namespace {
constexpr int N=2500, INF=20000;
int home,turn,me;
bool ffa,imperial;
int occ[N],pass[N],slow[N],no2[N];
short adj[N][6],degree[N];
short openAdj[N][6],openCount[N];
short disc[N][332],discLen[N][11];
bool traversable[N];
int pathVersion=0;
unsigned char hexD[N][N];
vector<int> flat,land,perimeter;
vector<Unit> us,en;
vector<Building> ours,theirs;
int U[22],B[22],done[22],E[22];
int tax[N],breach[N];
struct Field {
    int d[N];
    int updatedOn=-10,version=-1,oldGoal=-1,oldSecond=-1;
    void init(int goal,int second=-1,int r=0,int slot=-1){
        // Alternate fixed routes. Terrain changes and interceptions always refresh.
        if(slot>=0&&updatedOn==turn-1&&version==pathVersion&&
           oldGoal==goal&&oldSecond==second&&((turn+slot)&1))return;
        updatedOn=turn;version=pathVersion;oldGoal=goal;oldSecond=second;
        // At most one pending entry per cell in the circular queue.
        int q[4096],n=0;
        bool queued[N]={};
        fill(d,d+N,INF);
        for(int center:{goal,second})if(center>=0){
            for(int j=0;j<discLen[center][r];j++){
                int p=disc[center][j];
                if(traversable[p]&&!queued[p])d[p]=0,q[n++]=p,queued[p]=true;
            }
        }
        for(int i=0;i<n;i++){
            int p=q[i&4095],cost=d[p]+tax[p];queued[p]=false;
            for(int j=0;j<openCount[p];j++){
                int t=openAdj[p][j];
                if(d[t]<=cost)continue;
                d[t]=cost;
                if(!queued[t])q[(n++)&4095]=t,queued[t]=true;
            }
        }
    }
} route[12];
int siteDist(const Site &s,int p){return min(distance(p,s.pos),s.second>=0?distance(p,s.second):INF);}
int badUntil[N],jam[N],shown[N],lastKnown[N],failedOre[N],lastOre=-1;
struct March {int at=0,src=0,first=-1,last=-1;};
March sent[32768];
vector<Building> fog;
Building known[N];
int lastbuild=-1,buildIndex=-1;
void observe(const Obs&o){
    me=o.me;home=o.bases[me];turn=o.round;ffa=o.bases.size()>2;
    if(turn==1){
        imperial=o.age>=2;
        for(int p=0;p<N;p++){
            if(distance(p,home)==2&&walkableTerrain(o.tiles[p]))perimeter.push_back(p);
            auto ok=[&](int v){return o.tiles[v]=='.'||o.tiles[v]=='^';};
            if(!ok(p))continue;
            bool big=neighbors(p).size()==6;
            for(int t:neighbors(p))if(!ok(t))big=false;
            for(auto&s:o.sites)if(siteDist(s,p)<=2)big=false;
            flat.push_back(p);if(big)land.push_back(p);
        }
    }
    for(int i:o.failed)if(i==buildIndex&&lastbuild>=0){
        badUntil[lastbuild]=turn+55;
        if(lastOre>=0&&++failedOre[lastOre]>=2)failedOre[lastOre]=2;
        for(int q:neighbors(lastbuild))badUntil[q]=max(badUntil[q],turn+9);
        // On the frontier the build exclusion zone can extend beyond sight.
        if(lastOre<0&&turn>180&&distance(home,lastbuild)>9){
            for(auto&issue:o.issues)if(issue.index==i&&issue.reason==Problem::BadSite){
                for(int j=0;j<discLen[lastbuild][2];j++){
                    int q=disc[lastbuild][j];
                    badUntil[q]=max(badUntil[q],turn+25);
                }
            }
        }
    }
    for(int p:o.visible)if(valid(p))shown[p]=turn;
    for(auto&b:o.buildings)if(b.team!=me)known[b.pos]=b,lastKnown[b.pos]=turn;
    lastbuild=buildIndex=lastOre=-1;fog.clear();
    us.clear();en.clear();ours.clear();theirs.clear();
    fill(U,U+22,0);fill(B,B+22,0);fill(done,done+22,0);fill(E,E+22,0);
    for(int p=0;p<N;p++){
        char t=o.tiles[p];pass[p]=walkableTerrain(t);slow[p]=t=='T'||t=='~';occ[p]=no2[p]=0;jam[p]=max(0,jam[p]-1);
    }
    auto block=[&](int p,int r){pass[p]=false;if(r)for(int t:neighbors(p))pass[t]=false;};
    for(int i=0;i<(int)o.bases.size();i++)if(o.alive[i])block(o.bases[i],1);
    for(auto&b:o.buildings){
        if(b.team==me){
            ours.push_back(b);B[b.kind]++;if(!b.left)done[b.kind]++;
        }else theirs.push_back(b);
        if(b.team==me&&b.kind==Wall&&!b.left)slow[b.pos]=true;
        else block(b.pos,radius(b.kind));
    }
    for(int p=0;p<N;p++)if(lastKnown[p]&&lastKnown[p]<turn){
        auto&b=known[p];
        if(shown[p]==turn||turn-lastKnown[p]>110||!o.alive[b.team])lastKnown[p]=0;
        else{
            if(turn-lastKnown[p]<45)block(p,radius(b.kind));
            fog.push_back(b);
        }
    }
    for(auto&u:o.units){
        if(u.team==me){
            auto&z=sent[u.id&32767];
            if(z.at==turn-1&&z.first>=0){
                int stuck=(u.pos==z.src?z.first:(u.pos==z.first?z.last:-1));
                if(stuck>=0)jam[stuck]=min(39,jam[stuck]+12);
            }
        }
        if(u.team==me)us.push_back(u),U[u.kind]++,occ[u.pos]=1;
        else en.push_back(u),E[u.kind]++,occ[u.pos]=2;
    }
}
int centerD[N],nearSite[N],theirD[N],ourD[N],nears[N];
bool buildable[N];
int waitMine[N],nearFort[N];
struct Expand {
    int pos,cost,dist,value;
};
vector<Expand> prospects;
int owned,security,danger,workers,current,allinc,basehp;
int frontGap[N],futureGap[N],enemyGap[N];
int updated[N],revision;
int baseEnemy=0;
int focusTeam=-1;
int forts[4],walls[4],entrenched[4],siegeNeed=0;
bool heavyFort(int team){return team>=0&&entrenched[team]>=turn;}
int oppHome(const Obs&o,int p){
    int v=INF;
    for(int i=0;i<(int)o.bases.size();i++)if(i!=me&&o.alive[i])v=min(v,distance(p,o.bases[i]));
    return v;
}
void basic(const Obs&o){
    for(int p=0;p<N;p++){
        centerD[p]=distance(p,1275);
        theirD[p]=oppHome(o,p);
        ourD[p]=distance(home,p);
        nearSite[p]=INF;
        for(int i=0;i<(int)o.sites.size();i++)if(siteDist(o.sites[i],p)<nearSite[p])
            nearSite[p]=siteDist(o.sites[i],p);
        buildable[p]=(o.tiles[p]=='.'||o.tiles[p]=='^')&&nearSite[p]>1;
        int v=0;
        for(int t:neighbors(p))if(walkableTerrain(o.tiles[t]))v++;
        nears[p]=v;
    }
}
// A foundation reserves space and a future expansion, but cannot extend yet.
void gap(int p){
    if(updated[p]==revision)return;
    updated[p]=revision;
    int a=INF,f=INF,e=INF,h=INF;
    for(auto &b:ours){
        int d=hexD[p][b.pos]-radius(b.kind);
        if(extends(b.kind)){
            if(!b.left)a=min(a,d);
            f=min(f,d);
        }
        if(b.kind==Castle||b.kind==Tower||b.kind==Cannon)h=min(h,d);
    }
    for(auto &b:theirs)e=min(e,distance(p,b.pos)-radius(b.kind)+(b.kind==Wall?6:0));
    for(auto &b:fog)if(turn-lastKnown[b.pos]<50)e=min(e,distance(p,b.pos)-radius(b.kind)+(b.kind==Wall?6:0));
    frontGap[p]=a;futureGap[p]=f;enemyGap[p]=e;nearFort[p]=h;
}
int military(int k){
    if(k==Knight)return 5;
    if(k==Ballista||k==Trebuchet||k==Gunner)return 3;
    return (k==Scout||k==Medic)?1:2;
}
int aliveMask=-1;
void evaluate(const Obs&o){
    int mask=0;
    for(int t=0;t<(int)o.alive.size();t++)if(o.alive[t])mask|=1<<t;
    if(aliveMask!=mask){basic(o);aliveMask=mask;}
    for(auto&m:o.ores)if(failedOre[m.pos]>=2)waitMine[m.pos]=turn+80,failedOre[m.pos]=0;
    ++revision;
    owned=security=danger=workers=allinc=baseEnemy=current=0;
    for(auto&s:o.sites)if(s.owner==me)owned++;
    for(auto&b:ours){
        if(b.kind==Collector){
            for(auto&m:o.ores)if(m.pos==b.ore&&m.left!=0)workers++,allinc+=2+(o.tiles[b.ore]=='*');
        }
        if(b.kind==Base)basehp=b.hp;
    }
    for(auto&u:us){
        int s=military(u.kind);
        if(ourD[u.pos]<14)security+=s;
        current+=s;
    }
    for(auto&u:en){
        int v=military(u.kind),d=ourD[u.pos];
        if(d<=12)danger+=v;
        if(d<7)baseEnemy+=v;
    }
    prospects.clear();
    for(auto&m:o.ores)if(m.left!=0&&m.owner<0&&waitMine[m.pos]<turn){
        int p=m.pos;gap(p);
        if(theirD[p]<10||theirD[p]+11<ourD[p]||enemyGap[p]<9)continue;
        int d=futureGap[p];
        int v=(o.tiles[p]=='*'?155:104)+max(0,16-abs(theirD[p]-ourD[p]))*3;
        if(ffa&&ourD[p]>theirD[p]+3)v-=30;
        if(ourD[p]>theirD[p]+5)v-=35;
        if(d>6&&d<20)prospects.push_back({p,(d-2)/5,d,v});
    }
}
struct Opponent {
    int mass=0,cav=0,pikes=0,bows=0,siege=0,gun=0,force=0,sapalarm=0;
    int exposed=0,nearby=0,power=0,far=0,firing=0,heavy=0;
    int recentK=0,recentS=0,recentAll=0,lastRaid=0,lastAttack=0;
    bool cavalry=false,phalanx=false;
    void inspect(const Obs&o){
        mass=cav=pikes=bows=siege=gun=force=sapalarm=exposed=nearby=power=far=firing=heavy=0;
        int army[4]={};
        int knights[4]={},spears[4]={};
        for(auto&u:en){
            int p=u.pos,d=ourD[p],k=u.kind,v=military(k);
            army[u.team]+=v;
            knights[u.team]+=(k==Knight);
            spears[u.team]+=(k==Spear);
            if(k==Knight)cav++;
            if(k==Spear)pikes++;
            if(k==Sapper&&d<=14)sapalarm++;
            if(k==Gunner)gun++;
            if(k==Ballista||k==Trebuchet)siege++;
            if(k==Archer||k==Rider)bows++;
            if(d<=17)nearby+=v;
            if(d<=9||((k==Ballista||k==Trebuchet)&&d<=12))power+=v;
            if(d<=15&&k==Knight)heavy++;
            if(d<=16&&k==Spear)far++;
            mass+=v;
        }
        int kk=0,ss=0;
        for(int i=0;i<(int)o.bases.size();i++)force=max(force,army[i]),kk=max(kk,knights[i]),ss=max(ss,spears[i]);
        if(!ffa)nearby=max(nearby,mass/2);
        for(auto&b:theirs)if(b.kind==Castle||b.kind==Cannon||b.kind==Tower){
            firing+=b.kind==Tower?1:2;
            if(nearSite[b.pos]<=7||ourD[b.pos]<=20)exposed++;
        }
        if(turn%9==0)recentK=max(0,recentK-1),recentS=max(0,recentS-1);
        recentK=max(recentK,max(heavy,kk));recentS=max(recentS,max(ss,far));
        recentAll=max(force,max(nearby,recentAll-2));
        if(power>=4||sapalarm||baseEnemy>=2)lastRaid=turn;
        if(danger>=9||power>=5||sapalarm)lastAttack=turn;
        cavalry=recentK>=3&&recentK*5>=recentAll/3;
        phalanx=recentS>=5&&recentS*3>=recentAll;
    }
} opp;
int birth[12];
void economic(const Obs&o,Commands&c){
    evaluate(o);
    opp.inspect(o);
    fill(forts,forts+4,0);fill(walls,walls+4,0);
    auto assess=[&](const Building& b){
        int k=b.kind,t=b.team;
        if(!o.alive[t]||hexD[b.pos][o.bases[t]]>11)return;
        if(k==Cannon||k==Castle)forts[t]+=2;
        if(k==Tower)forts[t]++;
        if(k==Wall)walls[t]++;
    };
    for(auto&b:theirs)assess(b);
    for(auto&b:fog)if(turn-lastKnown[b.pos]<35)assess(b);
    siegeNeed=0;
    for(int t=0;t<(int)o.bases.size();t++)if(t!=me&&o.alive[t]){
        if(forts[t]>=4||walls[t]>=5||(forts[t]>=2&&walls[t]>=3))entrenched[t]=turn+28;
        if(heavyFort(t)&&(t==focusTeam||!ffa||focusTeam<0))
            siegeNeed=max(siegeNeed,(forts[t]>=7||walls[t]>=10)?2:1);
    }
    int money=o.money, pop=o.pop;
    bool made=false;
    auto build=[&](int k,int p,int ore=-1){
        if(p<0||money<prices[k]||made)return false;
        lastbuild=p;lastOre=ore;buildIndex=c.orders.size();c.build(k,p,ore);money-=prices[k];
        pass[p]=false;if(radius(k))for(int t:neighbors(p))pass[t]=false;
        made=true;return true;
    };
    bool dangerClose=opp.power>=8||opp.sapalarm||opp.heavy>=3;
    bool crisis=(danger>security+3&&danger>7)||baseEnemy>security||(opp.sapalarm&&opp.power*2>=security);
    bool pressure=crisis||(dangerClose&&opp.power+3>=security)||(opp.nearby>current+7&&opp.nearby>=15);
    bool needUnits=pressure||(opp.cavalry&&opp.recentAll*4>current*3&&current<68);
    bool emergency=opp.power>=max(7,security/2)||opp.sapalarm>0;
    int best=-100000,bp=-1,bo=-1;
    bool needMine=false;
    bool bankAge=o.age==1&&!o.upgrade&&(workers>=(ffa?6:8)||turn>=(ffa?43:55)||danger>7||opp.heavy);
    bool pump=o.age==2&&turn>40&&birth[Knight]<2;
    int reserve=85*min(2,max(1,(int)done[Barracks]));
    bool transition=ffa&&o.age==1&&o.upgrade>0&&o.upgrade<=12;
    int forecast=money+max(6,o.income)*max(0,o.upgrade-1);
    bool preserve=transition&&forecast<reserve+70&&current<14;
    if(ffa&&pump&&U[Knight]==0&&opp.nearby>5&&money<220)preserve=true;
    bool alarmTower=turn>19&&turn<125&&B[Tower]==0&&!done[Castle]&&
            (opp.power>=4||opp.sapalarm||danger>=7||(ffa&&turn>=32&&turn<92));
    if(alarmTower&&o.age==1&&!o.upgrade&&money>=220&&danger<7&&turn<55)alarmTower=false;
    if(!preserve&&!alarmTower&&!bankAge&&(o.age!=1||o.upgrade==0||o.upgrade>4||money>=155)&&(!pump||money>=155)&&turn<940&&(!crisis||turn<25))for(auto&m:o.ores)if(m.left!=0&&m.owner<0&&waitMine[m.pos]<turn){
        gap(m.pos);
        if(frontGap[m.pos]>6||enemyGap[m.pos]<9||theirD[m.pos]<10)continue;
        for(int p:neighbors(m.pos)){
            if(badUntil[p]>turn||!buildable[p]||!pass[p]||occ[p])continue;
            if(money<70){needMine=true;continue;}
            if(!o.can_build(Collector,p,m.pos))continue;
            gap(p);
            int v=500*(o.tiles[m.pos]=='*')+5*ourD[p]-nearSite[p]*2-centerD[p]*2+5*futureGap[p];
            if(ourD[p]>theirD[p]+3)v-=90;
            if(ourD[p]>12)for(auto&e:en)if(distance(p,e.pos)<5)v-=60;
            for(auto&g:prospects)if(distance(g.pos,p)<=6)v+=23;
            if(v>best)best=v,bp=p,bo=m.pos;
        }
    }
    if(bp>=0)build(Collector,bp,bo);
    if(turn==1&&made)for(auto&m:o.ores)if(m.pos!=bo&&money>=70&&m.left!=0&&m.owner<0){
        int top=-100000,pick=-1;
        for(int p:neighbors(m.pos))if(pass[p]&&o.can_build(Collector,p,m.pos)){
            int v=ourD[p]*4-3*centerD[p]-nearSite[p]*2;
            for(auto&g:prospects)if(distance(p,g.pos)<=6)v+=17;
            if(v>top)top=v,pick=p;
        }
        if(pick>=0)made=false,build(Collector,pick,m.pos);
    }
    auto place=[&](int k){
        if(made||money<prices[k])return false;
        int top=-100000,pick=-1,r=radius(k),checks=0;
        for(int p:r?land:flat){
            if(turn>1&&((++checks&255)==0)&&o.elapsed_us()>2550)break;
            if(badUntil[p]>turn||!pass[p]||occ[p]||!buildable[p])continue;
            gap(p);
            if(frontGap[p]>5+r||enemyGap[p]<=9+r||theirD[p]<=10+r)continue;
            int d=ourD[p],s=nearSite[p],v=0,ext=0;
            if(k==Beacon||k==Barracks||k==Castle)for(auto &g:prospects){
                int dist=distance(g.pos,p)-r;
                if(dist>=g.dist||dist>11)continue;
                int gain=dist<=6?g.value-(dist*2):max(0,(g.value-35)/2-5*(dist-7));
                if(g.cost>=2&&dist>6&&g.dist-dist<4)gain/=2;
                if(gain>0)ext+=gain;
            }
            if(k==Beacon){
                if(ext<40||futureGap[p]<3)continue;
                v=ext*2-2*s-2*centerD[p]+futureGap[p]*4+(o.tiles[p]=='^'?16:0);
            }else if(k==Tower||k==Cannon){
                int range=k==Cannon?7:5;
                int pref=3;
                if(d>8&&k==Tower)continue;
                if(d>8&&k==Cannon&&B[Cannon]==0)continue;
                v=-(abs(d-pref)*18)-centerD[p]*4-3*theirD[p]+(o.tiles[p]=='^'?48:0);
                v+=min(6,nearFort[p])*7;
                if(k==Tower&&ffa){
                    int blind=0;
                    for(int x:perimeter)if(pass[x]&&hexD[p][x]>5)blind++;
                    v-=blind*19;
                }
                if(k==Cannon&&B[Cannon]>=1){
                    v=-(abs(d-5)*9)-nearSite[p]*6-3*theirD[p]+(o.tiles[p]=='^'?37:0);
                    v+=min(8,nearFort[p])*11;
                    if(nearSite[p]<=7)v+=83;
                }
                for(auto&e:en)if(ourD[e.pos]<=15){
                    int delta=distance(p,e.pos);
                    v+=max(-6,min(4,ourD[e.pos]-delta))*4;
                    if(delta<=range)v+=18;
                    if(delta<=2)v-=60;
                }
                for(auto &b:ours)if(b.kind==Collector&&distance(b.pos,p)<=range-1)v+=9;
            }else if(k==Academy)v=-d*8+4*theirD[p]-centerD[p];
            else if(k==Castle){
                v=6*min(nearFort[p],12)-10*s-4*centerD[p]+(o.tiles[p]=='^'?40:0)+ext/3;
                for(auto&site:o.sites){
                    int dist=siteDist(site,p);
                    v+=max(0,8-dist)*12;
                    if(dist<=6)v+=50;
                }
                if(crisis||(!B[Castle]&&danger>security))v-=22*abs(d-6);
                if(nearFort[p]<=4)v-=55;
                if(!B[Castle]&&d>12)v-=6*(d-12);
                if(!B[Castle]&&d<=8)v+=32;
            }else v=-s*5-3*centerD[p]+2*d+ext+3*frontGap[p];
            if(k==Barracks&&ffa&&B[Barracks]&&!B[Castle]&&opp.nearby>4)
                v-=max(0,d-6)*26;
            if(k!=Academy&&k!=Tower&&k!=Cannon)for(auto&e:en){
                int d0=distance(e.pos,p);
                if(d0<6)v-=(6-d0)*military(e.kind)*(k==Castle?2:4);
            }
            if(turn>180&&d>10&&shown[p]!=turn)v-=40;
            if(v<=top||!o.can_build(k,p))continue;
            top=v;pick=p;
        }
        return build(k,pick);
    };
    if(!B[Barracks]&&!B[Castle]){
        if(money<65)return;
        place(Barracks);
    }
    auto train=[&](int type){
        if(pop+weight(type)>o.cap||money<prices[type])return false;
        Building *pick=nullptr;
        int best=-10000;
        for(auto&b:ours)if((b.kind==Castle||b.kind==Barracks)&&!b.left&&!b.queue){
            int p=b.pos;
            int score=(b.kind==Castle?68:0)-nearSite[p]*2-centerD[p]+ourD[p];
            if(emergency||crisis||(ffa&&pump&&opp.nearby>=5))score= -ourD[p]*7+(b.kind==Castle?38:0);
            if(type==Trebuchet||type==Ballista||type==Medic){
                for(auto&u:en)if(distance(u.pos,p)<=5)score-=20;
            }
            if(score>best)best=score,pick=&b;
        }
        if(pick){
            c.train(pick->id,type);pick->queue++;money-=prices[type];pop+=weight(type);
            U[type]++;birth[type]++;
            return true;
        }
        return false;
    };
    if(alarmTower)place(Tower);
    int first=birth[Spear]+birth[Archer]+birth[Scout];
    if(o.age==1){
        bool waitKnight=transition&&o.upgrade<=5&&!emergency&&(forecast<reserve+35||current>4);
        bool replaceLoss=transition&&current<=4&&opp.nearby>=4&&o.upgrade>=6&&forecast>=reserve+25;
        if(!waitKnight&&(first<(ffa?3:4)||pressure||danger>=security+3||o.upgrade>10||replaceLoss))
            train((!opp.heavy&&first%2==1)||opp.sapalarm?Archer:Spear);
        if(pressure&&money>=25&&B[Barracks]>1&&!waitKnight&&(!preserve||emergency))train(opp.phalanx?Archer:Spear);
        if(!alarmTower&&!bankAge&&(!o.upgrade||o.upgrade>=13)&&!made&&B[Beacon]<2&&!prospects.empty()&&workers>=2&&turn>12)place(Beacon);
        if((!preserve||o.upgrade>=8)&&o.upgrade>0&&o.upgrade<17&&B[Barracks]<2&&money>=65&&workers>=5)place(Barracks);
        if(!o.upgrade&&money>=280)c.upgrade();
        return;
    }
    if(!pump&&!pressure&&turn<640&&B[Beacon]<6&&workers<12&&!prospects.empty()&&turn%3==0)place(Beacon);
    if(crisis){
        if(!U[Knight]||money>=85)train(Knight);
        if(money>=25&&money<85&&(!pump||opp.power>=7||opp.heavy))train(Spear);
    }
    if(!B[Castle]&&(!crisis||U[Knight]>=2)){
        if(U[Knight]<3)train(Knight);
        if(U[Knight]<3&&B[Barracks]>=2)train(Knight);
        if(U[Knight]>=3&&money<260&&!crisis)return;
        place(Castle);
    }
    bool mature=!imperial||turn>85||(turn>=52&&U[Knight]>=4&&workers>=6);
    if(o.age==2&&done[Castle]&&!o.upgrade&&current>=26&&!crisis&&mature&&
        (!needUnits||current>=opp.recentAll*6/5+12||money>=620||turn>=290)){
        if(money<520)return;
        money-=520;c.upgrade();
    }
    if(o.age==3){
        if(!B[Academy]&&(!crisis||money>=340)){
            if(money<180)return;
            place(Academy);
        }
        if(done[Academy]&&o.research<0)for(int t:{Mining,Veterans,Powder})if(!(o.mask&(1<<t))){
            if(t==Mining&&(turn>470||workers<3||(!(o.mask&2)&&(opp.cavalry||pressure||current>92))))continue;
            if(money<tech_price(t)){if(!crisis&&(!pressure||t==Veterans))return;break;}
            c.research(t);money-=tech_price(t);break;
        }
    }
    if(imperial&&turn<32&&workers<7&&U[Knight]>=3&&money<165&&!pressure)return;
    int futureCap=min(o.age==2?75:110,12+B[Barracks]*10+B[Castle]*15);
    bool needProduction=(B[Castle]+B[Barracks]*2<5&&o.income>33&&turn>110)||
        (opp.cavalry&&B[Castle]*2+B[Barracks]<5&&o.income>24);
    if((pop+7>=futureCap&&futureCap<(o.age==2?75:110))||
       (needProduction&&money>=235&&pop+8<o.cap)){
        if(money>=310&&B[Castle]<5)place(Castle);
        else place(Barracks);
    }
    if(money>460&&B[Castle]<4&&turn<780)place(Castle);
    if(o.mask&4){
        int want=1+(ffa?1:0)+(opp.cavalry||current>=130)+(owned>1)+(money>980?3:0);
        if(B[Cannon]<want&&money>=(B[Cannon]?440:350)&&(!made&&current>=46))place(Cannon);
    }
    if(!made&&B[Wall]<18&&o.age>=2&&
        ((opp.cavalry&&turn>160&&money>=170&&current>=50&&danger>=7)||
        (money>=730&&current>=130)||(money>=145&&turn>540&&current>=110&&opp.heavy>=3))){
        int best=-9999,wp=-1;
        for(int p:flat)if(ourD[p]==3&&badUntil[p]<turn&&o.can_build(Wall,p)){
            int v=0;
            for(auto&e:en)if(ourD[e.pos]<=16)v-=distance(p,e.pos)*4;
            for(int q:neighbors(p))if(!pass[q]||slow[q])v+=9;
            v-=centerD[p]*3;
            if(v>best)wp=p,best=v;
        }
        if(wp>=0)build(Wall,wp);
    }
    int ready=0;
    int mix[11]={};
    for(auto&b:ours)if(!b.left&&(b.kind==Castle||b.kind==Barracks)){
        if(b.queue>0){
            if(b.training>=0&&b.training<=Trebuchet)mix[b.training]++;
        }else ready++;
    }
    for(int i=0;i<ready;i++){
        int cav=U[Knight]+mix[Knight],type=Knight;
        int spear=U[Spear]+mix[Spear],cross=U[Rider]+mix[Rider]+U[Gunner]+mix[Gunner]+U[Archer]+mix[Archer];
        int trebu=U[Trebuchet]+mix[Trebuchet],bolt=U[Ballista]+mix[Ballista];
        bool firearms=(o.mask&4);
        bool direct=opp.sapalarm||opp.power>=5;
        if(direct&&opp.heavy&&spear<min(8,opp.heavy+2)&&cav>=2)type=Spear;
        else if(opp.cavalry&&spear<min(opp.recentK*2,cav*3/4)&&cav>=4&&pop<87)type=Spear;
        else if((opp.phalanx||opp.sapalarm)&&cav>=3&&cross<max(2,cav/3))
            type=firearms?Gunner:(opp.power>5?Archer:Rider);
        else if(cav>=7&&(U[Medic]+mix[Medic])*9<cav)type=Medic;
        else if(o.age==3&&!emergency&&cav>=10&&trebu<min(7,(cav+6)/16+
                ((!pressure&&current>=65)?siegeNeed:0)))type=Trebuchet;
        else if(o.age==2&&!pressure&&cav>=7&&bolt<1+(siegeNeed>0&&cav>=12)&&
                (opp.exposed||opp.firing>=4||siegeNeed))type=Ballista;
        else if(o.age==3&&cav>=16&&firearms&&cross<cav/4)type=Gunner;
        else if(cav>=15&&opp.mass>=42&&bolt<cav/13+1)type=Ballista;
        if(!train(type)){
            if(type==Trebuchet&&pop+1==o.cap)train(Knight);
            if(emergency&&money>=25&&money<85)train(Spear);
            break;
        }
    }
}
constexpr int MAXU=168, MAXE=N, RAD=10;
unsigned char obstruction[N][N];
int friendAt[N],foeAt[N],fortAt[N],allied[N],hostile[N],risk[N],turret[N],charge[N];
int crowded[N],cover[N],oppDist[N],aid[N],fire[N];
int attacks[MAXE],claimed[MAXE];
int terrainH[N],rock[N],thick[N],canBash[N];
int artillery[N],adjWall[N],shielding[N];
int assigned[MAXU];
int anchors[3],homeThreat=0,finishTarget=-1;
struct History {
    int pos=-1,old=-1,seen=-10,hp=0,goal=-1,still=0;
} hist[32768];
History&memo(int id){return hist[id&32767];}
int powerAt(int k,int mask){return k==Base?22:combatPower(k,mask);}
int reach(int k,int mask){
    return k==Base?4:arena::ranges[k]+((mask&4)&&(k==Gunner||k==Archer||k==Rider||k==Castle||k==Tower));
}
void setuparea(const Obs&o){
    for(int p=0;p<N;p++){
        terrainH[p]=o.tiles[p]=='^';rock[p]=o.tiles[p]=='#';thick[p]=o.tiles[p]=='T';
        for(int q:neighbors(p))if(walkableTerrain(o.tiles[q]))adj[p][degree[p]++]=q;
        int temp[11]={};
        for(int q=0;q<N;q++){
            int d=distance(p,q);hexD[p][q]=d;
            if(d<=RAD)temp[d]++;
        }
        int num=0;
        for(int d=0;d<=RAD;d++)num+=temp[d],discLen[p][d]=num,temp[d]=num;
        for(int q=0;q<N;q++)if(hexD[p][q]<=RAD)disc[p][--temp[hexD[p][q]]]=q;
    }
}
int roundPart(int x,int d){return x>=0?(x+d/2)/d:-((-x+d/2)/d);}
// Lazily cache terrain along the cube-coordinate line of fire.
int lineType(int p,int q){
    if(obstruction[p][q])return obstruction[p][q];
    int d=hexD[p][q],a=axial(p),b=p/50,u=axial(q),v=q/50;
    int result=1;
    for(int i=1;i<d;i++){
        int x=a*(d-i)+u*i,z=b*(d-i)+v*i,y=-x-z;
        int rx=roundPart(x,d),rz=roundPart(z,d),ry=roundPart(y,d);
        int dx=abs(rx*d-x),dz=abs(rz*d-z),dy=abs(ry*d-y);
        if(dx>dy&&dx>dz)rx=-ry-rz;
        else if(dz>dy)rz=-rx-ry;
        int t=rz*50+rx+rz/2;
        if(!valid(t)||rock[t]){result=3;break;}
        if(thick[t]||(terrainH[t]&&!terrainH[p]&&!terrainH[q]))result=2;
    }
    obstruction[p][q]=result;
    return result;
}
bool clearShot(int p,int q,int k){
    if(k==Trebuchet||hexD[p][q]<=1)return true;
    int v=lineType(p,q);
    return v==1||(v==2&&(terrainH[p]||k>=Base));
}
int foeMask=0;
int str(int k,int hp){
    static const int values[11]={20,15,20,6,14,14,58,27,29,40,34};
    return values[k]*(55+min(70,hp*55/health[k]))/100;
}
void mapCombat(const Obs&o){
    for(int p=0;p<N;p++){
        friendAt[p]=foeAt[p]=fortAt[p]=canBash[p]=0;
        allied[p]=hostile[p]=risk[p]=turret[p]=charge[p]=0;
        artillery[p]=adjWall[p]=shielding[p]=0;
        crowded[p]=cover[p]=aid[p]=fire[p]=0;
        oppDist[p]=20;
        // Reservations before and after the second movement phase.
        no2[p]=occ[p];
    }
    fill(attacks,attacks+MAXE,0);fill(claimed,claimed+MAXE,0);
    int i=0;
    for(auto&u:us){
        friendAt[u.pos]=++i;
        int p=u.pos,s=str(u.kind,u.hp);
        if(u.kind==Trebuchet||u.kind==Ballista){
            int r=arena::ranges[u.kind];
            for(int j=0;j<discLen[p][r];j++)artillery[disc[p][j]]++;
        }
        for(int l=0;l<discLen[p][6];l++){
            int q=disc[p][l],d=hexD[p][q];
            allied[q]+=s*(7-d)/6;
            if(d<=2)crowded[q]+=3-d;
            if(u.kind==Medic&&d<=3)aid[q]+=4-d;
        }
    }
    for(auto&u:en){
        if(u.hp>health[u.kind])foeMask|=2;
        if(u.kind==Gunner)foeMask|=4;
    }
    if(turn>290)foeMask|=4;
    i=0;
    for(auto&u:en){
        int p=u.pos,k=u.kind,s=str(k,u.hp),r=reach(k,foeMask),pw=powerAt(k,foeMask);
        foeAt[p]=++i;
        for(int l=0;l<discLen[p][max(7,r)];l++){
            int q=disc[p][l],d=hexD[p][q];
            if(d<=6)hostile[q]+=s*(7-d)/6;
            oppDist[q]=min(oppDist[q],d);
            if(d<=r&&(k!=Trebuchet||d>=4)){
                int z=(terrainH[p]&&!terrainH[q]?pw*5/4:pw);
                if(d>1&&!clearShot(p,q,k))z/=4;
                if(!u.ready)fire[q]+=z;
                risk[q]+=u.ready?z/2:z;
            }else if((k==Knight&&d<=3)||(k==Rider&&d<=r+1)){
                charge[q]+=pw; risk[q]+=pw*2/3;
            }else if(k<=Rider&&k!=Ballista&&d==r+1)risk[q]+=pw/3;
        }
    }
    i=0;
    for(auto&b:theirs){
        int p=b.pos,k=b.kind;
        if(k==Cannon)foeMask|=4;
        fortAt[p]=++i;
        if(k==Wall&&!b.left)for(int q:neighbors(p)){
            if(foeAt[q]&&en[foeAt[q]-1].team==b.team)shielding[q]=min(24,shielding[q]+12);
            adjWall[q]=min(24,adjWall[q]+12);
        }
        for(int j=0;j<discLen[p][1+radius(k)];j++)canBash[disc[p][j]]=1;
        if(radius(k))for(int q:neighbors(p))fortAt[q]=i;
        int r=reach(k,foeMask)+radius(k);
        if((k!=Base&&k!=Castle&&k!=Tower&&k!=Cannon)||b.left>2)continue;
        for(int l=0;l<discLen[p][min(10,r+1)];l++){
            int q=disc[p][l],d=hexD[p][q],z=powerAt(k,foeMask)*(k==Castle?2:1);
            if(d>r)z/=5;
            if(!clearShot(p,q,k))z/=4;
            if(b.ready||b.left)z=z*3/5;
            turret[q]+=z;
            risk[q]+=z;
            hostile[q]+=z;
        }
    }
    for(auto&b:fog){
        int k=b.kind,p=b.pos;
        if(turn-lastKnown[p]>38||!(k==Tower||k==Cannon||k==Castle||k==Base))continue;
        int reach0=reach(k,foeMask)+radius(k);
        int v=powerAt(k,foeMask)*(k==Castle?2:1)*2/3;
        for(int i=0;i<discLen[p][reach0];i++){
            int q=disc[p][i];
            turret[q]+=v;hostile[q]+=v;risk[q]+=v;
        }
    }
    for(auto&b:ours)if(!b.left&&(b.kind==Castle||b.kind==Tower||b.kind==Cannon||(b.kind==Base&&o.age>=2))){
        int p=b.pos,k=b.kind,r=reach(k,o.mask)+radius(k);
        for(int l=0;l<discLen[p][r];l++){
            int q=disc[p][l],z=powerAt(k,o.mask)*(k==Castle?2:1);
            cover[q]+=z;allied[q]+=z;
        }
    }
}
void remember(){
    for(auto&u:us){
        auto &h=memo(u.id);
        if(h.pos==u.pos)h.still++;else h.still=0;
        h.seen=turn;h.old=h.pos;h.pos=u.pos;h.hp=u.hp;
    }
    for(auto&u:en){
        auto &h=memo(u.id);h.seen=turn;h.old=h.pos;h.pos=u.pos;h.hp=u.hp;
    }
}
struct Shot {
    int target=-1,index=0,value=-10000,hit=0;
    bool army()const{return index>0;}
};
int checkedAt[N];
Shot cacheShot[N];
int damageUnit(int p,int k,const Unit&u,int mask){
    int a=counterDamage(k,u.kind,powerAt(k,mask));
    if(terrainH[p]&&!terrainH[u.pos])a=a*5/4;
    bool arrow=k==Archer||k==Rider||k==Tower||k==Castle||k==Base;
    if(arrow&&thick[u.pos]&&u.kind!=Ballista&&u.kind!=Trebuchet)a=a*4/5;
    if(arrow&&u.kind==Shield)a/=2;
    if(shielding[u.pos])a=a*(100-shielding[u.pos])/100;
    return max(1,a);
}
int damageFort(int p,int k,const Building&b,int mask){
    int a=powerAt(k,mask);
    if(k==Sapper)a=veteranStat(k,54,mask);
    if(k==Ballista)a=veteranStat(k,84,mask);
    if(k==Trebuchet)a=210;
    if((k==Ballista||k==Trebuchet)&&(mask&4))a=a*6/5;
    if(k==Archer||k==Rider)a/=2;
    if(k==Gunner)a=a*3/4;
    if(terrainH[p]&&!terrainH[b.pos])a=a*5/4;
    if(adjWall[b.pos])a=a*(100-adjWall[b.pos])/100;
    return max(a,1);
}
int siegeValue(int k){
    if(k==Base)return 190;
    if(k==Cannon)return 204;
    if(k==Castle)return 164;
    if(k==Collector)return 145;
    if(k==Tower)return 137;
    if(k==Barracks)return 114;
    if(k==Academy)return 92;
    if(k==Wall)return 25;
    return 62;
}
Shot choose(int k,int p,int mask,bool mobile=false){
    Shot ret;
    int r=reach(k,mask);
    if(k==Medic||!r)return ret;
    auto soldier=[&](int i){
        auto&e=en[i];
        int d=hexD[p][e.pos];
        if(d>r+radius(k)||(k==Trebuchet&&d<4)||!clearShot(p,e.pos,k))return;
        int hit=damageUnit(p,k,e,mask),hp=e.hp-attacks[i];
        static const int value[]={58,28,94,36,126,95,93,158,111,155,183};
        int v=226+value[e.kind]+min(hit,hp)*2+max(0,100-hp)/2;
        if(k==Gunner&&e.kind==Shield)v+=24;
        if(k==Knight&&e.kind==Spear)v+=30;
        if(k==Knight&&(e.kind==Ballista||e.kind==Trebuchet))v+=185;
        if(hp<=hit)v+=138;
        if(k==Ballista||k==Trebuchet||k==Cannon){
            for(int t:neighbors(e.pos))if(foeAt[t])v+=k==Trebuchet?55:33;
        }
        if(e.kind==Knight&&k==Spear)v+=45;
        if(e.kind==Sapper&&ourD[e.pos]<=11)v+=ourD[e.pos]<=5?265:125;
        if(ourD[e.pos]<=3)v+=100;
        if(hp<=0)v=mobile?35:100;
        else if(attacks[i]>0)v+=25;
        if(mobile&&hp>0){
            auto &h=memo(e.id);
            if(h.seen==turn-1&&h.pos!=e.pos&&e.stationary==0)v-=28;
        }
        if(v>ret.value)ret={e.id,i+1,v,hit};
    };
    auto structure=[&](int i){
        auto&b=theirs[i];
        int d=hexD[p][b.pos]-radius(b.kind);
        if(d>r||(k==Trebuchet&&d<4))return;
        if(d>1&&!clearShot(p,b.pos,k))return;
        int hit=damageFort(p,k,b,mask),hp=b.hp-claimed[i];
        int v=siegeValue(b.kind);
        if(k==Trebuchet||k==Ballista||k==Sapper)v+=220;
        if(b.kind==Base){
            if(finishTarget==b.team)v+=315;
            v+=min(260,allied[p]*2/3)+max(0,1600-b.hp)/6;
            if(k==Trebuchet||k==Ballista)v+=350;
        }
        if(hp<=hit)v+=112;
        if(b.kind==Cannon||b.kind==Castle||b.kind==Tower){
            v+=min(150,4000/max(1,hp/4));
            if(k==Trebuchet||k==Ballista)v+=148;
        }
        if(b.kind==Collector&&b.ore>=0&&turn>510)v-=60;
        if(hp<=0)v=7;
        if(v>ret.value)ret={b.id,-1-i,v,hit};
    };
    if(r==1){
        for(int q:neighbors(p)){
            if(foeAt[q])soldier(foeAt[q]-1);
            if(fortAt[q])structure(fortAt[q]-1);
        }
    }else{
        for(int i=0;i<(int)en.size();i++)soldier(i);
        if(k<Base)for(int i=0;i<(int)theirs.size();i++)structure(i);
    }
    return ret;
}
void claim(int k,const Shot&s,bool mobile){
    if(s.target<0)return;
    if(s.index>0){
        int i=s.index-1;
        attacks[i]+=s.hit*(mobile?9:10)/10;
        if(k==Trebuchet||k==Ballista||k==Cannon){
            for(int p:neighbors(en[i].pos))if(foeAt[p])
                attacks[foeAt[p]-1]+=k==Trebuchet?24:k==Ballista?11:16;
        }
    }else if(s.index<0)claimed[-1-s.index]+=s.hit;
}
void towers(const Obs&o,Commands&c){
    for(auto&b:ours)if(!b.ready&&!b.left&&
        ((b.kind==Base&&o.age>=2)||b.kind==Castle||b.kind==Tower||b.kind==Cannon)){
        auto a=choose(b.kind,b.pos,o.mask);
        if(a.target>=0){
            c.attack(b.id,a.target);claim(b.kind,a,false);
        }
    }
}
void traffic(){
    bool changed=pathVersion==0;
    for(int p=0;p<N;p++){
        breach[p]=fortAt[p]>0&&theirs[fortAt[p]-1].kind!=Base;
        bool opened=pass[p]||breach[p];
        if(opened!=traversable[p])changed=true;
        traversable[p]=opened;
        int cost=10+3*slow[p]+(friendAt[p]?4:0)+(foeAt[p]?3:0);
        if(breach[p])cost+=theirs[fortAt[p]-1].kind==Wall?33:67;
        tax[p]=cost+jam[p]+min(16,turret[p]/6)+min(5,risk[p]/18);
    }
    if(changed){
        ++pathVersion;
        for(int p=0;p<N;p++){
            int n=0;
            for(int i=0;i<degree[p];i++){
                int q=adj[p][i];
                if(traversable[q])openAdj[p][n++]=q;
            }
            openCount[p]=n;
        }
    }
}
int nearestPrey(const Unit&u,int goal){
    int p=u.pos,best=-9999,tar=-1;
    for(int i=0;i<(int)en.size();i++){
        auto&e=en[i];int q=e.pos,d=hexD[p][q];if(d>8)continue;
        int v=-44*d+min(40,(route[goal].d[p]-route[goal].d[q]))-e.hp/18;
        if(e.hp<=attacks[i])v-=190;
        if(ourD[q]<=6)v+=70;
        if(e.kind==Ballista||e.kind==Trebuchet)v+=u.kind==Knight?155:83;
        if(e.kind==Gunner)v+=68;
        if(e.kind==Medic)v+=27;
        if(turret[q]&&hostile[q]>allied[p])v-=55;
        if(v>best)best=v,tar=q;
    }
    return tar;
}
void maneuver(const Obs&o,Commands&c,int index,int goal){
    const Unit&u=us[index];
    int p=u.pos,k=u.kind,r=reach(k,o.mask),hp=u.hp,maxhp=veteranStat(k,health[k],o.mask);
    bool cav=k==Knight,ranged=r>=3,doctor=k==Medic,engine=k==Trebuchet||k==Ballista;
    auto&flow=route[goal];
    int dist=flow.d[p],foes=hostile[p],support=allied[p],near=oppDist[p];
    auto &h=memo(u.id);
    bool anchor=goal<3&&anchors[goal]==index;
    bool active=anchor&&o.sites[goal].owner!=me;
    int sap=-1,urgency=0;
    if(opp.sapalarm&&!doctor&&!engine&&(goal>=4||ourD[p]<=10)){
        for(int i=0;i<(int)en.size();i++){
            auto&e=en[i];int d=hexD[p][e.pos];
            if(e.kind!=Sapper||ourD[e.pos]>11||d>10||e.hp<=attacks[i])continue;
            int v=210-ourD[e.pos]*9-d*11;
            if(v>urgency)urgency=v,sap=e.pos;
        }
    }
    bool intercept=goal>=4&&homeThreat>=6&&ourD[p]>7;
    bool finish=goal==3&&finishTarget>=0&&hexD[p][o.bases[finishTarget]]<=5;
    int injured=-1,healscore=-100000;
    if(doctor){
        for(auto&v:us)if(v.kind!=Ballista&&v.kind!=Trebuchet){
            int d=hexD[p][v.pos],need=veteranStat(v.kind,health[v.kind],o.mask)-v.hp;
            if(d>10||need<=0)continue;
            int sc=min(need,125)-d*27+(d<=2?290:0)+(v.kind==Knight?22:0);
            if(sc>healscore)healscore=sc,injured=v.pos;
        }
        if(injured>=0&&hexD[p][injured]<=2&&risk[p]<hp*2/3) return;
    }
    bool weak=hp*3<maxhp&&(aid[p]||near<=4||turret[p]);
    bool flee=(foes>support*3/2+22&&ourD[p]>7&&goal<4&&near>=2&&!finish);
    int retreat=-1,rs=-10000;
    if(!engine&&!doctor&&hp*2<maxhp&&U[Medic]&&!finish&&!intercept){
        for(auto&v:us)if(v.kind==Medic&&hexD[p][v.pos]<=7){
            int score=130-hexD[p][v.pos]*17-risk[v.pos]-turret[v.pos];
            if(score>rs)rs=score,retreat=v.pos;
        }
        if(rs<0)retreat=-1;
        if(retreat>=0&&hp*5<maxhp*2)weak=true;
    }
    bool raiding=goal==3&&support>155;
    bool hazard=!raiding&&turret[p]>25&&support<hostile[p]+36&&ourD[p]>8;
    bool push=raiding||support>hostile[p]+70;
    int capital=o.bases[focusTeam],dc=hexD[p][capital];
    bool siegeLine=goal==3&&heavyFort(focusTeam)&&!finish&&dc<=16;
    bool screen=siegeLine&&!engine&&!doctor&&U[Trebuchet]&&support<hostile[p]+240&&dc>=6;
    bool relocate=false;
    bool outmatched=goal<4&&!finish&&foes>support+65&&ourD[p]>9&&near<=5;
    bool regather=outmatched&&(!active||risk[p]>=hp/2);
    bool saving=weak&&retreat>=0&&!active&&hp>fire[p]+turret[p]&&near>=1;
    int huntSiege=-1,siegeV=-10000;
    if(cav&&opp.siege&&hp>=90)for(int i=0;i<(int)en.size();i++){
        auto&e=en[i];int d=hexD[p][e.pos];
        if(d>6||(e.kind!=Ballista&&e.kind!=Trebuchet)||e.hp<=attacks[i])continue;
        int v=195-26*d-e.hp/6-turret[e.pos];
        if(v>siegeV)siegeV=v,huntSiege=e.pos;
    }
    Shot main=choose(k,p,o.mask);
    bool shoot=main.target>=0&&(main.value>50||(ranged&&!engine)||engine);
    if(shoot){
        if(main.index<0&&!engine&&main.value<335){
            if((near<=3&&cav&&!u.ready)||hazard||weak)shoot=false;
            if(main.value<68&&dist>40&&near<=5)shoot=false;
        }
        if(k==Rider&&(near<=2||risk[p]>25))shoot=false;
        if(finish&&cav&&(main.index>=0||theirs[-1-main.index].kind!=Base)&&dist>0)shoot=false;
        if(intercept&&cav&&dist>=45&&main.value<500)shoot=false;
        if(cav&&huntSiege>=0&&hexD[p][huntSiege]<=3&&main.value<600&&!finish)shoot=false;
        if(cav&&main.index>0&&attacks[main.index-1]>=en[main.index-1].hp)shoot=false;
        if(saving&&cav&&main.value<505)shoot=false;
        if(engine&&goal==3&&dc>r+1&&dc<=r+6&&near>=4&&risk[p]<65){
            bool worthwhile=main.index<0&&siegeValue(theirs[-main.index-1].kind)>=137;
            if(!worthwhile&&main.value<520&&(!u.stationary||u.ready||siegeLine||dc<=r+3))
                shoot=false,relocate=true;
        }
        if(sap>=0&&hexD[p][sap]>r&&main.value<575&&
           (ourD[sap]<=6||ourD[p]>7))shoot=false;
        if(shoot&&(!u.ready||engine)){
            if(!u.ready&&(!engine||u.stationary>=(k==Ballista?1:2))){
                c.attack(u.id,main.target);
                claim(k,main,false);
            }
            return;
        }
    }
    int prey=(!doctor&&!engine&&near<=7)?nearestPrey(u,goal):-1;
    if(huntSiege>=0&&siegeV>0)prey=huntSiege;
    if(prey>=0&&hexD[p][prey]>5&&(hexD[p][prey]*10>dist+17||turret[prey]>0))prey=-1;
    int safe=hp*2/3;
    bool hunt=prey>=0&&!flee&&!hazard&&!weak&&!intercept&&!finish;
    int best=-10000000,to1=-1,to2=-1;
    Shot aim;
    auto score=[&](int a,int b){
        int q=b<0?a:b;
        bool wait=q==p,movable=(cav&&!slow[q])||(k==Rider&&b<0);
        Shot act;
        if(!wait&&movable&&!u.ready&&(oppDist[q]<=r||canBash[q]||(!cav&&!theirs.empty()))){
            int stamp=turn*256+index;
            if(checkedAt[q]!=stamp){
                cacheShot[q]=choose(k,q,o.mask,true);
                checkedAt[q]=stamp;
            }
            act=cacheShot[q];
        }
        if(wait&&!relocate)act=main;
        int gain=clamp(dist-flow.d[q],-60,60);
        int value=gain*7;
        if(!wait)value-=jam[a]*11+(b<0?0:jam[b]*9);
        if(anchor){
            int sd=siteDist(o.sites[goal],q);
            if(sd>2)value-=active?415:110;
            else if(!weak&&active)value+=28;
        }
        if(intercept||finish)value+=gain*6;
        if(sap>=0){
            int d=hexD[q][sap],prev=hexD[p][sap];
            value+=(max(prev-r,0)-max(d-r,0))*192;
            if(d<=r&&clearShot(q,sap,k))value+=137;
            if(d>r&&ourD[q]<ourD[sap])value+=35;
        }
        if(relocate)value+=(dc-hexD[q][capital])*86;
        if(screen){
            int d=hexD[q][capital];
            int threatened=max(0,turret[q]-15);
            value-=min(250,threatened*3);
            if(artillery[q]&&d>=6&&d<=10)value+=36;
            if(artillery[capital]&&d<=6+terrainH[q]&&d>=5)value+=60;
        }
        if((regather||saving)&&!finish)value-=gain*5;
        if(regather){
            value+=clamp(allied[q]-support,-80,70)*2;
            value-=clamp(hostile[q]-foes,-65,65)*2;
            value+=clamp(ourD[p]-ourD[q],-2,2)*16;
        }
        if(weak&&retreat>=0&&!active){
            int d=hexD[q][retreat],before=hexD[p][retreat];
            value+=clamp(before-d,-2,2)*82;
            if(d<=2)value+=92;
        }
        if(huntSiege>=0&&!finish&&!intercept&&siegeV>=45){
            value+=(hexD[p][huntSiege]-hexD[q][huntSiege])*103;
        }
        if(finish&&hexD[q][o.bases[finishTarget]]<=2)value+=420;
        int danger0=risk[q],bad=turret[q],z=oppDist[q],buddy=allied[q];
        int cost=1;
        if(k==Medic||engine||k==Gunner||k==Archer||k==Rider)cost+=2;
        if(weak)cost+=3;
        if(flee||hazard)cost+=2;
        value-=min(380,danger0*cost);
        if(!push)value-=bad*2;
        if(!finish&&!intercept&&charge[q]>0&&z>=2&&opp.cavalry){
            int intensity=clamp((int)charge[q]+fire[q]-buddy/4,0,165);
            value-=intensity*(ranged||regather?2:1);
        }
        if(danger0>hp&&hp<=maxhp/2&&danger0>risk[p])value-=85;
        if(weak&&danger0>=safe)value-=115;
        if(weak&&aid[q])value+=min(170,aid[q]*56);
        if((weak||flee||hazard)&&near<9){
            value+=clamp(buddy-allied[p],-65,85)+clamp(int(z)-near,-2,2)*47;
            value+=min(cover[q],70);
        }
        if(terrainH[q])value+=ranged?35:19;
        if(thick[q]&&!engine)value+=10;
        if(slow[q]&&fast(k))value-=10;
        if(wait)value+=5;
        if(q==h.pos&&h.pos!=p&&h.seen==turn-1)value-=23;
        if(!wait&&(crowded[q]>10||dist>45))value-=2*crowded[q];
        if(opp.siege&&z<=7)value-=min(93,7*crowded[q]);
        if(hunt){
            int d=hexD[q][prey];
            int now=hexD[p][prey];
            if(cav||!ranged){
                value+=clamp(now-d,-2,2)*(now<=4?121:83);
                if(d==1&&cav&&slow[q])value-=26;
            }else{
                value+=(abs(now-r)-abs(d-r))*90;
                if(d<=r&&clearShot(q,prey,k))value+=88;
                if(z<=1)value-=135;
            }
        }
        if(ranged&&!engine&&(k==Gunner||k==Rider)&&z<=3){
            value-=95*(4-z);
        }
        if(doctor||engine){
            if(doctor&&injured>=0){
                int d=hexD[q][injured];
                value+=(hexD[p][injured]-d)*112;
                if(d<=2)value+=66;
                if(d==2)value+=21;
            }else if(doctor){
                if(flow.d[q]<=30)value-=max(0,30-flow.d[q])*9;
            }
            value+=clamp(buddy-allied[p],-86,86);
            if(doctor&&z<=3)value-=(4-z)*75;
            if(engine&&z<=3)value-=(4-z)*38;
        }
        if(act.target>=0&&!u.ready){
            int factor=100;
            if(flee||weak)factor=act.index>0?76:30;
            if(hazard&&act.index<0)factor=24;
            if(act.index<0&&goal!=3&&dist<100&&turret[q]&&support<160)factor=22;
            if(act.index<0&&prey>=0&&hexD[q][prey]<=3)factor/=2;
            if(regather&&act.value<555)factor/=2;
            if(saving&&act.value<485)factor/=3;
            if(screen&&act.index<0&&theirs[-act.index-1].kind!=Base)factor/=3;
            if((intercept&&dist>45)||(sap>=0&&hexD[q][sap]>r))factor/=3;
            if(finish&&act.index>=0)factor/=4;
            value+=max(0,act.value)*factor/100;
        }
        if(!wait&&q==to1)value-=2;
        if(!wait&&b>=0&&no2[a])value-=6;
        if(value>best)best=value,to1=a,to2=b,aim=act;
    };
    score(p,-1);
    for(int a:neighbors(p))if(pass[a]&&!occ[a]){
        if(!no2[a])score(a,-1);
        if(fast(k)&&!slow[a])for(int b:neighbors(a))if(pass[b]&&!no2[b]&&b!=p)score(a,b);
    }
    if(to1==p||to1<0){
        if(!u.ready&&main.target>=0){c.attack(u.id,main.target);claim(k,main,false);}
        return;
    }
    int dest=to2<0?to1:to2;
    sent[u.id&32767]={turn,p,to1,to2};
    c.step(u.id,to1,to2);
    if(aim.target>=0){
        c.attack(u.id,aim.target);
        claim(k,aim,true);
    }
    occ[p]=no2[p]=0;occ[to1]=1;no2[dest]=1;
}
// Goals 0..2 guard shrines, 3 attacks a capital, 4 and 5 intercept raids.
struct Region {
    int index=0,allies=0,enemy=0,nearFoe=0,watch=0,core=0,rating=0,holding=0;
    int threat=0;
} site[3];
struct Report {int seen=0,hp=2500,mass=0,castles=0,siteCount=0;};
Report report[4];
int switchAt=0,commitUntil=0,war=0,aliveCount=0;
int assignedPower[10];
int assaultGoal(const Obs&o){
    int best=-100000,pick=-1;
    aliveCount=0;
    for(int t=0;t<(int)o.bases.size();t++)if(o.alive[t]&&t!=me){
        ++aliveCount;
        int p=o.bases[t],siteCount=0,nearby=0,themen=0,towers=0;
        auto&r=report[t];
        for(auto&s:o.sites)if(s.owner==t)siteCount++;
        for(auto&b:theirs)if(b.team==t){
            if(b.kind==Base)r.hp=b.hp,r.seen=turn;
            if(b.kind==Castle||b.kind==Cannon)++towers;
        }
        for(auto&u:us)if(hexD[u.pos][p]<=11)nearby+=military(u.kind);
        for(auto&u:en)if(u.team==t)themen+=military(u.kind);
        r.mass=max(themen,r.mass-1);r.castles=max(r.castles,towers);r.siteCount=siteCount;
        int score=390-8*ourD[p]+18*siteCount+3*min(100,nearby)-10*r.castles-min(80,r.mass*2);
        if(r.seen>0)score+=max(0,2800-r.hp)/10;
        if(focusTeam==t)score+=(turn<switchAt?220:65);
        if(score>best)best=score,pick=t;
    }
    if(pick!=focusTeam)focusTeam=pick,switchAt=turn+42,commitUntil=0;
    if(pick<0)return -1;
    return o.bases[pick];
}
int shieldGoal[2],shieldNeed[2];
void scanFront(const Obs&o,int enemy){
    for(int k=0;k<2;k++){
        int best=0,alarm=-1,estimate=0;
        for(auto&e:en){
            int p=e.pos,d=ourD[p],m=military(e.kind);
            if(k&&hexD[shieldGoal[0]][p]<=7)continue;
            int v=max(0,15-d)*11;
            if(d<=7)v+=95;
            if(e.kind==Trebuchet||e.kind==Ballista)v+=d<13?85:15;
            if(e.kind==Sapper&&d<=14)v+=d<=8?104:47;
            if(e.kind==Knight&&d<=12)v+=21;
            auto&prev=memo(e.id);
            if(prev.seen==turn-1&&valid(prev.pos)&&ourD[prev.pos]>d&&d<=14)v+=16;
            for(auto&b:ours)if(b.kind==Collector||b.kind==Barracks||b.kind==Castle||b.kind==Academy){
                int a=hexD[b.pos][p]-radius(b.kind);
                if(a<=5&&ourD[b.pos]<=17)v=max(v,(b.kind==Collector?77:50)+9*(5-a)-ourD[b.pos]);
            }
            if(v<28||enemy==p)continue;
            v+=m*3+min(26,hostile[p]/10);
            if(v>best)best=v,alarm=p;
        }
        if(best<75)for(auto&m:o.last_seen)if(m.team>=0&&m.team<(int)o.alive.size()&&m.team!=me&&m.kind<=Trebuchet&&o.alive[m.team]&&
            turn-m.round<=5&&valid(m.pos)&&ourD[m.pos]<=11){
            int v=120-7*ourD[m.pos]-9*(turn-m.round);
            if(k&&hexD[shieldGoal[0]][m.pos]<=7)continue;
            if(v>best&&v>=38)best=v,alarm=m.pos;
        }
        shieldGoal[k]=alarm;shieldNeed[k]=0;
        if(alarm<0){if(!k)shieldGoal[1]=-1;break;}
        for(auto&e:en)if(hexD[alarm][e.pos]<=6)estimate+=military(e.kind);
        int need=max(3,estimate*5/4+1);
        if(cover[alarm]>=46&&ourD[alarm]>5)need=max(1,need*2/3);
        if(ourD[alarm]<=6)need+=5;
        if(opp.sapalarm&&ourD[alarm]<=12)need+=3;
        shieldNeed[k]=need;
        route[k+4].init(alarm,-1,1);
    }
}
int leadingCount=0;
int criticalSite=-1;
void survey(const Obs&o){
    leadingCount=0;criticalSite=-1;int criticalScore=-1;
    for(int t=0;t<(int)o.bases.size();t++)if(o.alive[t]&&t!=me)
        leadingCount=max(leadingCount,report[t].siteCount);
    for(int i=0;i<3;i++){
        auto&s=o.sites[i];auto&z=site[i];z={};z.index=i;
        route[i].init(s.pos,s.second,1,i);
        for(auto&u:us){
            int d=siteDist(s,u.pos);
            if(d<=6)z.allies+=military(u.kind);
            if(d<=2)z.core++;
        }
        for(auto&u:en){
            int d=siteDist(s,u.pos);
            if(d<=7)z.enemy+=military(u.kind);
            if(d<=3)z.nearFoe+=military(u.kind);
            if(d<=2)z.threat++;
        }
        int d=siteDist(s,home);
        for(auto&b:ours)if(!b.left&&(b.kind==Castle||b.kind==Tower||b.kind==Cannon)&&siteDist(s,b.pos)<=6)
            z.watch+=b.kind==Tower?2:5;
        for(auto&b:theirs)if(!b.left&&(b.kind==Castle||b.kind==Tower||b.kind==Cannon)&&siteDist(s,b.pos)<=6)
            z.enemy+=b.kind==Tower?3:7;
        int now=s.owner==me;
        z.rating=100-3*d+min(30,z.allies*2)+4*z.watch-2*min(30,z.enemy)+(s.second>=0?7:0);
        if(!now)z.rating+=s.owner<0?67:57;
        if(s.claim==me&&s.progress>0)z.rating+=22;
        if(now&&z.nearFoe>0)z.rating+=83;
        if(now&&!z.enemy)z.rating-=25;
        if(!now&&z.enemy>current&&current<18)z.rating-=30;
        if(turn>=490){
            bool heldByLeader=s.owner>=0&&s.owner!=me&&report[s.owner].siteCount==leadingCount;
            if(now&&z.enemy>0)z.rating+=27;
            if(!now&&heldByLeader)z.rating+=(leadingCount>=owned?59:20);
            if(!now&&s.owner<0&&leadingCount>owned)z.rating+=35;
            if(!now&&z.enemy>current*3/4&&z.allies*2<z.enemy)z.rating-=45;
            if(!now&&s.claim==me)z.rating+=min(35,s.progress*4);
            if(now&&z.threat>0&&s.progress>0)z.rating+=37;
            if(heldByLeader||(!now&&owned<leadingCount)){
                int score=z.rating+max(0,z.allies-z.enemy)/2;
                if(score>criticalScore)criticalScore=score,criticalSite=i;
            }
        }
        z.holding=now;
    }
}
int spare;
int selectMan(int g,bool garrison){
    int best=200000,idx=-1;
    for(int j=0;j<(int)us.size();j++)if(assigned[j]<0){
        auto&u=us[j];int k=u.kind;
        if(k==Medic||k==Ballista||k==Trebuchet)continue;
        int d=route[g].d[u.pos];if(d==INF)continue;
        int sc=fast(k)?d*6/10:d;
        if(memo(u.id).goal==g)sc-=45;
        if(g<3&&d<=14)sc-=24;
        if(g<3&&site[g].core&&d<=14&&!site[g].holding)sc-=52;
        if(g>=4){
            if(k==Knight)sc-=30;
            if(k==Spear)sc-=8;
            if(g==4&&ourD[shieldGoal[0]]>7&&memo(u.id).goal==3)sc+=55;
        }else if(garrison){
            if(k==Spear||k==Archer||k==Shield)sc-=26;
            if(k==Knight&&u.hp>250)sc+=16;
        }
        if(u.hp<health[k]/3&&!garrison)sc+=19;
        if(sc<best)best=sc,idx=j;
    }
    return idx;
}
void allocate(int g,int number,int limit,bool garrison=false){
    int initial=spare;
    while(spare>0&&assignedPower[g]<number&&initial-spare<limit){
        int j=selectMan(g,garrison);if(j<0)return;
        assigned[j]=g;
        int w=military(us[j].kind);spare-=w;assignedPower[g]+=w;
    }
}
void assignArmy(const Obs&o,int enemy){
    fill(assigned,assigned+MAXU,-1);
    fill(assignedPower,assignedPower+10,0);
    spare=0;int forward=0;
    for(auto&u:us){
        int k=u.kind;
        if(k!=Medic&&k!=Trebuchet&&k!=Ballista)spare+=military(k);
        if(hexD[enemy][u.pos]<=13)forward+=military(k);
    }
    vector<int> rank={0,1,2};
    sort(rank.begin(),rank.end(),[&](int a,int b){return site[a].rating>site[b].rating;});
    int main=rank[0],second=rank[1],third=rank[2];
    bool multi=aliveCount>1;
    int launch=multi?96:52;
    int resistance=report[focusTeam].mass;
    int keeps=report[focusTeam].castles;
    int baseDefense=0,breachers=0;
    for(auto&u:en)if(u.team==focusTeam&&hexD[u.pos][enemy]<=10)baseDefense+=military(u.kind);
    for(auto&u:us)if(hexD[u.pos][enemy]<=6)breachers+=military(u.kind);
    if(resistance>28)launch+=min(48,(resistance-24)*2/3);
    if(opp.cavalry&&owned>=2)launch+=15;
    if(keeps>=2)launch+=min(30,keeps*7);
    if(owned==3&&turn>=210)launch+=12;
    if(owned<2&&turn>230&&baseDefense+20<forward)launch-=10;
    finishTarget=-1;
    for(auto&b:theirs)if(b.kind==Base&&b.team==focusTeam){
        if(b.hp<=900||(breachers>=24&&breachers>baseDefense+7)||
            (b.hp<breachers*40&&breachers>=22))finishTarget=b.team;
    }
    homeThreat=opp.power;
    if(owned==3)launch-=8;
    if(report[focusTeam].hp<1350)launch-=12;
    if(owned<2)launch+=multi?100:26;
    if(turn>=560&&owned==3)launch+=multi?80:36;
    if(spare>=launch&&danger<spare/3+5)commitUntil=turn+27;
    if((spare<28&&forward<16)||baseEnemy>spare/2)commitUntil=0;
    war=turn<=commitUntil||(forward>=23&&spare>=36&&(!multi||owned>=2));
    bool behind=leadingCount>owned;
    bool late=turn>=550;
    if(late&&behind&&forward<max(35,spare/3))war=false;
    if(turn>=565&&owned>=2&&forward<spare/5&&
        (opp.recentAll>spare/3||spare<85)&&finishTarget<0)war=false;
    if(turn>=580&&owned<2&&forward<32)war=false;
    if(baseDefense>spare*3/4&&forward<24&&owned>=2&&spare<145)war=false;
    if(finishTarget>=0&&breachers>=12&&baseEnemy<20)war=true;
    if(turn>=940&&owned<2&&spare>20)war=true;
    if(turn>=920&&spare>=30&&basehp<=report[focusTeam].hp-250&&baseEnemy<12)war=true;
    if(ffa&&o.age==1&&turn>=30&&spare>=4&&(shieldGoal[0]<0||ourD[shieldGoal[0]]>9)&&B[Tower]){
        int guard=-1,best=10000;
        for(int i=0;i<(int)us.size();i++)if(assigned[i]<0&&us[i].kind==Archer){
            int p=us[i].pos,d=ourD[p];
            int cost=10*d+(nearSite[p]<=2?75:0)-(memo(us[i].id).goal==6?30:0);
            if(cost<best)guard=i,best=cost;
        }
        if(guard>=0&&best<160){
            route[6].init(home,-1,3);
            assigned[guard]=6;spare-=2;
        }
    }
    if(shieldGoal[0]>=0){
        bool dangerNow=ourD[shieldGoal[0]]<=9;
        int cap=dangerNow?spare:max(5,spare/2);
        if(war&&!dangerNow)cap=min(cap,max(5,spare/4));
        allocate(4,shieldNeed[0],cap);
    }
    if(shieldGoal[1]>=0&&spare>4)allocate(5,shieldNeed[1],ourD[shieldGoal[1]]<8?spare:max(4,spare/3));
    // Leave one nearby rider in reserve for a follow-up raid beyond vision.
    if(o.age>=2&&opp.lastRaid>0&&turn-opp.lastRaid<=(multi?21:13)&&spare>=20&&
       (shieldGoal[0]<0||ourD[shieldGoal[0]]>12)&&finishTarget<0&&turn<920){
        int candidate=-1,top=10000;
        for(int i=0;i<(int)us.size();i++)if(assigned[i]<0&&us[i].kind==Knight){
            auto&u=us[i];
            int d=ourD[u.pos];if(d>14||u.hp<120)continue;
            int v=d*10+(nearSite[u.pos]<3?75:0)+(oppDist[u.pos]<=3?58:0);
            if(memo(u.id).goal==6)v-=48;
            if(v<top)candidate=i,top=v;
        }
        if(candidate>=0&&top<147){
            route[6].init(home,-1,4);
            assigned[candidate]=6;spare-=5;
        }
    }
    int available=spare;
    if(spare>0){
        for(int g:rank)if(!site[g].holding&&site[g].core&&!site[g].threat)
            allocate(g,1,4,true);
        if(current<16){
            allocate(main,min(5,max(3,site[main].enemy+2)),spare);
            if(spare>0&&!site[second].holding)allocate(second,2,3);
        }else{
            for(int g:rank)if(spare>0){
                auto&z=site[g];
                bool keep=z.holding&&(multi||turn>=420||available>=32||z.enemy>0);
                if(!z.holding||keep)allocate(g,1,4,z.holding&&!z.enemy);
            }
            int guardPercent=multi?48:28;
            if(late)guardPercent+=18;
            if(finishTarget>=0&&breachers>=12)guardPercent=18;
            if(turn>=930&&behind)guardPercent=21;
            int budget=war?available*guardPercent/100:available;
            if(late&&criticalSite>=0&&behind&&turn<930&&spare>8){
                int force=max(8,site[criticalSite].enemy*5/4+6);
                allocate(criticalSite,min(force,budget*3/5),max(5,budget*3/5));
            }
            int reserved=war?available-budget:0;
            for(int g:rank)if(spare>reserved){
                auto&z=site[g];
                if(!z.holding&&!z.enemy&&z.core)continue;
                int n=z.enemy?max(5,z.enemy*5/4+2-z.watch):(multi?6:3);
                if(late&&z.holding)n=max(n,available/(multi?10:14));
                if(z.enemy>available&&!z.holding&&g!=main)n=2;
                if(z.holding&&z.enemy>0)n+=2;
                allocate(g,n,min(spare-reserved,max(6,budget*2/3)));
            }
            if(!war&&spare>6)allocate(second,available*3/10,spare/2);
            if(!war&&spare>8)allocate(third,available/5,spare/3);
        }
    }
    int rest=war?3:main;
    for(int i=0;i<(int)us.size();i++)if(assigned[i]<0){
        auto&u=us[i];int g=rest;
        if(u.kind==Medic||u.kind==Ballista||u.kind==Trebuchet){
            int top=-100000;
            for(int a=0;a<=5;a++){
                if(a>=4&&shieldGoal[a-4]<0)continue;
                if(a==3&&!war)continue;
                int v=(assignedPower[a]+(rest==a?spare:0))*4-route[a].d[u.pos]/3;
                if(a==3&&u.kind==Trebuchet)v+=400;
                if(memo(u.id).goal==a)v+=65;
                if(a>=4&&baseEnemy>10)v+=160;
                if(v>top)top=v,g=a;
            }
        }
        assigned[i]=g;
    }
}
void fight(const Obs&o,Commands&c){
    if(us.empty()&&en.empty())return;
    mapCombat(o);traffic();towers(o,c);
    if(turn>1&&o.elapsed_us()>5100)return;
    if(us.empty())return;
    int enemy=assaultGoal(o);if(enemy<0)return;
    scanFront(o,enemy);
    survey(o);
    route[3].init(enemy,-1,2,3);
    assignArmy(o,enemy);
    for(int g=0;g<3;g++){
        anchors[g]=-1;int top=-10000;
        for(int j=0;j<(int)us.size();j++)if(assigned[j]==g){
            auto&u=us[j];int d=siteDist(o.sites[g],u.pos);
            if(d>2||u.kind==Trebuchet||u.kind==Medic||u.kind==Ballista)continue;
            int v=100*u.hp/health[u.kind]+10*terrainH[u.pos]-risk[u.pos]/2+(u.kind==Knight?0:27)-d*6;
            if(v>top)top=v,anchors[g]=j;
        }
    }
    vector<pair<int,int>> priority;
    for(int i=0;i<(int)us.size();i++){
        auto&u=us[i];int t=assigned[i];
        int d=route[t].d[u.pos];
        memo(u.id).goal=t;
        int v=d;
        if(oppDist[u.pos]<=reach(u.kind,o.mask))v-=2000;
        else if(oppDist[u.pos]<=3)v-=550;
        if(u.kind==Trebuchet||u.kind==Ballista)v-=300;
        if(u.kind==Medic)v+=80;
        priority.push_back({v,i});
    }
    sort(priority.begin(),priority.end());
    int go=0;
    for(auto [dd,j]:priority){
        if((++go%10==0)&&turn>1&&o.elapsed_us()>6200)break;
        maneuver(o,c,j,assigned[j]);
    }
    remember();
}
}
void act(const arena::Obs&o,Commands&c){
    observe(o);
    if(turn==1)setuparea(o);
    economic(o,c);
    fight(o,c);
    c.think("R"+to_string(turn)+" A"+to_string(o.age)+" M"+to_string(o.money)+" +"+to_string(o.income)+" mines"+to_string(B[Collector])+" C"+to_string(B[Castle])+" K"+to_string(U[Knight])+" E"+to_string(en.size())+" tech"+to_string(o.mask)+" us"+to_string(o.elapsed_us()));
}
