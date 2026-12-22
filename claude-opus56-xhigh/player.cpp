// player.cpp —— 「六步先手」：延迟补偿 + 对手假设粒子 + 收益矩阵混合博弈推演
#include "fight.hpp"
#include <chrono>
#include <cmath>
#include <algorithm>
#include <cstring>
using namespace fight;

#ifndef MYSKILL
#define MYSKILL K_MINE
#endif
#ifndef BUDGET_US
#define BUDGET_US 6200
#endif
#ifndef HZ
#define HZ 20
#endif
#ifndef KCOL
#define KCOL 110
#endif
#ifndef LTOT
#define LTOT 70
#endif
#ifndef F_OP
#define F_OP 0.35
#endif
#ifndef F_MINE
#define F_MINE 0.35
#endif
#ifndef F_KOMINE
#define F_KOMINE 0.35
#endif
#ifndef F_KOME
#define F_KOME 0.7
#endif
#ifndef F_LAM
#define F_LAM 15.0
#endif
#ifndef F_HZ
#define F_HZ 30
#endif
#ifndef F_APPR
#define F_APPR APPR
#endif
#ifndef MINEV
#define MINEV 0.0
#endif
#ifndef HPW
#define HPW 0.0
#endif
#ifndef F_SKILL
#define F_SKILL K_BLINK
#endif
#ifndef F_FOC
#define F_FOC 0.0
#endif
#ifndef B_FOC
#define B_FOC 0.0
#endif
#ifndef B_OP
#define B_OP 0.75
#endif
#ifndef B_KO
#define B_KO 0.45
#endif
#ifndef B_SKILL
#define B_SKILL K_BLINK
#endif
#ifndef T_SKILL
#define T_SKILL K_BLINK
#endif
#ifndef NRAND
#define NRAND 50
#endif
#ifndef CONT
#define CONT 0.002
#endif
#ifndef PTEMP
#define PTEMP 40.0
#endif
#ifndef GAMMA
#define GAMMA 0.96
#endif
#ifndef EN_W
#define EN_W 0.055
#endif
#ifndef LAMBDA
#define LAMBDA 15.0
#endif
#ifndef APPR
#define APPR 0.004
#endif
#ifndef RISK
#define RISK 0.0
#endif

typedef double D;

// 轻量局面：只拷用到的人和物件，规则结算仍用官方 Game::step
struct Lite {
    Player p[MAXP];
    Obj o[MAXOBJ];
    int no;
    i64 t;
    int lasthit[MAXP];
};

enum XAct { X_NONE = 0, X_L, X_H, X_U, X_THROW, X_DASHF, X_DASHB, X_SK, X_SUP, X_JN, X_JF, X_JB, X_DROP, X_SLAM, X_J2F, X_J2B, X_J2N, X_GUARD, X_BURST, X_JCH, NX };

struct Plan {
    int8_t mv = 0;   // 出手前：0 站着 1 靠近 -1 后退 2 防御
    int8_t d = 0;    // 能动以后等几步出手
    int8_t a = 0;    // 出什么
    int8_t c = 0;    // 打中后的接法
    int8_t b = 0;    // 被挡后的接法 0 停 1 续轻 2 取消技能
    int8_t nt = 0;   // 之后的习惯
    int8_t a2 = 0;   // 起跳后空中动作
    int8_t d2 = 0;   // 离地几步后做
    int8_t bu = 0;   // 挨打第几下替身（0 = 不）
    float w = 1;
};
struct Run {
    Plan pl;
    int wait = 0;
    bool acted = false;
    bool acted2 = false;
    int air = 0;
};

static Game G;
static int N, ME;
static int MODE;
static bool ALLY[MAXP];
static u64 rs = 88172645463325252ULL;
static inline u64 rnd() { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static inline D rnd01() { return (D)(rnd() >> 11) / 9007199254740992.0; }

static inline void save(Lite& S) {
    for (int i = 0; i < N; ++i) S.p[i] = G.p[i], S.lasthit[i] = G.lasthit[i];
    S.no = G.no;
    for (int k = 0; k < G.no; ++k) S.o[k] = G.o[k];
    S.t = G.t;
}
static inline void load(const Lite& S) {
    for (int i = 0; i < N; ++i) G.p[i] = S.p[i], G.lasthit[i] = S.lasthit[i];
    G.no = S.no;
    for (int k = 0; k < S.no; ++k) G.o[k] = S.o[k];
    G.t = S.t;
    G.over = false;
}

struct Act4 { i64 mx = 0, my = 0, act = 0, face = 0; };

// 官方 input 的无字符串 / 无统计版本（规则逐句照抄）
static inline void inputF(int i, const Act4& a) {
    Player& P = G.p[i];
    if (P.st == S_KO) return;
    const Config& cf = G.cf;
    const i64 mx = a.mx, my = a.my, fc = a.face, act = a.act;
    if (P.st == S_IDLE) P.aux = mx;
    if (act == A_BURST) {
        if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= cf.en_bar && P.combo >= 1 && P.hp > 0) G.do_burst(i);
        return;
    }
    if (P.st == S_GUARD && act != A_GUARD) {
        G.enter(P, S_IDLE, 0, true);
        P.aux = mx;
    }
    const bool idle = P.st == S_IDLE, gr = G.ground(P);
    if (!idle && P.st != S_GUARD && attack_move(P.st) < 0) return;
    if ((idle || P.st == S_GUARD) && fc) P.face = fc;
    const bool canc = G.can_cancel(P);
    auto start = [&](i64 st, int m) {
        const MoveData& v = cf.mv[m];
        G.enter(P, st, v.s + v.a + v.r, true);
        if (gr) P.vx = 0;
    };
    switch (act) {
        case A_GUARD:
            if (gr && idle) {
                G.enter(P, S_GUARD, 0, true);
                P.vx = 0;
            }
            break;
        case A_LIGHT:
            if (idle) {
                if (gr) start(S_L1, M_L1);
                else start(S_AIRL, M_AIRL);
            } else if (canc && P.st == S_L1) start(S_L2, M_L2);
            else if (canc && P.st == S_L2) start(S_L3, M_L3);
            break;
        case A_HEAVY:
            if (idle || (canc && (P.st == S_L1 || P.st == S_L2 || P.st == S_AIRL))) {
                if (gr) {
                    if (my > 0) start(S_UPPER, M_UPPER);
                    else start(S_HEAVY, M_HEAVY);
                } else {
                    if (my < 0) start(S_SLAM, M_SLAM), P.len = 0;
                    else start(S_AIRH, M_AIRH);
                }
            }
            break;
        case A_THROW:
            if ((idle || P.st == S_GUARD) && gr) {
                start(S_THROW, M_THROW);
                P.aux = mx ? mx : P.face;
            }
            break;
        case A_DASH:
            if ((idle || P.st == S_GUARD) && gr && P.dcd == 0) {
                G.enter(P, S_DASH, cf.dash_t, true);
                P.aux = mx ? mx : P.face;
                P.dcd = cf.dash_cd;
            }
            break;
        case A_SKILL:
            if ((idle || P.st == S_GUARD || canc) && P.en >= cf.en_bar && P.scd == 0 && (gr || G.skill_air_ok((int)P.skill, false))) {
                const MoveData& m = cf.mv[M_BLINK + P.skill];
                G.enter(P, S_SKILL, m.s + m.a + m.r, true);
                if (gr) P.vx = 0;
                P.en -= cf.en_bar;
                P.scd = m.cd;
                P.tg = G.nearest(i);
            }
            break;
        case A_SUPER:
            if ((idle || P.st == S_GUARD || canc) && P.en >= 3 * cf.en_bar && (gr || G.skill_air_ok((int)P.skill, true))) {
                const MoveData& m = cf.mv[M_XBLINK + P.skill];
                G.enter(P, S_SUPER, m.s + m.a + m.r, true);
                P.vx = 0;
                if (!gr) P.vy = 0;
                P.en -= 3 * cf.en_bar;
                P.tg = G.nearest(i);
            }
            break;
        default: break;
    }
    if (act == A_NONE || act == A_GUARD) {
        if (P.st == S_IDLE && my > 0) {
            if (gr) {
                G.enter(P, S_JUMPSQ, cf.jump_pre, true);
                P.aux = mx;
                P.vx = 0;
            } else if (!P.jumps && P.jt >= cf.jump2_gap) G.start_jump(P, i, true);
        } else if (P.st == S_IDLE && my < 0 && P.plat >= 0) {
            P.dropk = P.plat;
            P.dropt = cf.drop_t;
            P.plat = -2;
            P.vy = 0;
            P.y -= 1;
        } else if (P.st == S_UPPER && P.hit == 1 && P.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a && my > 0) {
            G.enter(P, S_IDLE, 0, true);
            G.start_jump(P, i, false);
        }
    }
}
static long STEPS = 0;
// 与 Game::step 相同的结算顺序，省掉字符串拷贝、统计和历史
static inline void stepF(const Act4* a) {
    ++STEPS;
    for (int i = 0; i < N; ++i) inputF(i, a[i]);
    for (int i = 0; i < N; ++i) {
        const i64 st = G.p[i].st;
        if (st == S_JUMPSQ || st == S_SKILL || st == S_SUPER || st == S_THROWING || st == S_PULLED) G.script(i);
    }
    for (int i = 0; i < N; ++i) G.physics(i);
    G.push_apart();
    const i64 lo = G.xmin(), hi = G.xmax();
    for (int i = 0; i < N; ++i) G.p[i].x = iclamp(G.p[i].x, lo, hi);
    if (G.no) {
        for (int k = 0; k < G.no; ++k)
            if (G.o[k].kind == O_MINE && (G.o[k].x < lo - G.cf.half_w || G.o[k].x > hi + G.cf.half_w)) G.del_obj(k--);
        G.objects();
    }
    for (int i = 0; i < N; ++i) {
        const i64 st = G.p[i].st;
        if ((st >= S_L1 && st <= S_SLAM) || st == S_SKILL || st == S_THROW) G.melee(i);
    }
    if (!G.hits.empty()) G.resolve();
    for (int i = 0; i < N; ++i) G.tick(i);
    ++G.t;
    bool foe = false;
    for (int i = 0; i < N; ++i) {
        if (G.p[i].hp <= 0 && G.p[i].st != S_KO) {
            G.enter(G.p[i], S_KO, 0, true);
            for (int k = 0; k < G.no; ++k)
                if (G.o[k].owner == i && (G.o[k].kind == O_MINE || G.o[k].kind == O_WAVE)) G.del_obj(k--);
        }
        if (i != ME && !ALLY[i] && G.p[i].st != S_KO) foe = true;
    }
    if (!foe || G.t >= G.cf.steps) G.over = true;
}

