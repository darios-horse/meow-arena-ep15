#include "fight.hpp"
#include <chrono>
#include <algorithm>
#include <array>
using namespace fight;

// “玉衡”——基于规则引擎的滚动博弈搜索
//   1. 用最近若干帧的观察和动作回放，把 6 帧前的确定局面推演到现在；
//   2. 从预测局面出发，对每个当前候选动作做带宽度限制的前瞻搜索；
//   3. 评估同时考虑血量、能量、受击/收招硬直、位置与所有比赛形式。
struct Bot {
    static const int SKILL = K_RUSH;
    GameInfo gi;
    int meSeat = 0, N = 2;
    static const int RING = 32;
    struct HF { i64 t = -1; Player p[MAXP]; std::vector<Obj> objs; };
    struct HA { i64 t = -1; Action a; };
    HF hf[RING];
    HA ha[RING];
    i64 lastT = -1;
    int calls = 0;

    void init(const GameInfo& g) {
        gi = g; meSeat = g.me(); N = g.n; lastT = -1;
        for (int i = 0; i < RING; ++i) { hf[i].t = -1; ha[i].t = -1; }
    }

    static i64 mix64(u64 x) {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return (i64)(x ^ (x >> 31));
    }
    static int roll(i64 t, int i, int salt, int sd = 0) {
        return (int)((u64)mix64((u64)t * 131ULL + (u64)i * 977ULL + (u64)salt * 7919ULL +
                                (u64)sd * 0x9E3779B97F4A7C15ULL) % 100ULL);
    }

    bool airOk(int sk, bool super) const {
        if (super) return sk == K_BLINK || sk == K_CHAIN;
        return sk == K_BLINK || sk == K_WAVE || sk == K_CHAIN || sk == K_MINE;
    }
    bool legalSkill(const Player& P, const MoveData& m, bool super) const {
        if (super) return P.en >= 3 * gi.cf.en_bar && (P.plat >= -1 || airOk((int)P.skill, true));
        return P.en >= gi.cf.en_bar && P.scd == 0 && (P.plat >= -1 || airOk((int)P.skill, false));
    }

