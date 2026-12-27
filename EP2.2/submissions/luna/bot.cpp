#include "arena_sdk.hpp"
using namespace arena;

namespace {
static bool rejectedBuildSite[2500]={};
static int lastBuildIndex=-1,lastBuildPos=-1,lastBuildRound=-2;
int ownCount(const Obs& o,int k){int n=0;for(auto& b:o.buildings)if(b.team==o.me&&b.kind==k&&b.hp>0)n++;return n;}
int finishedCount(const Obs& o,int k){int n=0;for(auto& b:o.buildings)if(b.team==o.me&&b.kind==k&&b.hp>0&&b.left==0)n++;return n;}
int nextTech(const Obs& o,int collectors,int skip=-1){
    bool enemyGuns=false;
    for(auto& u:o.units)if(u.team!=o.me&&u.kind==Gunner)enemyGuns=true;
    if(enemyGuns&&!(o.mask&(1<<Powder))&&skip!=Powder)return Powder;
    if(!(o.mask&(1<<Veterans))&&skip!=Veterans)return Veterans;
    if(collectors>=3&&!(o.mask&(1<<Mining))&&skip!=Mining)return Mining;
    if(!(o.mask&(1<<Powder))&&skip!=Powder)return Powder;
    if(!(o.mask&(1<<Mining))&&skip!=Mining)return Mining;
    return -1;
}
int aliveCount(const Obs& o,int k){int n=0;for(auto& b:o.buildings)if(b.team==o.me&&b.kind==k&&b.hp>0)n++;return n;}
int nearSite(const Site& s,int p){int d=distance(s.pos,p);if(s.second>=0)d=std::min(d,distance(s.second,p));return d;}
int rangeOf(int k,int mask){int r=ranges[k];if((k==Archer||k==Rider||k==Gunner)&&(mask&(1<<Powder)))r++;return r;}
bool vis(const Obs& o,int p){return std::find(o.visible.begin(),o.visible.end(),p)!=o.visible.end();}
bool isUnitKind(int k){return k>=Spear&&k<=Trebuchet;}
bool inSite(const Site& s,int p){return nearSite(s,p)<=2;}
int enemyCountNear(const Obs& o,const Site& s){int n=0;for(auto& u:o.units)if(u.team!=o.me&&nearSite(s,u.pos)<=2)n++;return n;}
int friendlyCountNear(const Obs& o,const Site& s){int n=0;for(auto& u:o.units)if(u.team==o.me&&nearSite(s,u.pos)<=2)n++;return n;}
int baseThreat(const Obs& o,int p){int d=99;for(auto& b:o.buildings)if(b.team!=o.me&&b.kind==Base&&b.hp>0)d=std::min(d,distance(p,b.pos));return d;}
int buildScore(const Obs& o,int p,int ore,int kind){
    int d=99,enemy=99,sh=99;
    for(auto& b:o.buildings)if(b.team==o.me&&b.hp>0)d=std::min(d,distance(p,b.pos));
    for(auto& b:o.buildings)if(b.team!=o.me&&b.hp>0)enemy=std::min(enemy,distance(p,b.pos));
    for(auto& s:o.sites)sh=std::min(sh,nearSite(s,p));
    int score=d*4+std::max(0,12-enemy)*3+sh;
    if(o.tiles[p]=='^')score-=2;
    if(kind==Collector&&valid(ore)){
        int left=0;for(auto& x:o.ores)if(x.pos==ore)left=x.left;
        score-=std::min(12,left/100);
    }
    return score;
}
int chooseBuild(const Obs& o,int kind,int& oreOut){
    int best=-1,bs=100000;oreOut=-1;
    if(kind==Collector){
        for(auto& m:o.ores)if(m.owner==-1&&m.left!=0){
            for(int p:neighbors(m.pos))if(!rejectedBuildSite[p]&&o.can_build(Collector,p,m.pos)){
                int sc=buildScore(o,p,m.pos,Collector);
                if(sc<bs){bs=sc;best=p;oreOut=m.pos;}
            }
        }
    }else{
        for(int p=0;p<2500;p++)if(!rejectedBuildSite[p]&&o.can_build(kind,p)){
            int sc=buildScore(o,p,-1,kind);
            if(sc<bs){bs=sc;best=p;}
        }
    }
    return best;
}
int chooseHomeTower(const Obs& o,int home,int kind){
    int best=-1,bs=100000;
    for(int p=0;p<2500;p++)if(!rejectedBuildSite[p]&&o.can_build(kind,p)){
        int d=distance(p,home),enemy=100;
        for(auto& b:o.buildings)if(b.team!=o.me&&b.hp>0)enemy=std::min(enemy,distance(p,b.pos));
        for(auto& u:o.units)if(u.team!=o.me)enemy=std::min(enemy,distance(p,u.pos));
        int score=d*20+std::max(0,12-enemy)*3;
        if(score<bs){bs=score;best=p;}
    }
    return best;
}
int pathFirst(const bool walkable[2500],const bool stop[2500],const Unit& u,
              const bool goals[2500],const bool blocked[2500],int& second,bool fastMove){
    second=-1;if(!valid(u.pos))return -1;
    static int dista[2500],parent[2500],q[2500];
    for(int i=0;i<2500;i++){dista[i]=-1;parent[i]=-1;}
    int h=0,t=0;q[t++]=u.pos;dista[u.pos]=0;int end=-1;
    while(h<t){
        int p=q[h++];
        if(goals[p]){end=p;break;}
        if(p!=u.pos&&stop[p])continue;
        for(int v:neighbors(p)){
            if(dista[v]>=0||!walkable[v]||blocked[v]||v==u.pos)continue;
            dista[v]=dista[p]+1;parent[v]=p;q[t++]=v;
        }
    }
    if(end<0||end==u.pos)return -1;
    int rev[2500],n=0,x=end;
    while(x!=u.pos&&x>=0&&n<2500){rev[n++]=x;x=parent[x];}
    if(n==0||x!=u.pos)return -1;
    int first=rev[n-1];
    if(n>=2&&fastMove)second=rev[n-2];
    return first;
}
void fillGoals(const bool walkable[2500],const Site& s,bool goal[2500]){
    for(int p=0;p<2500;p++)goal[p]=(nearSite(s,p)<=2&&walkable[p]);
}
void enemyGoals(const bool walkable[2500],int targetPos,int targetKind,int atkRange,bool goal[2500]){
    int extra=radius(targetKind)?1:0;
    for(int p=0;p<2500;p++)goal[p]=(walkable[p]&&distance(p,targetPos)<=atkRange+extra&&distance(p,targetPos)>0);
}
int targetScore(const Obs& o,int kind,const Unit* u,int tk,int hp,int d){
    int s=1000;
    if(isUnitKind(tk)){
        int power=combatPower(kind,o.mask);
        int dmg=counterDamage(kind,tk,power);
        s=500-dmg*3+std::min(hp,120)*2;
        if(tk==Medic)s-=120;
        if(tk==Trebuchet||tk==Ballista)s-=70;
        if(tk==Gunner)s-=120;
    }else{
        s=900;
        if(tk==Base)s-=180;
        if(tk==Castle)s-=100;
        if(kind==Sapper||kind==Trebuchet||kind==Ballista)s-=180;
    }
    s+=d*4;
    if(u&&hp<combatPower(kind,o.mask))s-=80;
    return s;
}
}