static inline int target_of(int i) { return G.nearest(i); }

static inline int rem_of(const Player& Q) {  // 还有几步不能动（不定长返回 0）
    if (Q.st == S_IDLE || Q.st == S_GUARD) return 0;
    if (Q.len <= 0) return Q.st == S_AIRHIT || Q.st == S_SLAM ? 8 : 4;
    return (int)(Q.len - Q.f + 1);
}

// 之后的习惯
static void neutral(int i, Run& r, Act4& a, int q) {
    const Player& P = G.p[i];
    const Player& Q = G.p[q];
    const i64 dx = Q.x - P.x, adx = iabs(dx), dy = Q.y - P.y;
    const i64 dir = dx >= 0 ? 1 : -1;
    a.face = dir;
    const bool gr = G.ground(P);
    if (gr) {
        const bool level = dy > -1200 && dy < 1500;
        const bool hurt = Q.st == S_HIT || Q.st == S_AIRHIT || Q.st == S_BREAK || Q.st == S_GSTUN || Q.st == S_PULLED;
        const bool vis = Q.f >= 7;
        const int rem = rem_of(Q);
        const bool inv = G.invul(Q);
        // 对手破绽：打得到就打
        if (!inv && level && Q.st != S_IDLE && Q.st != S_GUARD && Q.st != S_GSTUN && (hurt || vis || Q.st == S_LAND) && rem >= 5) {
            if (adx <= 1250) { a.act = A_LIGHT; return; }
            const bool danger = is_attack(Q.st) && Q.f <= G.mv(attack_move(Q.st)).s + G.mv(attack_move(Q.st)).a;
            if (!danger) {
                if (adx > 2600 && rem >= 13 && P.dcd == 0 && r.pl.nt != 2) { a.act = A_DASH; a.mx = dir; return; }
                if (adx - 1200 <= (rem - 5) * 200) { a.mx = dir; return; }
            }
        }
        // 看得见的攻击：防
        if (vis && !inv && adx < 3000 && dy > -2500 && dy < 4000 && (is_attack(Q.st) || (Q.st == S_SKILL && Q.skill == K_RUSH))) {
            a.act = A_GUARD;
            return;
        }
        if (inv && (Q.st == S_DOWN || Q.st == S_GETUP || Q.st == S_THROWN)) {
            if (adx > 1500) a.mx = dir; else if (r.pl.nt != 1) a.act = A_GUARD;
            return;
        }
        switch (r.pl.nt) {
            case 1:
                if (adx <= 1250 && level) { a.act = A_LIGHT; return; }
                break;
            case 2: a.mx = -dir; return;
            case 3:
                if (adx <= 1080 && iabs(dy) <= 300 && G.ground(Q) && Q.tprot <= 4) { a.act = A_THROW; return; }
                break;
            default:
                if (adx < 2200 && level) { a.act = A_GUARD; return; }
        }
        if (dy > 1200 && adx < 5000) { a.my = 1; a.mx = adx > 600 ? dir : 0; return; }
        if (dy < -1200 && P.plat >= 0 && adx < 4000) { a.my = -1; return; }
        if (adx > 900) a.mx = dir;
    } else {
        const i64 want = r.pl.nt == 2 ? -dir : (adx > 500 ? dir : 0);
        a.mx = want;
        const bool inbox = adx <= 1200 && dy > -2000 && dy < 1300;
        if (inbox && !G.invul(Q) && (r.pl.nt == 1 || Q.st == S_AIRHIT || Q.st == S_HIT) && r.pl.nt != 2) a.act = A_LIGHT;
        else if (P.vy < 60 && !P.jumps && dy > 1500 && P.jt >= 6 && r.pl.nt != 2) a.my = 1;
    }
}

