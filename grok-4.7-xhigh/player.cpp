// 锁魂
// 锁链。自己的连段、替身、满能量大招、起身脱离用规则，不交给搜索。
// 其余时刻：把 6 步前的局面按对手的几种意图推到现在，再对现在试自己的十几种动作。
#include "fight.hpp"
#include <chrono>
#include <climits>
#include <string>

using namespace fight;
using Clock = std::chrono::steady_clock;

namespace {
i64 sgn(i64 v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); }
bool feet(const Player& P) { return P.plat >= -1; }
bool free_st(const Player& P) { return P.st == S_IDLE || P.st == S_GUARD; }

bool cancelling(const Config& cf, const Player& P) {
    const int m = attack_move(P.st);
    return m >= 0 && P.hit && P.f > cf.mv[m].s;
}
}  // namespace

struct Bot {
    int n = 2, me = 0, mode = 0, boss_seat = -1;
    bool i_am_boss = false;
    std::string names[MAXP];
    int prev_hp[MAXP] = {};
    int lines_left = 3, last_say = -1000;

    static const int RING = 24;
    Player self_hist[RING];
    static const int ACTN = 16;
    Action act_log[ACTN];
    bool have_hist = false;

    int choose_skill(const GameInfo& gi) {
        // 强档实验里瞬身对其他技能得分最高。组队和围攻时锁链容易误伤队友，也改用瞬身绕到单个人身后。
        (void)gi;
        return K_BLINK;
    }

    void init(const GameInfo& gi) {
        n = gi.n;
        me = gi.me();
        mode = (int)gi.cf.mode;
        boss_seat = gi.boss();
        i_am_boss = boss_seat == me;
        have_hist = false;
        lines_left = 3;
        last_say = -1000;
        for (int i = 0; i < MAXP; ++i) prev_hp[i] = 0;
        for (int i = 0; i < n; ++i) {
            names[i] = gi.name[i];
            prev_hp[i] = (int)gi.initial_hp(i);
        }
    }

    bool is_ally(int i) const { return mode == 2 && info().team_of(i) == info().team_of(me); }

    int nearest_enemy(const Game& g, int i) const {
        int b = -1;
        i64 bd = 0;
        for (int j = 0; j < n; ++j) {
            if (j == i || g.p[j].st == S_KO || g.p[j].hp <= 0) continue;
            if (mode == 2 && info().team_of(j) == info().team_of(i)) continue;
            const i64 d = iabs(g.p[j].x - g.p[i].x) + iabs(g.p[j].y - g.p[i].y);
            if (b < 0 || d < bd) b = j, bd = d;
        }
        return b;
    }

    int pick_target(const Obs& o) const {
        if (mode == 2 && boss_seat >= 0 && boss_seat != me && o.alive(boss_seat)) return boss_seat;
        int b = -1;
        i64 bs = 0;
        const Player& P = o.me();
        // 满能量时大招锁的是最近的人，不是我选的目标。这时改去打最近的人，大招才打在我想打的人身上。
        const bool meter = n >= 3 && P.en >= 3 * info().cf.en_bar;
        for (int j = 0; j < n; ++j) {
            if (j == me || !o.alive(j) || o.ally(j)) continue;
            i64 s = -(iabs(o.p[j].x - P.x) + iabs(o.p[j].y - P.y) * 2);
            if (!meter) s += (info().max_hp(j) - o.p[j].hp) * (n >= 3 ? 4 : 1);
            if (!meter && n >= 3 && o.p[j].hp * 100 < info().max_hp(j) * 40) s += 9000;
            if (o.p[j].st == S_BREAK || o.p[j].st == S_LAND) s += 2000;
            if (b < 0 || s > bs) b = j, bs = s;
        }
        return b;
    }

    bool ally_blocks(const Obs& o, i64 face, i64 reach) const {
        if (mode != 2) return false;
        const Player& P = o.me();
        const i64 f = face ? face : P.face;
        for (int j = 0; j < n; ++j) {
            if (j == me || !o.ally(j) || !o.alive(j)) continue;
            const i64 dx = o.p[j].x - P.x;
            if (f && dx * f <= 0) continue;
            if (iabs(dx) < reach && iabs(o.p[j].y - P.y) < 1500) return true;
        }
        return false;
    }