    // ---------------- behavioural model of another fighter (full state) ----------------
    // Used both to bring the delayed snapshot forward and as the opponent in
    // look-ahead.  It is deliberately stochastic (hash by frame) rather than
    // assuming that everybody parries every fast attack.
    Action modelAction(const Game& g, int i, int sd = 0) {
        Action a;
        const Config& cf = g.cf;
        const Player& P = g.p[i];
        if (!g.alive(i)) return a;
        const int j = g.nearest(i);
        if (j < 0 || j == i) return a;
        const Player& Q = g.p[j];
        const i64 dir = Q.x >= P.x ? 1 : -1;
        const i64 dx = iabs(Q.x - P.x), dy = Q.y - P.y;
        a.face = dir;

        // Escape a non-knockdown combo when it is getting serious.
        if (P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) {
            if (!P.kd && P.en >= cf.en_bar && P.combo >= 1 && P.hp > 0 &&
                (P.st == S_PULLED || P.combo >= 2 || P.hp < 520) && roll(g.t, i, 31, sd) < 82)
                a.act = A_BURST;
            return a;
        }
        const int am = (P.st >= S_L1 && P.st <= S_SLAM) ? attack_move(P.st) : -1;
        const bool canc = am >= 0 && P.hit && P.f > cf.mv[am].s;
        if (canc && P.hit == 1) {
            if (P.st == S_L1 || P.st == S_L2) {
                if (P.en >= 3 * cf.en_bar) { a.act = A_SUPER; a.face = 0; return a; }
                if (P.skill == K_RUSH && P.scd == 0 && P.en >= cf.en_bar) { a.act = A_SKILL; a.face = 0; return a; }
                a.act = A_LIGHT; a.face = 0; return a;
            }
            if (P.st == S_AIRL) { a.act = A_HEAVY; a.face = 0; return a; }
        }
        if (P.st != S_IDLE && P.st != S_GUARD) return a;

        // A visible attack from Q which can reach us in a few frames.
        bool danger = false;
        if (Q.st == S_SKILL || Q.st == S_SUPER) {
            i64 f = Q.f;
            const MoveData& m = cf.m((Q.st == S_SKILL ? M_BLINK : M_XBLINK) + Q.skill);
            if (f <= m.s + m.a + 2 && dx < (Q.skill == K_CHAIN ? 10800 : 7500) && iabs(dy) < 1700) danger = true;
        } else if (is_attack(Q.st)) {
            int qm = attack_move(Q.st);
            const MoveData& m = cf.mv[qm];
            if (dx < m.x1 + cf.half_w + 250 && iabs(dy) < 2000 &&
                Q.f >= imax(1, m.s - 2) && Q.f <= m.s + m.a + 1) danger = true;
        }
        if (danger) {
            int r = roll(g.t, i, 5, sd);
            if (P.plat == -2) { a.mx = dir; return a; }
            if (r < 58) { a.act = A_GUARD; return a; }
            if (r < 72 && P.dcd == 0) { a.act = A_DASH; a.mx = -dir; return a; }
            if (r < 82) { a.act = A_NONE; a.my = 1; a.mx = -dir; return a; }
            if (dx < 1300 && iabs(dy) < 480) { a.act = A_LIGHT; return a; }
            a.act = A_GUARD; return a;
        }

        // Airborne decisions.
        if (P.plat == -2) {
            if (dx < 1250 && dy > -500 && dy < 1300) {
                int r = roll(g.t, i, 9, sd);
                if (dy < -350 || r < 10) { a.act = A_HEAVY; a.my = -1; return a; }
                if (r < 45) { a.act = A_LIGHT; a.mx = dir; return a; }
                if (r < 65) { a.act = A_HEAVY; a.mx = dir; return a; }
            }
            a.mx = dx > 180 ? dir : 0;
            if (P.jumps == 0 && P.jt >= cf.jump2_gap && Q.y > P.y + 250 && P.vy < 80) a.my = 1;
            return a;
        }

        // Ground, neutral.
        if (Q.st == S_DOWN || Q.st == S_GETUP) {
            // Do not waste a hit on invulnerability, shuffle toward centre / wait.
            if (dx > 850) a.mx = dir;
            return a;
        }
        bool close = dx < 1240 && iabs(dy) < 480;
        if (close) {
            int r = roll(g.t, i, 13, sd);
            if (Q.st == S_GUARD || Q.st == S_GSTUN) {
                if (dx < 1080 && r < 68) { a.act = A_THROW; return a; }
                if (r < 86) { a.act = A_LIGHT; return a; }
                a.mx = -dir; return a;
            }
            if (Q.st == S_HIT || Q.st == S_AIRHIT || Q.st == S_LAND || Q.st == S_BREAK ||
                (amOf(Q) >= 0 && Q.f + cf.delay > cf.mv[amOf(Q)].s + cf.mv[amOf(Q)].a)) {
                // Punish / continue pressure.
                if (P.en >= 3 * cf.en_bar && dx < 5000 && iabs(dy) < 1700 && r < 85) { a.act = A_SUPER; return a; }
                if (P.en >= cf.en_bar && P.scd == 0 && dx > 900 && r < 65) { a.act = A_SKILL; return a; }
                if (r < 80) { a.act = A_LIGHT; return a; }
                if (dx < 1080) { a.act = A_THROW; return a; }
                a.mx = dir; return a;
            }
            if (r < 41) { a.act = A_LIGHT; return a; }
            if (r < 55) { a.act = A_THROW; return a; }
            if (r < 67) { a.act = A_HEAVY; return a; }
            if (r < 75) { a.act = A_HEAVY; a.my = 1; return a; }
            if (r < 87) { a.act = A_GUARD; return a; }
            if (r < 93 && P.dcd == 0) { a.act = A_DASH; a.mx = -dir; return a; }
            if (r < 97 && P.dcd == 0) { a.act = A_DASH; a.mx = dir; return a; }
            a.mx = -dir; return a;
        }

        // Far / different heights.
        if (P.en >= 3 * cf.en_bar && dx < 5200 && dy > -300 && dy < 1700 && P.scd >= 0 && roll(g.t, i, 17, sd) < 34) {
            if (!(Q.skill == K_COUNTER && (Q.st == S_SKILL || Q.st == S_SUPER))) { a.act = A_SUPER; return a; }
        }
        if (P.en >= cf.en_bar && P.scd == 0 && P.skill == K_RUSH && dx > 1250 && dx < 6100 &&
            dy > -220 && dy < 220 && roll(g.t, i, 19, sd) < 24) {
            a.act = A_SKILL; return a;
        }
        if (dy > 520) {
            if (P.st == S_IDLE && P.plat >= -1) { a.my = 1; a.mx = dx > 600 ? dir : 0; return a; }
            if (P.st == S_IDLE && P.plat == -2 && P.jumps == 0 && P.jt >= cf.jump2_gap && P.vy < 80) { a.my = 1; a.mx = dir; return a; }
            a.mx = dx > 250 ? dir : 0; return a;
        }
        if (dy < -520) {
            if (P.st == S_IDLE && P.plat >= 0) { a.my = -1; return a; }
            a.mx = dx > 250 ? dir : 0; return a;
        }
        int r = roll(g.t, i, 23, sd);
        if (r < 68) { a.mx = dir; return a; }
        if (r < 79 && P.dcd == 0 && dx > 1400) { a.act = A_DASH; a.mx = dir; return a; }
        if (r < 87 && P.st == S_IDLE) { a.my = 1; a.mx = dir; return a; }
        if (r < 93) { a.act = A_GUARD; return a; }
        return a;
    }
    int amOf(const Player& P) const {
        return is_attack(P.st) ? attack_move(P.st) : -1;
    }