void act(const arena::Obs& o,arena::Commands& c){
    if(lastBuildRound==o.round-1&&lastBuildPos>=0)
        for(auto& issue:o.issues)if(issue.index==lastBuildIndex&&issue.reason==Problem::BadSite)
            rejectedBuildSite[lastBuildPos]=true;
    bool visible[2500]={},reserved[2500]={},walkable[2500],stop[2500];
    for(int p:o.visible)if(valid(p))visible[p]=true;
    for(int p=0;p<2500;p++){walkable[p]=o.walk(p);stop[p]=(o.tiles[p]=='T'||o.tiles[p]=='~');}
    for(auto& b:o.buildings)if(b.team==o.me&&b.kind==Wall&&!b.left){
        if(valid(b.pos))stop[b.pos]=true;
        for(int p:neighbors(b.pos))stop[p]=true;
    }
    for(auto& u:o.units)if(valid(u.pos))reserved[u.pos]=true;
    std::vector<int> own;
    for(int i=0;i<(int)o.units.size();i++)if(o.units[i].team==o.me)own.push_back(i);
    int need[8]={},task[256],assigned[256]={};
    for(int i=0;i<256;i++)task[i]=-1;
    int focusSite=-1,focusDist=10000;
    int home=(o.me>=0&&o.me<(int)o.bases.size())?o.bases[o.me]:-1;
    for(int j=0;j<(int)o.sites.size()&&j<8;j++)if(o.sites[j].owner!=o.me){
        int d=home>=0?nearSite(o.sites[j],home):nearSite(o.sites[j],o.units.empty()?o.sites[j].pos:o.units[0].pos);
        if(o.sites[j].owner<0)d-=50;
        if(o.sites[j].claim==o.me)d-=10;
        if(d<focusDist){focusDist=d;focusSite=j;}
    }
    for(int j=0;j<(int)o.sites.size()&&j<8;j++){
        const Site& s=o.sites[j];int en=0,near=0;
        for(auto& e:o.units)if(e.team!=o.me){
            int d=nearSite(s,e.pos);if(d<=2)en++;if(d<=5)near++;
        }
        int focusForce=o.alive.size()>=4?12:16;
        int target=0;
        if(s.owner==o.me)target=en>0?std::max(5,en+2):(near>0?std::max(5,near+2):2);
        else if(j==focusSite||s.claim==o.me)target=std::max(focusForce,en+2);
        else if(en>0)target=std::max(5,en+2);
        else target=1;
        need[j]=target;
    }
    for(int oi=0;oi<(int)own.size()&&oi<256;oi++){
        const Unit& u=o.units[own[oi]];
        for(int j=0;j<(int)o.sites.size()&&j<8;j++)
            if(need[j]>0&&inSite(o.sites[j],u.pos)){task[oi]=j;assigned[oi]=1;need[j]--;}
    }
    for(int loop=0;loop<256;loop++){
        int bi=-1,bj=-1,bs=100000;
        for(int oi=0;oi<(int)own.size()&&oi<256;oi++)if(!assigned[oi]){
            const Unit& u=o.units[own[oi]];
            for(int j=0;j<(int)o.sites.size()&&j<8;j++)if(need[j]>0){
                int sc=nearSite(o.sites[j],u.pos)*10;
                if(o.sites[j].claim==o.me)sc-=5;
                if(o.sites[j].owner>=0&&o.sites[j].owner!=o.me&&j!=focusSite)sc+=300;
                if(sc<bs){bs=sc;bi=oi;bj=j;}
            }
        }
        if(bi<0)break;task[bi]=bj;assigned[bi]=1;need[bj]--;
    }

    // Move and focus attacks. A unit only gets one final order, except mobile attacks.
    for(int oi=0;oi<(int)own.size()&&oi<256;oi++){
        const Unit& u=o.units[own[oi]];
        if(u.kind==Medic){
            bool heal=false;
            for(auto& ally:o.units)if(ally.team==o.me&&ally.id!=u.id&&isUnitKind(ally.kind)&&
                ally.hp<veteranStat(ally.kind,health[ally.kind],o.mask)&&distance(u.pos,ally.pos)<=2)heal=true;
            if(heal)continue;
        }
        int direct=-1,directScore=100000,moveTarget=-1,moveKind=-1,moveScore=100000;
        if(u.kind!=Medic){
            for(auto& e:o.units)if(e.team!=o.me&&visible[e.pos]){
                int d=distance(u.pos,e.pos),r=rangeOf(u.kind,o.mask);
                int sc=targetScore(o,u.kind,&u,e.kind,e.hp,d);
                if(d<=r&&sc<directScore){directScore=sc;direct=e.id;}
                int approach=d-r;if(approach<0)approach=0;
                int ms=approach*12+sc/4;
                if(d<=r+5&&ms<moveScore){moveScore=ms;moveTarget=e.pos;moveKind=e.kind;moveTarget=e.id;}
            }
            for(auto& b:o.buildings)if(b.team!=o.me&&b.hp>0&&visible[b.pos]){
                int d=distance(u.pos,b.pos),r=rangeOf(u.kind,o.mask)+(radius(b.kind)?1:0);
                int sc=targetScore(o,u.kind,&u,b.kind,b.hp,d);
                if(d<=r&&sc<directScore){directScore=sc;direct=b.id;}
                int approach=std::max(0,d-r);
                int ms=approach*12+sc/4+25;
                if(d<=r+6&&ms<moveScore){moveScore=ms;moveTarget=b.pos;moveKind=b.kind;moveTarget=b.id;}
            }
        }
        if(direct>=0){c.attack(u.id,direct);continue;}
        bool urgent=moveTarget>=0&&(moveKind==Ballista||moveKind==Trebuchet||
                                     moveKind==Gunner||moveKind==Sapper);
        if(moveTarget>=0)for(auto& e:o.units)
            if(e.id==moveTarget&&distance(u.pos,e.pos)<=4)urgent=true;
        if(task[oi]>=0&&task[oi]<(int)o.sites.size()&&!urgent){
            bool goals[2500];fillGoals(walkable,o.sites[task[oi]],goals);
            int second=-1,first=pathFirst(walkable,stop,u,goals,reserved,second,fast(u.kind));
            if(first>=0){c.step(u.id,first,second);reserved[u.pos]=false;reserved[first]=true;
                if(second>=0)reserved[second]=true;continue;}
            if(inSite(o.sites[task[oi]],u.pos))continue;
        }
        if(moveTarget>=0){
            int pos=-1,kind=moveKind;
            for(auto& e:o.units)if(e.id==moveTarget){pos=e.pos;kind=e.kind;break;}
            for(auto& b:o.buildings)if(b.id==moveTarget){pos=b.pos;kind=b.kind;break;}
            bool goals[2500];enemyGoals(walkable,pos,kind,rangeOf(u.kind,o.mask),goals);
            int second=-1;bool fastMove=fast(u.kind);
            int first=pathFirst(walkable,stop,u,goals,reserved,second,fastMove);
            if(first>=0){
                bool mobileAttack=(u.kind==Knight||u.kind==Rider),useSecond=second>=0;
                if(mobileAttack){
                    int r=rangeOf(u.kind,o.mask);
                    bool canAfter=distance(first,pos)<=r+(radius(kind)?1:0);
                    if(second>=0&&u.kind==Knight)
                        canAfter=distance(second,pos)<=r+(radius(kind)?1:0);
                    if(canAfter){
                        c.step_attack(u.id,first,moveTarget,u.kind==Knight?second:-1);
                        useSecond=(u.kind==Knight&&second>=0);
                    }else c.step(u.id,first,u.kind==Scout||u.kind==Rider?second:-1);
                }else c.step(u.id,first,second);
                reserved[u.pos]=false;reserved[first]=true;
                if(useSecond)reserved[second]=true;
                continue;
            }
        }
        // After shrines are secured, gather on the nearest live enemy stronghold.
        int bp=-1,bd=10000;
        for(int i=0;i<(int)o.bases.size()&&i<(int)o.alive.size();i++)if(i!=o.me&&o.alive[i]){
            int d=distance(u.pos,o.bases[i]);if(d<bd){bd=d;bp=o.bases[i];}
        }
        if(bp>=0&&u.kind!=Medic&&bd>rangeOf(u.kind,o.mask)+1){
            bool goals[2500];enemyGoals(walkable,bp,Base,rangeOf(u.kind,o.mask),goals);
            int second=-1,first=pathFirst(walkable,stop,u,goals,reserved,second,fast(u.kind));
            if(first>=0){c.step(u.id,first,second);reserved[u.pos]=false;reserved[first]=true;
                if(second>=0)reserved[second]=true;}
        }
    }

    // Finished defensive buildings focus visible enemies in their firing radius.
    for(auto& b:o.buildings)if(b.team==o.me&&b.left==0&&b.hp>0&&
        (b.kind==Tower||b.kind==Cannon||b.kind==Castle||b.kind==Base)){
        int r=b.kind==Base?(o.age>=3?6:o.age>=2?5:0):ranges[b.kind];
        if((b.kind==Tower||b.kind==Cannon)&&(o.mask&(1<<Powder))&&b.kind==Cannon)r++;
        int best=-1,score=100000;
        for(auto& e:o.units)if(e.team!=o.me&&visible[e.pos]&&distance(b.pos,e.pos)<=r){
            int sc=e.hp*2+distance(b.pos,e.pos)*8+(e.kind==Sapper?-100:0);
            if(sc<score){score=sc;best=e.id;}
        }
        if(best>=0)c.attack(b.id,best);
    }

    int spend=0;
    bool startUpgrade=false;
    int goalCost=o.age==1?280:(o.age==2?520:999999);
    bool prereq=o.age==1?ownCount(o,Barracks)>0:finishedCount(o,Castle)>0;
    if(o.age<3&&o.upgrade==0&&prereq&&o.money>=goalCost){startUpgrade=true;spend+=goalCost;c.upgrade();}
    int bkind=-1,bore=-1,bpos=-1;
    int collectors=ownCount(o,Collector),barracks=ownCount(o,Barracks);
    bool techPending=o.age>=3&&(o.mask&7)!=7;
    int collectorLimit=o.age==1?(ownCount(o,Tower)>0||o.round>=40?2:1):(o.age==2?3:(techPending?3:5));
    if(o.age==2&&finishedCount(o,Castle)>0)collectorLimit=2;
    if(barracks==0&&o.money-spend>=prices[Barracks]){
        bkind=Barracks;bpos=chooseBuild(o,bkind,bore);
    }else if(o.age>=2&&ownCount(o,Castle)==0&&o.money-spend>=prices[Castle]){
        bkind=Castle;bpos=chooseBuild(o,bkind,bore);
    }else if(o.age>=3&&ownCount(o,Academy)==0&&o.money-spend>=prices[Academy]){
        bkind=Academy;bpos=chooseBuild(o,bkind,bore);
    }else if(collectors<collectorLimit&&o.money-spend>=prices[Collector]+((o.age<2&&collectors==0)?40:0)){
        bkind=Collector;bpos=chooseBuild(o,bkind,bore);
    }else if(o.age>=2&&barracks<2&&o.money-spend>=prices[Barracks]+100){
        bkind=Barracks;bpos=chooseBuild(o,bkind,bore);
    }
    if(bpos<0&&bkind==Castle&&o.money-spend>=prices[Collector]&&collectors<5){
        bkind=Collector;bpos=chooseBuild(o,bkind,bore);
    }
    if(bpos<0&&(bkind==Castle||bkind==Academy||bkind==Collector)&&
       barracks<4&&o.money-spend>=prices[Barracks]){
        bkind=Barracks;bpos=chooseBuild(o,bkind,bore);
    }
    if(bpos<0&&(bkind==Academy||bkind==Collector||bkind==Castle)&&o.money-spend>=prices[Workshop]){
        bkind=Workshop;bpos=chooseBuild(o,bkind,bore);
    }
    if(techPending&&ownCount(o,Academy)>0){bkind=-1;bpos=-1;bore=-1;}
    bool nearHomeEnemy=false;
    for(auto& e:o.units)if(e.team!=o.me&&visible[e.pos]){
        for(int i=0;i<(int)o.bases.size()&&i<(int)o.alive.size();i++)
            if(i==o.me&&o.alive[i]&&distance(e.pos,o.bases[i])<=14)nearHomeEnemy=true;
    }
    bool towerTiming=(o.age>=2&&(o.round<15||o.round>=90))||(o.age==1&&o.round>=20&&collectors>=1);
    if((nearHomeEnemy||towerTiming)&&!(techPending&&ownCount(o,Academy)>0)&&
       ownCount(o,Tower)<2&&o.money-spend>=prices[Tower]){
        int tp=home>=0?chooseHomeTower(o,home,Tower):-1;
        if(tp>=0){bkind=Tower;bpos=tp;bore=-1;}
    }
    if(o.age>=3&&(o.mask&7)==7&&ownCount(o,Cannon)==0&&
       o.money-spend>=prices[Cannon]+80){
        int cp=home>=0?chooseHomeTower(o,home,Cannon):-1;
        if(cp>=0){bkind=Cannon;bpos=cp;bore=-1;}
    }
    if(bpos>=0){
        lastBuildIndex=(int)c.orders.size();lastBuildPos=bpos;lastBuildRound=o.round;
        c.build(bkind,bpos,bore);spend+=prices[bkind];
    }else{lastBuildIndex=-1;lastBuildPos=-1;lastBuildRound=o.round;}

    if(o.age>=3&&o.research<0){
        int tech=nextTech(o,collectors);
        if(tech>=0&&o.money-spend>=tech_price(tech)&&o.can_research(tech)){
            c.research(tech);spend+=tech_price(tech);
        }
    }

    int remain=o.money-spend,popRemaining=o.pop;
    static int quotaAge=-1,trained=0;
    if(quotaAge!=o.age){quotaAge=o.age;trained=0;}
    int quota=o.age==1?20:(o.age==2?20:10000);
    int reserve=0,armyGoal=o.age==1?8:16;
    if(o.age==2&&ownCount(o,Castle)==0)armyGoal=8;
    if(!startUpgrade&&o.upgrade==0){
        if(o.age==1)reserve=280;
        else if(o.age==2)reserve=ownCount(o,Castle)>0?520:260;
        else if(o.age>=3){
            if(ownCount(o,Academy)==0)reserve=prices[Academy];
            else{
                int tech=nextTech(o,collectors,o.research);
                if(tech>=0)reserve=tech_price(tech);
            }
        }
    }
    if(reserve>0)armyGoal=8;
    for(auto& b:o.buildings)if(b.team==o.me&&b.hp>0&&b.left==0&&
        (b.kind==Barracks||b.kind==Castle)&&b.queue<1&&remain>=20&&o.pop<o.cap){
        int counts[11]={},total=0,enemyCav=0,enemyRange=0,enemyGuns=0,enemyKnights=0;
        for(auto& e:o.units){
            if(e.team==o.me&&isUnitKind(e.kind)){counts[e.kind]++;total++;}
            if(e.team!=o.me){
                if(e.kind==Knight||e.kind==Rider||e.kind==Scout)enemyCav++;
                if(e.kind==Knight)enemyKnights++;
                if(e.kind==Archer||e.kind==Rider||e.kind==Gunner||e.kind==Ballista||e.kind==Trebuchet)enemyRange++;
                if(e.kind==Gunner)enemyGuns++;
            }
        }
        int kind=Scout;
        if(o.age==1&&counts[Scout]<1&&total<5)kind=Scout;
        else{
            int ratio[11]={};
            if(o.age>=3&&(o.mask&(1<<Powder))){
                if(enemyGuns||enemyRange>enemyCav){
                    ratio[Spear]=5;ratio[Shield]=20;ratio[Archer]=5;ratio[Knight]=15;ratio[Ballista]=15;ratio[Gunner]=30;ratio[Medic]=10;
                }else{ratio[Spear]=15;ratio[Shield]=20;ratio[Archer]=5;ratio[Knight]=15;ratio[Ballista]=10;ratio[Gunner]=30;ratio[Medic]=5;}
            }else if(o.age>=2){
                if(enemyGuns){ratio[Spear]=10;ratio[Shield]=20;ratio[Archer]=0;ratio[Knight]=50;ratio[Ballista]=10;ratio[Medic]=10;}
                else if(enemyKnights>=2){ratio[Spear]=25;ratio[Shield]=10;ratio[Archer]=0;ratio[Knight]=65;}
                else if(enemyCav>enemyRange){ratio[Spear]=60;ratio[Shield]=20;ratio[Archer]=0;ratio[Knight]=20;}
                else if(enemyRange>enemyCav){ratio[Spear]=10;ratio[Shield]=45;ratio[Archer]=5;ratio[Knight]=20;ratio[Ballista]=15;ratio[Medic]=5;}
                else{ratio[Spear]=15;ratio[Shield]=50;ratio[Archer]=5;ratio[Knight]=15;ratio[Ballista]=10;ratio[Medic]=5;}
            }else{
                if(enemyCav>enemyRange){ratio[Spear]=70;ratio[Shield]=20;ratio[Archer]=10;}
                else if(enemyRange>enemyCav){ratio[Spear]=15;ratio[Shield]=70;ratio[Archer]=15;}
                else{ratio[Spear]=45;ratio[Shield]=45;ratio[Archer]=10;}
            }
            int best=100000;
            for(int k=Spear;k<=Gunner;k++)if(ratio[k]>0&&o.unlocked(k)){
                int score=counts[k]*100-total*ratio[k];
                if(score<best){best=score;kind=k;}
            }
        }
        bool emergency=(o.age==1&&popRemaining<armyGoal);
        if(trained<quota&&popRemaining+weight(kind)<=o.cap&&remain>=prices[kind]&&
           (reserve==0||remain>=reserve+prices[kind]||emergency)){
            c.train(b.id,kind);remain-=prices[kind];popRemaining+=weight(kind);trained++;
        }
    }
}