    Action foe_act(const Game& g, int i, int focus, int intent) const {
        Action a;
        const Player& P = g.p[i];
        if (!free_st(P)) return a;
        int tgt = nearest_enemy(g, i);
        if (tgt < 0) return a;
        const Player& T = g.p[tgt];
        const i64 dir = sgn(T.x - P.x);
        a.face = dir ? dir : P.face;
        const i64 dx = iabs(T.x - P.x);
        const i64 dy = T.y - P.y;
        const int use = (i == focus) ? intent : 1;
        if (use == 0) return Action();
        if (use == 3) {
            if (feet(P)) a.act = A_GUARD;
            return a;
        }
        if (use == 4) {
            a.my = 1;
            a.mx = dir;
            return a;
        }
        if (use == 5 && P.en >= g.cf.en_bar && P.scd == 0 && feet(P)) {
            a.act = A_SKILL;
            return a;
        }
        if (use == 6) {
            a.mx = dir ? -dir : 0;
            return a;
        }
        if (use == 7 && feet(P) && dx < 1200 && iabs(dy) < 500) {
            a.act = A_THROW;
            return a;
        }
        if (use == 2 && dx < 1100 && iabs(dy) < 800 && feet(P)) {
            a.act = A_LIGHT;
            return a;
        }
        if (dy > 1800 && feet(P)) {
            a.my = 1;
            a.mx = dir;
        } else if (dy < -1600 && P.plat >= 0) a.my = -1;
        else if (dx > 800) a.mx = dir;
        else if (feet(P) && iabs(dy) < 700 && (g.t & 7) == (i & 7)) a.act = A_LIGHT;
        return a;
    }

    Action follow_me(const Game& g, int tgt) const {
        Action a;
        const Player& P = g.p[me];
        if (cancelling(g.cf, P) && P.hit == 1 && (P.st == S_L1 || P.st == S_L2)) {
            a.act = A_LIGHT;
            return a;
        }
        if (!free_st(P) || tgt < 0 || g.p[tgt].st == S_KO) return a;
        const i64 dir = sgn(g.p[tgt].x - P.x);
        a.face = dir ? dir : P.face;
        const i64 dx = iabs(g.p[tgt].x - P.x);
        const i64 dy = g.p[tgt].y - P.y;
        if (g.p[tgt].plat >= 0 && dy > 1400 && feet(P)) {
            a.my = 1;
            a.mx = dir;
        } else if (dy > 2600 && feet(P)) {
            a.my = 1;
            a.mx = dir;
        } else if (dy < -1700 && P.plat >= 0) a.my = -1;
        else if (feet(P) && iabs(dy) < 600 && dx < 1000) a.act = A_LIGHT;
        else if (dx > 700) a.mx = dir;
        return a;
    }

    i64 score_of(const Game& g) const {
        if (g.p[me].hp <= 0 || g.p[me].st == S_KO) return -800000;
        i64 s = g.p[me].hp * 24 + g.p[me].en / 6 + g.p[me].gd / 30;
        for (int j = 0; j < n; ++j) {
            if (j == me) continue;
            const bool ally = is_ally(j);
            if (g.p[j].hp <= 0 || g.p[j].st == S_KO) {
                s += ally ? -5000 : 2200;
                continue;
            }
            if (ally) s += g.p[j].hp * 7;
            else s -= g.p[j].hp * (i_am_boss ? 7 : 14);
        }
        if (i_am_boss) {
            int L = 0, R = 0;
            for (int j = 0; j < n; ++j) {
                if (j == me || is_ally(j) || g.p[j].st == S_KO) continue;
                if (iabs(g.p[j].y - g.p[me].y) > 1500) continue;
                if (iabs(g.p[j].x - g.p[me].x) > 2400) continue;
                if (g.p[j].x < g.p[me].x) ++L;
                else ++R;
            }
            if (L && R) s -= 700 * (L + R);
        }
        return s;
    }

    struct Cand {
        i64 mx, my, act, face;
    };