    // ---------------- evaluate a simulated state for me ----------------
    double terminalScore(const Game& g, int me) const {
        const Config& cf = g.cf;
        if (!g.over) return 0;
        if (cf.mode == 2) {
            int tm = team(cf, me);
            if (g.winner_team == tm) return 1000000.0;
            if (g.winner_team == -1) return 0.0;
            return -1000000.0;
        }
        if (cf.mode == 0) {
            if (g.winner == me) return 1000000.0;
            if (g.winner == -1) return 0.0;
            return -1000000.0;
        }
        int rk[MAXP]; g.ranks(rk);
        // FFA uses rank points; killing matters as a tie-breaker.
        double v = (double)(g.n - rk[me]) * 100000.0;
        if (g.winner == me) v += 500000.0;
        v += g.sts[me].kills * 12000.0;
        return v;
    }

    double evaluate(const Game& g, int me) const {
        if (g.over) return terminalScore(g, me);
        const Config& cf = g.cf;
        const Player& P = g.p[me];
        if (!g.alive(me)) return -900000.0;
        double v = 0.0;
        if (cf.mode == 0 || (cf.mode == 1 && g.n == 2)) {
            const int j = g.nearest(me);
            if (j < 0) return 900000.0;
            const Player& Q = g.p[j];
            v += (double)P.hp - (double)Q.hp;
            v += ((double)P.en - (double)Q.en) * 0.11;
            // Tempo: an opponent trapped in stun/recovery is worth a little.
            if (Q.st == S_HIT || Q.st == S_AIRHIT || Q.st == S_GSTUN || Q.st == S_BREAK || Q.st == S_LAND)
                v += (double)imin(frames_left(Q), 20) * 0.35;
            if (is_attack(Q.st) && Q.f > cf.mv[attack_move(Q.st)].s + cf.mv[attack_move(Q.st)].a)
                v += (double)imin(frames_left(Q), 18) * 0.3;
            if (P.st == S_HIT || P.st == S_GSTUN || P.st == S_BREAK || P.st == S_LAND)
                v -= (double)imin(frames_left(P), 20) * 0.3;
            v -= (double)iabs(P.x - Q.x) * 0.002;
        } else if (cf.mode == 2) {
            int tm = team(cf, me);
            double ah = 0, eh = 0, ae = 0, ee = 0;
            for (int i = 0; i < g.n; ++i) if (g.alive(i)) {
                if (team(cf, i) == tm) { ah += g.p[i].hp; ae += g.p[i].en; }
                else { eh += g.p[i].hp; ee += g.p[i].en; }
            }
            v += ah - eh;
            v += (ae - ee) * 0.11;
            for (int i = 0; i < g.n; ++i) if (g.alive(i) && team(cf, i) != tm) {
                const Player& Q = g.p[i];
                if (Q.st == S_HIT || Q.st == S_AIRHIT || Q.st == S_GSTUN || Q.st == S_BREAK || Q.st == S_LAND)
                    v += (double)imin(frames_left(Q), 16) * 0.2;
            }
            v -= (double)P.gd * 0.025;
            v -= (double)iabs(P.x - (g.wall_lo() + g.wall_hi()) / 2) * 0.001;
        } else {
            // FFA: survive, deal damage broadly, and take kills.
            int aliveN = 0, ihp = 0; int target = -1; i64 bd = 0;
            for (int i = 0; i < g.n; ++i) if (g.alive(i)) {
                ++aliveN;
                if (i != me && team(cf, i) != team(cf, me)) {
                    const i64 d = iabs(g.p[i].x - P.x) + iabs(g.p[i].y - P.y);
                    if (target < 0 || d < bd) target = i, bd = d;
                    ihp += (int)g.p[i].hp;
                }
            }
            v += (double)P.hp * 1.1;
            v -= (double)ihp / (double)imax(1, aliveN - 1) * 1.0;
            v += (double)P.en * 0.10;
            for (int i = 0; i < g.n; ++i) if (g.alive(i) && i != me) {
                const Player& Q = g.p[i];
                v -= (double)Q.hp * 0.35;
                v += (double)(g.cf.hp - Q.hp) * 0.0;
                if (Q.st == S_HIT || Q.st == S_AIRHIT || Q.st == S_GSTUN) v += (double)imin(frames_left(Q),12) * 0.14;
            }
            if (target >= 0) v -= (double)iabs(P.x - g.p[target].x) * 0.0015;
        }
        return v;
    }

