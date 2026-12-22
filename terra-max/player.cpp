#include "fight.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>

using namespace fight;

struct Bot {
    static const int SKILL = K_CHAIN;
    struct Frame {
        i64 t = -1;
        Player p[MAXP];
        std::vector<Obj> allies;
        Action a;
    };
    Frame hist[32];
    int me = 0;
    std::vector<Plat> surfaces;
    std::vector<std::array<int,2>> jump_cache;
    int nav_to = -1;
    i64 nav_from_y = 0, nav_started = -1;
    bool nav_double = false;

    void init(const GameInfo& gi) {
        me = gi.me();
        surfaces.push_back({0,gi.M().w,0});
        for(const Plat& p:gi.M().plats) surfaces.push_back(p);
        int n=(int)surfaces.size();
        if(n<=100) {
            jump_cache.resize(n*n);
            for(int u=0;u<n;u++) for(int v=0;v<n;v++) {
                jump_cache[u*n+v][0]=jump_time(surfaces[u].y,surfaces[v].y,false);
                jump_cache[u*n+v][1]=jump_time(surfaces[u].y,surfaces[v].y,true);
            }
        }
    }

    static int sg(i64 x) { return (x > 0) - (x < 0); }
    static bool ally(const Game& g, int i, int j) { return team(g.cf,i)==team(g.cf,j); }

    static bool ready(const Game& g, const Player& p) {
        return p.st==S_IDLE || p.st==S_GUARD || g.can_cancel(p);
    }

    // Reachability of one or two jumps, including the ceiling.  Return the
    // number of airborne frames at the descending crossing of destination y.
    int jump_time(i64 from, i64 to, bool second) const {
        const Config& c=info().cf;
        i64 y=0, vy=c.jump_v, peak=0;
        i64 ceiling=info().M().h-c.body_h-from, target=to-from;
        if(ceiling<0 || target>ceiling) return -1;
        bool used=false;
        for(int t=1;t<=90;t++) {
            if(second && !used && t>=c.jump2_gap && vy<=80) {vy=c.jump2_v;used=true;}
            i64 old=y;
            vy=std::max(-c.fall_max,vy-c.grav); y+=vy;
            if(y>ceiling) {y=ceiling;vy=std::min<i64>(vy,0);}
            peak=std::max(peak,y);
            if(t>2 && peak>=target && vy<=0 && old>=target && y<=target) return t;
        }
        return -1;
    }