    bool legal(const Player& P, const Cand& c) const {
        const Config& cf = info().cf;
        if (c.act == A_SKILL && P.en >= 3 * cf.en_bar) return false;  // 满格只放大招
        if (c.act == A_SKILL && P.en >= 2 * cf.en_bar && P.skill != K_BLINK) return false;
        if (c.act == A_DASH && (P.dcd || !feet(P))) return false;
        if ((c.act == A_THROW || c.act == A_GUARD) && !feet(P)) return false;
        if (c.act == A_SKILL && (P.en < cf.en_bar || P.scd)) return false;
        if (c.act == A_SKILL && !feet(P) && P.skill != K_BLINK && P.skill != K_WAVE && P.skill != K_CHAIN &&
            P.skill != K_MINE)
            return false;
        if (c.act == A_SUPER && P.en < 3 * cf.en_bar) return false;
        if (c.act == A_SUPER && !feet(P) && P.skill != K_BLINK && P.skill != K_CHAIN) return false;
        if (c.my < 0 && c.act == 0 && P.plat < 0) return false;
        if (c.act == A_HEAVY && c.my < 0 && feet(P)) return false;
        if (c.act == A_HEAVY && c.my > 0 && !feet(P)) return false;
        return true;
    }

    i64 simulate(const Game& now, int tgt, int focus, Cand c, int intent, int H) const {
        Game g = now;
        Action acts[MAXP];
        for (int s = 0; s < H && !g.over; ++s) {
            for (int i = 0; i < n; ++i) acts[i] = Action();
            if (s == 0) {
                acts[me].mx = c.mx;
                acts[me].my = c.my;
                acts[me].act = c.act;
                acts[me].face = c.face;
            } else acts[me] = follow_me(g, tgt);
            for (int i = 0; i < n; ++i) {
                if (i == me) continue;
                if (is_ally(i)) acts[i] = follow_me_ally(g, i);
                else acts[i] = foe_act(g, i, focus, i == focus ? intent : 1);
            }
            g.step(acts);
        }
        return score_of(g);
    }

    Action follow_me_ally(const Game& g, int i) const {
        Action a;
        const Player& P = g.p[i];
        if (!free_st(P)) return a;
        int t = nearest_enemy(g, i);
        if (t < 0) return a;
        const i64 dir = sgn(g.p[t].x - P.x);
        a.face = dir ? dir : P.face;
        if (iabs(g.p[t].x - P.x) > 800) a.mx = dir;
        return a;
    }

    int roll(Game& g, const Obs& o, int focus, int intent) const {
        Action acts[MAXP];
        while (g.t < o.t && !g.over) {
            for (int i = 0; i < n; ++i) {
                if (i == me) acts[i] = act_log[(int)(g.t % ACTN)];
                else if (o.ally(i)) acts[i] = Action();
                else acts[i] = foe_act(g, i, focus, i == focus ? intent : 1);
            }
            g.step(acts);
        }
        int sc = 0;
        if (iabs(g.p[me].x - o.me().x) > 600 || iabs(g.p[me].y - o.me().y) > 600) sc -= 60;
        else sc += 40;
        if (g.p[me].st != o.me().st) sc -= 20;
        else sc += 20;
        if (focus >= 0) {
            const Player& was = o.p[focus];
            const bool locked = busy_attacking(was) || was.st == S_DASH || was.st == S_HIT || was.st == S_AIRHIT ||
                                was.st == S_JUMPSQ || was.st == S_DOWN || was.st == S_GETUP || was.st == S_LAND ||
                                was.st == S_BURST;
            if (locked) sc += intent == 0 ? 35 : -12;
        }
        return sc;
    }

    Game past_of(const Obs& o) const {
        Game g(info(), o);
        const int d = (int)info().cf.delay;
        if (o.t >= d && have_hist) g.p[me] = self_hist[(int)((o.t - d) % RING)];
        g.t = o.t >= d ? o.t - d : o.t;
        return g;
    }

    void remember(const Obs& o, const Action& a) {
        self_hist[(int)(o.t % RING)] = o.me();
        Action b;
        b.mx = a.mx;
        b.my = a.my;
        b.act = a.act;
        b.face = a.face;
        act_log[(int)(o.t % ACTN)] = b;
        have_hist = true;
    }

    double ms(Clock::time_point t0) const {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    }

    bool threat_active(const Config& cf, const Player& Q) const {
        auto live = [&](i64 s, i64 a) { return Q.f <= s + a + 1; };
        if (Q.st == S_HEAVY) return live(cf.mv[M_HEAVY].s, cf.mv[M_HEAVY].a);
        if (Q.st == S_UPPER) return live(cf.mv[M_UPPER].s, cf.mv[M_UPPER].a);
        if (Q.st == S_L3) return live(cf.mv[M_L3].s, cf.mv[M_L3].a);
        if (Q.st == S_AIRH) return live(cf.mv[M_AIRH].s, cf.mv[M_AIRH].a);
        if (Q.st == S_SKILL && (Q.skill == K_RUSH || Q.skill == K_WAVE || Q.skill == K_CHAIN)) return Q.f <= 24;
        if (Q.st == S_SUPER && Q.skill != K_COUNTER) return Q.f <= cf.mv[M_XBLINK + Q.skill].s + 2;
        if (Q.st == S_SLAM) return true;
        return false;
    }