    // ---------------- candidate actions for my seat ----------------
    void addUnique(std::vector<Action>& v, Action a) {
        for (const Action& b : v)
            if (a.mx == b.mx && a.my == b.my && a.act == b.act && a.face == b.face) return;
        v.push_back(a);
    }

    std::vector<Action> candidates(const Game& g, int me) {
        std::vector<Action> v;
        const Config& cf = g.cf;
        const Player& P = g.p[me];
        if (!g.alive(me) || g.over) return v;
        const int j = g.nearest(me);
        if (j < 0) return v;
        const Player& Q = g.p[j];
        const i64 dir = Q.x >= P.x ? 1 : -1;
        Action b; b.face = dir;

        if (P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) {
            if (!P.kd && P.en >= cf.en_bar && P.combo >= 1) { Action z; z.act = A_BURST; addUnique(v, z); }
            Action z; addUnique(v, z);
            return v;
        }
        const int am = amOf(P);
        const bool canc = am >= 0 && P.hit && P.f > cf.mv[am].s;
        if (canc) {
            Action z; addUnique(v, z); // let the move finish / recover
            if (P.st == S_L1 || P.st == S_L2) {
                z = Action(); z.act = A_LIGHT; addUnique(v, z);
                z = Action(); z.act = A_HEAVY; addUnique(v, z);
                z = Action(); z.act = A_HEAVY; z.my = 1; addUnique(v, z);
            } else if (P.st == S_AIRL) {
                z = Action(); z.act = A_HEAVY; addUnique(v, z);
                z = Action(); z.act = A_HEAVY; z.my = -1; addUnique(v, z);
            }
            if (legalSkill(P, cf.mv[M_BLINK + P.skill], false)) {
                Action z2; z2.act = A_SKILL; addUnique(v, z2);
            }
            if (P.en >= 3 * cf.en_bar && (P.plat >= -1 || airOk((int)P.skill, true))) {
                Action z2; z2.act = A_SUPER; addUnique(v, z2);
            }
            return v;
        }
        if (P.st != S_IDLE && P.st != S_GUARD) {
            addUnique(v, Action()); // keep the committed animation going
            return v;
        }

        const bool ground = P.plat >= -1;
        addUnique(v, b); // wait / face
        { Action z = b; z.mx = dir; addUnique(v, z); }
        { Action z = b; z.mx = -dir; addUnique(v, z); }
        { Action z = b; z.act = A_GUARD; addUnique(v, z); }
        if (ground) {
            { Action z = b; z.act = A_LIGHT; addUnique(v, z); }
            { Action z = b; z.act = A_HEAVY; addUnique(v, z); }
            { Action z = b; z.act = A_HEAVY; z.my = 1; addUnique(v, z); }
            { Action z = b; z.act = A_THROW; addUnique(v, z); }
            if (P.dcd == 0) {
                { Action z = b; z.act = A_DASH; z.mx = dir; addUnique(v, z); }
                { Action z = b; z.act = A_DASH; z.mx = -dir; addUnique(v, z); }
            }
            { Action z = b; z.my = 1; z.mx = dir; addUnique(v, z); }
            if (P.plat >= 0 && Q.y < P.y - 280) { Action z = b; z.my = -1; addUnique(v, z); }
        } else {
            { Action z = b; z.act = A_LIGHT; z.mx = dir; addUnique(v, z); }
            { Action z = b; z.act = A_HEAVY; z.mx = dir; addUnique(v, z); }
            { Action z = b; z.act = A_HEAVY; z.my = -1; addUnique(v, z); }
            if (!P.jumps && P.jt >= cf.jump2_gap) {
                { Action z = b; z.my = 1; z.mx = dir; addUnique(v, z); }
                { Action z = b; z.my = 1; z.mx = -dir; addUnique(v, z); }
            }
        }
        if (legalSkill(P, cf.mv[M_BLINK + P.skill], false)) {
            Action z = b; z.act = A_SKILL; addUnique(v, z);
        }
        if (legalSkill(P, cf.mv[M_XBLINK + P.skill], true)) {
            Action z = b; z.act = A_SUPER; addUnique(v, z);
        }
        return v;
    }

