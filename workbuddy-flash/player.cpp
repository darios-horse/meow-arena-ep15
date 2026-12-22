// 墨 · 武林大会参赛程序
#include "fight.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>
using namespace fight;

static inline int sgn(i64 v) { return (v > 0) - (v < 0); }

struct Bot {
    static const int SKILL = K_BLINK;
    static const int MAXD = 7;
    static const int BEAM = 20;
    static const int BEAM_M = 10;

    const GameInfo* gi = nullptr;
    int me = 0, n = 2, mode = 0, boss = -1;
    i64 W = 0, H = 0;
    int foe = 1;
    int mfoe = -1;

    struct Hyp {
        Game g;
        int score = 0;
        u64 h = 0;
    };
    std::vector<Hyp> hyps;   // 当前时刻的信念（只用于一对一）
    struct Hist { Obs o; Action a; };
    std::vector<Hist> hist;  // 最近若干步的观察和我的动作
    bool beam_on = false;

    void init(const GameInfo& g) {
        gi = &g;
        me = g.me(); n = g.n; mode = g.cf.mode; boss = g.boss();
        W = g.M().w; H = g.M().h;
        hyps.clear(); hist.clear();
        beam_on = (g.cf.delay <= MAXD);
        foe = 1 - me;
    }

    static u64 mix64(u64 h, u64 v) {
        h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
        return h;
    }
    static u64 hashPlayer(u64 h, const Player& p) {
        i64 f[P_FIELDS];
        player_fields(p, f);
        for (int i = 0; i < P_FIELDS; ++i) h = mix64(h, (u64)f[i]);
        return h;
    }
    static u64 hashGame(const Game& g) {
        u64 h = 1469598103934665603ULL;
        h = mix64(h, (u64)g.t);
        for (int i = 0; i < g.n; ++i) h = hashPlayer(h, g.p[i]);
        for (int i = 0; i < g.no; ++i) {
            const Obj& w = g.o[i];
            h = mix64(h, (u64)w.kind); h = mix64(h, (u64)w.owner);
            h = mix64(h, (u64)w.x); h = mix64(h, (u64)w.y);
            h = mix64(h, (u64)w.vx); h = mix64(h, (u64)w.vy);
            h = mix64(h, (u64)w.age); h = mix64(h, (u64)w.arg);
        }
        return h;
    }
    static bool samePlayer(const Player& a, const Player& b) {
        i64 x[P_FIELDS], y[P_FIELDS];
        player_fields(a, x); player_fields(b, y);
        for (int i = 0; i < P_FIELDS; ++i) if (x[i] != y[i]) return false;
        return true;
    }

