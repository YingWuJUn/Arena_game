#include "arena_sdk.hpp"
#include <queue>
#include <utility>
using namespace arena;
using namespace std;

struct Pending { int k,p,ore; };
static int bannedSiteUntil[2500],bannedOreUntil[2500],buildBackoff[21],tileVisible[2500];
static vector<Order> previousOrders;
static bool clearPending(int k,int p,int ore,const vector<Pending>& v){
    for(const auto& b:v){
        int gap=distance(p,b.p)-radius(k)-radius(b.k);
        if(gap<=int(radius(k)||radius(b.k)))return false;
        if(k==Collector && ore==b.ore)return false;
    }
    return true;
}
static bool makeBuilding(const Obs& o,Commands& c,int k,int& cash,vector<Pending>& pending,int enemy){
    if(cash<prices[k] || !o.unlocked(k)||buildBackoff[k]>o.round)return false;
    int home=o.bases[o.me],best=-1,bscore=-1000000,checks=0;
    for(int p=0;p<2500;p++){
        if((p%64)==0 && o.round>1 && o.remaining_us()<3000)break;
        if(bannedSiteUntil[p]>o.round)continue;
        if(o.tiles[p]!='.' && o.tiles[p]!='^')continue;
        int dh=distance(home,p);
        if(dh>(k==Academy?30:23))continue;
        if(!clearPending(k,p,-1,pending))continue;
        if(!o.can_build(k,p))continue;
        int score;
        if(k==Castle){
            bool firstCastle=true;
            for(const auto& b:o.buildings)if(b.team==o.me&&b.kind==Castle)firstCastle=false;
            if(firstCastle)score=-5*dh-2*distance(p,enemy);
            else score=-3*distance(p,enemy)-dh;
        }
        else if(k==Tower||k==Cannon){
            int separation=6;
            for(const auto& b:o.buildings)if(b.team==o.me&&(b.kind==Tower||b.kind==Cannon))
                separation=min(separation,distance(p,b.pos));
            score=-5*dh-2*distance(p,enemy)+3*min(6,separation);
        }else if(k==Workshop){
            int near=100;
            for(const auto& b:o.buildings)if(b.team==o.me&&(b.kind==Barracks||b.kind==Castle))near=min(near,distance(p,b.pos));
            score=-8*near-2*dh;
        }else score=-3*dh-distance(p,enemy)/3;
        if(o.tiles[p]=='^')score+=3;
        if(score>bscore){bscore=score;best=p;}
        if((++checks%40)==0&&o.remaining_us()<2200)break;
    }
    if(best<0)return false;
    c.build(k,best); pending.push_back({k,best,-1}); cash-=prices[k];
    return true;
}
static bool makeCollector(const Obs& o,Commands& c,int& cash,vector<Pending>& pending,int enemy){
    if(cash<prices[Collector]||buildBackoff[Collector]>o.round)return false;
    int best=-1,bore=-1,bscore=-1000000;
    int home=o.bases[o.me],checks=0;
    for(const auto& m:o.ores){
        if(m.left==0||m.owner>=0)continue;
        if(!valid(m.pos)||bannedOreUntil[m.pos]>o.round)continue;
        if(m.owner==-2&&!tileVisible[m.pos])continue;
        for(int p:neighbors(m.pos)){
            if(!clearPending(Collector,p,m.pos,pending))continue;
            if(!o.can_build(Collector,p,m.pos))continue;
            int score=(o.tiles[m.pos]=='*'?55:30)-distance(home,p)*2;
            score+=min(15,distance(enemy,p));
            if(m.left>0)score+=min(12,m.left/100);
            if(score>bscore){bscore=score;best=p;bore=m.pos;}
        }
        if((++checks%20)==0&&o.remaining_us()<2500)break;
    }
    if(best<0)return false;
    c.build(Collector,best,bore); pending.push_back({Collector,best,bore});cash-=prices[Collector];
    return true;
}
static bool futureCollectorSite(const Obs& o,int p,int ore,const vector<Pending>& pending){
    if(!valid(p)||(o.tiles[p]!='.'&&o.tiles[p]!='^')||!clearPending(Collector,p,ore,pending))return false;
    for(const auto& s:o.sites)if(distance(p,s.pos)<=1||
       (valid(s.second)&&distance(p,s.second)<=1))return false;
    for(const auto& u:o.units)if(u.pos==p)return false;
    for(const auto& b:o.buildings){
        int gap=distance(p,b.pos)-radius(b.kind);
        if(gap<=int(radius(b.kind)))return false;
        if(b.kind==Collector&&b.ore==ore)return false;
        if(b.team!=o.me&&gap<=(b.kind==Wall?3:9))return false;
    }
    return true;
}
static bool makeOutpost(const Obs& o,Commands& c,int& cash,vector<Pending>& pending,int home){
    if(cash<prices[Beacon]||buildBackoff[Beacon]>o.round)return false;
    vector<pair<int,int>> ores;
    for(int i=0;i<(int)o.ores.size();i++){
        const auto& m=o.ores[i];
        if(!valid(m.pos)||m.left==0||m.owner>=0||bannedOreUntil[m.pos]>o.round)continue;
        int score=distance(home,m.pos)*3+(m.owner==-2?10:0)-(o.tiles[m.pos]=='*'?8:0);
        ores.push_back({score,i});
    }
    sort(ores.begin(),ores.end());
    int probes=0;
    for(const auto& oi:ores){
        const auto& m=o.ores[oi.second];
        for(int q:neighbors(m.pos)){
            if(!futureCollectorSite(o,q,m.pos,pending))continue;
            int qx=q%50,qy=q/50,best=-1,bestD=100;
            for(int dy=-5;dy<=5;dy++)for(int dx=-5;dx<=5;dx++){
                int x=qx+dx,y=qy+dy;
                if(x<0||x>=50||y<0||y>=50)continue;
                int p=y*50+x,d=distance(p,q);
                if(d<1||d>5||d>=bestD||bannedSiteUntil[p]>o.round)continue;
                if(o.tiles[p]!='.'&&o.tiles[p]!='^')continue;
                if(!clearPending(Beacon,p,-1,pending))continue;
                probes++;
                if(o.can_build(Beacon,p)){best=p;bestD=d;}
                if((probes%32)==0&&o.remaining_us()<3500)break;
            }
            if(best>=0){
                c.build(Beacon,best);pending.push_back({Beacon,best,-1});cash-=prices[Beacon];
                return true;
            }
            if(probes>1000||o.remaining_us()<3500)return false;
        }
    }
    return false;
}
static bool makeAcademyOutpost(const Obs& o,Commands& c,int& cash,
                               vector<Pending>& pending,int home){
    if(cash<prices[Beacon]||buildBackoff[Beacon]>o.round)return false;
    vector<pair<int,int>> sites;
    for(int q=0;q<2500;q++){
        if((q%64)==0&&o.remaining_us()<4500)break;
        if(o.tiles[q]!='.'&&o.tiles[q]!='^')continue;
        int dh=distance(q,home);
        if(dh>30||neighbors(q).size()!=6||!clearPending(Academy,q,-1,pending))continue;
        bool okay=true;
        for(int p:neighbors(q))if(o.tiles[p]!='.'&&o.tiles[p]!='^'){okay=false;break;}
        if(!okay)continue;
        for(const auto& s:o.sites)if(distance(q,s.pos)<=2||
           (valid(s.second)&&distance(q,s.second)<=2)){okay=false;break;}
        if(!okay)continue;
        for(const auto& u:o.units)if(distance(q,u.pos)<=1){okay=false;break;}
        if(!okay)continue;
        int reach=100;
        for(const auto& b:o.buildings){
            int gap=distance(q,b.pos)-1-radius(b.kind);
            if(gap<=1||(b.team!=o.me&&gap<=(b.kind==Wall?3:9))){okay=false;break;}
            if(b.team==o.me&&b.left==0&&extends(b.kind))reach=min(reach,gap);
        }
        if(!okay||reach<=5||reach>11)continue;
        sites.push_back({dh*3+reach,q});
    }
    sort(sites.begin(),sites.end());
    int probes=0;
    for(const auto& item:sites){
        int q=item.second,x0=q%50,y0=q/50;
        for(int dy=-6;dy<=6;dy++)for(int dx=-6;dx<=6;dx++){
            int x=x0+dx,y=y0+dy;if(x<0||x>=50||y<0||y>=50)continue;
            int p=y*50+x,d=distance(p,q);
            if(d<3||d>6||bannedSiteUntil[p]>o.round)continue;
            if(o.tiles[p]!='.'&&o.tiles[p]!='^')continue;
            if(!clearPending(Beacon,p,-1,pending))continue;
            probes++;
            if(o.can_build(Beacon,p)){
                c.build(Beacon,p);pending.push_back({Beacon,p,-1});cash-=prices[Beacon];return true;
            }
            if(probes>=900||o.remaining_us()<3500)return false;
        }
    }
    return false;
}
static int passable[2500],occupied[2500],reserved[2500],field[7][2500];
static void buildField(const Obs& o,int idx,const vector<int>& targets){
    int q[2500],head=0,tail=0;
    fill(field[idx],field[idx]+2500,10000);
    for(int p=0;p<2500;p++){
        if((p%128)==0&&o.remaining_us()<2000)return;
        if(!passable[p])continue;
        bool source=false;
        for(int t:targets)if(valid(t)&&distance(p,t)<=2){source=true;break;}
        if(source){field[idx][p]=0;q[tail++]=p;}
    }
    while(head<tail){
        if((head%128)==0&&o.remaining_us()<1800)return;
        int p=q[head++];
        for(int x:neighbors(p))if(passable[x]&&field[idx][x]>field[idx][p]+1){
            field[idx][x]=field[idx][p]+1;q[tail++]=x;
        }
    }
}
static bool stops(const Obs& o,int p){
    if(o.tiles[p]=='~'||o.tiles[p]=='T')return true;
    for(const auto& b:o.buildings)if(b.pos==p&&b.team==o.me&&b.kind==Wall&&b.left==0)return true;
    return false;
}
static int unitRange(const Obs& o,const Unit& u){
    int r=arena::ranges[u.kind];
    if((o.mask&(1<<Powder))&&(u.kind==Archer||u.kind==Rider||u.kind==Gunner))r++;
    return r;
}
void act(const Obs& o,Commands& c){
    if(o.me<0||o.me>=(int)o.bases.size()||o.tiles.size()<2500)return;
    for(const auto& issue:o.issues){
        if(issue.index<0||issue.index>=(int)previousOrders.size())continue;
        if(issue.reason!=Problem::BadSite&&issue.reason!=Problem::DuplicateBuild&&issue.reason!=Problem::Conflict)continue;
        const auto& order=previousOrders[issue.index];
        if(order.op!=4)continue;
        if(order.a>=0&&order.a<=Cannon)buildBackoff[order.a]=o.round+8;
        if(valid(order.b)){
            int x=order.b%50,y=order.b/50;
            for(int dy=-4;dy<=4;dy++)for(int dx=-4;dx<=4;dx++){
                int nx=x+dx,ny=y+dy;if(nx<0||nx>=50||ny<0||ny>=50)continue;
                int p=ny*50+nx;if(distance(p,order.b)<=4)bannedSiteUntil[p]=o.round+90;
            }
        }
        if(order.a==Collector&&valid(order.c))bannedOreUntil[order.c]=o.round+120;
    }
    fill(tileVisible,tileVisible+2500,0);
    for(int p:o.visible)if(valid(p))tileVisible[p]=1;
    int home=o.bases[o.me],enemy=home,nearest=999;
    bool ffa=o.bases.size()>2;
    for(int i=0;i<(int)o.bases.size()&&i<(int)o.alive.size();i++)if(i!=o.me&&o.alive[i]){
        int d=distance(home,o.bases[i]);
        if(d<nearest){nearest=d;enemy=o.bases[i];}
    }
    int bc[21]={},complete[21]={},uc[11]={};
    vector<Unit> mine,foes;
    vector<Building> enemyBuildings;
    for(const auto& b:o.buildings){
        if(b.team==o.me&&b.kind>=Base&&b.kind<=Cannon){
            bc[b.kind]++;if(b.left==0)complete[b.kind]++;
        }else if(b.team!=o.me)enemyBuildings.push_back(b);
    }
    for(const auto& u:o.units){
        if(u.team==o.me){mine.push_back(u);if(u.kind>=0&&u.kind<=Trebuchet)uc[u.kind]++;}
        else foes.push_back(u);
    }
    int activeCollectors=0;
    for(const auto& b:o.buildings)if(b.team==o.me&&b.kind==Collector){
        bool depleted=false;
        for(const auto& m:o.ores)if(m.pos==b.ore&&m.left==0){depleted=true;break;}
        if(!depleted)activeCollectors++;
    }
    int cash=o.money;
    bool threatened=false,underSiege=false;
    int defenseEnemy=enemy,defenseDistance=999;
    for(const auto& e:foes){
        int d=distance(e.pos,home);
        if(d<=13)threatened=true;
        if(d<=11&&(e.kind==Ballista||e.kind==Trebuchet))underSiege=true;
        if(d<defenseDistance){defenseDistance=d;defenseEnemy=e.pos;}
    }
    if(!threatened)defenseEnemy=enemy;
    vector<Pending> pending;
    if(o.upgrade==0){
        if(o.age==1&&cash>=280){c.upgrade();cash-=280;}
        else if(o.age==2&&complete[Castle]&&cash>=520){c.upgrade();cash-=520;}
    }
    static int age3Since=0;
    if(o.age>=3&&age3Since==0)age3Since=o.round;
    int enemyArchers=0,enemyKnights=0;
    for(const auto& e:foes){
        if(e.kind==Archer||e.kind==Rider)enemyArchers++;
        if(e.kind==Knight)enemyKnights++;
    }
    bool powderFirst=(uc[Knight]<3&&mine.size()<8)||
                     (enemyArchers>=5&&enemyArchers>=enemyKnights*2);
    int techPlan=-1;
    if(!(o.mask&(1<<Powder))&&powderFirst)techPlan=Powder;
    else if(!(o.mask&(1<<Veterans)))techPlan=Veterans;
    else if(!(o.mask&(1<<Powder)))techPlan=Powder;
    else if(!(o.mask&(1<<Mining)))techPlan=Mining;
    bool techEmergency=threatened&&mine.size()<8&&o.age>=3&&o.round<age3Since+60;
    bool startedResearch=false;
    if(o.age==3&&complete[Academy]&&o.research<0){
        int tech=techPlan;
        if(techEmergency)tech=-1;
        if(tech==Mining&&(activeCollectors<3||o.round>550)&&cash<350)tech=-1;
        if(tech>=0&&cash>=tech_price(tech)&&o.can_research(tech)){
            c.research(tech);cash-=tech_price(tech);startedResearch=true;
        }
    }
    if(bc[Barracks]==0&&cash>=prices[Barracks]){
        if(makeBuilding(o,c,Barracks,cash,pending,enemy))bc[Barracks]++;
    }
    if(o.age>=2&&bc[Castle]==0&&cash>=prices[Castle]){
        if(makeBuilding(o,c,Castle,cash,pending,defenseEnemy))bc[Castle]++;
    }
    static int lastAcademyOutpost=-100;
    if(o.age>=3&&bc[Academy]==0&&cash>=prices[Academy]&&!techEmergency){
        if(makeBuilding(o,c,Academy,cash,pending,enemy))bc[Academy]++;
        else if(complete[Beacon]==bc[Beacon]&&bc[Beacon]<8&&
                o.round-lastAcademyOutpost>=15&&o.remaining_us()>4500){
            lastAcademyOutpost=o.round;
            if(makeAcademyOutpost(o,c,cash,pending,home))bc[Beacon]++;
        }
    }
    int researchReserve=0;
    if(o.age>=3&&o.research<0&&!startedResearch&&(o.mask&7)!=7){
        if(bc[Academy]==0)researchReserve=prices[Academy];
        else if(techPlan>=0)researchReserve=tech_price(techPlan);
    }
    if(techEmergency)researchReserve=0;
    if((o.mask&6)==6&&!(o.mask&(1<<Mining))&&(activeCollectors<3||o.round>550))researchReserve=0;
    int targetCollectors=o.age==1?(o.upgrade>0?6:4):8;
    if(o.age>=2&&bc[Castle]==0)targetCollectors=4;
    bool needExpansion=false;
    for(int i=0;i<2&&activeCollectors<targetCollectors&&cash>=prices[Collector]+researchReserve;i++){
        if(makeCollector(o,c,cash,pending,enemy)){bc[Collector]++;activeCollectors++;}
        else{needExpansion=true;break;}
    }
    if(needExpansion&&((o.age==1&&o.upgrade>0&&bc[Collector]>=3&&(!ffa||bc[Tower]>0))||
       (o.age>=2&&bc[Castle]>0))&&o.round<650&&bc[Beacon]<4&&
       complete[Beacon]==bc[Beacon]&&cash>=prices[Beacon]+researchReserve){
        if(makeOutpost(o,c,cash,pending,home))bc[Beacon]++;
    }
    if(bc[Tower]==0&&o.round<140&&bc[Collector]>=3&&cash>=prices[Tower]+researchReserve){
        if(makeBuilding(o,c,Tower,cash,pending,defenseEnemy))bc[Tower]++;
    }
    if(o.age>=2&&bc[Castle]>0&&bc[Workshop]==0&&cash>=260+researchReserve){
        if(makeBuilding(o,c,Workshop,cash,pending,enemy))bc[Workshop]++;
    }
    if(bc[Barracks]>0&&o.pop+6>=o.cap&&cash>=prices[Barracks]+60+researchReserve){
        if(makeBuilding(o,c,Barracks,cash,pending,enemy))bc[Barracks]++;
    }
    if(o.age>=3&&bc[Castle]<2&&cash>=550+researchReserve){
        if(makeBuilding(o,c,Castle,cash,pending,enemy))bc[Castle]++;
    }
    int army=(int)mine.size();
    static bool commitAge3=false;
    static int lastSavingTrain=-100;
    if(o.age==2&&army>=18)commitAge3=true;
    bool saving=(o.upgrade==0&&o.age<3);
    if(ffa&&o.age==2&&!commitAge3&&bc[Castle]>0)saving=false;
    int usedPop=o.pop;
    static int lastScoutOrder=-1000;
    bool missingShrine=false;int enemyShrines=0;
    for(const auto& s:o.sites){
        if(s.owner!=o.me)missingShrine=true;
        if(s.owner>=0&&s.owner!=o.me)enemyShrines++;
    }
    bool scoutQueued=false;
    for(const auto& b:o.buildings)if(b.team==o.me&&b.training==Scout&&b.queue>0)scoutQueued=true;
    for(const auto& b:o.buildings){
        if(b.team!=o.me||b.left||!(b.kind==Barracks||b.kind==Castle)||b.queue>=2)continue;
        if(usedPop>=o.cap)break;
        int trainInterval=(o.age==1?7:9);
        if(threatened&&army<10)trainInterval=4;
        if(saving&&o.round-lastSavingTrain<trainInterval)continue;
        int k=Spear;
        int arrows=0,cavalry=0;
        for(const auto& e:foes){
            if(e.kind==Archer||e.kind==Rider)arrows++;
            if(e.kind==Knight)cavalry+=2;
            else if(e.kind==Rider)cavalry++;
        }
        int fronts=uc[Shield]+uc[Spear];
        int shieldShare=(cavalry>0&&cavalry*2>=arrows?3:5);
        int infantry=(fronts==0||uc[Shield]*6<fronts*shieldShare?Shield:Spear);
        if(o.age==1){
            if(uc[Scout]<1&&o.round<80)k=Scout;
            else k=infantry;
        }else if(b.kind==Castle){
            if(o.age>=3&&army>=(ffa?18:18)&&uc[Trebuchet]<2)k=Trebuchet;
            else if(o.age==2&&army>=12&&uc[Ballista]<1)k=Ballista;
            else k=Knight;
        }else{
            if(uc[Medic]*6<army&&army>=6)k=Medic;
            else if((o.mask&(1<<Powder))&&fronts*3>=army)k=Gunner;
            else if(o.age==2&&army>=8&&uc[Rider]*5<army&&uc[Knight]>=1)k=Rider;
            else k=infantry;
        }
        if((ffa||enemyShrines>=2)&&b.kind==Barracks&&o.round>=80&&o.round-lastScoutOrder>=35&&
           uc[Scout]==0&&!scoutQueued&&!threatened&&army>=6&&missingShrine)k=Scout;
        if(!o.unlocked(k))k=Spear;
        if(usedPop+weight(k)>o.cap)continue;
        if(cash<prices[k])continue;
        if(cash-prices[k]<researchReserve&&!(threatened&&army<8&&(o.round+b.id)%12==0))continue;
        c.train(b.id,k);cash-=prices[k];uc[k]++;usedPop+=weight(k);
        if(k==Scout){lastScoutOrder=o.round;scoutQueued=true;}
        if(saving)lastSavingTrain=o.round;
        if((int)c.orders.size()>460)break;
    }
    for(const auto& b:o.buildings){
        if(b.team!=o.me||b.left||!(b.kind==Tower||b.kind==Castle||b.kind==Cannon))continue;
        int r=arena::ranges[b.kind];
        if((o.mask&(1<<Powder))&&(b.kind==Tower||b.kind==Castle))r++;
        int target=-1,best=-1;
        for(const auto& e:foes){
            if(distance(b.pos,e.pos)>r)continue;
            int value=0;
            if(e.kind==Trebuchet)value=3000;
            else if(e.kind==Ballista)value=2000;
            else if(e.kind==Sapper)value=1000;
            if(value>0){value+=max(0,300-e.hp);if(value>best){best=value;target=e.id;}}
        }
        if(target>=0)c.attack(b.id,target);
    }
    for(int p=0;p<2500;p++){
        passable[p]=walkableTerrain(o.tiles[p])?1:0;
        occupied[p]=0;reserved[p]=0;
    }
    for(int i=0;i<(int)o.bases.size()&&i<(int)o.alive.size();i++)if(o.alive[i]){
        int p=o.bases[i];if(valid(p)){passable[p]=0;for(int q:neighbors(p))passable[q]=0;}
    }
    for(const auto& b:o.buildings){
        if(!valid(b.pos))continue;
        if(b.kind==Wall&&b.team==o.me&&b.left==0)continue;
        passable[b.pos]=0;
        if(radius(b.kind))for(int q:neighbors(b.pos))passable[q]=0;
    }
    for(const auto& b:pending){
        passable[b.p]=0;
        if(radius(b.k))for(int q:neighbors(b.p))passable[q]=0;
    }
    for(const auto& u:o.units)if(valid(u.pos))occupied[u.pos]=1;
    int siteCount=min(3,(int)o.sites.size());
    for(int s=0;s<siteCount;s++){
        vector<int> targets={o.sites[s].pos};
        if(valid(o.sites[s].second))targets.push_back(o.sites[s].second);
        buildField(o,s,targets);
    }
    buildField(o,3,vector<int>{enemy});
    if(army>=12)buildField(o,5,vector<int>{home});
    if(threatened){
        int tp=-1,td=999;
        for(const auto& e:foes){int d=distance(home,e.pos);if(d<td){td=d;tp=e.pos;}}
        if(valid(tp))buildField(o,4,vector<int>{tp});
    }
    static bool rallyMode=false;
    int rallyPos=home,rallyDist=999;
    for(const auto& b:o.buildings)if(b.team==o.me&&b.kind==Castle&&b.left==0){
        int d=distance(home,b.pos);if(d<rallyDist){rallyDist=d;rallyPos=b.pos;}
    }
    if(!ffa&&o.age>=2&&o.round>120&&army<10&&enemyShrines>=2&&rallyDist<999)rallyMode=true;
    if(ffa||army>=20||o.round>=560||rallyDist==999)rallyMode=false;
    if(rallyMode)buildField(o,6,vector<int>{rallyPos});
    int primary=-1,secondary=-1,primaryPressure=0;
    int siteScores[3]={10000,10000,10000};
    for(int s=0;s<siteCount;s++){
        const auto& site=o.sites[s];
        int d=distance(home,site.pos);
        if(valid(site.second))d=min(d,distance(home,site.second));
        int score=d*2;
        if(site.owner==o.me)score-=18;
        if(site.owner>=0&&site.owner!=o.me){
            int owned=0;for(const auto& other:o.sites)if(other.owner==site.owner)owned++;
            if(owned>=2)score-=8;
        }
        int nearby=0;
        for(const auto& e:foes)if(distance(e.pos,site.pos)<=6||
             (valid(site.second)&&distance(e.pos,site.second)<=6))nearby++;
        score+=min(18,nearby*2);
        for(const auto& b:enemyBuildings){
            int bd=distance(b.pos,site.pos);
            if(valid(site.second))bd=min(bd,distance(b.pos,site.second));
            if(bd<=7&&(b.kind==Castle||b.kind==Cannon))score+=24;
            else if(bd<=7&&b.kind==Tower)score+=10;
        }
        for(const auto& m:o.last_seen)if(o.round-m.round<=35&&
            (m.kind==Castle||m.kind==Cannon||m.kind==Tower)){
            int bd=distance(m.pos,site.pos);
            if(valid(site.second))bd=min(bd,distance(m.pos,site.second));
            if(bd<=7)score+=(m.kind==Tower?10:24);
        }
        siteScores[s]=score;
    }
    static int savedPrimary=-1,nextSiteChoice=0;
    if(ffa&&savedPrimary>=0&&savedPrimary<siteCount&&o.round<nextSiteChoice)primary=savedPrimary;
    else{
        for(int s=0;s<siteCount;s++)if(primary<0||siteScores[s]<siteScores[primary])primary=s;
        savedPrimary=primary;nextSiteChoice=o.round+30;
    }
    for(int s=0;s<siteCount;s++)if(s!=primary&&(secondary<0||siteScores[s]<siteScores[secondary]))secondary=s;
    if(primary>=0)for(const auto& e:foes){
        if(distance(e.pos,o.sites[primary].pos)<=7||
          (valid(o.sites[primary].second)&&distance(e.pos,o.sites[primary].second)<=7))primaryPressure++;
    }
    int primaryCap=army;
    if(primary>=0&&secondary>=0&&army>=10&&o.sites[primary].owner==o.me&&primaryPressure==0)
        primaryCap=max(3,army/3);
    else if(army>=22&&primaryPressure<4)primaryCap=max(10,army*2/3);
    vector<int> goals(mine.size(),3);
    static int guardIds[2]={-1,-1};
    int guardCount=ffa?(army>=28?1:0):(army>=12?2:0);
    if(!ffa&&enemyShrines>=2&&!threatened)guardCount=min(guardCount,1);
    for(int j=0;j<2;j++){
        bool exists=false;
        for(const auto& u:mine)if(u.id==guardIds[j]&&u.kind==Knight)exists=true;
        if(!exists||j>=guardCount)guardIds[j]=-1;
        if(guardIds[j]<0&&j<guardCount){
            int d=1000,id=-1;
            for(const auto& u:mine)if(u.kind==Knight&&u.id!=guardIds[1-j]){
                int nd=distance(home,u.pos);
                if(nd<d){d=nd;id=u.id;}
            }
            guardIds[j]=id;
        }
    }
    int load[3]={0,0,0};
    int capPerSite=army<20?4:(army<45?6:8);
    for(int i=0;i<(int)mine.size();i++){
        const auto& u=mine[i];
        if(threatened&&distance(u.pos,home)<=25&&u.kind!=Scout&&
           (!rallyMode||defenseDistance<=9||underSiege)){goals[i]=4;continue;}
        if(rallyMode&&u.kind!=Scout){goals[i]=6;continue;}
        if((u.id==guardIds[0]||u.id==guardIds[1])&&army>=12){goals[i]=5;continue;}
        if(u.kind==Scout&&o.round>80&&(ffa||enemyShrines>=2)){
            int best=-1,bestScore=100000;
            for(int t=0;t<siteCount;t++){
                int score=field[t][u.pos];
                if(o.sites[t].owner==o.me)score+=60;
                else if(o.sites[t].owner<0)score-=5;
                for(const auto& e:foes){
                    int d=distance(e.pos,o.sites[t].pos);
                    if(valid(o.sites[t].second))d=min(d,distance(e.pos,o.sites[t].second));
                    if(d<=6)score+=12;
                }
                for(const auto& b:enemyBuildings)if(b.kind==Castle||b.kind==Cannon||b.kind==Tower){
                    int d=distance(b.pos,o.sites[t].pos);
                    if(valid(o.sites[t].second))d=min(d,distance(b.pos,o.sites[t].second));
                    if(d<=7)score+=20;
                }
                if(score<bestScore){bestScore=score;best=t;}
            }
            if(best>=0){goals[i]=best;load[best]++;continue;}
        }
        if(ffa&&primary>=0){
            int s=(secondary>=0&&load[primary]>=primaryCap)?secondary:primary;
            goals[i]=s;load[s]++;continue;
        }
        if((u.kind==Ballista||u.kind==Trebuchet)&&army>=14)continue;
        int best=-1,bestscore=1000000;
        for(int s=0;s<siteCount;s++){
            int pressure=0;
            for(const auto& e:foes)if(distance(e.pos,o.sites[s].pos)<=5||
                (valid(o.sites[s].second)&&distance(e.pos,o.sites[s].second)<=5))pressure++;
            int maxLoad=capPerSite+min(8,pressure*2);
            if(load[s]>=maxLoad)continue;
            int d=field[s][u.pos];
            if(d>=10000)d=distance(u.pos,o.sites[s].pos)+20;
            int score=3*d+load[s]*14;
            if(o.sites[s].owner!=o.me)score-=8;
            if(score<bestscore){bestscore=score;best=s;}
        }
        if(best>=0){goals[i]=best;load[best]++;}
    }
    vector<int> order;
    for(int i=0;i<(int)mine.size();i++)order.push_back(i);
    sort(order.begin(),order.end(),[&](int a,int b){
        return field[goals[a]][mine[a].pos]<field[goals[b]][mine[b].pos];
    });
    vector<int> plannedDamage(foes.size(),0);
    for(int index:order){
        if(o.remaining_us()<1000||c.orders.size()>490)break;
        const Unit& u=mine[index];
        if(u.kind<0||u.kind>Trebuchet||!valid(u.pos))continue;
        int range=unitRange(o,u);
        if(u.kind==Medic){
            bool heal=false;
            for(const auto& f:mine)if(f.id!=u.id&&distance(u.pos,f.pos)<=2&&
                f.hp<veteranStat(f.kind,health[f.kind],o.mask)){heal=true;break;}
            if(heal)continue;
        }
        int foe=-1,fd=10000;
        for(int j=0;j<(int)foes.size();j++){
            int d=distance(u.pos,foes[j].pos);
            if(d<fd){fd=d;foe=j;}
        }
        if(u.kind==Gunner&&u.ready>0&&foe>=0&&fd<=4){
            int escape=-1,best=fd*20+(o.tiles[u.pos]=='^'?4:0)+(o.tiles[u.pos]=='T'?4:0);
            for(int p:neighbors(u.pos)){
                if(!passable[p]||occupied[p]||reserved[p])continue;
                int d=distance(p,foes[foe].pos);if(d>range||d<fd)continue;
                int score=d*20+(o.tiles[p]=='^'?4:0)+(o.tiles[p]=='T'?4:0);
                if(score>best){best=score;escape=p;}
            }
            if(escape>=0){
                occupied[u.pos]=0;occupied[escape]=1;reserved[escape]=1;
                c.step(u.id,escape);continue;
            }
        }
        if(u.kind==Scout&&foe>=0&&fd<=4){
            int first=-1,best=fd*30;
            for(int p:neighbors(u.pos)){
                if(!passable[p]||occupied[p]||reserved[p])continue;
                int md=100;for(const auto& e:foes)md=min(md,distance(p,e.pos));
                int score=md*30-field[goals[index]][p]/5;
                if(score>best){best=score;first=p;}
            }
            if(first>=0){
                int second=-1;
                if(!stops(o,first)){
                    int md=100;for(const auto& e:foes)md=min(md,distance(first,e.pos));
                    int best2=md*30-field[goals[index]][first]/5;
                    for(int p:neighbors(first)){
                        if(!passable[p]||occupied[p]||reserved[p]||p==u.pos)continue;
                        int near=100;for(const auto& e:foes)near=min(near,distance(p,e.pos));
                        int score=near*30-field[goals[index]][p]/5;
                        if(score>best2){best2=score;second=p;}
                    }
                }
                occupied[u.pos]=0;reserved[first]=1;
                occupied[second>=0?second:first]=1;if(second>=0)reserved[second]=1;
                c.step(u.id,first,second);continue;
            }
        }
        bool canHit=foe>=0&&range>0&&fd<=range;
        if(u.kind==Trebuchet&&fd<4){
            canHit=false;
            for(int j=0;j<(int)foes.size();j++){
                int d=distance(u.pos,foes[j].pos);
                if(d>=4&&d<=range){foe=j;fd=d;canHit=true;break;}
            }
        }
        if(canHit&&u.kind==Rider&&fd<=2){
            int retreat=-1,best=-100000;
            for(int p:neighbors(u.pos)){
                if(!passable[p]||occupied[p]||reserved[p]||distance(p,foes[foe].pos)>range)continue;
                int md=100;for(const auto& e:foes)md=min(md,distance(p,e.pos));
                if(md<=fd)continue;
                int score=md*20+(o.tiles[p]=='^'?5:0)+(o.tiles[p]=='T'?4:0)-distance(p,home)/4;
                if(score>best){best=score;retreat=p;}
            }
            if(retreat>=0){
                occupied[u.pos]=0;occupied[retreat]=1;reserved[retreat]=1;
                c.step_attack(u.id,retreat,foes[foe].id);continue;
            }
        }
        if(canHit){
            int chosen=-1,bestScore=-1;
            int power=combatPower(u.kind,o.mask);
            for(int j=0;j<(int)foes.size();j++){
                const auto& v=foes[j];int d=distance(u.pos,v.pos);
                if(d>range||(u.kind==Trebuchet&&d<4))continue;
                int hp=v.hp-plannedDamage[j];
                if(hp<=0)continue;
                int dmg=counterDamage(u.kind,v.kind,power);
                if((u.kind==Archer||u.kind==Rider)&&v.kind==Shield)dmg=max(1,dmg/2);
                if((u.kind==Archer||u.kind==Rider||u.kind==Gunner)&&o.tiles[v.pos]=='T')dmg=max(1,dmg*4/5);
                int danger=combatPower(v.kind,0);
                if(v.kind==Gunner||v.kind==Trebuchet)danger/=2;
                if(v.kind==Medic)danger=16;
                if(threatened&&(v.kind==Ballista||v.kind==Trebuchet)&&distance(v.pos,home)<=12)danger+=100;
                int score=(danger+12)*max(1,dmg)*100/max(1,hp);
                if(score>bestScore){bestScore=score;chosen=j;}
            }
            if(chosen<0)chosen=foe;
            c.attack(u.id,foes[chosen].id);
            if(u.ready==0&&((u.kind!=Ballista&&u.kind!=Trebuchet)||
                u.stationary>=(u.kind==Trebuchet?2:1)))
                plannedDamage[chosen]+=max(1,counterDamage(u.kind,foes[chosen].kind,power));
            continue;
        }
        bool canHitBuilding=false;
        if(range>0&&(foe<0||fd>7)&&goals[index]!=6){
            for(const auto& b:enemyBuildings){
                int d=distance(u.pos,b.pos)-radius(b.kind);
                if(d<=range&&(u.kind!=Trebuchet||d>=4)){canHitBuilding=true;break;}
            }
        }
        if(canHitBuilding)continue;
        int goal=goals[index];
        if(threatened&&u.kind==Knight){
            int siege=-1,sd=8;
            for(int j=0;j<(int)foes.size();j++)if((foes[j].kind==Ballista||foes[j].kind==Trebuchet)&&
                distance(foes[j].pos,home)<=12){
                int d=distance(u.pos,foes[j].pos);if(d<sd){sd=d;siege=j;}
            }
            if(siege>=0){foe=siege;fd=sd;}
        }
        if(foe>=0&&fd<=7&&u.kind!=Medic&&u.kind!=Scout&&u.kind!=Ballista&&u.kind!=Trebuchet&&
           goals[index]!=6&&!(threatened&&distance(u.pos,home)<=16)){
            int support=0,threat=0;
            for(const auto& ally:mine)if(distance(u.pos,ally.pos)<=4){
                int value=ally.hp;
                if(ally.kind==Medic)value=value*3/2;
                support+=value;
            }
            for(const auto& e:foes)if(distance(u.pos,e.pos)<=6){
                int value=e.hp;
                if(e.kind==Spear&&u.kind==Knight)value=value*3/2;
                if(e.kind==Medic)value=value*3/2;
                threat+=value;
            }
            if(support*10<threat*8){
                if(fd>=4)continue;
                int escape=-1,escore=-100000;
                for(int p:neighbors(u.pos)){
                    if(!passable[p]||occupied[p]||reserved[p])continue;
                    int ed=distance(p,foes[foe].pos);
                    if(ed<=fd)continue;
                    int score=ed*30-distance(p,home);
                    if(score>escore){escore=score;escape=p;}
                }
                if(escape>=0){
                    occupied[u.pos]=0;occupied[escape]=1;reserved[escape]=1;
                    c.step(u.id,escape);continue;
                }
                continue;
            }
        }
        bool local=(foe>=0&&fd<=7&&u.kind!=Medic&&u.kind!=Trebuchet&&u.kind!=Scout&&
                    (goal!=6||distance(foes[foe].pos,rallyPos)<=5));
        if(u.kind==Medic&&foe>=0&&fd<=2)continue;
        int baseValue=local?distance(u.pos,foes[foe].pos)*2:field[goal][u.pos]*2;
        if(!local&&baseValue==0)continue;
        int first=-1,best=100000;
        for(int p:neighbors(u.pos)){
            if(!passable[p]||occupied[p]||reserved[p])continue;
            int v=local?distance(p,foes[foe].pos)*2:field[goal][p]*2;
            if(v>=20000)continue;
            if(o.tiles[p]=='~'||o.tiles[p]=='T')v++;
            if(v<best){best=v;first=p;}
        }
        if(first<0||best>baseValue+1)continue;
        int second=-1;
        if(fast(u.kind)&&!stops(o,first)&&!(u.kind==Rider&&foe>=0&&fd<=5)){
            int best2=local?distance(first,foes[foe].pos)*2:field[goal][first]*2;
            for(int p:neighbors(first)){
                if(!passable[p]||occupied[p]||reserved[p]||p==u.pos)continue;
                int v=local?distance(p,foes[foe].pos)*2:field[goal][p]*2;
                if(v<best2){best2=v;second=p;}
            }
        }
        occupied[u.pos]=0;
        reserved[first]=1;
        occupied[second>=0?second:first]=1;
        if(second>=0)reserved[second]=1;
        int end=second>=0?second:first;
        if((u.kind==Knight||u.kind==Rider)&&foe>=0&&
            distance(end,foes[foe].pos)<=(u.kind==Knight?1:range)&&
            !(u.kind==Rider&&second>=0))
            c.step_attack(u.id,first,foes[foe].id,second);
        else c.step(u.id,first,second);
    }
    previousOrders=c.orders;
}