static void policy(int i, Run& r, Act4& a) {
    a.mx = a.my = a.act = a.face = 0;
    Player& P = G.p[i];
    const int st = (int)P.st;
    if (st == S_KO) return;
    if (st == S_HIT || st == S_AIRHIT || st == S_PULLED) {
        if (r.pl.bu && P.combo >= r.pl.bu && P.en >= 1000 && !P.kd) a.act = A_BURST;
        if (r.pl.a == X_BURST && !r.acted) { a.act = A_BURST; r.acted = true; }
        r.air = 0;
        return;
    }
    const int am = attack_move(st);
    if (am >= 0) {
        if (!P.hit || P.f <= G.mv(am).s) return;
        const bool en1 = P.en >= 1000 && P.scd == 0, en3 = P.en >= 3000;
        const bool gr = G.ground(P);
        if (P.hit == 2) {
            if (r.pl.b == 1) {
                if (st == S_L1 || st == S_L2) a.act = A_LIGHT;
            } else if (r.pl.b == 2) {
                if (en1 && gr) a.act = A_SKILL;
            } else if (r.pl.b == 3) {
                if (en3 && (gr || G.skill_air_ok((int)P.skill, true))) a.act = A_SUPER;
            }
            return;
        }
        int c = r.pl.c;
        if (c == 5) return;
        if (c == 2 && !en3) c = 1;
        if ((c == 3 || c == 6) && !en1) c = 0;
        if (c == 7) {  // 立刻大招
            if (en3 && (gr || G.skill_air_ok((int)P.skill, true))) a.act = A_SUPER;
            return;
        }
        if (c == 8) {  // 立刻技能
            if (en1 && (gr || G.skill_air_ok((int)P.skill, false))) a.act = A_SKILL;
            return;
        }
        switch (st) {
            case S_L1: a.act = A_LIGHT; break;
            case S_L2:
                if (c == 1) a.act = A_HEAVY, a.my = 1;
                else if (c == 2) a.act = A_SUPER;
                else if (c == 3) a.act = A_SKILL;
                else if (c == 4) a.act = A_HEAVY;
                else a.act = A_LIGHT;
                break;
            case S_L3: case S_HEAVY:
                if (c == 2) a.act = A_SUPER;
                else if (c == 3 || c == 6) a.act = A_SKILL;
                break;
            case S_UPPER:
                if (c == 2) a.act = A_SUPER;
                else if (c == 3) a.act = A_SKILL;
                else if (P.f > G.mv(am).s + G.mv(am).a) {
                    const int q = target_of(i);
                    a.my = 1;
                    if (q >= 0) a.mx = iabs(G.p[q].x - P.x) > 500 ? isign(G.p[q].x - P.x) : 0;
                    r.acted = r.acted2 = true;
                }
                break;
            case S_AIRL:
                if (c == 2 && G.skill_air_ok((int)P.skill, true)) a.act = A_SUPER;
                else if (c == 4) a.act = A_HEAVY, a.my = -1;
                else a.act = A_HEAVY;
                break;
            case S_AIRH:
                if (c == 2 && G.skill_air_ok((int)P.skill, true)) a.act = A_SUPER;
                break;
        }
        return;
    }
    if (st == S_JUMPSQ) { r.air = 0; return; }
    if (st != S_IDLE && st != S_GUARD) return;
    const int q = target_of(i);
    if (q < 0) return;
    const Player& Q = G.p[q];
    const i64 dir = Q.x >= P.x ? 1 : -1;
    a.face = dir;
    const bool gr = G.ground(P);
    if (!gr) ++r.air;
    if (!r.acted) {
        if (r.wait < r.pl.d) {
            ++r.wait;
            switch (r.pl.mv) {
                case 1: a.mx = dir; break;
                case -1: a.mx = -dir; break;
                case 2: if (gr) a.act = A_GUARD; break;
            }
            return;
        }
        r.acted = true;
        r.air = gr ? 0 : r.air;
        switch (r.pl.a) {
            case X_NONE: r.acted2 = true; break;
            case X_L: a.act = A_LIGHT; r.acted2 = true; return;
            case X_H: a.act = A_HEAVY; r.acted2 = true; return;
            case X_U: a.act = A_HEAVY; a.my = 1; r.acted2 = true; return;
            case X_THROW: a.act = A_THROW; a.mx = dir; r.acted2 = true; return;
            case X_DASHF: a.act = A_DASH; a.mx = dir; r.acted2 = true; return;
            case X_DASHB: a.act = A_DASH; a.mx = -dir; r.acted2 = true; return;
            case X_SK: a.act = A_SKILL; r.acted2 = true; return;
            case X_SUP: a.act = A_SUPER; r.acted2 = true; return;
            case X_JN: a.my = 1; r.air = 0; return;
            case X_JF: a.my = 1; a.mx = dir; r.air = 0; return;
            case X_JB: a.my = 1; a.mx = -dir; r.air = 0; return;
            case X_JCH: a.my = 1; r.air = 0; return;
            case X_DROP: a.my = -1; r.air = 0; return;
            case X_SLAM: a.act = A_HEAVY; a.my = -1; r.acted2 = true; return;
            case X_J2F: a.my = 1; a.mx = dir; r.air = 0; return;
            case X_J2B: a.my = 1; a.mx = -dir; r.air = 0; return;
            case X_J2N: a.my = 1; r.air = 0; return;
            case X_GUARD: a.act = A_GUARD; r.acted2 = true; return;
            default: r.acted2 = true; break;
        }
    }
    if (!r.acted2 && !gr) {  // 起跳后的空中段
        a.mx = r.pl.a == X_JB || r.pl.a == X_J2B ? -dir : (r.pl.a == X_JN || r.pl.a == X_J2N ? 0 : dir);
        if (r.air >= r.pl.d2) {
            r.acted2 = true;
            switch (r.pl.a2) {
                case X_L: a.act = A_LIGHT; return;
                case X_H: a.act = A_HEAVY; return;
                case X_SLAM: a.act = A_HEAVY; a.my = -1; return;
                case X_SK: a.act = A_SKILL; return;
                case X_SUP: a.act = A_SUPER; return;
                case X_J2F: a.my = 1; a.mx = dir; return;
                case X_J2N: a.my = 1; a.mx = 0; return;
                default: break;
            }
        } else return;
    }
    neutral(i, r, a, q);
}

// ------------------------------------------------------------ 评价
struct Weights {
    D en = EN_W;
} W;
static D HPS = 1000.0;
static D w_foc = 0;  // 集火：残血的对手，每点伤害更值钱
static D w_me = 1, w_op = 1, w_al = 0, w_koMe = 0.6, w_koOp = 0.6, w_koAl = 0, w_mine = 0;

static inline D en_val(i64 e) { return W.en * (D)e / 1000.0 + (e >= 3000 ? 0.02 : 0.0); }