    // The graph has one vertex per walkable surface.  Edges use jump/drop
    // reach and the current contracting walls, not map names or seat numbers.
    bool navigate(const Obs& o, const Game& g, Action& a) {
        const Player& p=o.me();
        if(p.st!=S_IDLE && p.st!=S_GUARD) {
            if(p.st!=S_JUMPSQ) nav_to=-1;
            return false;
        }
        int k=g.nearest(me); if(k<0) return false;
        const Player& q=g.p[k];
        const Config& c=g.cf;
        for(int j=0;j<g.n;j++) if(!ally(g,me,j) && g.alive(j)) {
            const Player& z=g.p[j];
            if(iabs(z.x-p.x)<2800 && iabs(z.y-p.y)<3000) {nav_to=-1;return false;}
        }
        auto bounds=[&](int v, i64& lo, i64& hi) {
            lo=std::max(surfaces[v].x0,g.xmin());
            hi=std::min(surfaces[v].x1,g.xmax());
            return lo+100<hi;
        };
        a.face=q.x>=p.x?1:-1;
        if(p.plat==-2 && nav_to>=0 && nav_to<(int)surfaces.size() && o.t-nav_started<100) {
            i64 lo,hi;
            if(!bounds(nav_to,lo,hi)) {nav_to=-1;return false;}
            lo+=100;hi-=100;
            i64 stop=p.x+p.vx*3;
            a.mx=sg(iclamp(stop,lo,hi)-stop);
            if(nav_double && !p.jumps && p.jt>=c.jump2_gap && p.vy<=80 && surfaces[nav_to].y>nav_from_y)
                a.my=1;
            return true;
        }
        nav_to=-1;
        if(p.plat < -1 || iabs(q.y-p.y)<1800) return false;
        int src=p.plat==-1 ? 0 : (int)p.plat+1;
        if(src<0 || src>=(int)surfaces.size()) return false;
        int dest=0;
        if(q.plat>=0 && q.plat+1<(i64)surfaces.size()) dest=(int)q.plat+1;
        else if(q.plat==-2) {
            i64 yy=0;
            for(int i=1;i<(int)surfaces.size();i++) if(q.x>=surfaces[i].x0 && q.x<=surfaces[i].x1 && surfaces[i].y<=q.y && surfaces[i].y>yy) dest=i,yy=surfaces[i].y;
        }
        if(src==dest) return false;
        int n=(int)surfaces.size();
        if(n>100) return false;
        auto edge=[&](int u,int v)->double {
            if(u==v) return 1e9;
            i64 ul,uh,vl,vh;
            if(!bounds(u,ul,uh) || !bounds(v,vl,vh)) return 1e9;
            i64 dy=surfaces[v].y-surfaces[u].y;
            i64 gap=std::max<i64>(0,std::max(vl-uh,ul-vh));
            if(dy<0 && gap==0) return 14.0+std::abs((double)dy)/450.0;
            int t1=jump_cache[u*n+v][0];
            int t2=jump_cache[u*n+v][1];
            i64 reach=std::max(t1,t2)*c.air_v;
            if(std::max(t1,t2)<0 || gap+350>reach) return 1e9;
            return 26.0+(t1<0?14.0:0.0)+(double)gap/200.0+std::abs((double)dy)/700.0;
        };
        std::vector<double> d(n,1e9);
        std::vector<int> done(n,0);
        d[dest]=0;
        for(int pass=0;pass<n;pass++) {
            int v=-1;
            for(int j=0;j<n;j++) if(!done[j] && (v<0 || d[j]<d[v])) v=j;
            if(v<0 || d[v]>=1e8) break;
            done[v]=1;
            for(int u=0;u<n;u++) if(!done[u]) d[u]=std::min(d[u],d[v]+edge(u,v));
        }
        i64 sl,sh; if(!bounds(src,sl,sh)) return false;
        int nxt=-1; double best=1e9;
        for(int j=0;j<n;j++) if(j!=src && d[j]<1e8) {
            i64 lo,hi; if(!bounds(j,lo,hi)) continue;
            i64 launch=iclamp(p.x,sl,sh);
            if(std::max(sl,lo)<=std::min(sh,hi)) launch=iclamp(p.x,std::max(sl,lo),std::min(sh,hi));
            else launch=hi<sl?sl:sh;
            double cost=edge(src,j)+d[j]+(double)iabs(launch-p.x)/std::max<i64>(1,c.walk_v);
            if(cost<best) best=cost,nxt=j;
        }
        if(nxt<0 || best>=1e8) return false;
        i64 lo,hi; if(!bounds(nxt,lo,hi)) return false;
        i64 il=std::max(sl,lo), ih=std::min(sh,hi);
        bool overlap=il+300<ih;
        i64 launch=overlap ? iclamp(p.x,il+150,ih-150) : (hi<sl?sl+150:sh-150);
        if(iabs(launch-p.x)>180) {a.mx=sg(launch-p.x);return true;}
        nav_to=nxt; nav_started=o.t; nav_from_y=p.y;
        if(surfaces[nxt].y<p.y && overlap && p.plat>=0) {
            nav_double=false; a.my=-1; return true;
        }
        int t1=jump_cache[src*n+nxt][0];
        i64 gap=std::max<i64>(0,std::max(lo-sh,sl-hi));
        nav_double=(t1<0 || gap+350>t1*c.air_v);
        a.my=1;
        a.mx=overlap?0:sg((lo+hi)/2-p.x);
        return true;
    }