    Action decide(const Obs& o) {
        const auto t0 = Clock::now();
        Action out;
        voice(o, out);
        const Player& P = o.me();
        if (P.st == S_KO) return out;

        auto finish = [&](Action a) {
            a.say = out.say;
            a.last_words = out.last_words;
            a.victory = out.victory;
            if (o.grouped && !i_am_boss) {
                const int tg = pick_target(o);
                int mates = 0;
                for (int j = 0; j < n; ++j)
                    if (j != me && o.ally(j) && o.alive(j)) ++mates;
                // 没别的动作时，按座位号分到目标两侧，避免两个自己人叠在一条线上互挡大招。
                if (mates && tg >= 0 && a.act == 0 && a.my == 0 && feet(o.me())) {
                    const i64 want = (me % 2 == 0) ? o.p[tg].x - 1600 : o.p[tg].x + 1600;
                    if (iabs(o.me().x - want) > 600) a.mx = o.me().x < want ? 1 : -1;
                }
                a.msg.intent = (a.act == A_SKILL || a.act == A_SUPER || a.act == A_LIGHT || a.act == A_HEAVY) ? 1 : 3;
                a.msg.target = tg;
                a.msg.side = me % 2 == 0 ? -1 : 1;
            }
            remember(o, a);
            return a;
        };

        if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= info().cf.en_bar &&
            P.en < 3 * info().cf.en_bar && (P.combo >= 2 || P.st == S_PULLED || P.hp <= 320)) {
            out.act = A_BURST;
            return finish(out);
        }

        if (cancelling(info().cf, P)) {
            if (P.hit == 1) {
                if (P.st == S_L1) out.act = A_LIGHT;
                else if (P.st == S_L2) out.act = (P.en >= 3 * info().cf.en_bar && feet(P)) ? A_SUPER : A_LIGHT;
                else if (P.st == S_AIRL) out.act = A_HEAVY;
            } else if (P.hit == 2 && P.en >= info().cf.en_bar && P.en < 2 * info().cf.en_bar && P.scd == 0 && feet(P)) {
                out.act = A_SKILL;
            }
            return finish(out);
        }

        // 挑飞打中、判定已经结束：可以取消起跳追。不追的话收招 20 帧，对手落地就打回来。
        if (P.st == S_UPPER && P.hit == 1 && P.f > info().cf.mv[M_UPPER].s + info().cf.mv[M_UPPER].a) {
            out.my = 1;
            out.mx = P.face;
            return finish(out);
        }

        // 挨了一下之后，能动的第一帧先防。轻 1 打中后对方会在你能动后第 2 帧再打到。
        if (P.st == S_HIT && P.f >= P.len && feet(P)) {
            out.act = A_GUARD;
            return finish(out);
        }

        if (!free_st(P)) return finish(out);

        const int tgt = pick_target(o);
        const i64 dir = tgt >= 0 ? sgn(o.p[tgt].x - P.x) : P.face;
        const i64 face = dir ? dir : (P.face ? P.face : 1);

        // 起身：冲离开，避免被投。能量满则直接用大招的无敌起手。
        // 背后有人贴着：防御只挡正面，先转过去。用旧观察也够用，因为人已经在身后。
        if (feet(P) && free_st(P)) {
            for (int j = 0; j < n; ++j) {
                if (j == me || !o.alive(j) || o.ally(j)) continue;
                const i64 dx = o.p[j].x - P.x;
                if (iabs(dx) < 1400 && iabs(o.p[j].y - P.y) < 700 && dx * P.face < 0) {
                    out.face = sgn(dx);
                    out.act = A_GUARD;
                    return finish(out);
                }
            }
        }

        // 刚从硬直里出来的头两帧：先防，除非能量满了可以拿大招的无敌硬开。
        if (feet(P) && o.t > 0) {
            const Player& prev = self_hist[(int)((o.t - 1) % RING)];
            if (have_hist && (prev.st == S_HIT || prev.st == S_GSTUN || prev.st == S_LAND) && prev.st != P.st) {
                if (!(P.en >= 3 * info().cf.en_bar)) {
                    out.act = A_GUARD;
                    out.face = face;
                    return finish(out);
                }
            }
        }