static D termv() {
    D v = 0;
    const Player& P = G.p[ME];
    if (P.st != S_KO) {
        v += en_val(P.en);
        v += 0.06 * (D)P.gd / 1000.0;
        const i64 lo = G.xmin(), hi = G.xmax();
        const i64 wd = imin(P.x - lo, hi - P.x);
        const D half = (D)(hi - lo) / 2;
        if (half > 1) v += 0.02 * std::min(1.0, (D)wd / std::min(half, 4000.0));
        if (P.st == S_DOWN || P.st == S_GETUP || P.st == S_THROWN) v -= 0.03;
        else if (P.st == S_AIRHIT || P.st == S_HIT || P.st == S_PULLED) v -= 0.06;
        else if (P.st == S_LOCKED) v -= 0.10;
        else if (P.st == S_BREAK) v -= 0.15;
        else if (P.st != S_IDLE && P.st != S_GUARD) v -= 0.0015 * std::min(30, rem_of(P));
    }
    if (MINEV > 0)
        for (int k = 0; k < G.no; ++k)
            if (G.o[k].kind == O_MINE) {
                const i64 cx = (G.xmin() + G.xmax()) / 2;
                const D z = MINEV * (1.0 - 0.5 * std::min(1.0, (D)iabs(G.o[k].x - cx) / 8000.0));
                if (G.o[k].owner == ME) v += z;
                else if (!ALLY[G.o[k].owner]) v -= z * w_op;
            }
    i64 best = 1 << 30;
    int nb = 0;
    for (int j = 0; j < N; ++j) {
        if (j == ME || ALLY[j] || G.p[j].st == S_KO) continue;
        const Player& Q = G.p[j];
        const D k = w_op;
        v -= k * en_val(Q.en) * (MODE == 1 ? 0.5 : 1.0);
        v -= k * 0.06 * (D)Q.gd / 1000.0;
        if (Q.st == S_DOWN || Q.st == S_GETUP || Q.st == S_THROWN) v += k * 0.03;
        else if (Q.st == S_AIRHIT || Q.st == S_HIT || Q.st == S_PULLED) v += k * 0.06;
        else if (Q.st == S_LOCKED) v += k * 0.10;
        else if (Q.st == S_BREAK) v += k * 0.15;
        else if (Q.st != S_IDLE && Q.st != S_GUARD) v += k * 0.0015 * std::min(30, rem_of(Q));
        const i64 lo = G.xmin(), hi = G.xmax();
        const D half = (D)(hi - lo) / 2;
        if (half > 1) v -= k * 0.02 * std::min(1.0, (D)imin(Q.x - lo, hi - Q.x) / std::min(half, 4000.0));
        const i64 ds = iabs(Q.x - P.x) + iabs(Q.y - P.y) * 3 / 2;
        if (ds < best) best = ds;
        ++nb;
    }
    if (nb) v -= (N > 2 ? F_APPR : APPR) * std::max(0.0, (D)(best - 1800)) / 1000.0;
    return v;
}

struct Track {
    i64 hp[MAXP];
    bool al[MAXP];
    void init() { for (int i = 0; i < N; ++i) hp[i] = G.p[i].hp, al[i] = G.p[i].st != S_KO && hp[i] > 0; }
    inline D delta() {
        D v = 0;
        for (int i = 0; i < N; ++i) {
            if (!al[i]) continue;
            const i64 h = G.p[i].hp;
            if (h == hp[i]) continue;
            const D dm = (D)(hp[i] - h) / HPS;
            hp[i] = h;
            const bool ko = h <= 0;
            if (ko) al[i] = false;
            if (i == ME) v -= w_me * dm + (ko ? w_koMe : 0);
            else if (ALLY[i]) v -= w_al * dm + (ko ? w_koAl : 0);
            else {
                if (w_foc > 0) v += w_foc * dm * std::max(0.0, 1.0 - (D)(h > 0 ? h : 0) / HPS);
                v += w_op * dm + (ko ? w_koOp : 0);
                if (w_mine > 0 && G.lasthit[i] == ME) v += w_mine * dm + (ko ? F_KOMINE : 0);
            }
        }
        return v;
    }
};

// ------------------------------------------------------------ 主体
struct Hist {
    Player p[MAXP];
    Obj o[MAXOBJ];
    int no = 0;
    Action a;
};

struct Hyp {
    Lite s;
    Run r[MAXP];
    D w;
    int cat;
};

enum Cat { C_WAIT = 0, C_L, C_H, C_U, C_T, C_DF, C_DB, C_SK, C_SUP, C_J, NCAT };

struct Learn {
    // 按距离档统计对手每个能动步出什么
    D cnt[4][NCAT];
    D tot[4];
    D bo = 30, bc = 1;  // 能替身的步数 / 真的替身的次数
    D mvc[4][4];  // 走近 / 后退 / 站 / 防
    void init() {
        static const D pr[4][NCAT] = {
            // 贴身
            {0, .050, .008, .012, .028, .008, .016, .012, .020, .030},
            {0, .012, .010, .006, .003, .014, .010, .014, .020, .035},
            {0, .002, .002, .002, .000, .012, .006, .014, .018, .030},
            {0, .001, .001, .001, .000, .010, .004, .010, .010, .025}};
        for (int b = 0; b < 4; ++b) {
            tot[b] = LTOT;
            for (int c = 0; c < NCAT; ++c) cnt[b][c] = pr[b][c] * tot[b];
            mvc[b][0] = b == 0 ? 4 : 12;
            mvc[b][1] = 6;
            mvc[b][2] = 5;
            mvc[b][3] = b == 0 ? 8 : b == 1 ? 5 : 2;
        }
    }
};

static inline int dbucket(i64 adx, i64 ady) {
    if (ady > 1800) return adx < 6000 ? 2 : 3;
    return adx < 1400 ? 0 : adx < 3000 ? 1 : adx < 7000 ? 2 : 3;
}

struct Bot {
    int choose_skill(const GameInfo& gi) { return gi.n == 2 ? MYSKILL : gi.cf.mode != 2 ? F_SKILL : gi.boss() == gi.me() ? B_SKILL : T_SKILL; }
    static const int SKILL = MYSKILL;

    Hist H[32];
    Obs prev;
    bool have_prev = false;
    Learn L[MAXP];
    std::vector<Hyp> hy;
    std::vector<Run> mine;
    Run lastRun;
    i64 lastT = -9;
    std::chrono::steady_clock::time_point T0;
    D el() const { return std::chrono::duration<D, std::micro>(std::chrono::steady_clock::now() - T0).count(); }

    void init(const GameInfo& gi) {
        N = gi.n;
        ME = gi.me();
        MODE = (int)gi.cf.mode;
        G.cf = gi.cf;
        G.cf.players = N;
        G.cf.ff = MODE == 2;
        G.map = gi.map;
        G.n = N;
        G.keep_hist = false;
        G.record = false;
        G.hits.reserve(64);
        rs ^= (u64)std::chrono::steady_clock::now().time_since_epoch().count() * 0x9E3779B97F4A7C15ULL;
        for (int i = 0; i < 10; ++i) rnd();
        for (int i = 0; i < N; ++i) {
            ALLY[i] = gi.team_of(i) == gi.team_of(ME);
            L[i].init();
        }
        if (MODE == 1) {
            w_me = 1.0; w_op = F_OP; w_koMe = F_KOME; w_koOp = 0.12; w_mine = F_MINE;
            w_foc = F_FOC;
            if (N == 2) w_op = 1.0, w_mine = 0, w_koOp = 0.6, w_foc = 0;
        } else if (MODE == 2) {
            int en = 0, al = 0;
            for (int i = 0; i < N; ++i) (ALLY[i] ? al : en)++;
            w_al = 0.75; w_koAl = 0.35;
            if (gi.boss() == ME) { w_op = B_OP; w_koOp = B_KO; w_me = 1.0; w_foc = B_FOC; }
            else if (en > 1) { w_op = 0.8; w_koOp = 0.45; }
        }
        hy.reserve(512);
        mine.reserve(256);
    }