    // ---------------- 敌方动作候选 ----------------
    void genEnemyActs(const Game& g, int e, std::vector<Action>& out) {
        out.clear();
        const Player& P = g.p[e];
        const Config& cf = g.cf;
        auto add = [&](int mx, int my, int act, int face = 0) {
            Action a; a.mx = mx; a.my = my; a.act = act; a.face = face;
            out.push_back(a);
        };
        if (!g.alive(e)) { add(0, 0, 0); return; }
        if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= cf.en_bar && P.combo >= 1 && P.hp > 0)
            add(0, 0, A_BURST);
        int tgt = g.nearest(e);
        int dir = 1; i64 adx = 99999, ady = 99999;
        if (tgt >= 0) { adx = iabs(g.p[tgt].x - P.x); ady = iabs(g.p[tgt].y - P.y); dir = sgn(g.p[tgt].x - P.x); if (!dir) dir = 1; }
        const bool gr = g.ground(P);
        const bool skillReady = P.en >= cf.en_bar && P.scd == 0 && (gr || g.skill_air_ok((int)P.skill, false));
        const bool superReady = P.en >= 3 * cf.en_bar && (gr || g.skill_air_ok((int)P.skill, true));
        if (g.can_cancel(P)) {
            add(0, 0, A_NONE);
            add(0, 0, A_LIGHT);
            add(0, 0, A_HEAVY);
            if (gr) add(0, 1, A_HEAVY);
            if (skillReady) add(0, 0, A_SKILL);
            if (superReady) add(0, 0, A_SUPER);
            if (P.st == S_UPPER) add(dir, 1, A_NONE);
            return;
        }
        if (P.st == S_IDLE) {
            if (gr) {
                add(dir, 0, A_NONE, dir);
                add(0, 0, A_GUARD, dir);
                if (adx <= 1600 && ady <= 800) {
                    add(0, 0, A_LIGHT, dir); add(0, 1, A_HEAVY, dir);
                    if (adx <= 1350) add(0, 0, A_HEAVY, dir);
                    if (adx <= 1200 && ady <= 350) add(0, 0, A_THROW, dir);
                }
                if (adx > 1250) {
                    add(dir, 1, A_NONE, dir);
                    if (P.dcd == 0 && adx > 1500) add(dir, 0, A_DASH, 0);
                } else {
                    add(-dir, 0, A_NONE, dir);
                    if (P.dcd == 0) add(-dir, 0, A_DASH, 0);
                }
                if (skillReady) add(0, 0, A_SKILL, dir);
                if (superReady) add(0, 0, A_SUPER, dir);
                if (P.plat >= 0 && g.p[tgt < 0 ? e : tgt].y < P.y - 300) add(0, -1, A_NONE, 0);
            } else {
                add(dir, 0, A_NONE, 0);
                add(-dir, 0, A_NONE, 0);
                add(0, 0, A_LIGHT); add(0, 0, A_HEAVY); add(0, -1, A_HEAVY);
                if (!P.jumps && P.jt >= cf.jump2_gap) add(0, 1, A_NONE);
                if (skillReady) add(0, 0, A_SKILL);
                if (superReady) add(0, 0, A_SUPER);
            }
            return;
        }
        if (P.st == S_GUARD) {
            add(0, 0, A_GUARD, dir);
            add(dir, 0, A_NONE, dir);
            if (adx <= 1600 && ady <= 800) {
                add(0, 0, A_LIGHT, dir); add(0, 1, A_HEAVY, dir);
                if (adx <= 1200 && ady <= 350) add(0, 0, A_THROW, dir);
            }
            if (P.dcd == 0 && adx > 1500) add(dir, 0, A_DASH, 0);
            if (adx > 1250) add(dir, 1, A_NONE, dir);
            if (skillReady) add(0, 0, A_SKILL, dir);
            if (superReady) add(0, 0, A_SUPER, dir);
            return;
        }
        add(0, 0, A_NONE);
    }

    int priorFor(const Game& g, int e, const Action& a) {
        const Player& P = g.p[e];
        int tgt = g.nearest(e);
        int dir = 1; i64 adx = 99999, ady = 0;
        if (tgt >= 0) { i64 dx = g.p[tgt].x - P.x; dir = sgn(dx); if (!dir) dir = 1; adx = iabs(dx); ady = iabs(g.p[tgt].y - P.y); }
        int sc = 10;
        if (a.act == A_BURST) return 80;
        if (a.act == A_GUARD) sc = 20;
        else if (a.act == A_LIGHT) sc = (adx <= 1500 && ady <= 700) ? 36 : 8;
        else if (a.act == A_HEAVY) sc = (adx <= 1700 && ady <= 700) ? 26 : 8;
        else if (a.act == A_THROW) sc = (adx <= 1200 && ady <= 300) ? 20 : 4;
        else if (a.act == A_DASH) sc = (adx > 1500) ? 20 : 10;
        else if (a.act == A_SKILL) sc = 20;
        else if (a.act == A_SUPER) sc = (P.en >= 3 * g.cf.en_bar) ? 34 : 4;
        else if (a.my == 1 && a.act == 0) sc = (P.plat == -2) ? 26 : 26;
        else if (a.my == -1 && a.act == A_HEAVY) sc = (P.plat == -2) ? 24 : 2;
        else if (a.act == A_HEAVY && P.plat == -2) sc = 26;
        else if (a.act == A_LIGHT && P.plat == -2) sc = 34;
        else if (a.act == A_NONE) {
            if (a.mx == dir) sc = 26;
            else if (a.mx == 0) sc = 16;
            else sc = 8;
        }
        return sc;
    }

    // ---------------- 延迟观测下的当前局面估计：从 t-D 的真实局面推演 D 步 ----------------
    void trimBeam(std::vector<Hyp>& v, int cap) {
        if (v.empty()) return;
        const int N = (int)v.size();
        std::vector<std::pair<u64, int>> ord(N);
        for (int i = 0; i < N; ++i) ord[i] = {v[i].h, i};
        std::sort(ord.begin(), ord.end(), [](const std::pair<u64, int>& a, const std::pair<u64, int>& b) {
            if (a.first != b.first) return a.first < b.first;
            return a.second < b.second;
        });
        std::vector<int> keep;
        keep.reserve(N);
        for (int i = 0; i < N;) {
            int j = i + 1, best = ord[i].second;
            while (j < N && ord[j].first == ord[i].first) {
                if (v[ord[j].second].score > v[best].score) best = ord[j].second;
                ++j;
            }
            keep.push_back(best);
            i = j;
        }
        if ((int)keep.size() > cap) {
            std::nth_element(keep.begin(), keep.begin() + cap, keep.end(), [&](int a, int b) { return v[a].score > v[b].score; });
            keep.resize(cap);
        }
        std::vector<Hyp> out;
        out.reserve(keep.size());
        for (int id : keep) out.push_back(std::move(v[id]));
        v.swap(out);
    }

    // 多人模式下对其他角色的粗略行为预测（朝最近对手靠近，近了就出招）
    Action modelAct(const Game& g, int j) {
        Action a;
        const Player& P = g.p[j];
        const Config& cf = g.cf;
        if (!g.alive(j)) return a;
        int t = g.nearest(j);
        if (t < 0) return a;
        const Player& Q = g.p[t];
        int dir = sgn(Q.x - P.x); if (!dir) dir = 1;
        i64 adx = iabs(Q.x - P.x), dy = Q.y - P.y;
        a.face = dir;
        if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= cf.en_bar && P.combo >= 2 && P.hp > 0) { a.act = A_BURST; return a; }
        if (is_attack(P.st)) {
            const MoveData& m = cf.mv[attack_move(P.st)];
            if (P.hit == 1 && P.f > m.s) {
                if (P.st == S_L1) { a.act = A_LIGHT; return a; }
                if (P.st == S_L2) { a.act = A_HEAVY; return a; }
                if ((P.st == S_L3 || P.st == S_HEAVY) && P.en >= 3 * cf.en_bar) { a.act = A_SUPER; return a; }
                if (P.st == S_UPPER) { a.my = 1; a.mx = dir; return a; }
                if (P.st == S_AIRL) { a.act = A_HEAVY; return a; }
            } else if (P.hit == 2 && (P.st == S_L1 || P.st == S_L2)) { a.act = A_LIGHT; return a; }
            return a;
        }
        if (P.plat == -2) {
            if (adx <= 1250 && dy >= -2100 && dy <= 1400) { a.act = A_LIGHT; return a; }
            a.mx = (adx > 400) ? dir : 0;
            return a;
        }
        if (adx <= 1280 && iabs(dy) <= 450) {
            if (Q.st == S_GUARD) { a.act = A_THROW; return a; }
            a.act = A_LIGHT; return a;
        }
        if (dy > 500 && dy <= 2700 && adx <= 1450) { a.act = A_HEAVY; a.my = 1; return a; }
        if (is_attack(Q.st) && adx <= 1900 && iabs(dy) <= 700) { a.act = A_GUARD; return a; }
        if (dy > 500) { a.my = 1; a.mx = dir; return a; }
        if (dy < -500 && P.plat >= 0) { a.my = -1; a.mx = dir; return a; }
        if (adx > 1250) {
            if (P.dcd == 0 && adx > 2300 && adx <= 4200) { a.act = A_DASH; a.mx = dir; return a; }
            a.mx = dir; return a;
        }
        a.act = A_GUARD; return a;
    }

    int pickBeamTarget(const Obs& o) {
        int k = -1; i64 best = 0;
        for (int j = 0; j < n; ++j) if (!o.ally(j) && o.alive(j)) {
            i64 d = iabs(o.p[j].x - o.me().x) + iabs(o.p[j].y - o.me().y);
            if (k < 0 || d < best) { k = j; best = d; }
        }
        return k;
    }

    void updateBeam(const Obs& o) {
        if (!beam_on) return;
        const bool duel = (mode == 0 && n == 2);
        const int D = (int)info().cf.delay;
        const i64 tb = imax((i64)0, o.t - D);
        if (tb >= o.t) { // 延迟为 0：直接就是当前
            Hyp h; h.g = Game(info(), o); h.score = 0; h.h = hashGame(h.g);
            hyps.assign(1, h);
            return;
        }
        int idx = -1;
        for (int i = 0; i < (int)hist.size(); ++i) if (hist[i].o.t == tb) idx = i;
        if (idx < 0) {
            Hyp h; h.g = Game(info(), o); h.score = 0; h.h = hashGame(h.g);
            hyps.assign(1, h);
            return;
        }
        Obs base = hist[idx].o;
        for (int j = 0; j < n; ++j) if (!base.ally(j)) base.p[j] = o.p[j];
        base.objs.clear();
        for (const Obj& w : hist[idx].o.objs) if (base.ally((int)w.owner)) base.objs.push_back(w);
        for (const Obj& w : o.objs) if (!base.ally((int)w.owner)) base.objs.push_back(w);
        base.t = tb; base.seat = me; base.n = n; base.grouped = o.grouped;
        for (int j = 0; j < n; ++j) base.side[j] = o.side[j];

        const int bt = duel ? foe : mfoe;
        const int cap = duel ? BEAM : BEAM_M;
        std::vector<Hyp> beam;
        Hyp h0; h0.g = Game(info(), base); h0.score = 0; h0.h = hashGame(h0.g);
        beam.push_back(std::move(h0));
        std::vector<Action> eacts;
        for (i64 s = tb; s < o.t; ++s) {
            const Action myAct = hist[idx + (int)(s - tb)].a;
            std::vector<Hyp> next;
            next.reserve(beam.size() * 12);
            for (const auto& h : beam) {
                Action fixed[MAXP];
                for (int j = 0; j < n; ++j) if (j != me && j != bt) fixed[j] = modelAct(h.g, j);
                if (bt < 0 || bt >= n) {
                    next.emplace_back();
                    Hyp& nh = next.back();
                    nh.g = h.g;
                    Action acts[MAXP];
                    for (int j = 0; j < n; ++j) acts[j] = (j == me) ? myAct : fixed[j];
                    nh.g.step(acts);
                    nh.score = h.score;
                    nh.h = hashGame(nh.g);
                    continue;
                }
                genEnemyActs(h.g, bt, eacts);
                for (const Action& ea : eacts) {
                    next.emplace_back();
                    Hyp& nh = next.back();
                    nh.g = h.g;
                    Action acts[MAXP];
                    for (int j = 0; j < n; ++j) acts[j] = (j == me) ? myAct : (j == bt ? ea : fixed[j]);
                    nh.g.step(acts);
                    nh.score = h.score + priorFor(h.g, bt, ea);
                    nh.h = hashGame(nh.g);
                }
            }
            trimBeam(next, cap);
            beam.swap(next);
        }
        // 用真实观察校验我方状态；多人模式里队友当前状态是已知的，直接覆盖
        std::vector<Hyp> good;
        for (auto& h : beam) {
            if (samePlayer(h.g.p[me], o.me())) {
                if (!duel) {
                    for (int j = 0; j < n; ++j) if (j != me && o.ally(j)) h.g.p[j] = o.p[j];
                }
                good.push_back(std::move(h));
            }
        }
        if (!good.empty()) beam.swap(good);
        hyps.swap(beam);
    }

    const Hyp* bestHyp() const {
        if (hyps.empty()) return nullptr;
        const Hyp* b = &hyps[0];
        for (const auto& h : hyps) if (h.score > b->score) b = &h;
        return b;
    }

    // ---------------- 决策：一对一 ----------------
    Action decideDuel(const Obs& o, const Hyp* bh) {
        const Config& cf = info().cf;
        const Player& P = o.me();
        Action a;
        int e = foe;
        Player E = bh ? bh->g.p[e] : o.p[e];
        auto calcInv = [&](const Player& Q) -> bool {
            if (Q.inv > 0) return true;
            switch (Q.st) {
                case S_DOWN: case S_GETUP: case S_THROWN: case S_THROWING: case S_COUNTER: case S_BURST: case S_KO: case S_LOCKED: return true;
                case S_DASH: return Q.f <= cf.dash_inv;
                case S_SUPER: return Q.f <= cf.mv[M_XBLINK + (int)Q.skill].s || Q.sub == 3;
                case S_SKILL: return Q.skill == K_BLINK && Q.f <= cf.mv[M_BLINK].s;
                default: return false;
            }
        };
        bool eInv = bh ? bh->g.invul(E) : calcInv(E);
        int dir = sgn(E.x - P.x); if (!dir) dir = (P.face ? (int)P.face : 1);
        i64 dx = E.x - P.x, adx = iabs(dx), dy = E.y - P.y;
        bool pg = P.plat >= -1, eg = E.plat >= -1;

        // 1) 替身
        if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= cf.en_bar && P.combo >= 1 && P.hp > 0) {
            bool want = (P.st == S_PULLED) || (P.combo >= 2 && (P.hp <= 700 || P.en >= 2 * cf.en_bar || E.en >= 2 * cf.en_bar));
            if (want) { a.act = A_BURST; return a; }
            return a;
        }

        // 2) 连段 / 取消
        if (is_attack(P.st)) {
            const int mk = attack_move(P.st);
            const MoveData& m = cf.mv[mk];
            bool canc = P.hit && P.f > m.s;
            if (P.hit == 1) {
                if (P.st == S_L1) { a.act = A_LIGHT; return a; }
                if (P.st == S_L2) {
                    if (P.en >= 3 * cf.en_bar) { a.act = A_LIGHT; return a; }
                    a.act = A_HEAVY; return a;
                }
                if (P.st == S_L3 || P.st == S_HEAVY) {
                    if (P.en >= 3 * cf.en_bar) { a.act = A_SUPER; return a; }
                    return a;
                }
                if (P.st == S_UPPER) {
                    if (canc) {
                        if (P.en >= 3 * cf.en_bar) { a.act = A_SUPER; return a; }
                        a.my = 1; a.mx = dir; a.act = A_NONE; return a;
                    }
                    return a;
                }
                if (P.st == S_AIRL) { a.act = A_HEAVY; return a; }
                if (P.st == S_AIRH) {
                    if (P.en >= 3 * cf.en_bar && (P.skill == K_BLINK || P.skill == K_CHAIN)) { a.act = A_SUPER; return a; }
                    return a;
                }
                return a;
            }
            if (P.hit == 2) {
                if (P.st == S_L1 || P.st == S_L2) { a.act = A_LIGHT; return a; }
                return a;
            }
            return a;
        }

        // 3) 空中
        if (!pg) {
            bool canHitAir = !eInv && E.st != S_KO && E.st != S_DOWN && E.st != S_GETUP && E.st != S_LOCKED && E.st != S_THROWN && E.st != S_THROWING && E.st != S_COUNTER;
            if (canHitAir) {
                bool inAirl = adx <= 1250 && dy >= -2100 && dy <= 1400;
                bool inAirh = adx <= 1450 && dy >= -2100 && dy <= 1500;
                if (inAirl && (!eg || E.st == S_AIRHIT || E.st == S_HIT || E.st == S_LAND || E.st == S_JUMPSQ)) {
                    a.act = A_LIGHT; a.face = dir; return a;
                }
                if (inAirh && !eg && (E.st == S_LAND || E.st == S_SKILL || E.st == S_SUPER || E.st == S_DASH)) {
                    a.act = A_HEAVY; a.face = dir; return a;
                }
            }
            if (eg && !eInv && E.st != S_DOWN && E.st != S_GETUP && E.st != S_KO && E.st != S_THROWN && E.st != S_THROWING && E.st != S_COUNTER) {
                if (dy > 500 && dy < 2600 && adx <= 1050 && P.vy <= 40) {
                    bool badGuard = (E.st == S_GUARD || E.st == S_GSTUN);
                    if (!badGuard) { a.my = -1; a.act = A_HEAVY; a.face = dir; return a; }
                }
                if (adx <= 1150 && dy >= 0 && dy <= 1900 && P.vy <= 80) {
                    bool vulnerable = (E.st == S_LAND || E.st == S_SKILL || E.st == S_SUPER || E.st == S_THROW || E.st == S_BREAK || E.st == S_HIT || E.st == S_AIRHIT || E.st == S_DASH);
                    if (vulnerable) { a.act = A_LIGHT; a.face = dir; return a; }
                }
            }
            a.face = dir;
            if (dy > 400) {
                a.mx = dir;
                if (!P.jumps && P.jt >= cf.jump2_gap && P.vy <= 80) a.my = 1;
            } else if (dy < -400) {
                a.mx = dir;
            } else {
                a.mx = (adx > 500) ? dir : 0;
            }
            return a;
        }

        // 4) 地面自由 / 防御
        bool eStanceNormal = (E.st == S_SKILL && E.skill == K_COUNTER && E.sub == 1);
        bool eStanceSuper = (E.st == S_SUPER && E.skill == K_COUNTER && E.sub == 1);
        bool eSafeToHit = !eInv && E.st != S_KO && E.st != S_DOWN && E.st != S_GETUP && E.st != S_THROWN && E.st != S_THROWING && E.st != S_COUNTER && E.st != S_LOCKED;

        // 4.1 敌方大招应对（大招起手 s 步无敌，只能躲不能打断）
        if (E.st == S_SUPER && E.sub <= 1) {
            bool inFront = (dx * E.face > 0);
            if (E.skill == K_BLINK && E.f >= 8 && E.f <= 10 && adx <= 7000) {
                if (P.dcd == 0) { a.act = A_DASH; a.mx = dir; return a; }
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800) { a.act = A_SKILL; return a; }
            }
            if (E.skill == K_RUSH && E.f <= 12 && inFront && adx <= 6500 && iabs(dy) <= 1500) {
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && E.f <= 6) { a.act = A_SKILL; a.face = dir; return a; }
                if (P.dcd == 0 && adx <= 3300 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
                if (E.f <= 2) { a.my = 1; a.mx = dir; return a; }
                if (P.dcd == 0 && adx <= 3300) { a.act = A_DASH; a.mx = dir; return a; }
                a.act = A_GUARD; a.face = dir; return a;
            }
            if (E.skill == K_CHAIN && E.f <= 10 && adx <= 13500) {
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && adx > 700 && E.f <= 7) { a.act = A_SKILL; return a; }
                if (P.dcd == 0 && adx <= 2600 && adx > 500 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
                if (E.f <= 4) { a.my = 1; a.mx = dir; return a; }
            }
            if (E.skill == K_WAVE && E.f <= 10 && dx * E.face >= 150) {
                bool lane = (P.y <= E.y + 1700 && P.y + 1800 >= E.y + 200);
                if (lane) {
                    if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && E.f <= 6) { a.act = A_SKILL; return a; }
                    if (P.dcd == 0 && adx <= 2000 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
                    if (E.f <= 3) { a.my = 1; a.mx = 0; return a; }
                    if (P.dcd == 0 && adx <= 3300) { a.act = A_DASH; a.mx = dir; return a; }
                    a.my = 1; a.mx = 0; return a;
                }
            }
            if (E.skill == K_MINE && E.f <= 10 && dx * E.face >= 450 && dx * E.face <= 6050) {
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && adx > 700 && E.f <= 5) { a.act = A_SKILL; return a; }
                if (P.dcd == 0 && ((E.f <= 6 && adx <= 2900) || (E.f >= 7 && adx <= 3700))) { a.act = A_DASH; a.mx = dir; return a; }
            }
        }
        if (eStanceSuper) {
            a.face = dir; a.mx = (adx > 1200) ? dir : 0; return a;
        }
        if (eStanceNormal) {
            a.face = dir;
            if (adx <= 1050 && iabs(dy) <= 300 && eg) { a.act = A_THROW; a.mx = dir; return a; }
            if (adx > 1300) a.mx = dir;
            return a;
        }

        // 4.2 技能应对
        if (E.st == S_SKILL && E.skill == K_WAVE && E.sub <= 1 && E.f <= 7) {
            bool inFront = (dx * E.face > 0) && adx > 600;
            bool lane = (P.y <= E.y + 1300 && P.y + 1800 >= E.y + 700);
            if (inFront && lane && adx <= 6500) {
                if (P.gd >= 260) { a.act = A_GUARD; a.face = dir; return a; }
                if (P.dcd == 0 && adx <= 3300) { a.act = A_DASH; a.mx = dir; return a; }
            }
        }
        if (E.st == S_SKILL && E.skill == K_RUSH && E.sub <= 1 && E.f <= 18) {
            bool inFront = (dx * E.face > 0);
            if (inFront && adx <= 5200 && iabs(dy) <= 1600) { a.act = A_GUARD; a.face = dir; return a; }
        }
        if (E.st == S_SKILL && E.skill == K_CHAIN && E.sub <= 1 && E.f <= 7) {
            if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && adx > 700) {
                a.act = A_SKILL; a.face = dir; return a;
            }
            if (adx <= 1300 && iabs(dy) <= 500 && E.f <= 2) { a.act = A_LIGHT; a.face = dir; return a; }
            if (P.dcd == 0 && adx <= 2600 && adx > 400 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
            if (E.f <= 4) { a.my = 1; a.mx = dir; return a; }
        }
        if (E.st == S_THROW && E.f <= 4) {
            if (adx <= 1300 && iabs(dy) <= 500) { a.act = A_LIGHT; a.face = dir; return a; }
        }
        // 4.3 防空
        bool eAir = (E.plat == -2) || (E.st == S_JUMPSQ);
        bool eAirThreat = (E.st == S_JUMPSQ || E.st == S_IDLE || E.st == S_HIT || E.st == S_AIRHIT || E.st == S_SKILL || E.st == S_SUPER);
        if ((E.st == S_AIRL || E.st == S_AIRH) && E.f <= cf.mv[attack_move(E.st)].s + cf.mv[attack_move(E.st)].a) eAirThreat = true;
        if (eSafeToHit && eAir && ((eAirThreat && adx <= 1350 && dy >= -1200 && dy <= 2300) || (adx <= 1000 && dy >= -1200 && dy <= 2600))) {
            a.act = A_HEAVY; a.my = 1; a.face = dir; return a;
        }
        if (eSafeToHit && eg && E.y > P.y + 350 && adx <= 1400 && dy <= 2700) {
            a.act = A_HEAVY; a.my = 1; a.face = dir; return a;
        }

        // 4.4 对方出招中：防御
        bool eAtk = is_attack(E.st);
        if (eAtk) {
            int mk = attack_move(E.st);
            const MoveData& m = cf.mv[mk];
            bool activeOrStartup = (E.st == S_SLAM) ? true : (E.f <= m.s + m.a);
            if (activeOrStartup && adx <= 1900 && iabs(dy) <= 700) {
                a.act = A_GUARD; a.face = dir; return a;
            }
        }
        if (E.st == S_DASH) {
            bool toward = (E.aux * dx < 0) || adx <= 1100;
            if (toward && adx <= 1700 && iabs(dy) <= 500) {
                a.act = A_GUARD; a.face = dir; return a;
            }
        }
        if (bh) {
            for (int k = 0; k < bh->g.no; ++k) {
                const Obj& w = bh->g.o[k];
                if (w.kind == O_WAVE && team(cf, w.owner) != team(cf, me)) {
                    bool coming = (w.vx > 0 && w.x < P.x + 200) || (w.vx < 0 && w.x > P.x - 200);
                    i64 wd = iabs(w.x - P.x);
                    if (coming && wd <= 2600 && P.y <= w.y + 600 && P.y + 1800 >= w.y - 600) {
                        int fdir = w.vx > 0 ? -1 : 1;
                        if (wd > 1300 || P.gd < 350) { a.my = 1; a.mx = -fdir; a.face = -fdir; return a; }
                        a.act = A_GUARD; a.face = fdir; return a;
                    }
                }
            }
        }

        // 4.5 破绽惩罚
        bool eRecover = false;
        if (eAtk) {
            int mk = attack_move(E.st);
            const MoveData& m = cf.mv[mk];
            if (E.st != S_SLAM) eRecover = (E.f > m.s + m.a);
        }
        if (E.st == S_LAND || E.st == S_BREAK) eRecover = true;
        if (E.st == S_THROW && E.f > 5) eRecover = true;
        if ((E.st == S_SKILL || E.st == S_SUPER) && E.sub == 2) eRecover = true;
        if (E.st == S_DASH && E.f > 4) {
            if (adx <= 1050 && iabs(dy) <= 300 && P.tprot == 0) { a.act = A_THROW; a.mx = dir; a.face = dir; return a; }
        }
        if (eRecover && eSafeToHit) {
            if (eg && adx <= 1300 && iabs(dy) <= 500) { a.act = A_LIGHT; a.face = dir; return a; }
            if (eg && adx <= 1430 && iabs(dy) <= 500) { a.act = A_HEAVY; a.my = 1; a.face = dir; return a; }
            if (!eg && adx <= 1450 && dy >= -1200 && dy <= 2750) { a.act = A_HEAVY; a.my = 1; a.face = dir; return a; }
        }

        // 4.6 对方防御
        if (E.st == S_GUARD || E.st == S_GSTUN) {
            if (eg && adx <= 1050 && iabs(dy) <= 300 && P.tprot == 0) { a.act = A_THROW; a.mx = dir; a.face = dir; return a; }
            if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx > 1050 && adx <= 6500 && iabs(dy) <= 1200) {
                a.act = A_SKILL; a.face = dir; return a;
            }
            if (adx <= 1300 && iabs(dy) <= 450) { a.act = A_LIGHT; a.face = dir; return a; }
        }

        // 4.7 近身自由态
        if (eg && iabs(dy) <= 450) {
            if (adx <= 1280) { a.act = A_LIGHT; a.face = dir; return a; }
        }
        // 4.8 大招
        if (P.en >= 3 * cf.en_bar && eSafeToHit && adx <= 6800) {
            bool good = false;
            if (E.dcd > 0) good = true;
            if (E.st == S_GUARD || E.st == S_GSTUN || E.st == S_LAND || E.st == S_BREAK || E.st == S_DASH || E.st == S_THROW || E.st == S_JUMPSQ) good = true;
            if (E.st == S_SKILL || E.st == S_SUPER) good = true;
            if (E.skill == K_COUNTER && E.st == S_IDLE && E.dcd == 0) good = false;
            if (good) { a.act = A_SUPER; a.face = dir; return a; }
        }

        // 4.9 接近 / 垂直移动
        a.face = dir;
        if (eg) {
            if (E.y > P.y + 500) {
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6500 && adx + dy <= 6800 && E.y > P.y + 1500) {
                    a.act = A_SKILL; return a;
                }
                a.my = 1; a.mx = dir; return a;
            }
            if (E.y < P.y - 500) {
                if (P.plat >= 0) { a.my = -1; a.mx = dir; return a; }
                a.mx = dir; return a;
            }
        }
        if (adx > 1250) {
            if (P.dcd == 0 && adx > 2300 && adx <= 4200 && E.st != S_GUARD && E.st != S_KO) {
                a.act = A_DASH; a.mx = dir; return a;
            }
            a.mx = dir; return a;
        }
        if (E.st == S_DOWN || E.st == S_GETUP) {
            a.mx = (adx > 1000) ? dir : 0;
            if (adx < 700) a.mx = -dir;
            return a;
        }
        a.act = A_GUARD; a.face = dir;
        return a;
    }

    // ---------------- 决策：多人 / 组队 / Boss ----------------
    Action decideMulti(const Obs& o, const Hyp* bh) {
        const Config& cf = info().cf;
        const Player& P = o.me();
        Action a;
        Game gtmp;
        if (!bh) gtmp = Game(info(), o);
        const Game& g = bh ? bh->g : gtmp;
        int k = -1; i64 best = 0;
        for (int j = 0; j < n; ++j) if (!o.ally(j) && o.alive(j)) {
            const Player& Q = g.p[j];
            i64 d = iabs(Q.x - P.x) + iabs(Q.y - P.y);
            if (Q.st == S_LAND || Q.st == S_BREAK || Q.st == S_GSTUN || Q.st == S_THROW || Q.st == S_DASH) d -= 700;
            if (Q.st == S_DOWN || Q.st == S_GETUP) d += 800;
            if (Q.st == S_GUARD) d += 250;
            if (k < 0 || d < best) { k = j; best = d; }
        }
        if (k < 0) { a.act = A_GUARD; return a; }
        const Player& E = g.p[k];
        bool eInv = g.invul(E);
        int dir = sgn(E.x - P.x); if (!dir) dir = (P.face ? (int)P.face : 1);
        i64 dx = E.x - P.x, adx = iabs(dx), dy = E.y - P.y;
        bool pg = P.plat >= -1, eg = E.plat >= -1;
        auto allyAhead = [&](int d, i64 reach, i64 ytol) {
            if (mode != 2) return false;
            for (int j = 0; j < n; ++j) if (j != me && o.ally(j) && o.alive(j)) {
                i64 ddx = (o.p[j].x - P.x) * d;
                if (ddx > -150 && ddx <= reach && iabs(o.p[j].y - P.y) <= ytol) return true;
            }
            return false;
        };
        bool safeStrike = !allyAhead(dir, 1850, 700);
        auto safeWide = [&](i64 reach, i64 ytol) { return !allyAhead(dir, reach, ytol); };

        // 1) 替身
        if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= cf.en_bar && P.combo >= 1 && P.hp > 0) {
            bool want = (P.st == S_PULLED) || (P.combo >= 2 && (P.hp <= 700 || P.en >= 2 * cf.en_bar || E.en >= 2 * cf.en_bar));
            if (want) { a.act = A_BURST; return a; }
            return a;
        }
        // 2) 连段 / 取消
        if (is_attack(P.st)) {
            const int mk = attack_move(P.st);
            const MoveData& m = cf.mv[mk];
            bool canc = P.hit && P.f > m.s;
            if (P.hit == 1) {
                if (P.st == S_L1) { if (safeStrike) { a.act = A_LIGHT; return a; } return a; }
                if (P.st == S_L2) {
                    if (P.en >= 3 * cf.en_bar) { if (safeStrike) { a.act = A_LIGHT; return a; } return a; }
                    if (!safeWide(1850, 700)) return a;
                    a.act = A_HEAVY; return a;
                }
                if (P.st == S_L3 || P.st == S_HEAVY) {
                    if (P.en >= 3 * cf.en_bar && adx <= 6800) { a.act = A_SUPER; return a; }
                    return a;
                }
                if (P.st == S_UPPER) {
                    if (canc) {
                        if (P.en >= 3 * cf.en_bar && adx <= 6800) { a.act = A_SUPER; return a; }
                        a.my = 1; a.mx = dir; a.act = A_NONE; return a;
                    }
                    return a;
                }
                if (P.st == S_AIRL) { if (safeWide(1500, 900)) { a.act = A_HEAVY; return a; } return a; }
                if (P.st == S_AIRH) {
                    if (P.en >= 3 * cf.en_bar && adx <= 6800 && (P.skill == K_BLINK || P.skill == K_CHAIN)) { a.act = A_SUPER; return a; }
                    return a;
                }
                return a;
            }
            if (P.hit == 2) {
                if (P.st == S_L1 || P.st == S_L2) { if (safeStrike) { a.act = A_LIGHT; return a; } return a; }
                return a;
            }
            return a;
        }
        // 3) 空中：不追打空中的敌人，只打浮空/收招中的
        if (!pg) {
            bool canHitAir = !eInv && E.st != S_DOWN && E.st != S_GETUP && E.st != S_LOCKED && E.st != S_THROWN && E.st != S_THROWING && E.st != S_COUNTER;
            if (canHitAir) {
                bool inAirl = adx <= 1250 && dy >= -2100 && dy <= 1400;
                bool inAirh = adx <= 1450 && dy >= -2100 && dy <= 1500;
                bool eVuln = (E.st == S_AIRHIT || E.st == S_HIT || E.st == S_LAND || E.st == S_JUMPSQ || E.st == S_THROW || E.st == S_BREAK);
                if (inAirl && eVuln && safeWide(1350, 900)) { a.act = A_LIGHT; a.face = dir; return a; }
                if (inAirh && eVuln && !eg && safeWide(1550, 900)) { a.act = A_HEAVY; a.face = dir; return a; }
            }
            if (eg && !eInv && E.st != S_DOWN && E.st != S_GETUP && E.st != S_THROWN && E.st != S_THROWING && E.st != S_COUNTER) {
                if (dy > 500 && dy < 2600 && adx <= 1050 && P.vy <= 40) {
                    bool badGuard = (E.st == S_GUARD || E.st == S_GSTUN);
                    if (!badGuard && safeWide(1500, 1200)) { a.my = -1; a.act = A_HEAVY; a.face = dir; return a; }
                }
                if (adx <= 1150 && dy >= 0 && dy <= 1900 && P.vy <= 80) {
                    bool vulnerable = (E.st == S_LAND || E.st == S_SKILL || E.st == S_SUPER || E.st == S_THROW || E.st == S_BREAK || E.st == S_HIT || E.st == S_AIRHIT || E.st == S_DASH);
                    if (vulnerable) { a.act = A_LIGHT; a.face = dir; return a; }
                }
            }
            a.face = dir;
            if (dy > 400) {
                a.mx = (adx > 300) ? dir : 0;
            } else if (dy < -400) {
                a.mx = dir;
            } else {
                a.mx = (adx > 500) ? dir : 0;
            }
            return a;
        }

        // 4) 地面
        int est = g.stance(E);
        bool eStanceNormal = (est == 1);
        bool eStanceSuper = (est == 2);
        bool eSafeToHit = !eInv && E.st != S_DOWN && E.st != S_GETUP && E.st != S_THROWN && E.st != S_THROWING && E.st != S_COUNTER && E.st != S_LOCKED;

        // 4.1 敌方大招应对（起手 s 步无敌，只能躲）
        if (E.st == S_SUPER && E.sub <= 1) {
            bool inFront = (dx * E.face > 0);
            if (E.skill == K_BLINK && E.f >= 8 && E.f <= 10 && adx <= 7000) {
                if (P.dcd == 0) { a.act = A_DASH; a.mx = dir; return a; }
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800) { a.act = A_SKILL; return a; }
            }
            if (E.skill == K_RUSH && E.f <= 12 && inFront && adx <= 6500 && iabs(dy) <= 1500) {
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && E.f <= 6) { a.act = A_SKILL; a.face = dir; return a; }
                if (P.dcd == 0 && adx <= 3300 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
                if (E.f <= 2) { a.my = 1; a.mx = dir; return a; }
                if (P.dcd == 0 && adx <= 3300) { a.act = A_DASH; a.mx = dir; return a; }
                a.act = A_GUARD; a.face = dir; return a;
            }
            if (E.skill == K_CHAIN && E.f <= 10 && adx <= 13500) {
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && adx > 700 && E.f <= 7) { a.act = A_SKILL; return a; }
                if (P.dcd == 0 && adx <= 2600 && adx > 500 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
                if (E.f <= 4) { a.my = 1; a.mx = dir; return a; }
            }
            if (E.skill == K_WAVE && E.f <= 10 && dx * E.face >= 150) {
                bool lane = (P.y <= E.y + 1700 && P.y + 1800 >= E.y + 200);
                if (lane) {
                    if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && E.f <= 6) { a.act = A_SKILL; return a; }
                    if (P.dcd == 0 && adx <= 2000 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
                    if (E.f <= 3) { a.my = 1; a.mx = 0; return a; }
                    if (P.dcd == 0 && adx <= 3300) { a.act = A_DASH; a.mx = dir; return a; }
                    a.my = 1; a.mx = 0; return a;
                }
            }
            if (E.skill == K_MINE && E.f <= 10 && dx * E.face >= 450 && dx * E.face <= 6050) {
                if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && adx > 700 && E.f <= 5) { a.act = A_SKILL; return a; }
                if (P.dcd == 0 && ((E.f <= 6 && adx <= 2900) || (E.f >= 7 && adx <= 3700))) { a.act = A_DASH; a.mx = dir; return a; }
            }
        }
        if (eStanceSuper) { a.face = dir; a.mx = (adx > 1200) ? dir : 0; return a; }
        if (eStanceNormal) {
            a.face = dir;
            if (adx <= 1050 && iabs(dy) <= 300 && eg && !allyAhead(dir, 1050, 350)) { a.act = A_THROW; a.mx = dir; return a; }
            if (adx > 1300) a.mx = dir;
            return a;
        }
        // 4.2 敌方技能应对
        if (E.st == S_SKILL && E.skill == K_WAVE && E.sub <= 1 && E.f <= 7) {
            bool inFront = (dx * E.face > 0) && adx > 600;
            bool lane = (P.y <= E.y + 1300 && P.y + 1800 >= E.y + 700);
            if (inFront && lane && adx <= 6500) {
                if (P.gd >= 260) { a.act = A_GUARD; a.face = dir; return a; }
                if (P.dcd == 0 && adx <= 3300) { a.act = A_DASH; a.mx = dir; return a; }
            }
        }
        if (E.st == S_SKILL && E.skill == K_RUSH && E.sub <= 1 && E.f <= 18) {
            bool inFront = (dx * E.face > 0);
            if (inFront && adx <= 5200 && iabs(dy) <= 1600) { a.act = A_GUARD; a.face = dir; return a; }
        }
        if (E.st == S_SKILL && E.skill == K_CHAIN && E.sub <= 1 && E.f <= 7) {
            if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx <= 6800 && adx > 700) {
                a.act = A_SKILL; a.face = dir; return a;
            }
            if (adx <= 1300 && iabs(dy) <= 500 && E.f <= 2 && safeStrike) { a.act = A_LIGHT; a.face = dir; return a; }
            if (P.dcd == 0 && adx <= 2600 && adx > 400 && E.f <= 6) { a.act = A_DASH; a.mx = dir; return a; }
            if (E.f <= 4) { a.my = 1; a.mx = dir; return a; }
        }
        if (E.st == S_THROW && E.f <= 4) {
            if (adx <= 1300 && iabs(dy) <= 500 && safeStrike) { a.act = A_LIGHT; a.face = dir; return a; }
        }
        // 4.3 防空
        bool eAir = (E.plat == -2) || (E.st == S_JUMPSQ);
        bool eAirThreat = (E.st == S_JUMPSQ || E.st == S_IDLE || E.st == S_HIT || E.st == S_AIRHIT || E.st == S_SKILL || E.st == S_SUPER);
        if ((E.st == S_AIRL || E.st == S_AIRH) && E.f <= cf.mv[attack_move(E.st)].s + cf.mv[attack_move(E.st)].a) eAirThreat = true;
        if (eSafeToHit && eAir && ((eAirThreat && adx <= 1350 && dy >= -1200 && dy <= 2300) || (adx <= 1000 && dy >= -1200 && dy <= 2600)) && safeWide(1500, 1000)) {
            a.act = A_HEAVY; a.my = 1; a.face = dir; return a;
        }
        if (eSafeToHit && eg && E.y > P.y + 350 && adx <= 1400 && dy <= 2700 && safeWide(1500, 1000)) {
            a.act = A_HEAVY; a.my = 1; a.face = dir; return a;
        }
        // 4.4 对方出招中：防御（目标或身边的第三方）
        auto guardThreat = [&](const Player& Q) -> bool {
            if (is_attack(Q.st)) {
                const MoveData& m = cf.mv[attack_move(Q.st)];
                bool activeOrStartup = (Q.st == S_SLAM) ? true : (Q.f <= m.s + m.a);
                if (activeOrStartup && iabs(Q.x - P.x) <= 1900 && iabs(Q.y - P.y) <= 700) return true;
            }
            if (Q.st == S_DASH) {
                bool toward = (Q.aux * (P.x - Q.x) > 0) || iabs(Q.x - P.x) <= 1100;
                if (toward && iabs(Q.x - P.x) <= 1700 && iabs(Q.y - P.y) <= 500) return true;
            }
            return false;
        };
        if (guardThreat(E)) {
            int gd = sgn(E.x - P.x); if (!gd) gd = dir;
            a.act = A_GUARD; a.face = gd; return a;
        }
        if (mode == 1) {
            for (int j = 0; j < n; ++j) if (j != k && !o.ally(j) && o.alive(j) && guardThreat(g.p[j])) {
                int gd = sgn(g.p[j].x - P.x); if (!gd) gd = dir;
                a.act = A_GUARD; a.face = gd; return a;
            }
        }
        // 4.4b 气功波
        for (int i2 = 0; i2 < g.no; ++i2) {
            const Obj& w = g.o[i2];
            if (w.kind == O_WAVE && (int)w.owner != me) {
                bool coming = (w.vx > 0 && w.x < P.x + 200) || (w.vx < 0 && w.x > P.x - 200);
                i64 wd = iabs(w.x - P.x);
                if (coming && wd <= 2600 && P.y <= w.y + 600 && P.y + 1800 >= w.y - 600) {
                    int fdir = w.vx > 0 ? -1 : 1;
                    if (wd > 1300 || P.gd < 350) { a.my = 1; a.mx = -fdir; a.face = -fdir; return a; }
                    a.act = A_GUARD; a.face = fdir; return a;
                }
            }
        }
        // 4.5 破绽惩罚
        bool eRecover = false;
        if (is_attack(E.st)) {
            const MoveData& m = cf.mv[attack_move(E.st)];
            if (E.st != S_SLAM) eRecover = (E.f > m.s + m.a);
        }
        if (E.st == S_LAND || E.st == S_BREAK) eRecover = true;
        if (E.st == S_THROW && E.f > 5) eRecover = true;
        if ((E.st == S_SKILL || E.st == S_SUPER) && E.sub == 2) eRecover = true;
        if (E.st == S_DASH && E.f > 4 && adx <= 1050 && iabs(dy) <= 300 && P.tprot == 0 && !allyAhead(dir, 1050, 350)) {
            a.act = A_THROW; a.mx = dir; a.face = dir; return a;
        }
        if (eRecover && eSafeToHit) {
            if (eg && adx <= 1300 && iabs(dy) <= 500 && safeStrike) { a.act = A_LIGHT; a.face = dir; return a; }
            if (eg && adx <= 1430 && iabs(dy) <= 500 && safeWide(1900, 1000)) { a.act = A_HEAVY; a.my = 1; a.face = dir; return a; }
            if (!eg && adx <= 1450 && dy >= -1200 && dy <= 2750 && safeWide(1900, 1200)) { a.act = A_HEAVY; a.my = 1; a.face = dir; return a; }
        }
        // 4.6 对方防御
        if (E.st == S_GUARD || E.st == S_GSTUN) {
            if (eg && adx <= 1050 && iabs(dy) <= 300 && P.tprot == 0 && !allyAhead(dir, 1050, 350)) { a.act = A_THROW; a.mx = dir; a.face = dir; return a; }
            if (P.skill == K_BLINK && P.en >= cf.en_bar && P.scd == 0 && adx > 1050 && adx <= 6500 && iabs(dy) <= 1200) {
                a.act = A_SKILL; a.face = dir; return a;
            }
            if (adx <= 1300 && iabs(dy) <= 450 && safeStrike) { a.act = A_LIGHT; a.face = dir; return a; }
        }
        // 4.7 近身自由态
        if (eg && iabs(dy) <= 450 && adx <= 1280 && safeStrike) { a.act = A_LIGHT; a.face = dir; return a; }
        // 4.8 大招
        if (P.en >= 3 * cf.en_bar && eSafeToHit && adx <= 6800) {
            bool good = false;
            if (E.dcd > 0) good = true;
            if (E.st == S_GUARD || E.st == S_GSTUN || E.st == S_LAND || E.st == S_BREAK || E.st == S_DASH || E.st == S_THROW || E.st == S_JUMPSQ) good = true;
            if (E.st == S_SKILL || E.st == S_SUPER) good = true;
            if (E.skill == K_COUNTER && E.st == S_IDLE && E.dcd == 0) good = false;
            if (good) { a.act = A_SUPER; a.face = dir; return a; }
        }
        // 4.9 接近 / 垂直移动
        a.face = dir;
        if (eg) {
            if (E.y > P.y + 500) {
                if (adx > 500) { a.mx = dir; return a; }
                a.act = A_GUARD; a.face = dir; return a;
            }
            if (E.y < P.y - 500) {
                if (P.plat >= 0) { a.my = -1; a.mx = dir; return a; }
                a.mx = dir; return a;
            }
        }
        if (adx > 1250) {
            if (P.dcd == 0 && adx > 2300 && adx <= 4200 && E.st != S_GUARD) { a.act = A_DASH; a.mx = dir; return a; }
            a.mx = dir; return a;
        }
        if (E.st == S_DOWN || E.st == S_GETUP) {
            a.mx = (adx > 1000) ? dir : 0;
            if (adx < 700) a.mx = -dir;
            return a;
        }
        a.act = A_GUARD; a.face = dir;
        return a;
    }

    Action decide(const Obs& o) {
        const bool duel = (mode == 0 && n == 2);
        if (beam_on) {
            if (!duel) mfoe = pickBeamTarget(o);
            updateBeam(o);
        }
        const Hyp* bh = beam_on ? bestHyp() : nullptr;
        Action a;
        if (duel) a = decideDuel(o, bh);
        else a = decideMulti(o, bh);
        if (o.t == 0) {
            a.say = "墨门开擂，承让。";
            a.last_words = "墨迹未干，来日再战。";
            a.victory = "一笔定乾坤，承让。";
        }
        // 记录历史（供下一步重建 t-D 局面）
        Hist h; h.o = o; h.a = a;
        hist.push_back(std::move(h));
        const int keep = (int)info().cf.delay + 2;
        if ((int)hist.size() > keep) hist.erase(hist.begin(), hist.begin() + (hist.size() - keep));
        return a;
    }
};

FIGHT_MAIN(Bot)