        if (feet(P) && P.tprot > 0) {
            if (P.en >= 3 * info().cf.en_bar && !ally_blocks(o, face, 1600)) out.act = A_SUPER;
            else if (P.dcd == 0) {
                out.act = A_DASH;
                out.mx = dir ? -dir : -face;
                if (!out.mx) out.mx = 1;
            } else out.act = A_GUARD;
            out.face = face;
            return finish(out);
        }

        // 满能量，目标在锁链大招距离内：直接放。搜索经常把大招的空放惩罚看得太重。
        if (tgt >= 0 && P.en >= 3 * info().cf.en_bar) {
            const i64 dx = iabs(o.p[tgt].x - P.x);
            const i64 dy = iabs(o.p[tgt].y - P.y);
            const Player& T = o.p[tgt];
            const bool down = T.st == S_DOWN || T.st == S_GETUP || T.st == S_BURST || T.inv > 0;
            const bool blink = P.skill == K_BLINK;
            // 瞬身大招只看水平距离 7 米，空中也能放。锁链大招要站在地上。
            // 瞬身大招锁人只看水平 7 米。观察晚 6 步，对手可能已经走出范围，落空要罚 35 帧。收紧到 5.5 米。
            const bool range_ok = blink ? (dx <= 5500 && dy < 2500) : (feet(P) && dx < 10000 && dy < 3000);
            if (!down && range_ok && !ally_blocks(o, face, blink ? 900 : 1800)) {
                out.act = A_SUPER;
                out.face = face;
                out.say = blink ? "瞬影五斩" : "锁魂连斩";
                return finish(out);
            }
        }

        // 看得见的慢招。收招阶段不算威胁，否则会防着防着被投。
        if (tgt >= 0 && feet(P)) {
            for (int j = 0; j < n; ++j) {
                if (j == me || !o.alive(j) || o.ally(j)) continue;
                if (!threat_active(info().cf, o.p[j])) continue;
                if (!((o.p[j].face > 0 && P.x >= o.p[j].x) || (o.p[j].face < 0 && P.x <= o.p[j].x))) continue;
                const i64 dx = iabs(o.p[j].x - P.x);
                const i64 dy = iabs(o.p[j].y - P.y);
                if (dy > 1600) continue;
                const bool super = o.p[j].st == S_SUPER;
                const bool chain = o.p[j].skill == K_CHAIN && (o.p[j].st == S_SKILL || super);
                const bool wave = o.p[j].skill == K_WAVE && (o.p[j].st == S_SKILL || super);
                const bool rush = o.p[j].st == S_SKILL && o.p[j].skill == K_RUSH;
                if (dx > (super || chain || wave || rush ? 8000 : 1800)) continue;
                if (super && o.p[j].skill != K_COUNTER && P.dcd == 0) {
                    out.act = A_DASH;
                    out.mx = sgn(P.x - o.p[j].x);
                    if (!out.mx) out.mx = 1;
                } else if ((chain || rush || o.p[j].st == S_SLAM) && P.dcd == 0) {
                    out.act = A_DASH;
                    out.mx = sgn(P.x - o.p[j].x);
                    if (!out.mx) out.mx = 1;
                } else if (wave && super) {
                    out.my = 1;
                    out.mx = sgn(P.x - o.p[j].x);
                } else out.act = A_GUARD;
                out.face = sgn(o.p[j].x - P.x);
                if (!out.face) out.face = face;
                return finish(out);
            }
        }

        if (tgt < 0) return finish(out);

        // 一对一里，目标在头顶平台上、同层没人：起跳。混战里硬跳会跳进别人的对打，已经测过会掉名次。
        if (mode == 0 && feet(P) && o.p[tgt].plat >= 0 && o.p[tgt].y > P.y + 2000) {
            bool near = false;
            for (int j = 0; j < n; ++j) {
                if (j == me || !o.alive(j) || o.ally(j)) continue;
                if (iabs(o.p[j].y - P.y) < 900 && iabs(o.p[j].x - P.x) < 1600) near = true;
            }
            if (!near) {
                out.my = 1;
                out.mx = dir ? dir : face;
                out.face = face;
                return finish(out);
            }
        }