    // 从上一帧观察到这一帧观察，推断对手 t-7 那一步按了什么
    void learn(const Obs& o) {
        if (!have_prev || o.t < 8) return;
        for (int e = 0; e < N; ++e) {
            if (ALLY[e]) continue;
            const Player& A = prev.p[e];
            const Player& B = o.p[e];
            if (B.st == S_KO) continue;
            if ((A.st == S_HIT || A.st == S_AIRHIT || A.st == S_PULLED) && !A.kd && A.en >= 1000 && A.combo >= 1) {
                L[e].bo += 1;
                if (B.en < A.en - 500 && B.inv > 0) L[e].bc += 1;
            }
            if (A.st != S_IDLE && A.st != S_GUARD) continue;
            // 离他最近的人（用我的历史）
            const Hist& h = H[(o.t - 7) & 31];
            const Player& m = h.p[ME];
            const int b = dbucket(iabs(m.x - A.x), iabs(m.y - A.y));
            const bool gr = A.plat >= -1;
            int c = C_WAIT;
            switch (B.st) {
                case S_L1: case S_AIRL: if (B.f <= 2) c = C_L; break;
                case S_HEAVY: case S_AIRH: case S_SLAM: if (B.f <= 2) c = C_H; break;
                case S_UPPER: if (B.f <= 2) c = C_U; break;
                case S_THROW: c = C_T; break;
                case S_DASH: c = (B.aux > 0) == (m.x > A.x) ? C_DF : C_DB; break;
                case S_SKILL: c = C_SK; break;
                case S_SUPER: c = C_SUP; break;
                case S_JUMPSQ: c = C_J; break;
                case S_IDLE: case S_GUARD: case S_LAND: break;
                default: continue;
            }
            if (!gr && B.st == S_IDLE) { if (B.jumps > A.jumps) c = C_J; else { L[e].tot[b] += 1; continue; } }
            L[e].tot[b] += 1;
            L[e].cnt[b][c] += 1;
            if (c == C_WAIT && gr) {
                int k = 2;
                if (B.st == S_GUARD) k = 3;
                else if (B.x != A.x) k = ((B.x > A.x) == (m.x > A.x)) ? 0 : 1;
                L[e].mvc[b][k] += 0.5;
            }
        }
    }

    int best_c(const Player& P) {
        if (P.en >= 2900) return 2;
        if (P.en >= 1000) return P.skill == K_RUSH || P.skill == K_CHAIN || P.skill == K_WAVE ? 3 : 1;
        return rnd() & 1 ? 1 : 0;
    }

    // 对手的计划库（带先验权重）
    void enemy_plans(int e, const Player& E, const Player& T, std::vector<Plan>& out) {
        out.clear();
        const int b = dbucket(iabs(T.x - E.x), iabs(T.y - E.y));
        const Learn& le = L[e];
        const D tot = le.tot[b];
        const bool gr = E.plat >= -1 || E.st == S_DOWN || E.st == S_GETUP;
        const bool air = E.plat == -2 && E.st == S_IDLE;
        D rate[NCAT];
        for (int c = 0; c < NCAT; ++c) rate[c] = le.cnt[b][c] / tot;
        if (E.en < 940) rate[C_SK] = 0;
        else rate[C_SK] *= 2;
        if (E.en < 2940) rate[C_SUP] = 0;
        else rate[C_SUP] *= 3;
        if (E.dcd > 6) rate[C_DF] = rate[C_DB] = 0;
        if (air) {
            rate[C_T] = rate[C_DF] = rate[C_DB] = rate[C_U] = 0;
            rate[C_L] = std::max(rate[C_L], b <= 1 ? 0.03 : 0.004);
            rate[C_H] = std::max(rate[C_H], b <= 1 ? 0.03 : 0.006);
            if (E.jumps) rate[C_J] = 0;
        }
        D sum = 0;
        for (int c = 1; c < NCAT; ++c) sum += rate[c];
        if (sum > 0.5) { for (int c = 1; c < NCAT; ++c) rate[c] *= 0.5 / sum; sum = 0.5; }
        const D bq = std::min(0.9, 9.0 * le.bc / le.bo);
        const D* mc = le.mvc[b];
        const D ms = mc[0] + mc[1] + mc[2] + mc[3];
        static const int mvs[4] = {1, -1, 0, 2};
        static const int dl[7] = {0, 1, 2, 4, 6, 9, 13};
        static const int dw[7] = {1, 1, 2, 2, 3, 4, 4};
        auto add = [&](int mv, int d, int a, D w, int nt, int a2 = 0, int d2 = 0) {
            if (w <= 0) return;
            Plan p;
            p.mv = mv; p.d = d; p.a = a; p.nt = nt; p.a2 = a2; p.d2 = d2;
            p.c = best_c(E);
            p.b = rnd() % 3 == 0 ? (E.en >= 1000 && (rnd() & 1) ? 2 : 1) : 0;
            p.bu = 0;
            if (E.en >= 1000)
                for (int k = 1; k < 6; ++k) if (rnd01() < bq) { p.bu = k; break; }
            p.w = (float)w;
            out.push_back(p);
        };
        for (int m = 0; m < 4; ++m) {
            const D mw = mc[m] / ms;
            if (air && mvs[m] == 2) continue;
            for (int k = 0; k < 7; ++k) {
                const D sv = std::pow(1 - sum, dl[k]) * dw[k] * mw;
                const int nt = (int)(rnd() % 4);
                const int d = dl[k];
                add(mvs[m], d, X_L, sv * rate[C_L], nt);
                if (gr || !air) {
                    add(mvs[m], d, X_H, sv * rate[C_H], nt);
                    add(mvs[m], d, X_U, sv * rate[C_U], nt);
                    add(mvs[m], d, X_THROW, sv * rate[C_T], nt);
                    add(mvs[m], d, X_DASHF, sv * rate[C_DF], nt);
                    add(mvs[m], d, X_DASHB, sv * rate[C_DB], nt);
                    if (k != 1 && k != 3) {
                        add(mvs[m], d, X_JF, sv * rate[C_J] * 0.8, nt, X_L, 5 + (int)(rnd() % 10));
                        add(mvs[m], d, X_JF, sv * rate[C_J] * 0.6, nt, X_SLAM, 6 + (int)(rnd() % 8));
                        add(mvs[m], d, X_JB, sv * rate[C_J] * 0.6, 2);
                    }
                } else {
                    add(mvs[m], d, X_H, sv * rate[C_H] * 0.5, nt);
                    add(mvs[m], d, X_SLAM, sv * rate[C_H] * 0.8, nt);
                    add(mvs[m], d, X_J2F, sv * rate[C_J], nt);
                }
                add(mvs[m], d, X_SK, sv * rate[C_SK], nt);
                add(mvs[m], d, X_SUP, sv * rate[C_SUP], nt);
            }
            const D sv = std::pow(1 - sum, 17) * mw;
            for (int nt = 0; nt < 4; ++nt) add(mvs[m], 17, X_NONE, sv * 0.25, nt);
            // 看到我以后才变的习惯：早早进入默认反应
            for (int nt = 0; nt < 4; ++nt) add(mvs[m], 5, X_NONE, sv * 0.15, nt);
        }
    }