    // Build a best estimate of the current (undelayed) position by replaying
    // from the last certain snapshot.  We keep our true real-time state.
    Game estimateCurrent(const Obs& o, int sd = 0) {
        const int D = (int)gi.cf.delay;
        const i64 T = o.t;
        const i64 s = imax((i64)0, T - D);
        Obs snap = o;
        snap.t = s;
        snap.objs.clear();
        const HF& h0 = hf[s % RING];
        for (int i = 0; i < o.n; ++i) {
            if (o.ally(i) && h0.t == s) snap.p[i] = h0.p[i];
            else if (!o.ally(i)) snap.p[i] = o.p[i];
        }
        // Delayed enemy objects come from the current observation; current
        // friendly objects come from the historical frame.
        for (const Obj& w : o.objs) if (!o.ally((int)w.owner)) snap.objs.push_back(w);
        if (h0.t == s) for (const Obj& w : h0.objs) if (o.ally((int)w.owner)) snap.objs.push_back(w);
        Game g(gi, snap);
        for (i64 u = s; u < T; ++u) {
            Action acts[MAXP];
            for (int i = 0; i < o.n; ++i) {
                if (i == meSeat && ha[u % RING].t == u) acts[i] = ha[u % RING].a;
                else acts[i] = modelAction(g, i, sd);
            }
            g.step(acts);
            if (g.over) break;
        }
        // Real-time information for us and allies is exact.
        for (int i = 0; i < o.n; ++i) if (o.ally(i)) g.p[i] = o.p[i];
        // Rebuild objects: current friendly ones from live observation, enemy
        // ones from the forward simulation.
        Obj tmp[MAXOBJ]; int nt = 0;
        for (const Obj& w : o.objs) if (o.ally((int)w.owner) && nt < MAXOBJ) tmp[nt++] = w;
        for (int k = 0; k < g.no; ++k) if (!o.ally((int)g.o[k].owner) && nt < MAXOBJ) tmp[nt++] = g.o[k];
        g.no = 0; for (int k = 0; k < nt; ++k) g.add_obj(tmp[k]);
        g.t = T; g.over = false; g.winner = -1; g.winner_team = -1; g.reason = 0;
        return g;
    }