    // A deliberately small family of opponent models; all simulations use the official engine.
    static Action policy(Game& g, int i, int style, int phase) {
        Action a;
        if (!g.alive(i)) return a;
        Player& p=g.p[i];
        int k=g.nearest(i);
        if(k<0) return a;
        Player& q=g.p[k];
        i64 dx=iabs(q.x-p.x), dy=q.y-p.y;
        int dir=q.x>=p.x ? 1:-1;
        a.face=dir;
        const Config& c=g.cf;
        bool ground=p.plat>=-1;
        if((p.st==S_HIT || p.st==S_AIRHIT || p.st==S_PULLED) && !p.kd && p.en>=c.en_bar && p.combo>0) {
            if(style!=0 && (dx<3000 || p.combo>1) && (p.hp<400 || style==3 || style==4)) a.act=A_BURST;
            return a;
        }
        if(g.can_cancel(p)) {
            if(p.hit==1) {
                if(p.en>=3*c.en_bar && p.skill==K_BLINK && dx<6000) a.act=A_SUPER;
                else if(p.st==S_L1) a.act=A_LIGHT;
                else if(p.st==S_L2) a.act=A_HEAVY;
                else if(p.st==S_AIRL) a.act=A_HEAVY;
            }
            return a;
        }
        if(p.st!=S_IDLE && p.st!=S_GUARD) return a;
        if(style==0) {
            if(p.st==S_GUARD) a.act=A_GUARD;
            else a.mx=sg(p.vx);
            return a;
        }
        bool level=dy<1300 && dy>-1400;
        if(!ground) {
            a.mx=dx>900?dir:0;
            if(dx<1450 && dy>-1800 && dy<1700) a.act=A_LIGHT;
            else if(dy>2200 && !p.jumps && p.jt>=c.jump2_gap && p.vy<120) a.my=1;
            return a;
        }
        if(dy>1800) { a.mx=dir; a.my=1; return a; }
        if(dy<-1800 && p.plat>=0 && dx<4500) { a.my=-1; return a; }
        if(level && dx<1550) {
            if(style==2 && (q.st==S_GUARD || q.st==S_GSTUN) && dx<1200 && q.tprot==0) a.act=A_THROW;
            else if(style==3 && (q.st==S_L1 || q.st==S_L2 || q.st==S_HEAVY || q.st==S_AIRL || (q.st==S_SKILL && q.skill==K_RUSH))) a.act=A_GUARD;
            else if(style==4 && q.plat==-2 && dy>400) a.act=A_HEAVY,a.my=1;
            else a.act=A_LIGHT;
            return a;
        }
        if(p.en>=c.en_bar && p.scd==0 && level && dx>1600 && dx<8500 && (style==2 || style==4)) {
            if(p.skill==K_CHAIN || p.skill==K_WAVE || (p.skill==K_RUSH && ground)) { a.act=A_SKILL; return a; }
        }
        a.mx=dir;
        if(style==3 && dx<2600 && level) a.act=A_GUARD,a.mx=0;
        if(style==4 && dx>5000 && p.dcd==0 && level) a.act=A_DASH;
        return a;
    }

    void remember(const Obs& o) {
        Frame& f=hist[o.t%32]; f.t=o.t;
        for(int j=0;j<o.n;j++) f.p[j]=o.p[j];
        f.allies.clear();
        for(const Obj& z:o.objs) if(o.ally((int)z.owner)) f.allies.push_back(z);
        f.a=Action();
    }