    void my_plans(const Player& P, const Obs& o) {
        mine.clear();
        const int q = o.nearest();
        const Player& Q = o.p[q < 0 ? ME : q];
        const i64 adx = iabs(Q.x - P.x), dy = Q.y - P.y;
        const bool en1 = P.en >= 1000 && P.scd == 0, en3 = P.en >= 3000;
        auto add = [&](int mv, int d, int a, int c = 0, int b = 0, int nt = 0, int a2 = 0, int d2 = 0) {
            Plan p;
            p.mv = mv; p.d = d; p.a = a; p.c = c; p.b = b; p.nt = nt; p.a2 = a2; p.d2 = d2;
            Run r;
            r.pl = p;
            mine.push_back(r);
        };
        const int st = (int)P.st;
        if (st == S_HIT || st == S_AIRHIT || st == S_PULLED) {
            add(0, 0, X_NONE);
            add(0, 0, X_NONE, 0, 0, 1);
            add(0, 0, X_BURST);
            add(0, 0, X_BURST, 0, 0, 1);
            return;
        }
        if (attack_move(st) >= 0) {
            // 取消选择：直接枚举接法
            if (P.hit == 1) {
                for (int c : {5, 0, 1, 4}) add(0, 0, X_NONE, c), add(0, 0, X_NONE, c, 0, 1);
                if (en1) for (int c : {3, 6, 8}) add(0, 0, X_NONE, c), add(0, 0, X_NONE, c, 0, 1);
                if (en3) for (int c : {2, 7}) add(0, 0, X_NONE, c), add(0, 0, X_NONE, c, 0, 1);
            } else {
                add(0, 0, X_NONE, 0, 0, 0);
                add(0, 0, X_NONE, 0, 0, 2);
                add(0, 0, X_NONE, 0, 1, 0);
                add(0, 0, X_NONE, 1, 1, 0);
                if (en1) add(0, 0, X_NONE, 0, 2, 0);
                if (en3) add(0, 0, X_NONE, 0, 3, 0);
            }
            return;
        }
        const bool gr = P.plat >= -1;
        const int cb = en3 ? 2 : en1 && P.skill != K_BLINK && P.skill != K_MINE && P.skill != K_COUNTER ? 3 : 1;
        if (gr) {
            // 移动 / 防御
            add(1, 6, X_NONE, 0, 0, 0);
            add(1, 12, X_NONE, 0, 0, 1);
            add(-1, 6, X_NONE, 0, 0, 0);
            add(-1, 14, X_NONE, 0, 0, 2);
            add(2, 6, X_NONE, 0, 0, 0);
            add(2, 14, X_NONE, 0, 0, 1);
            add(0, 6, X_NONE, 0, 0, 0);
            add(0, 12, X_NONE, 0, 0, 1);
            add(2, 3, X_NONE, 0, 0, 3);
            const bool near = adx < 4500 && dy < 4500 && dy > -3500;
            if (near) {
                add(0, 0, X_L, cb, 0, 0);
                add(0, 0, X_L, 0, 1, 0);
                add(0, 0, X_L, 1, 0, 2);
                add(0, 0, X_THROW, 0, 0, 0);
                add(0, 0, X_U, 1, 0, 0);
                add(0, 0, X_H, en1 ? 3 : 0, 0, 0);
                for (int d : {2, 4, 7}) {
                    add(1, d, X_L, cb, 0, 0);
                    add(1, d, X_THROW, 0, 0, 0);
                    add(2, d, X_L, cb, 0, 0);
                    add(2, d, X_THROW, 0, 0, 0);
                    add(-1, d, X_L, cb, 0, 0);
                }
                add(-1, 5, X_H, 0, 0, 0);
                add(1, 4, X_H, 0, 0, 0);
                add(1, 11, X_L, cb, 0, 0);
                add(0, 4, X_L, cb, 0, 0);
                add(0, 5, X_U, 1, 0, 0);
            }
            if (P.dcd == 0) {
                add(0, 0, X_DASHF, cb, 0, 0);
                add(0, 0, X_DASHF, cb, 0, 1);
                add(0, 0, X_DASHF, cb, 0, 3);
                add(0, 0, X_DASHB, cb, 0, 0);
                add(0, 0, X_DASHB, cb, 0, 1);
                for (int d : {1, 2, 4}) add(2, d, X_DASHF, cb, 0, 1);
                add(2, 2, X_DASHB, cb, 0, 0);
            }
            add(0, 0, X_JF, cb, 0, 0, X_L, 9);
            add(0, 0, X_JF, cb, 0, 0, X_L, 16);
            add(0, 0, X_JF, cb, 0, 0, X_SLAM, 10);
            add(0, 0, X_JF, cb, 0, 0, X_H, 14);
            add(0, 0, X_JF, cb, 0, 0, X_NONE, 60);
            add(0, 0, X_JF, cb, 0, 0, X_J2F, 12);
            add(0, 0, X_JN, cb, 0, 0, X_L, 5);
            add(0, 0, X_JN, cb, 0, 0, X_NONE, 60);
            add(0, 0, X_JN, cb, 0, 0, X_J2N, 12);
            add(0, 0, X_JB, cb, 0, 2, X_NONE, 60);
            if (P.plat >= 0) add(0, 0, X_DROP, cb, 0, 0, X_NONE, 2), add(0, 0, X_DROP, cb, 0, 0, X_L, 4);
            if (en1) {
                add(0, 0, X_SK, cb, 0, 0);
                add(0, 0, X_SK, cb, 0, 1);
                add(1, 3, X_SK, cb, 0, 0);
                add(0, 4, X_SK, cb, 0, 1);
            }
            if (en3) {
                add(0, 0, X_SUP);
                add(1, 3, X_SUP);
                add(0, 5, X_SUP);
            }
        } else {
            add(1, 5, X_NONE, 0, 0, 0);
            add(1, 5, X_NONE, 0, 0, 1);
            add(-1, 14, X_NONE, 0, 0, 2);
            add(0, 5, X_NONE, 0, 0, 0);
            add(0, 0, X_L, cb, 0, 0);
            add(0, 0, X_L, 4, 0, 0);
            add(0, 0, X_H, en3 ? 7 : 0, 0, 0);
            add(0, 0, X_SLAM);
            for (int m : {1, 0, -1})
                for (int d : {2, 5, 9}) {
                    add(m, d, X_L, cb, 0, 0);
                    add(m, d, X_SLAM);
                    if (d != 2) add(m, d, X_H, 0, 0, 0);
                }
            if (!P.jumps) {
                add(0, 0, X_J2F, cb, 0, 0, X_L, 8);
                add(0, 0, X_J2F, cb, 0, 0, X_NONE, 60);
                add(0, 0, X_J2B, cb, 0, 2, X_NONE, 60);
                add(0, 0, X_J2N, cb, 0, 0, X_NONE, 60);
                add(1, 5, X_J2F, cb, 0, 0, X_L, 8);
            }
            if (en1 && G.skill_air_ok((int)P.skill, false)) {
                add(0, 0, X_SK, cb, 0, 0);
                add(0, 0, X_SK, cb, 0, 1);
                add(1, 4, X_SK, cb, 0, 1);
            }
            if (en3 && G.skill_air_ok((int)P.skill, true)) {
                add(0, 0, X_SUP);
                add(1, 4, X_SUP);
            }
        }
    }