    struct Node { Game g; int first; double val; };

    Action decide(const Obs& o) {
        const Config& cf = gi.cf;
        const Player& me0 = o.me();
        // record the observation (before choosing this frame's action)
        HF& cur = hf[o.t % RING];
        cur.t = o.t;
        for (int i = 0; i < o.n; ++i) cur.p[i] = o.p[i];
        cur.objs = o.objs;

        if (o.t == 0) { calls = 0; }
        Action out;
        auto startClock = std::chrono::steady_clock::now();
        Game root = estimateCurrent(o, 0);

        // Only a handful of states can accept a new input.  For all others
        // return immediately; this keeps average CPU far below the budget.
        bool relevant = (me0.st == S_IDLE || me0.st == S_GUARD || me0.st == S_HIT || me0.st == S_AIRHIT || me0.st == S_PULLED);
        if (is_attack(me0.st)) {
            const MoveData& m = cf.mv[attack_move(me0.st)];
            relevant = me0.hit && me0.f > m.s;
        }
        if (!relevant) return out;

        std::vector<Action> rootCand = candidates(root, meSeat);
        if (rootCand.empty()) { lastT = o.t; ha[o.t % RING] = {o.t, out}; return out; }
        if (rootCand.size() == 1) {
            out = rootCand[0];
            lastT = o.t; ha[o.t % RING] = {o.t, out}; return out;
        }

        // Apply dialogue (never affects combat).
        if (o.t == 0) { out.say = "玉衡在此，请赐教"; out.last_words = "胜败乃兵家常事"; out.victory = "承让，玉衡技高一筹"; }
        if (o.t == 1 || o.t == 2) { out.last_words = "胜败乃兵家常事"; out.victory = "承让，玉衡技高一筹"; }
        // The dialogue above is copied to chosen result below.

        const int C = (int)rootCand.size();
        const int H = 17;
        const int K = 1;
        const int RESP = (N <= 2 ? 2 : 1);
        const int B = (N <= 2 ? 26 : 24);
        const int WORK_MAX = (N <= 2 ? 1050 : 600);
        const double BUDGET_US = 5500.0;
        int work = 0;
        const int MODELS[3] = {0, 11, 29};
        std::vector<double> totalBest(C, 0.0);
        auto nowUs = [&]() {
            return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - startClock).count();
        };
        for (int md = 0; md < K; ++md) {
            const int sd = MODELS[md];
            const double deadline = BUDGET_US * (double)(md + 1) / (double)K;
            Game mroot = (md == 0 ? root : estimateCurrent(o, sd));
            std::vector<Node> beam;
            beam.reserve(B);
            std::vector<double> best(C, -1e18);
            // Depth 0: each immediate candidate.
            for (int c = 0; c < C; ++c) {
                double sum = 0; bool anyTerm = false, kept = false; Game keep;
                for (int q = 0; q < RESP; ++q) {
                    Game h = mroot;
                    Action acts[MAXP];
                    for (int i = 0; i < o.n; ++i) acts[i] = (i == meSeat ? rootCand[c] : modelAction(h, i, sd + q * 17));
                    h.step(acts); ++work;
                    double v = evaluate(h, meSeat); sum += v;
                    if (h.over) anyTerm = true;
                    else if (!kept) { keep = std::move(h); kept = true; }
                }
                double v = sum / RESP;
                if (anyTerm) best[c] = v;
                if (kept) beam.push_back({std::move(keep), c, v});
            }
            std::sort(beam.begin(), beam.end(), [](const Node& a, const Node& b) { return a.val > b.val; });
            if ((int)beam.size() > B) beam.resize(B);
            for (int d = 1; d < H; ++d) {
                if (beam.empty() || work >= WORK_MAX || nowUs() > deadline) break;
                std::vector<Node> ch;
                ch.reserve(beam.size() * 10);
                for (int ni = 0; ni < (int)beam.size(); ++ni) {
                    if (work >= WORK_MAX) break;
                    if (ni && (ni % 4 == 0) && nowUs() > deadline) break;
                    if (beam[ni].g.over) continue;
                    std::vector<Action> cs = candidates(beam[ni].g, meSeat);
                    for (int ci = 0; ci < (int)cs.size(); ++ci) {
                        if (work >= WORK_MAX) break;
                        int f = beam[ni].first;
                        double sum = 0; bool anyTerm = false, kept = false; Game keep;
                        for (int q = 0; q < RESP; ++q) {
                            Game h = beam[ni].g;
                            Action acts[MAXP];
                            for (int i = 0; i < o.n; ++i) acts[i] = (i == meSeat ? cs[ci] : modelAction(h, i, sd + q * 17));
                            h.step(acts); ++work;
                            double vv = evaluate(h, meSeat); sum += vv;
                            if (h.over) anyTerm = true;
                            else if (!kept) { keep = std::move(h); kept = true; }
                        }
                        double v = sum / RESP;
                        if (anyTerm && v > best[f]) best[f] = v;
                        if (kept) ch.push_back({std::move(keep), f, v});
                    }
                }
                if (ch.empty()) break;
                std::sort(ch.begin(), ch.end(), [](const Node& a, const Node& b) { return a.val > b.val; });
                std::vector<Node> sel;
                sel.reserve(B);
                std::vector<char> got(C, 0), taken(ch.size(), 0);
                for (int k = 0; k < (int)ch.size() && (int)sel.size() < B; ++k) {
                    if (!got[ch[k].first]) { got[ch[k].first] = 1; taken[k] = 1; sel.push_back(std::move(ch[k])); }
                }
                for (int k = 0; k < (int)ch.size() && (int)sel.size() < B; ++k) {
                    if (!taken[k]) { taken[k] = 1; sel.push_back(std::move(ch[k])); }
                }
                beam.swap(sel);
            }
            for (const Node& nd : beam) if (nd.val > best[nd.first]) best[nd.first] = nd.val;
            for (int c = 0; c < C; ++c) totalBest[c] += (best[c] < -1e17 ? -1e8 : best[c]);
        }
        int pick = 0; double bv = totalBest[0];
        for (int c = 1; c < C; ++c) if (totalBest[c] > bv) { bv = totalBest[c]; pick = c; }
#ifdef DBG
        if (o.t < 35 || (o.t >= 125 && o.t <= 132) || o.t % 200 == 0) {
            std::cerr << "D t=" << o.t << " st=" << me0.st << " f=" << me0.f << " hit=" << me0.hit
                      << " x=" << me0.x << " eX=" << root.p[1-o.seat].x << " eSt=" << root.p[1-o.seat].st
                      << " C=" << C << " pick=" << pick << " bv=" << bv << " rootAlive=" << root.alive(1-o.seat);
            std::cerr << " work=" << work << " us=" << nowUs();
            for (int c = 0; c < C; ++c) std::cerr << " [" << c << ":" << rootCand[c].mx << "," << rootCand[c].my << "," << rootCand[c].act << "=" << totalBest[c] << "]";
            std::cerr << "\n";
        }
#endif
        out.mx = rootCand[pick].mx; out.my = rootCand[pick].my;
        out.act = rootCand[pick].act; out.face = rootCand[pick].face;
        if (o.t == 0) { out.say = "玉衡在此，请赐教"; out.last_words = "胜败乃兵家常事"; out.victory = "承让，玉衡技高一筹"; }
        if (o.t == 1 || o.t == 2) { out.last_words = "胜败乃兵家常事"; out.victory = "承让，玉衡技高一筹"; }
        lastT = o.t; ha[o.t % RING] = {o.t, out};
        return out;
    }
};
FIGHT_MAIN(Bot)