    struct Hyp { Game g; double err=0, weight=1; };
    std::vector<Hyp> predict(const Obs& o) {
        const int delay=(int)std::min<i64>(info().cf.delay,o.t);
        const i64 past=o.t-delay;
        Frame& start=hist[past%32];
        std::vector<Hyp> out;
        for(int style=0;style<5;style++) {
            Game g(info(),o);
            g.t=past; g.over=false; g.no=0;
            for(int j=0;j<o.n;j++) if(o.ally(j) && start.t==past) g.p[j]=start.p[j];
            for(const Obj& z:o.objs) if(!o.ally((int)z.owner)) g.add_obj(z);
            if(start.t==past) for(const Obj& z:start.allies) g.add_obj(z);
            double err=0;
            for(i64 tm=past;tm<o.t;tm++) {
                Action aa[MAXP];
                Frame& f=hist[tm%32];
                for(int j=0;j<o.n;j++) {
                    if(j==me && f.t==tm) aa[j]=f.a;
                    else if(o.ally(j)) aa[j]=policy(g,j,0,0);
                    else aa[j]=policy(g,j,style,(int)(tm-past));
                }
                g.step(aa);
                Frame& actual=hist[(tm+1)%32];
                if(actual.t==tm+1) for(int j=0;j<o.n;j++) if(o.ally(j)) {
                    const Player& p=g.p[j]; const Player& q=actual.p[j];
                    err+=std::abs((double)(p.hp-q.hp))*5.0;
                    err+=std::min(150.0,std::abs((double)(p.x-q.x))/18.0);
                    err+=std::min(150.0,std::abs((double)(p.y-q.y))/18.0);
                    if(p.st!=q.st) err+=65.0;
                    if(p.hit!=q.hit) err+=80.0;
                    g.p[j]=q;
                }
                g.over=false;
            }
            // Current allied objects are exact; delayed opponents were advanced by the engine.
            for(int z=0;z<g.no;) if(o.ally((int)g.o[z].owner)) g.del_obj(z); else ++z;
            for(const Obj& z:o.objs) if(o.ally((int)z.owner)) g.add_obj(z);
            g.t=o.t; g.over=false;
            out.push_back({g,err,1});
        }
        double best=1e100;
        for(auto& h:out) best=std::min(best,h.err);
        for(auto& h:out) h.weight=std::exp(-std::min(900.0,h.err-best)/100.0)+0.02;
        return out;
    }

    static double state_value(Game& g, const Game& base, int me) {
        double val=0;
        const Player& own=g.p[me];
        for(int j=0;j<g.n;j++) {
            const Player& q=g.p[j]; const Player& b=base.p[j];
            if(j==me) {
                val+=1.45*(q.hp-b.hp) + .012*(q.en-b.en);
                if(q.hp<=0 && b.hp>0) val-=500;
                if(q.st==S_HIT || q.st==S_AIRHIT || q.st==S_PULLED || q.st==S_LOCKED) val-=23;
                if(q.st==S_GSTUN || q.st==S_BREAK) val-=10;
            } else if(ally(g,me,j)) {
                val+=1.65*(q.hp-b.hp);
                if(q.hp<=0 && b.hp>0) val-=260;
            } else {
                double w=1.0;
                if(g.cf.mode==1 && q.hp>0 && b.hp>0) w=.65;
                val+=w*(b.hp-q.hp);
                if(q.hp<=0 && b.hp>0) val+=(g.lasthit[j]==me ? 220 : 40);
                if(q.st==S_HIT || q.st==S_AIRHIT || q.st==S_PULLED || q.st==S_LOCKED) val+=8;
            }
        }
        int k=g.nearest(me);
        if(k>=0) {
            const Player& q=g.p[k];
            i64 dx=iabs(q.x-own.x), dy=iabs(q.y-own.y);
            double d=(double)std::max<i64>(0,dx-1200)+.7*dy;
            val-=std::min(90.0,d*.008);
            if(dx<1800 && dy<1800 && own.st==S_IDLE && q.st==S_IDLE) val-=3;
        }
        return val;
    }