    // 随机补充一些时机不同的计划
    void rand_plans(const Player& P, int cb) {
        const bool gr = P.plat >= -1;
        const bool en1 = P.en >= 1000 && P.scd == 0, en3 = P.en >= 3000;
        for (int k = 0; k < NRAND; ++k) {
            Plan p;
            p.mv = (int8_t)((int)(rnd() % (gr ? 4 : 3)) - 1);
            p.d = (int8_t)(rnd() % 14);
            p.nt = (int8_t)(rnd() % 4);
            p.c = (int8_t)(rnd() % 3 ? cb : (int)(rnd() % 9));
            p.b = (int8_t)(rnd() % 4 ? 0 : 1 + (int)(rnd() % 3));
            if (gr) {
                static const int8_t ga[13] = {X_NONE, X_L, X_L, X_H, X_U, X_THROW, X_DASHF, X_DASHB, X_JF, X_JF, X_JN, X_JB, X_DROP};
                p.a = ga[rnd() % 13];
                if (p.a == X_DROP && P.plat < 0) p.a = X_JF;
                if ((p.a == X_DASHF || p.a == X_DASHB) && P.dcd > p.d) p.a = X_L;
                static const int8_t aa[7] = {X_NONE, X_L, X_L, X_H, X_SLAM, X_J2F, X_J2N};
                p.a2 = aa[rnd() % 7];
                p.d2 = (int8_t)(1 + rnd() % 24);
            } else {
                static const int8_t ga[7] = {X_NONE, X_L, X_L, X_H, X_SLAM, X_J2F, X_J2B};
                p.a = ga[rnd() % 7];
                if (P.jumps && (p.a == X_J2F || p.a == X_J2B)) p.a = X_L;
                p.a2 = (int8_t)(rnd() & 1 ? X_L : X_SLAM);
                p.d2 = (int8_t)(1 + rnd() % 14);
            }
            if (en1 && rnd() % 8 == 0) p.a = X_SK;
            if (en3 && rnd() % 8 == 0) p.a = X_SUP;
            Run r;
            r.pl = p;
            mine.push_back(r);
        }
    }

    D rollout(const Hyp& h, const Run& mr, int hz) {
        load(h.s);
        Run r[MAXP];
        for (int i = 0; i < N; ++i) r[i] = h.r[i];
        r[ME] = mr;
        static Act4 ac[MAXP];
        Track tr;
        tr.init();
        D v = 0, g = 1;
        for (int k = 0; k < hz; ++k) {
            for (int i = 0; i < N; ++i) policy(i, r[i], ac[i]);
            stepF(ac);
            v += g * tr.delta();
            g *= GAMMA;
            if (G.over || !tr.al[ME]) return v;
        }
        return v + g * termv();
    }

    Action decide(const Obs& o) {
        T0 = std::chrono::steady_clock::now();
        Action out = think(o);
        say(o, out);
        H[o.t & 31].a = Action();
        Action& sv = H[o.t & 31].a;
        sv.mx = out.mx; sv.my = out.my; sv.act = out.act; sv.face = out.face;
        prev = o;
        have_prev = true;
        return out;
    }

    int koSaid = 0;
    void say(const Obs& o, Action& a) {
        if (o.t == 0) {
            a.say = "你动手之前，我已经看完了。";
            a.last_words = "这一步……我没算到。";
        }
        if (o.t == 1) a.victory = "你的下一招，我六步前就拆完了。";
        if (a.act == A_SUPER) a.say = "千手已推演，收！";
        else if (o.t > 0) {
            for (int e = 0; e < N; ++e)
                if (!ALLY[e] && o.alive(e) && o.p[e].hp < 220) { a.say = "算到这里，刚好。"; break; }
        }
        if (o.grouped) {
            const int q = o.nearest();
            if (q >= 0) a.msg = Message{1, 0, q};
        }
    }