        // 看见他在防或破防，而且就在投距里：投。观察虽晚 6 步，防是按住的，破防要 50 帧，这两类还来得及。
        if (feet(P) && iabs(o.p[tgt].y - P.y) <= 300 && iabs(o.p[tgt].x - P.x) <= 1000 && o.p[tgt].tprot == 0) {
            const i64 st = o.p[tgt].st;
            if (st == S_GUARD || st == S_GSTUN || st == S_BREAK || st == S_LAND) {
                if (!ally_blocks(o, face, 1100)) {
                    out.act = A_THROW;
                    out.face = face;
                    out.mx = dir;
                    return finish(out);
                }
            }
        }

        // 看见倒地就退开。起身观察晚 6 步，等看见时人多半已经站起来。混战里继续退会把击杀让给旁边的人；一对一没有人来抢，仍退到他起身。
        if (feet(P) && iabs(o.p[tgt].y - P.y) < 800 &&
            (o.p[tgt].st == S_DOWN || (mode == 0 && o.p[tgt].st == S_GETUP))) {
            const i64 dx = iabs(o.p[tgt].x - P.x);
            if (dx < 1600) {
                out.mx = dir ? -dir : -face;
                if (!out.mx) out.mx = 1;
                out.face = face;
                return finish(out);
            }
            if (dx < 2800) {
                out.face = face;
                return finish(out);
            }
        }

        if (feet(P) && P.dcd == 0 && n >= 3 && (mode == 1 || i_am_boss)) {
            int L = 0, R = 0;
            for (int j = 0; j < n; ++j) {
                if (j == me || !o.alive(j) || o.ally(j)) continue;
                if (iabs(o.p[j].y - P.y) > 1200 || iabs(o.p[j].x - P.x) > 1800) continue;
                if (o.p[j].x < P.x) ++L;
                else ++R;
            }
            if (L && R) {
                if (P.en >= 3 * info().cf.en_bar && tgt >= 0 && iabs(o.p[tgt].x - P.x) <= 5200 &&
                    o.p[tgt].st != S_DOWN && o.p[tgt].st != S_GETUP && o.p[tgt].inv == 0 &&
                    !ally_blocks(o, face, 900)) {
                    out.act = A_SUPER;
                    out.face = face;
                    out.say = "瞬影五斩";
                    return finish(out);
                }
                out.act = A_DASH;
                out.mx = L <= R ? -1 : 1;
                out.face = face;
                return finish(out);
            }
        }

        Game belief = Game(info(), o);
        int belief_intent = 1;
        if (o.t >= info().cf.delay && have_hist) {
            int best_fit = -100000;
            const int intents[] = {0, 1, 2, 3, 4, 5};
            for (int intent : intents) {
                if (ms(t0) > 1.5) break;
                Game g = past_of(o);
                int fit = roll(g, o, tgt, intent);
                if (fit > best_fit) {
                    best_fit = fit;
                    belief_intent = intent;
                    belief = std::move(g);
                }
            }
            if (best_fit < 0) belief = Game(info(), o);
        }