    std::vector<Action> choices(const Obs& o, const Game& g) {
        std::vector<Action> v;
        const Player& p=o.me();
        int k=g.nearest(me); if(k<0) k=o.nearest();
        if(k<0) { v.push_back(Action()); return v; }
        const Player& q=g.p[k];
        int dir=q.x>=p.x?1:-1;
        const i64 dx=iabs(q.x-p.x), dy=q.y-p.y;
        auto friendly_risk=[&](int act,int my) {
            if(!o.grouped || (act!=A_LIGHT && act!=A_HEAVY && act!=A_THROW && act!=A_SKILL && act!=A_SUPER)) return false;
            int face=(p.st==S_IDLE || p.st==S_GUARD) ? dir : (int)p.face;
            for(int j=0;j<o.n;j++) if(j!=me && o.ally(j) && o.alive(j)) {
                const Player& z=o.p[j];
                i64 delta=(z.x-p.x)*face;
                i64 projected=(z.x+z.vx*5-p.x-(p.plat==-2?p.vx*5:0))*face;
                i64 ydiff=z.y-p.y;
                if(act==A_SKILL || act==A_SUPER) {
                    if(p.skill!=K_CHAIN) continue;
                    i64 reach=info().cf.mv[act==A_SKILL?M_CHAIN:M_XCHAIN].rng+1500;
                    i64 enemy_delta=(q.x-p.x)*face;
                    if(ydiff>-3200 && ydiff<2800 && std::max(delta,projected)>-900 &&
                       std::min(delta,projected)<reach && std::min(delta,projected)<enemy_delta+2500) return true;
                } else if(act==A_THROW) {
                    if(iabs(z.x-p.x)<2000 && iabs(ydiff)<1300) return true;
                } else if(p.plat==-2 && act==A_HEAVY && my<0) {
                    if(iabs(z.x-p.x)<1950 && ydiff>-4200 && ydiff<1600) return true;
                } else {
                    if(iabs(ydiff)<2500 && std::max(delta,projected)>-900 && std::min(delta,projected)<2200) return true;
                }
            }
            return false;
        };
        auto add=[&](int act,int mx,int my) { if(friendly_risk(act,my)) return; Action a; a.act=act;a.mx=mx;a.my=my;a.face=dir; v.push_back(a); };
        if((p.st==S_HIT || p.st==S_AIRHIT || p.st==S_PULLED) && !p.kd && p.en>=info().cf.en_bar && p.combo>0) {
            add(A_NONE,0,0); add(A_BURST,0,0); return v;
        }
        bool canc=g.can_cancel(p);
        if(p.st!=S_IDLE && p.st!=S_GUARD && !canc) { add(A_NONE,0,0);return v; }
        if(canc && p.st!=S_IDLE && p.st!=S_GUARD) {
            add(A_NONE,0,0);
            if(p.st==S_L1 || p.st==S_L2) { add(A_LIGHT,0,0); add(A_HEAVY,0,0); }
            if(p.st==S_AIRL) {add(A_HEAVY,0,0);add(A_HEAVY,0,-1);}
            if(p.en>=info().cf.en_bar && p.scd==0) add(A_SKILL,0,0);
            if(p.en>=3*info().cf.en_bar) add(A_SUPER,0,0);
            return v;
        }
        add(A_NONE,0,0); add(A_NONE,dir,0); add(A_NONE,-dir,0);
        if(p.plat>=-1) {
            add(A_GUARD,0,0);
            if(dx<2600 && dy>-2200 && dy<2500) { add(A_LIGHT,0,0); add(A_HEAVY,0,0); }
            if(dx<2000 && iabs(dy)<1300) add(A_THROW,0,0);
            if(dx<2600 && dy>-1000 && dy<3800) add(A_HEAVY,0,1);
            add(A_NONE,dir,1); add(A_NONE,0,1);
            if(p.plat>=0) add(A_NONE,0,-1);
            if(p.dcd==0) {add(A_DASH,dir,0);add(A_DASH,-dir,0);}
        } else {
            if(dx<2400 && dy>-2400 && dy<2500) {add(A_LIGHT,dir,0); add(A_HEAVY,dir,0);}
            if(dx<2200 && dy>-3500 && dy<1300) add(A_HEAVY,dir,-1);
            if(!p.jumps && p.jt>=info().cf.jump2_gap) add(A_NONE,dir,1);
        }
        if(p.en>=info().cf.en_bar && p.scd==0 && dy>-4000 && dy<3500) add(A_SKILL,0,0);
        if(p.en>=3*info().cf.en_bar && dy>-4000 && dy<3500) add(A_SUPER,0,0);
        return v;
    }