    Action think(const Obs& o) {
        Action out;
        const Player& P = o.me();
        // 记录现在
        Hist& h = H[o.t & 31];
        for (int i = 0; i < N; ++i) h.p[i] = o.p[i];
        h.no = 0;
        for (const Obj& w : o.objs) if (o.ally((int)w.owner) && h.no < MAXOBJ) h.o[h.no++] = w;
        learn(o);
        if (P.st == S_KO) return out;
        const int q0 = o.nearest();
        if (q0 < 0) return out;
        const bool idle = P.st == S_IDLE || P.st == S_GUARD;
        const bool canc = G.can_cancel(P) && !(P.st == S_SLAM);
        const bool bur = (P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= G.cf.en_bar && P.combo >= 1;
        if (!idle && !canc && !bur) return out;

        // 6 步以前的完整局面
        const i64 tb = imax(0, o.t - G.cf.delay);
        const Hist& hb = H[tb & 31];
        Lite base;
        base.no = 0;
        base.t = tb;
        for (int i = 0; i < N; ++i) {
            base.p[i] = ALLY[i] ? hb.p[i] : o.p[i];
            base.lasthit[i] = -1;
        }
        for (int k = 0; k < hb.no && base.no < MAXOBJ; ++k) base.o[base.no++] = hb.o[k];
        for (const Obj& w : o.objs) if (!o.ally((int)w.owner) && base.no < MAXOBJ) base.o[base.no++] = w;

        if (N == 2 && HPW > 0) {
            const D a = (D)P.hp, b = (D)o.p[q0].hp, s = 2 * (a + b);
            w_me = 1 + HPW * ((a + 3 * b) / s - 1);
            w_op = 1 + HPW * ((3 * a + b) / s - 1);
        }
        // 对手假设：从 tb 推到现在，和我亲眼所见对不上的降权
        hy.clear();
        static std::vector<Plan> ep[MAXP];
        static std::vector<Hyp> cand;
        cand.clear();
        int ne = 0, only = -1;
        for (int e = 0; e < N; ++e) {
            if (e == ME || base.p[e].st == S_KO) continue;
            int tq = ME;
            if (N > 2) {
                load(base);
                tq = G.nearest(e);
                if (tq < 0) tq = ME;
            }
            enemy_plans(e, base.p[e], base.p[tq], ep[e]);
            if (!ALLY[e]) ++ne, only = e;
        }
        const int ks = (int)(o.t - tb);
        static Act4 ac[MAXP];
        auto catchup = [&](Hyp& c) {
            load(base);
            for (int k = 0; k < ks; ++k) {
                const Hist& hh = H[(tb + k) & 31];
                for (int i = 0; i < N; ++i)
                    if (i == ME) ac[i].mx = hh.a.mx, ac[i].my = hh.a.my, ac[i].act = hh.a.act, ac[i].face = hh.a.face;
                    else if (ALLY[i]) ac[i].mx = ac[i].my = ac[i].act = ac[i].face = 0;
                    else policy(i, c.r[i], ac[i]);
                stepF(ac);
                G.over = false;
                if (N > 2)
                    for (int i = 0; i < N; ++i)
                        if (i != ME && ALLY[i]) G.p[i] = H[(tb + k + 1) & 31].p[i];
            }
            const Player& S = G.p[ME];
            if (S.st != P.st) c.w *= 0.02;
            else if (S.hit != P.hit) c.w *= 0.05;
            if (S.hp != P.hp) c.w *= 0.04;
            const i64 ex = iabs(S.x - P.x) + iabs(S.y - P.y);
            if (ex > 40) c.w *= ex > 400 ? 0.1 : 0.35;
            if (iabs(S.en - P.en) > 5) c.w *= 0.3;
            for (int i = 0; i < N; ++i) if (ALLY[i]) G.p[i] = o.p[i];
            int no = 0;
            for (int k = 0; k < G.no; ++k) if (!ALLY[G.o[k].owner]) G.o[no++] = G.o[k];
            G.no = no;
            for (const Obj& w : o.objs) if (o.ally((int)w.owner)) G.add_obj(w);
            G.t = o.t;
            save(c.s);
        };
        if (N == 2) {
            for (const Plan& p : ep[only]) {
                cand.emplace_back();
                Hyp& c = cand.back();
                c.r[only].pl = p;
                c.w = p.w;
                catchup(c);
            }
        } else {
            D cum[MAXP] = {};
            for (int e = 0; e < N; ++e) if (e != ME) for (const Plan& p : ep[e]) cum[e] += p.w;
            const int S = N <= 4 ? 70 : 48;
            for (int s = 0; s < S; ++s) {
                cand.emplace_back();
                Hyp& c = cand.back();
                c.w = 1;
                for (int e = 0; e < N; ++e) {
                    if (e == ME || ep[e].empty() || base.p[e].st == S_KO) continue;
                    D x = rnd01() * cum[e];
                    size_t k = 0;
                    while (k + 1 < ep[e].size() && x >= ep[e][k].w) x -= ep[e][k].w, ++k;
                    c.r[e].pl = ep[e][k];
                }
                catchup(c);
                if (el() > BUDGET_US * 0.25) break;
            }
        }
        // 分层抽样出 K 列
        const int K = KCOL;
        D tw = 0;
        for (auto& c : cand) tw += c.w;
        static std::vector<int> col;
        static std::vector<D> cw;
        col.clear();
        cw.clear();
        if (tw <= 0) return out;
        {
            const D stp = tw / K;
            D u = rnd01() * stp, acc = 0;
            for (size_t i = 0; i < cand.size(); ++i) {
                acc += cand[i].w;
                int m = 0;
                while (u < acc) ++m, u += stp;
                if (m) col.push_back((int)i), cw.push_back(m);
            }
            // 打乱列序，时间不够时提前截断也无偏
            for (size_t i = col.size(); i > 1; --i) {
                const size_t j = rnd() % i;
                std::swap(col[i - 1], col[j]);
                std::swap(cw[i - 1], cw[j]);
            }
        }
        my_plans(P, o);
        if (idle) {
            rand_plans(P, P.en >= 3000 ? 2 : P.en >= 1000 && P.skill != K_BLINK && P.skill != K_MINE && P.skill != K_COUNTER ? 3 : 1);
        }
        int contI = -1;
        if (lastT == o.t - 1 && idle) contI = (int)mine.size(), mine.push_back(lastRun);
        const int A = (int)mine.size(), C = (int)col.size();
        if (!A || !C) return out;
        static D M[256][128];
        static bool on[256];
        static D av[256];
        for (int i = 0; i < A; ++i) on[i] = true, av[i] = 0;
        int done = 0;
        int alive_n = A;
        const int hz = N == 2 ? HZ : F_HZ;
        for (int c = 0; c < C; ++c) {
            bool cut = false;
            for (int i = 0; i < A; ++i) {
                if (!on[i]) continue;
                if (c > 2 && (i & 3) == 0 && el() > BUDGET_US) { cut = true; break; }
                M[i][c] = rollout(cand[col[c]], mine[i], hz);
            }
            if (cut) break;
            ++done;
            for (int i = 0; i < A; ++i) if (on[i]) av[i] += M[i][c] * cw[c];
            if (el() > BUDGET_US) break;
            // 逐步淘汰明显差的
            if ((done == 5 || done == 10 || done == 18 || done == 30) && alive_n > 10) {
                static std::vector<D> tmp;
                tmp.clear();
                for (int i = 0; i < A; ++i) if (on[i]) tmp.push_back(av[i]);
                const size_t keep = (size_t)(alive_n * (done == 5 ? 0.6 : 0.6));
                std::nth_element(tmp.begin(), tmp.begin() + (long)keep, tmp.end(), std::greater<D>());
                const D th = tmp[keep];
                for (int i = 0; i < A; ++i) if (on[i] && av[i] <= th) on[i] = false, --alive_n;
            }
        }
        if (!done) return out;
        // 对手也会挑对他有利的：先验 × 理性度，几轮迭代
        static D qv[128], pv[256], rowv[256];
        for (int c = 0; c < done; ++c) qv[c] = cw[c];
        int best = -1;
        for (int it = 0; it < 12; ++it) {
            D qs = 0;
            for (int c = 0; c < done; ++c) qs += qv[c];
            D mx = -1e9;
            for (int i = 0; i < A; ++i) {
                if (!on[i]) continue;
                D s = 0;
                for (int c = 0; c < done; ++c) s += qv[c] * M[i][c];
                s /= qs;
                if (i == contI) s += CONT;
                rowv[i] = it == 0 ? s : 0.5 * rowv[i] + 0.5 * s;
                if (rowv[i] > mx) mx = rowv[i], best = i;
            }
            const D lam = N == 2 ? LAMBDA : F_LAM;
            if (lam <= 0) break;
            D ps = 0;
            for (int i = 0; i < A; ++i) if (on[i]) pv[i] = std::exp(PTEMP * (rowv[i] - mx)), ps += pv[i];
            for (int c = 0; c < done; ++c) {
                D s = 0;
                for (int i = 0; i < A; ++i) if (on[i]) s += pv[i] * M[i][c];
                qv[c] = cw[c] * std::exp(-lam * s / ps);
            }
        }
        if (best < 0) return out;
        // 输出该计划的第一步
        load(cand[col[0]].s);
        Run r = mine[best];
        Act4 oa;
        policy(ME, r, oa);
        lastRun = r;
        lastT = o.t;
        out.mx = oa.mx; out.my = oa.my; out.act = oa.act; out.face = oa.face;
#ifdef DBG
        std::cerr << o.t << " st" << P.st << " A" << A << " C" << C << " done" << done << " best a" << (int)mine[best].pl.a << " mv" << (int)mine[best].pl.mv << " d" << (int)mine[best].pl.d
                  << " c" << (int)mine[best].pl.c << " v" << rowv[best] << " us" << el() << " steps" << STEPS << "\n"; STEPS = 0;
#endif
        return out;
    }
};

FIGHT_MAIN(Bot)