        const Cand cs[] = {
            {0, 0, A_SKILL, face}, {0, 0, A_LIGHT, face}, {0, 0, A_THROW, face},
            {0, 0, A_GUARD, face}, {dir, 0, A_DASH, face}, {-dir, 0, A_DASH, -face},
            {0, 1, A_HEAVY, face}, {0, 0, A_HEAVY, face},
            {dir, 1, 0, face}, {-dir, 1, 0, -face}, {dir, 0, 0, face},
            {-dir, 0, 0, face}, {0, -1, 0, face}, {0, 0, 0, face},
            {0, -1, A_HEAVY, face},
        };
        const int NC = 15;
        i64 best = LLONG_MIN / 4;
        int bi = 10;
        const int H = n >= 5 ? 5 : 8;
        for (int i = 0; i < NC; ++i) {
            if (ms(t0) > (n >= 4 ? 3.2 : 3.8)) break;
            if (!dir && (cs[i].mx || cs[i].face < 0)) continue;
            if (!legal(belief.p[me], cs[i])) continue;
            if (cs[i].act == A_LIGHT || cs[i].act == A_HEAVY || cs[i].act == A_THROW) {
                const i64 rdx = iabs(belief.p[tgt].x - belief.p[me].x);
                const i64 rdy = iabs(belief.p[tgt].y - belief.p[me].y);
                if (cs[i].act == A_THROW && (rdx > 1100 || rdy > 500)) continue;
                if (cs[i].act == A_LIGHT && (rdx > 1300 || rdy > 1100)) continue;
                if (cs[i].act == A_HEAVY && cs[i].my < 0 && (rdx > 900 || belief.p[tgt].y > belief.p[me].y - 200))
                    continue;
                if (cs[i].act == A_HEAVY && cs[i].my > 0 && (rdx > 1400 || belief.p[tgt].y < belief.p[me].y)) continue;
                if (cs[i].act == A_HEAVY && cs[i].my == 0 && (rdx > 1500 || rdy > 1000)) continue;
            }
            if (cs[i].act == A_LIGHT || cs[i].act == A_HEAVY || cs[i].act == A_THROW || cs[i].act == A_SKILL) {
                if (ally_blocks(o, cs[i].face ? cs[i].face : face, cs[i].act == A_SKILL ? 3000 : 1200)) continue;
            }
            i64 sc = simulate(belief, tgt, tgt, cs[i], belief_intent, H);
            if (ms(t0) < 3.2 && n <= 2) {
                // 对手若贴身出拳，防御和后跳的价值要单独看，避免只按「他会走过来」评估
                const i64 sc2 = simulate(belief, tgt, tgt, cs[i], 2, H);
                const i64 dxb = iabs(belief.p[tgt].x - belief.p[me].x);
                if (dxb < 1600) {
                    const i64 sc3 = simulate(belief, tgt, tgt, cs[i], 7, imin(H, 6));
                    sc = (sc + sc2 + sc3) / 3;
                } else sc = (sc * 2 + sc2) / 3;
            }
            if (cs[i].act == A_LIGHT) sc += 30;
            if (cs[i].act == A_SKILL && belief.p[me].skill == K_BLINK) {
                const i64 gap = iabs(belief.p[tgt].x - belief.p[me].x) + iabs(belief.p[tgt].y - belief.p[me].y);
                if (gap > 1200 && gap < 6200) sc += 70;
            } else if (cs[i].act == A_SKILL) sc += 30;
            if (cs[i].my > 0 && cs[i].act == 0 && tgt >= 0 && o.p[tgt].plat >= 0 && o.p[tgt].y > o.me().y + 2800)
                sc += 90;
            if (cs[i].act == A_GUARD && iabs(belief.p[tgt].x - belief.p[me].x) < 1400) sc += 80;
            if (sc > best) best = sc, bi = i;
        }
        out.mx = cs[bi].mx;
        out.my = cs[bi].my;
        out.act = cs[bi].act;
        out.face = cs[bi].face ? cs[bi].face : face;
        return finish(out);
    }

    void voice(const Obs& o, Action& a) {
        if (o.t == 0) {
            a.say = i_am_boss ? "来，一起上" : (mode == 2 ? "我绕后，你们正面" : (mode == 1 ? "谁先过来谁先倒" : "你看不见我出刀"));
            a.last_words = i_am_boss ? "下一场还是我" : "人还在，影子先走";
            a.victory = i_am_boss ? "就这点人？" : (mode == 2 ? "这一队归我" : "背后那一刀，是我的");
            return;
        }
        for (int j = 0; j < n; ++j) {
            if (j == me || o.ally(j)) continue;
            if (prev_hp[j] > 0 && o.p[j].hp <= 0 && mode != 2) {
                std::string nm = names[j];
                if (nm.size() > 16) nm.resize(16);
                std::string v = nm + "倒下了";
                if (display_text(v)) a.victory = v;
            }
        }
        if (lines_left > 0 && o.t - last_say >= 300) {
            const Player& P = o.me();
            if (P.st == S_SUPER && P.f <= 2) {
                a.say = "锁魂连斩";
                last_say = (int)o.t;
                --lines_left;
            } else {
                for (int j = 0; j < n; ++j) {
                    if (j == me || o.ally(j)) continue;
                    if (prev_hp[j] > 80 && o.p[j].hp <= 0) {
                        std::string nm = names[j];
                        if (nm.size() > 12) nm.resize(12);
                        std::string line = nm + "，到此为止";
                        if (!display_text(line)) line = "到此为止";
                        a.say = line;
                        last_say = (int)o.t;
                        --lines_left;
                        break;
                    }
                }
            }
        }
        for (int j = 0; j < n; ++j) prev_hp[j] = (int)o.p[j].hp;
    }
};

FIGHT_MAIN(Bot)