    Action decide(const Obs& o) {
        auto started=std::chrono::steady_clock::now();
        remember(o);
        int near=o.nearest();
        Action ans;
        if(near>=0) {
            const Player& p=o.me();
            if(p.st!=S_IDLE && p.st!=S_GUARD && !((p.st==S_HIT || p.st==S_AIRHIT || p.st==S_PULLED) && !p.kd && p.en>=info().cf.en_bar && p.combo>0) &&
               !(is_attack(p.st) && p.hit && p.f>info().cf.mv[attack_move(p.st)].s)) {
                ans.face=o.p[near].x>=p.x?1:-1;
            } else {
                auto hs=predict(o);
                int bi=0;
                for(int i=1;i<(int)hs.size();i++) if(hs[i].weight>hs[bi].weight) bi=i;
                if(!navigate(o,hs[bi].g,ans)) {
                    auto opts=choices(o,hs[bi].g);
                    std::vector<double> sum(opts.size(),0), weights(opts.size(),0);
                    for(size_t h=0;h<hs.size();h++) {
                        if(hs[h].weight<.04) continue;
                        for(size_t c=0;c<opts.size();c++) {
                            Game g=hs[h].g; const Game base=g;
                            int horizon=(g.cf.mode==1 || (g.cf.mode==2 && info().boss()==me)) ? 23 : 18;
                            if(g.cf.mode==0) horizon=((o.t/90+me)%2) ? 18 : 20;
                            for(int t=0;t<horizon && !g.over;t++) {
                                Action aa[MAXP];
                                for(int j=0;j<g.n;j++) {
                                    if(j==me && t==0) aa[j]=opts[c];
                                    else if(j==me) aa[j]=policy(g,j,1,t);
                                    else if(ally(g,me,j)) aa[j]=policy(g,j,1,t);
                                    else aa[j]=policy(g,j,1+(int)((h+j)%4),t);
                                }
                                g.step(aa);
                            }
                            sum[c]+=hs[h].weight*state_value(g,base,me);
                            weights[c]+=hs[h].weight;
                        }
                        if(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count()>3.0) break;
                    }
                    size_t best=0;
                    for(size_t c=1;c<opts.size();c++) if(weights[c]>0 && sum[c]/weights[c]>sum[best]/std::max(.00001,weights[best])) best=c;
                    ans=opts[best];
                }
            }
        }
        if(o.grouped && near>=0) {
            int dir=o.p[near].x>=o.me().x ? 1 : -1;
            bool escaping=ans.act==A_DASH && ans.mx!=0 && ans.mx==-dir;
            bool attacking=(ans.act==A_LIGHT || ans.act==A_HEAVY || ans.act==A_THROW || ans.act==A_SKILL || ans.act==A_SUPER ||
                            is_attack(o.me().st) || o.me().st==S_SKILL || o.me().st==S_SUPER);
            if(escaping) ans.msg={2,(int)ans.mx,near};
            else if(attacking || ans.mx==dir || ans.my>0) ans.msg={1,0,near};
        }
        if(o.t==0) {ans.say="试问天下谁敌手";ans.last_words="青山不改";ans.victory="这擂台我说了算";}
        if(ans.act==A_SUPER) ans.say="看这一招";
        hist[o.t%32].a=ans;
        return ans;
    }
};
FIGHT_MAIN(Bot)
