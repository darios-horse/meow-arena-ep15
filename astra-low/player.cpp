#include "fight.hpp"
#include <chrono>
#include <cmath>
#include <algorithm>
#include <array>
using namespace fight;
using namespace std;
using Time=chrono::steady_clock;

struct Bot {
    static const int SKILL=K_BLINK;
    Config c;
    int me,n,boss,alive,foes,focus;
    bool alone=false, crowded=false,watched=false;
    bool ally[MAXP],ffa,teamplay,solo,lead;
    int cap[MAXP],start[MAXP];
    vector<Obs> hist;
    vector<Action> keys;
    Time::time_point begin;
    void init(const GameInfo& gi){
        c=gi.cf; n=gi.n; me=gi.me(); boss=gi.boss();
        ffa=c.mode==1; teamplay=c.mode==2;
        for(int j=0;j<n;j++){
            ally[j]=gi.team_of(j)==gi.team_of(me);
            cap[j]=gi.max_hp(j); start[j]=gi.initial_hp(j);
        }
        for(int j=0;j<(int)gi.M().plats.size();j++){
            auto&r=gi.M().plats[j];
            if(r.y>=3800&&r.x0<=gi.M().w/2+c.shrink_min/2-c.half_w-150&&r.x1>=gi.M().w/2-c.shrink_min/2+c.half_w+150&&
               (top<0||r.y>gi.M().plats[top].y))top=j;
        }
        hist.resize(c.delay+1); keys.resize(c.delay+1);
    }
    bool late(){return chrono::duration<double,milli>(Time::now()-begin).count()>4.0;}
    static Action key(int a=0,int f=0,int x=0,int y=0){
        Action z;z.act=a;z.face=f;z.mx=x;z.my=y;return z;
    }
    static int dir(int x){return x<0?-1:1;}
    static bool freep(const Player&p){return p.st<=S_GUARD;}
    static bool air(const Player&p){return p.plat==-2;}
    static int left(const Player&p){return p.len?int(p.len-p.f+1):0;}
    static int dist(const Player&p,const Player&q){return abs(p.x-q.x)+abs(p.y-q.y);}
    bool burst(const Player&p){return !p.kd&&p.combo&&p.en>=c.en_bar&&(p.st==S_HIT||p.st==S_AIRHIT||p.st==S_PULLED);}
    int local(const Game&g,int j){
        int b=g.nearest(j);
        return b<0?j:b;
    }
    // Continue a plausible line through the blind interval, then vary the opponent response.
    Action model(const Game&g,int j,int mode,int tick){
        auto&p=g.p[j];
        if(p.st==S_KO)return {};
        if(!freep(p)){
            if(p.st==S_L1&&p.hit)return key(A_LIGHT);
            if(p.st==S_L2&&p.hit)return key(p.hit==1?A_HEAVY:A_LIGHT);
            if(burst(p)&&mode%3==2)return key(A_BURST);
            return {};
        }
        auto&q=g.p[local(g,j)];
        int dx=q.x-p.x,dy=q.y-p.y,f=dir(dx),d=abs(dx);
        int v=p.st==S_IDLE?int(p.aux):0;
        if(abs(v)>1)v=0;
        if(mode==10){
            if(air(p)&&!p.jumps&&p.jt>=c.jump2_gap&&p.vy<250)return key(0,f,f,1);
            if(!air(p)&&tick>=-3)return key(0,f,f,1);
            return key(0,f,v);
        }
        if(mode==11){
            if(air(p)&&dy<-500&&d<1450)return key(A_HEAVY,f,0,-1);
            if(tick>=-2&&d<1900&&abs(dy)<1400)return key(A_LIGHT,f);
            return key(0,f,f);
        }
        if(mode==12){
            if(!air(p)&&tick>=-2&&tick<1&&p.dcd==0)return key(A_DASH,f,f);
            return key(0,f,-f);
        }
        if(mode==0) return key(p.st==S_GUARD?A_GUARD:0,p.face,v);
        if(mode==3&&!air(p))return key(A_GUARD,f);
        if(mode==4)return key(0,-f,-f);
        if(mode==5&&tick<0&&!air(p))return key(0,f,f,1);
        if(mode==6&&tick<0&&!air(p)&&!p.dcd)return key(A_DASH,f,f);
        if(mode==7&&tick<0&&p.en>=c.en_bar&&!p.scd)return key(A_SKILL,f);
        if(mode==8&&tick<0&&d<1700&&abs(dy)<350&&!p.tprot)return key(A_THROW,f);
        if(mode==9&&tick<0&&p.en>=c.en_max)return key(A_SUPER,f);
        if(mode==1)return key(0,f,f);
        if(d<1450&&dy<2700&&dy>=-1500){
            if(!air(p)&&dy>1350)return key(A_HEAVY,f,0,1);
            return key(A_LIGHT,f);
        }
        return key(0,f,f);
    }
    double rewindTo(Game&g,const Obs&o,int mode){
        Action a[MAXP];
        double error=0;
        while(g.t<o.t&&!g.over){
            int k=g.t%hist.size();
            for(int j=0;j<n;j++)a[j]=j==me?keys[k]:model(g,j,ally[j]?0:mode,g.t-o.t);
            g.step(a);
            auto&p=g.p[me];auto&q=hist[g.t%hist.size()].p[me];
            error+=min(3.,abs(p.x-q.x)*.004)+5*(p.st!=q.st)+8*(p.hp!=q.hp)+6*(p.hit!=q.hit);
        }
        for(int j=0;j<n;j++)if(ally[j])g.p[j]=o.p[j];
        return error;
    }
    Game past(const Obs&o){
        int t=max<i64>(0,o.t-c.delay);
        auto&h=hist[t%hist.size()];
        Game g(info(),o);
        g.t=t;g.no=0;
        for(int j=0;j<n;j++)if(ally[j])g.p[j]=h.p[j];
        for(auto&w:h.objs)if(ally[w.owner])g.add_obj(w);
        for(auto&w:o.objs)if(!ally[w.owner])g.add_obj(w);
        return g;
    }
    // Where would we like to be if neither side started an attack?
    bool gravitySafe(const Game&g,const Player&p){
        for(int j=0;j<n;j++)if(!ally[j]&&g.alive(j)){
            auto&e=g.p[j];
            if(e.y<p.y-3000&&abs(e.x-p.x)<4300)return false;
        }
        return true;
    }
    Action travel(const Game&g,const Obs&o){
        auto&p=g.p[me];auto&q=g.p[focus];
        int dx=q.x-p.x,dy=q.y-p.y,d=abs(dx),f=dir(dx);
        bool full=p.en>=c.en_max;
        bool avoid=(ffa||alone)&&foes>1;
        bool close=g.t>c.steps-220&&!lead;
        bool catchable=!freep(q)&&!g.invul(q)&&left(q)>5;
        bool hunt=close||catchable||(!avoid&&!lead&&g.t>c.shrink_t)||(teamplay&&!solo);
        int room=f>0?p.x-g.xmin():g.xmax()-p.x;
        int mx=0,my=0;
        if(avoid){
            double best=-1e9;
            for(int s:{0,-1,1}){
                int x=iclamp(p.x+s*1800,g.xmin(),g.xmax());
                double value=-abs(x-g.M().w/2)*.04;
                for(int j=0;j<n;j++)if(!ally[j]&&g.alive(j)){
                    auto&e=g.p[j];
                    value-=max<i64>(0,9500-abs(x-e.x)-abs(p.y-e.y));
                }
                if(value>best)best=value,mx=s;
            }
            // Ground is a roof too: from below we can launch through one-way platforms.
            if(p.plat>=0&&(gravitySafe(g,p)||g.xmax()-g.xmin()<6500))my=-1;
            if(p.y==0&&dy>c.body_h&&dy<c.mv[M_UPPER].y1&&d>1150)mx=f;
            if(!alone&&!watched&&!air(p)&&d<3800&&abs(dy)<1300&&room<1000&&g.xmax()-g.xmin()>7200)my=1;
            if(g.xmax()-g.xmin()>7200&&air(p)&&p.vy<=60&&p.vy>=-150&&!p.jumps&&dy<1800)my=1;
            if(full&&q.hp<260&&d>4900)mx=f;
            if(crowded&&full&&g.t>c.shrink_t/2){
                int low=-1;
                for(int j=0;j<n;j++)if(g.alive(j)&&j!=me&&g.p[j].hp<=205&&(low<0||g.p[j].hp<g.p[low].hp))low=j;
                if(low>=0&&abs(g.p[low].x-p.x)>3000&&dist(p,q)>3100)mx=dir(g.p[low].x-p.x);
            }
        }else{
            int zone=hunt?1500:(lead?7700:5100);
            if(full&&d>4700)zone=3700;
            if(d>zone+200)mx=f;
            else if(d<zone-200&&abs(dy)<3300)mx=-f;
            if(q.st==S_DOWN||q.st==S_GETUP)mx=d<2450?-f:0;
            if(p.plat>=0&&dy<-1700&&(hunt||!lead)&&d<5500)my=-1;
            if(dy>2400&&d<5900&&hunt&&!full&&(!solo||close)&&q.vy>=-50){
                if(!air(p)||(!p.jumps&&abs(p.vy)<75))my=1;
            }
            if(air(p)&&dy<0&&abs(dx)<2100&&!p.jumps&&p.vy<30)my=1;
            if(teamplay&&boss!=me)for(int j=0;j<n;j++)if(j!=me&&ally[j]&&g.alive(j)){
                auto&r=g.p[j];
                auto msg=o.inbox[j];
                bool blocking=abs(r.y-p.y)<c.body_h&&abs(r.x-p.x)<1900&&(r.x-p.x)*f>0;
                if(blocking&&d>1800){
                    if(d<3200||r.st==S_GUARD)mx=-f,my=0;
                    else my=1;
                }
                if(msg.target==focus&&msg.intent==1&&d>3600&&msg.side==-f&&abs(r.y-p.y)<1800&&
                  (r.x-p.x)*f>0&&abs(r.x-p.x)<3000)my=1;
                if(msg.intent==2&&blocking&&d<2800)mx=0,my=0;
            }
        }
        return key(0,mx?mx:f,mx,my);
    }
    struct Plan{Action a;double bias,sum=0,worst=1e9;};
    double run(const Game&base,Action pick,int mode){
        Game g=base;
        Action a[MAXP];
        auto&p=g.p[me];auto&old=base.p[me];
        int horizon=12;
        bool ult=pick.act==A_SUPER;
        int target=g.nearest(me);
        double react=0;
        int landed=0;
        for(int k=0;k<horizon&&!g.over;k++){
            for(int j=0;j<n;j++){
                if(j==me)continue;
                a[j]=model(g,j,ally[j]?0:((foes>1&&j!=target&&mode>0)?((mode+j*3)%6):mode),k);
                if(ult&&j==target&&k>=c.delay+1){
                    auto&e=g.p[j];
                    if(freep(e)){
                        if((!air(e)&&!e.dcd)||(e.skill==K_BLINK&&!e.scd&&e.en>=c.en_bar)||
                           (e.skill==K_COUNTER&&!air(e)&&!e.scd&&e.en>=c.en_bar&&k<=8)||
                           (e.en>=c.en_max&&g.skill_air_ok(e.skill,true)))react=1;
                    }
                    if(burst(e))react=1;
                }
            }
            a[me]={};
            if(!k)a[me]=pick;
            else if(freep(p)){
                if(pick.act==A_GUARD||pick.act==A_NONE){
                    a[me]=pick;a[me].my=0;
                }else if(!air(p))a[me]=key(A_GUARD,dir(g.p[local(g,me)].x-p.x));
            }else if(p.hit==1&&p.st==S_L1)a[me]=key(A_LIGHT);
            else if(p.hit==1&&p.st==S_L2)a[me]=key(A_HEAVY);
            g.step(a);
            if(p.hit==1||p.st==S_THROWING)landed=1;
        }
        double cost=(old.hp-p.hp)*(ffa&&foes>1?3.5:alone?2.3:1.65);
        if(p.hp==0)cost+=490;
        if((alone||crowded)&&freep(old)&&pick.act==0&&pick.my>0)cost+=26;
        if((alone||crowded)&&freep(old)&&!air(old)&&air(p)&&p.st!=S_SUPER)cost+=13;
        if(crowded&&pick.act==A_DASH)cost+=watched?41:11;
        if(p.st==S_HIT&&left(p)>4)cost+=p.en<c.en_bar?54:31;
        if(p.st==S_PULLED)cost+=65;
        if(p.st==S_LOCKED)cost+=185;
        double gain=0;
        for(int j=0;j<n;j++)if(j!=me&&base.alive(j)){
            auto&e=g.p[j];
            double dmg=base.p[j].hp-e.hp;
            if(!e.hp)dmg+=g.killer[j]==me?300:25;
            if(e.st==S_LOCKED&&e.lk==me){
                dmg+=min<i64>(e.hp,148);
                if(ffa&&e.hp<=151)dmg+=510;
            }
            if(e.st==S_HIT&&left(e)>4&&g.lasthit[j]==me)dmg+=e.en<c.en_bar?55:23;
            if(ally[j]){
                gain-=1.13*dmg;
                if(g.lasthit[j]==me)gain-=.57*dmg;
                if(pick.act!=A_DASH&&freep(e)&&dist(p,e)<1350&&base.alive(j))cost+=8;
            }
            else gain+=dmg*((ffa&&foes>1)?(g.lasthit[j]==me?.43:.0):1.);
        }
        if(ult){
            if(react)gain-=(crowded&&target>=0&&base.p[target].hp<=205)?90:350;
            if(crowded&&target>=0&&base.p[target].hp<=205&&p.st==S_SUPER&&p.sub==3)gain+=90;
            if(p.st==S_SUPER&&p.sub!=3)cost+=96;
        }
        bool swing=pick.act==A_LIGHT||pick.act==A_HEAVY||pick.act==A_THROW;
        if(crowded&&swing)cost+=watched?54:15;
        if(crowded&&old.hit==1&&swing)cost-=18;
        if(alone){
            if(swing&&!old.hit)cost+=19;
            int L=0,R=0;
            for(int j=0;j<n;j++)if(j!=me&&g.alive(j)&&dist(g.p[j],p)<3600&&!g.invul(g.p[j])){
                if(g.p[j].x>p.x)R++;else L++;
            }
            if(L&&R)cost+=30;
            if(!L&&!R)cost-=6;
            if(pick.act==A_GUARD)cost-=6;
        }
        if(swing&&!landed&&(!old.hit||p.hit==0)){
            cost+=pick.act==A_LIGHT?75:pick.act==A_THROW?135:122;
            if(freep(p)||p.st==S_LAND)cost-=30;
        }
        for(int j=0;j<n;j++)if(!ally[j]&&g.alive(j)){
            auto&e=g.p[j];
            int d=abs(p.x-e.x),dy=e.y-p.y;
            if(g.invul(p)||e.st==S_HIT||e.st==S_AIRHIT)continue;
            if(d<2050&&abs(dy)<1950){
                if(!freep(p)&&left(p)>3&&freep(e))cost+=58;
                if(freep(p)&&freep(e)&&!p.inv)cost+=(2050-d)*.009;
            }
        }
        return gain-cost;
    }
    // Enumerate walk-in windows. Stop at the first possible escape or cancel.
    bool punish(const Game&base,Action &out){
        int j=focus;
        auto&q=base.p[j];auto&p=base.p[me];
        if(!solo||!freep(p)||freep(q)||burst(q)||q.st==S_DOWN||q.st==S_GETUP||q.st==S_THROWN||
           q.st==S_LOCKED||q.st==S_BURST||base.can_cancel(q))return false;
        if(q.st==S_AIRHIT&&!q.kd&&q.en+18*c.en_tick>=c.en_bar)return false;
        bool full=p.en>=c.en_max;
        if(abs(p.x-q.x)>8500||(!full&&abs(p.x-q.x)>5700))return false;
        Game approach=base;
        double best=0;
        Action a[MAXP]={},first;
        int limit=full?14:11;
        for(int w=0;w<=limit;w++){
            if(approach.over||!freep(approach.p[me])||freep(approach.p[j])||approach.p[me].hp<p.hp)break;
            int f=dir(approach.p[j].x-approach.p[me].x);
            bool gr=!air(approach.p[me]);
            for(int move=0;move<5;move++){
                if(move==4&&(!full||w>4))continue;
                if(move==3&&(!gr||!approach.stance(approach.p[j])))continue;
                if(move==2&&!gr)continue;
                if(move!=4&&abs(approach.p[j].x-approach.p[me].x)>3200)continue;
                Action hit=key(move==0?A_LIGHT:move==3?A_THROW:move==4?A_SUPER:A_HEAVY,f,0,move==2);
                Game g=approach;
                for(int i=0;i<13&&!g.over;i++){
                    auto&r=g.p[j];
                    if(freep(r)||burst(r)||g.can_cancel(r))break;
                    a[me]=i?Action():hit;
                    g.step(a);
                    if(g.p[me].hp<p.hp)break;
                    if(r.hp<q.hp&&g.lasthit[j]==me){
                        double value=q.hp-r.hp;
                        if(move==4)value=207-45;
                        if(move==0&&gr&&r.st==S_HIT&&abs(r.x-g.p[me].x)<1260)value+=r.en+35*c.en_tick<c.en_bar?121:26;
                        if(move==2&&full)value+=76;
                        if(r.hp==0||(move==4&&q.hp<=207))value+=450;
                        value-=(w+i)*1.55+w*.55;
                        if(value>best){best=value;out=w?first:hit;}
                        break;
                    }
                }
            }
            if(best>160||late())break;
            a[me]=key(0,f,f);
            if(!w)first=a[me];
            approach.step(a);
        }
        return best>0;
    }
    int aim=-1,expiry=0,top=-1;
    int jumpHeight(i64 v)const{
        int h=0;for(int s=v-c.grav;s>0;s-=c.grav)h+=s;
        return h;
    }
    // Backward shortest route from the last high platform to the current foothold.
    bool route(const Game&g,Action &go){
        auto&p=g.p[me];auto &plats=g.M().plats;
        if(top<0||!crowded||g.t<c.shrink_t*2/3)return false;
        auto&t=plats[top];
        int high=jumpHeight(c.jump_v)+jumpHeight(c.jump2_v);
        int lo=g.xmin(),hi=g.xmax();
        if(p.plat==top){
            int x=iclamp((t.x0+t.x1)/2,lo,hi);
            if(abs(x-p.x)>270)go=key(0,dir(x-p.x),dir(x-p.x));
            else go=key(A_GUARD,dir(g.p[focus].x-p.x));
            return true;
        }
        if(!air(p)){
            int k=plats.size();
            vector<double>d(k,1e10);d[top]=0;
            vector<bool>done(k);
            for(int pass=0;pass<k;pass++){
                int u=-1;
                for(int j=0;j<k;j++)if(!done[j]&&(u<0||d[j]<d[u]))u=j;
                if(u<0||d[u]>1e9)break;
                done[u]=true;
                auto&a=plats[u];
                for(int j=0;j<k;j++){
                    auto&b=plats[j];
                    if(b.x1<lo||b.x0>hi||a.y-b.y>high||a.y<=b.y)continue;
                    int gap=max<i64>({0,a.x0-b.x1,b.x0-a.x1});
                    if(gap<=4900)d[j]=min(d[j],d[u]+4700+gap*.5);
                }
            }
            aim=-1;double best=1e9;
            for(int j=0;j<k;j++){
                auto&a=plats[j];
                if(a.y-p.y>high||a.y<=p.y||a.x1<lo||a.x0>hi)continue;
                double v=d[j]+abs(iclamp(p.x,a.x0,a.x1)-p.x);
                if(v<best)best=v,aim=j;
            }
            expiry=g.t+54;
        }
        if(aim<0||g.t>expiry)return false;
        auto&b=plats[aim];if(b.x1<lo||b.x0>hi)return false;
        int dx=iclamp((b.x0+b.x1)/2,lo,hi)-p.x;
        int mx=abs(dx)<200?0:dir(dx);
        int my=!air(p)?abs(dx)<3850:(!p.jumps&&p.vy<=c.grav&&p.y<b.y);
        go=key(0,mx,mx,my);
        return true;
    }
    // Chase a confirmed, unburstable launcher. Try braking and crossing under the
    // victim, both attack facings, and every takeoff-to-swing delay up to the apex.
    array<Action,28> pursuit{};
    int cutAt=-1,landAt=-1;
    bool juggle(const Game&base,Action&out){
        auto&p=base.p[me];auto&q=base.p[focus];
        if(!solo||base.no||q.st!=S_AIRHIT||!q.kd||q.inv||p.hp<=0)return false;
        if(base.t<=landAt&&base.t>=cutAt&&freep(p)&&air(p)){
            out=pursuit[base.t-cutAt];return true;
        }
        if(p.st!=S_UPPER||p.hit!=1||p.en>=c.en_max||
           p.f!=c.mv[M_UPPER].s+c.mv[M_UPPER].a+1)return false;
        int f=dir(q.x-p.x);
        double best=0;
        array<Action,28> seq{};
        Action a[MAXP]={};
        for(int brake:{24,8,4,0,12,16}){
            Game line=base;
            for(int w=0;w<=20&&!line.over;w++){
                auto&r=line.p[focus];
                if(r.st!=S_AIRHIT||!r.kd)break;
                if(w&&(!freep(line.p[me])||!air(line.p[me])))break;
                if(w>=2)for(int face:{f,-f}){
                    Game g=line;
                    seq[w]=key(A_HEAVY,face);
                    for(int h=0;h<c.mv[M_AIRH].s+c.mv[M_AIRH].a&&!g.over;h++){
                        a[me]=h?Action():seq[w];
                        g.step(a);
                        if(g.p[focus].st==S_DOWN||g.p[me].st==S_LAND)break;
                        if(g.p[focus].hp<q.hp&&g.p[me].hit==1){
                            double s=q.hp-g.p[focus].hp-(w+h)*.32;
                            if(s>best){
                                best=s;pursuit=seq;cutAt=base.t;landAt=cutAt+w;
                            }
                            break;
                        }
                    }
                }
                if(late())break;
                seq[w]=key(0,f,w<brake?f:0,w==0);
                a[me]=seq[w];line.step(a);
            }
            if(best>0||late())break;
        }
        if(best<=0)return false;
        out=pursuit[0];return true;
    }
    Action choose(const Obs&o){
        auto&p=o.me();
        if(burst(p)&&(p.st==S_PULLED||(p.st==S_HIT&&p.len<=c.mv[M_L2].hs&&p.f<7)||p.hp<130))return key(A_BURST);
        Game initial=past(o);
        bool cancel=initial.can_cancel(p);
        if(!freep(p)&&!cancel)return {};
        Game base=initial;
        double err=rewindTo(base,o,0);
        if(err>0){
            for(int m:{2,3,1,4,6,7,8,9}){
                Game b=initial;
                double e=rewindTo(b,o,m);
                if(e<err)base=b,err=e;
                if(err==0)break;
            }
        }
        focus=base.nearest(me);
        if(focus<0)return {};
        alive=foes=0;int mine=0,other=0;
        for(int j=0;j<n;j++)if(base.alive(j)){
            alive++;
            if(!ally[j])foes++,other+=base.p[j].hp;
            else mine+=base.p[j].hp;
        }
        if(teamplay){
            other=0;
            for(int j=0;j<n;j++)if(!ally[j]&&base.alive(j)){
                int total=0;
                for(int i=0;i<n;i++)if(base.alive(i)&&info().team_of(i)==info().team_of(j))total+=base.p[i].hp;
                other=max(other,total);
            }
        }
        solo=foes==1&&alive==2;lead=mine>other;
        alone=teamplay&&foes>=2&&alive==foes+1;
        crowded=ffa&&foes>1;watched=false;
        if(crowded)for(int j=0;j<n;j++)if(base.alive(j)&&!ally[j]){
            auto&e=base.p[j];
            if(e.en+25*c.en_tick>=c.en_max&&abs(e.x-p.x)<7600&&(freep(e)||left(e)<10)&&e.skill==K_BLINK)watched=true;
        }
        auto&q=base.p[focus];
        int d=abs(q.x-p.x),dy=q.y-p.y,f=dir(q.x-p.x);
        Action walk=travel(base,o);
        bool climb=freep(p)&&route(base,walk);
        Action lock;
        if(err<.1&&juggle(base,lock))return lock;
        if(!cancel&&err<.1&&punish(base,lock))return lock;
        bool full=p.en>=c.en_max;
        bool gr=!air(p);
        bool near=false,danger=false;
        for(int j=0;j<n;j++)if(j!=me&&base.alive(j)){
            auto&e=base.p[j];
            if(abs(e.x-p.x)<4900&&abs(e.y-p.y)<5100)near=true;
            if(e.st==S_SUPER||e.st==S_SKILL)danger=true;
        }
        if(crowded&&freep(p)&&full&&c.steps-o.t<=c.mv[M_XBLINK].s)return key(A_SUPER,f);
        if(!climb&&crowded&&gr&&!cancel&&!danger&&base.no==0&&p.y==0&&!air(q)&&d>2000&&d<3200&&abs(dy)<1200&&q.vx==0&&q.hp>230&&o.t<c.steps-20)return key(A_GUARD,f);
        if(solo&&freep(p)&&c.steps-o.t<=c.mv[M_XBLINK].s&&lead){
            if(full)return key(A_SUPER,f);
            if(c.steps-o.t<=c.mv[M_BLINK].s&&p.en>=c.en_bar&&!p.scd)return key(A_SKILL,f);
            if(c.steps-o.t<=c.dash_inv&&gr&&!p.dcd)return key(A_DASH,f,-f);
        }
        if(solo&&freep(p)&&!lead&&full&&c.steps-o.t==c.mv[M_XBLINK].s+1&&d<=c.mv[M_XBLINK].rng&&!base.stance(q))
            return key(A_SUPER,f);
        if(!cancel&&gr&&solo&&!danger&&!base.no&&freep(q)&&!air(q)&&abs(dy)<300){
            int remain=c.steps-o.t;
            int range=c.mv[M_L1].x1+c.half_w;
            int steps=max(0,int((d-range+c.walk_v-1)/c.walk_v));
            if(!lead&&remain<=steps+c.mv[M_L1].s+2&&remain>=c.mv[M_L1].s+1){
                if(d<=range)return key(A_LIGHT,f);
                return key(0,f,f);
            }
            if(!lead&&q.st==S_GUARD&&q.f>16&&d<=2400&&remain>30&&(p.hp<q.hp||o.t<c.steps-310)){
                if(d<=c.mv[M_THROW].x1)return key(A_THROW,f);
                if(d<=range&&q.en>=c.en_max)return key(A_LIGHT,f);
                return key(0,f,f);
            }
        }
        if(gr&&solo&&!danger&&!base.no&&d>3500&&!full&&!cancel&&abs(dy)<1700&&q.vy==0)return walk;
        if(!cancel&&solo&&gr&&freep(q)&&!air(q)&&!danger&&!base.no&&d<=2800&&abs(dy)<400&&
            o.p[focus].st==S_IDLE&&o.p[focus].vx*f<0&&o.p[focus].f>=3&&p.st==S_GUARD&&p.f>6&&!p.dcd&&
            (f*(p.x-(f>0?base.xmin():base.xmax()))<650))return key(A_DASH,f,f);
        if(solo&&!cancel&&!danger&&gr&&!base.no&&freep(q)&&!air(q)&&abs(dy)<500&&
            (q.skill==K_WAVE||q.skill==K_CHAIN)&&d>2000&&q.en+c.en_tick*28>=c.en_bar&&q.scd<16&&
            o.t<c.steps-120&&!full){
            if(d>5200)return key(0,f,f);
            if(d<3600&&((f>0?p.x-base.xmin():base.xmax()-p.x)>350))return key(0,-f,-f);
            return key(A_GUARD,f);
        }
        if(!near&&!danger&&!full&&!base.no&&!cancel)return walk;
        vector<Plan> plans;
        auto add=[&](Action a,double b=0){plans.push_back({a,b});};
        if(cancel){
            add({},0);
            if(p.st==S_L1||p.st==S_L2){
                add(key(A_LIGHT),p.hit==1?29:9);
                add(key(A_HEAVY),p.hit==1?10:0);
                add(key(A_HEAVY,0,0,1),2);
            }
            if(p.st==S_AIRL)add(key(A_HEAVY),0);
        }else{
            add(walk,climb?57:6);
            add(key(0,-f,-f),1);
            add(key(0,f,f),0);
            add(key(0,f),0);
            if(gr){
                add(key(A_GUARD,f),p.st==S_GUARD&&p.f>15?-13:-1);
                if(!p.dcd){
                    add(key(A_DASH,f,f),-16);
                    add(key(A_DASH,f,-f),-16);
                }
                if(p.plat>=0)add(key(0,f,0,-1),-5);
            }
            if(gr||(!p.jumps&&p.jt>=c.jump2_gap)){
                add(key(0,f,-f,1),-7);
                add(key(0,f,f,1),-7);
            }
            if(near){
                double restraint=solo&&freep(q)&&!air(q)&&!air(p)&&q.st==S_IDLE&&
                   abs(o.p[focus].x-p.x)>2500&&p.inv==0?72:0;
                add(key(A_LIGHT,f),-restraint);
                if(gr){
                    add(key(A_HEAVY,f,0,1),-restraint+(freep(q)&&(!air(q)||(!q.jumps&&q.vy>0))?-35:0));
                    if(d<2800&&abs(dy)<2400)add(key(A_THROW,f),-32-restraint);
                    if(d<2800&&!freep(q))add(key(A_HEAVY,f));
                }else{
                    add(key(A_HEAVY,f),-12);
                    if(dy<0)add(key(A_HEAVY,f,0,-1));
                }
                if(foes>1||d<1900)add(key(A_LIGHT,-f));
                if(foes>1&&gr){
                    add(key(A_HEAVY,-f,0,1),-10);
                    add(key(A_GUARD,-f),-2);
                }
            }
        }
        if(p.en>=c.en_bar&&!p.scd)add(key(A_SKILL,f),-52);
        if(full){
            int risky=(q.en+16*c.en_tick>=c.en_max&&base.skill_air_ok(q.skill,true))||
                (q.en+16*c.en_tick>=c.en_bar&&q.scd<=11&&q.skill==K_BLINK);
            bool certain=q.st==S_SUPER||q.st==S_AIRHIT&&q.kd||(!freep(q)&&left(q)>10&&!burst(q));
            add(key(A_SUPER,f),risky&&!certain?(ffa&&foes>1&&q.hp<210?-72:-340):(crowded&&q.hp>210?-106:-55));
        }
        if(plans.size()==1)return plans.front().a;
        double total=0;
        for(int m:{0,2,1,3,4,5,6,7,8,9,10,11,12}){
            if(crowded&&m==7&&gr&&!p.dcd)continue;
            if(alone&&m==7&&gr&&!p.dcd)continue;
            if(m==7&&(q.skill==K_BLINK||(!p.dcd&&gr&&d>2700&&q.skill!=K_COUNTER)))continue;
            if(m==7&&(q.en<c.en_bar||q.scd))continue;
            if(m==8&&(d>2600||!gr))continue;
            if(m==9)continue;
            if((m==6||m==5)&&air(q))continue;
            if(m==12&&(q.dcd||air(q)))continue;
            if(m==6&&q.dcd)continue;
            if(m&&late())break;
            double w=1;
            Game b=base;
            if(m){
                b=initial;
                double e=rewindTo(b,o,m);
                if(e>err+2)continue;
                const double weights[]={0,1.7,3.4,1.5,1.1,1,0.65,1.1,1.4,2.3,1.5,1.7,1.0};
                w=weights[m];
            }else w=4.8;
            total+=w;
            for(auto&v:plans){
                double s=run(b,v.a,m);
                v.sum+=s*w;v.worst=min(v.worst,s);
            }
        }
        double best=-1e20;Action a;
        for(auto&v:plans){
            double s=.92*v.sum/total+.08*v.worst+v.bias;
            if(s>best)best=s,a=v.a;
        }
        return a;
    }
    Action decide(const Obs&o){
        begin=Time::now();int k=o.t%hist.size();
        hist[k]=o;focus=o.nearest();
        Action a=choose(o);
        if(teamplay&&focus>=0){
            int side=dir(o.me().x-o.p[focus].x);
            int intent=a.act==A_GUARD?4:1;
            if((a.act==A_NONE||a.act==A_DASH)&&a.mx==side)intent=2;
            if(a.act==A_DASH&&a.mx==-side&&abs(o.me().x-o.p[focus].x)<c.dash_v*c.dash_t-600)intent=3,side=-side;
            a.msg={intent,side,focus};
        }
        keys[k]=a;
        if(!o.t){
            a.say=me==boss?(start[me]<cap[me]?"让的是血，没让招。":"一座擂台，够你们一起上。"):boss>=0?"诸位，给我留条刀路。":"请看影子。";
            a.last_words="原来，影子也会流血。";
            a.victory=me==boss?"下次，记得多叫两位。":teamplay?"这杯酒，敬同袍。":"你打中的是上一刻的我。";
        }else if(a.act==A_SUPER)a.say="借你一寸月光。";
        else if(focus>=0&&o.p[focus].hp<200)a.say="收刀，留影。";
        return a;
    }
};
FIGHT_MAIN(Bot)

