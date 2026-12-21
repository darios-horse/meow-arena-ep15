// player.cpp — "链狱判官" : simulation-search fighter with chain skill.
// Idea: rebuild the true state 6 steps ago (enemies from obs, me/allies from my own history),
// replay my known actions while trying several enemy hypotheses, weight them by consistency
// with what I see of myself now, then evaluate candidate plans by rolling out short futures
// against several enemy response policies. Pick the plan with the best blended (mean/min) value.
#include "fight.hpp"
#include <chrono>
#include <algorithm>
#include <cstring>
using namespace fight;

namespace {

typedef std::chrono::steady_clock Clk;

inline Action mk(i64 mx, i64 my, i64 act, i64 face) {
    Action a; a.mx = mx; a.my = my; a.act = act; a.face = face; return a;
}

inline bool onGround(const Player& P) { return P.plat >= -1; }
inline bool canAct(const Player& P) { return P.st == S_IDLE || P.st == S_GUARD; }

// nearest living enemy of seat i inside a game state
inline int nearestEnemy(const Game& g, int i) { return g.nearest(i); }

// platform navigation toward (tx, ty)
Action navTo(const Game& g, int i, i64 tx, i64 ty) {
    const Player& me = g.p[i];
    const Map& M = g.M();
    Action a;
    i64 dir = tx >= me.x ? 1 : -1;
    a.face = dir;
    i64 dy = ty - me.y;
    i64 dx = iabs(tx - me.x);
    if (onGround(me)) {
        if (me.st != S_IDLE && me.st != S_GUARD) return a;
        if (dy > 1100) {
            int best = -1; i64 bs = 0, bcx = 0;
            for (size_t k = 0; k < M.plats.size(); ++k) {
                const Plat& P = M.plats[k];
                if (P.y <= me.y + 500 || P.y > me.y + 5000) continue;
                i64 lo = P.x0 + 350, hi = P.x1 - 350;
                if (lo > hi) lo = hi = (P.x0 + P.x1) / 2;
                i64 cx = iclamp(me.x, lo, hi);
                // prefer the side toward the target
                i64 cost = iabs(cx - me.x) + iabs(iclamp(tx, lo, hi) - tx) / 2 + iabs(P.y - ty) / 2;
                if (P.y - me.y > 3000) cost += 800;
                if (best < 0 || cost < bs) best = (int)k, bs = cost, bcx = cx;
            }
            if (best >= 0) {
                const Plat& P = M.plats[best];
                i64 lo = P.x0 + 350, hi = P.x1 - 350;
                if (lo > hi) lo = hi = (P.x0 + P.x1) / 2;
                if (me.x >= lo - 600 && me.x <= hi + 600) {
                    a.my = 1;
                    i64 aim = iclamp(tx, lo, hi);
                    a.mx = aim > me.x + 200 ? 1 : (aim < me.x - 200 ? -1 : 0);
                } else {
                    a.mx = bcx > me.x ? 1 : -1;
                }
                return a;
            }
            a.mx = dx > 300 ? dir : 0;
            return a;
        }
        if (dy < -1100 && me.plat >= 0) {
            a.my = -1;
            return a;
        }
        if (dx > 700) a.mx = dir;
        return a;
    }
    // airborne
    if (dy > 800) {
        int best = -1; i64 bs = 0, bcx = 0;
        for (size_t k = 0; k < M.plats.size(); ++k) {
            const Plat& P = M.plats[k];
            if (P.y <= me.y - 200 || P.y > me.y + 3600) continue;
            i64 lo = P.x0 + 300, hi = P.x1 - 300;
            if (lo > hi) lo = hi = (P.x0 + P.x1) / 2;
            i64 cx = iclamp(me.x, lo, hi);
            i64 cost = iabs(cx - me.x) + iabs(P.y - ty) / 2;
            if (best < 0 || cost < bs) best = (int)k, bs = cost, bcx = cx;
        }
        i64 aimx = best >= 0 ? iclamp(tx, M.plats[best].x0 + 300, imax(M.plats[best].x0 + 300, M.plats[best].x1 - 300)) : tx;
        if (best >= 0 && (bcx != me.x)) aimx = (iabs(bcx - me.x) > 300) ? bcx : aimx;
        a.mx = aimx > me.x + 100 ? 1 : (aimx < me.x - 100 ? -1 : 0);
        if (me.jumps == 0 && me.jt >= 4 && me.vy < 80 && dy > 1000 && me.st == S_IDLE) a.my = 1;
    } else {
        a.mx = dx > 300 ? dir : 0;
    }
    return a;
}

// policy kinds used in simulation
enum Pol { PL_IDLE = 0, PL_TOWARD, PL_AWAY, PL_GUARD, PL_AGG, PL_THROWER, PL_DEFAULT, PL_NAV, PL_WAIT, PL_JUMPIN };

Action policy(const Game& g, int i, int kind, int step) {
    const Player& me = g.p[i];
    Action a;
    if (!g.alive(i)) return a;
    int tg = g.nearest(i);
    if (tg < 0) return a;
    const Player& op = g.p[tg];
    i64 dir = op.x >= me.x ? 1 : -1;
    a.face = dir;
    i64 dx = iabs(op.x - me.x), dy = op.y - me.y;
    bool sameLv = iabs(dy) < 400 && onGround(me);
    // combo continuation
    if (is_attack(me.st)) {
        if (me.hit == 1 && (me.st == S_L1 || me.st == S_L2) && kind != PL_IDLE) a.act = A_LIGHT;
        if (me.hit == 1 && me.st == S_AIRL) a.act = A_HEAVY;
        return a;
    }
    if (hurt_state(me.st)) return a;
    // threat awareness (enemy policies only see an attack after ~delay frames)
    if (kind == PL_AGG || kind == PL_THROWER || kind == PL_JUMPIN) {
        int mvk = attack_move(op.st);
        const Config& cf = g.cf;
        if (mvk >= 0 && op.f > cf.delay) {
            const MoveData& md = cf.mv[mvk];
            if (op.f <= md.s + md.a) {
                if (onGround(me) && canAct(me) && dx < 2000) { a.act = A_GUARD; return a; }
                if (onGround(me)) return a;  // hold position
                a.mx = 0; return a;           // airborne: drift, wait it out
            } else if (onGround(me) && sameLv && dx < 1000 && canAct(me)) {
                a.act = (kind == PL_THROWER) ? A_THROW : A_LIGHT;  // punish recovery
                return a;
            } else if (onGround(me) && sameLv && dx < 4500 && canAct(me)) {
                a.mx = dir; return a;  // run in to punish
            } else if (!onGround(me) && me.st == S_IDLE && dx < 800 && me.y > op.y + 600) {
                a.my = -1; a.act = A_HEAVY; return a;  // slam on recovery
            }
        }
        if ((op.st == S_THROW) && op.f > cf.delay && sameLv && dx < 1000 && canAct(me)) { a.act = A_LIGHT; return a; }
    }
    switch (kind) {
        case PL_JUMPIN: {
            if (onGround(me)) {
                if (!canAct(me)) return a;
                if (dx < 3500 && iabs(dy) < 1500) { a.my = 1; a.mx = dir; return a; }
                return navTo(g, i, op.x, op.y);
            }
            a.mx = dx > 200 ? dir : 0;
            if (me.st == S_IDLE && dx < 700 && me.y > op.y + 800) { a.my = -1; a.act = A_HEAVY; return a; }
            if (me.st == S_IDLE && dx < 900 && iabs(me.y - op.y) < 1400) { a.act = A_LIGHT; return a; }
            return a;
        }
        case PL_IDLE: return a;
        case PL_WAIT: if (me.st == S_GUARD) a.act = A_GUARD; return a;
        case PL_TOWARD: if (onGround(me)) a.mx = dir; else a.mx = dir; return a;
        case PL_AWAY: a.mx = -dir; a.face = dir; return a;
        case PL_GUARD: if (onGround(me)) a.act = A_GUARD; return a;
        case PL_NAV: return navTo(g, i, op.x, op.y);
        case PL_AGG: {
            if (sameLv && dx < 900) {
                if (canAct(me)) a.act = A_LIGHT;
                return a;
            }
            if (!onGround(me)) {
                a.mx = dx > 200 ? dir : 0;
                if (dx < 900 && iabs(dy) < 1500 && me.st == S_IDLE) a.act = A_LIGHT;
                return a;
            }
            return navTo(g, i, op.x, op.y);
        }
        case PL_THROWER: {
            if (sameLv && dx < 1000) {
                if (canAct(me)) a.act = A_THROW;
                return a;
            }
            return navTo(g, i, op.x, op.y);
        }
        case PL_DEFAULT: {
            if (sameLv && dx < 1200) {
                if (canAct(me)) {
                    // punish if the opponent is stuck in recovery / whiffed throw / landing
                    bool vuln = false;
                    int mvk = attack_move(op.st);
                    if (mvk >= 0) {
                        const MoveData& md = g.cf.mv[mvk];
                        if (op.f > md.s + md.a && frames_left(op) > 3) vuln = true;
                    }
                    if ((op.st == S_THROW && op.f > 5) || op.st == S_LAND || op.st == S_BREAK ||
                        (op.st == S_SKILL && op.sub == 2 && frames_left(op) > 3) || op.st == S_JUMPSQ) vuln = true;
                    if (op.st == S_THROW && op.f <= 4) vuln = true;  // beat throw startup with a jab
                    a.act = vuln ? A_LIGHT : A_GUARD;
                }
                return a;
            }
            if (!onGround(me)) { a.mx = dx > 300 ? dir : 0; return a; }
            return navTo(g, i, op.x, op.y);
        }
    }
    (void)step;
    return a;
}

struct Plan {
    Action first;
    int hold;      // how many steps to hold first
    int cont;      // continuation policy for me
    bool nav;      // navigation plan
    int id;
};

}  // namespace

struct Bot {
    int choose_skill(const GameInfo& gi) { (void)gi; return K_CHAIN; }

    struct Hist { Player p[MAXP]; std::vector<Obj> objs; Action a; bool ok = false; };
    Hist H[64];
    int me = 0, n = 2, mode = 0;
    bool said_open = false;
    std::string tauntName;

    void init(const GameInfo& gi) {
        me = gi.me(); n = gi.n; mode = gi.cf.mode;
    }

    double evalState(const Game& g, const Game& r, int seat) {
        const Obs* dummy = nullptr; (void)dummy;
        double v = 0;
        const GameInfo& gi = info();
        int myteam = gi.team_of(seat);
        for (int i = 0; i < g.n; ++i) {
            double dh = (double)(g.p[i].hp - r.p[i].hp);
            bool wasAlive = r.alive(i), isAlive = g.alive(i);
            if (i == seat) {
                v += 1.3 * dh;
                if (wasAlive && !isAlive) v -= 600;
            } else if (gi.team_of(i) == myteam) {
                v += 0.9 * dh;
                if (wasAlive && !isAlive) v -= 250;
            } else {
                double w = mode == 1 ? 0.8 : 1.0;
                v -= w * dh;
                if (wasAlive && !isAlive) v += mode == 1 ? 400 : 200;
            }
        }
        const Player& m = g.p[seat];
        int tg = g.nearest(seat);
        if (tg >= 0) {
            const Player& op = g.p[tg];
            i64 dx = iabs(op.x - m.x), dy = iabs(op.y - m.y);
            double d = (double)dx + 1.5 * (double)dy;
            v -= 0.003 * imax(0, (i64)d - 1500);
            // tempo: who can act
            bool meBad = hurt_state(m.st) || m.st == S_DOWN || m.st == S_BREAK;
            bool opBad = hurt_state(op.st) || op.st == S_DOWN || op.st == S_GETUP || op.st == S_BREAK;
            if (opBad && !meBad) v += 12;
            if (meBad && !opBad) v -= 12;
            // facing
            if (canAct(m) && ((op.x - m.x) * m.face < 0) && dx > 200) v -= 4;
        }
        v += 0.07 * (double)(m.en - r.p[seat].en);
        if (m.gd < 400) v -= (400 - m.gd) * 0.05;
        // wall proximity late game
        i64 lo = g.xmin(), hi = g.xmax();
        i64 edge = imin(m.x - lo, hi - m.x);
        if (edge < 1500) v -= (1500 - edge) * 0.004;
        return v;
    }

    Action decide(const Obs& o) {
        auto t0 = Clk::now();
        const GameInfo& gi = info();
        const Config& cf = gi.cf;
        me = o.seat; n = o.n; mode = cf.mode;
        const Player& self = o.me();
        Action out;
        // store history slot for this step (action filled later)
        Hist& cur = H[o.t & 63];
        for (int i = 0; i < n; ++i) cur.p[i] = o.p[i];
        cur.objs.clear();
        for (const Obj& w : o.objs) if (o.ally((int)w.owner)) cur.objs.push_back(w);
        cur.ok = true;

        if (o.t == 0) {
            out.last_words = "链断了，下次再锁你";
            out.victory = "天网恢恢，一链锁尽";
            out.say = "锁链在手，谁也别跑";
        }

        int tgt = o.nearest();
        if (tgt < 0 || !o.alive(me)) { cur.a = out; return finish(out, o); }

        // quick exits: states where nothing can be input
        bool inAttack = is_attack(self.st);
        bool hurt = (self.st == S_HIT || self.st == S_AIRHIT || self.st == S_PULLED);
        bool free_ = canAct(self);
        if (!free_ && !(inAttack && self.hit > 0) && !(hurt && self.en >= cf.en_bar)) {
            cur.a = out; return finish(out, o);
        }

        // ---------- reconstruct base state ----------
        i64 base = imax(0, o.t - cf.delay);
        int d = (int)(o.t - base);
        Obs bo = o;
        bool haveBase = true;
        for (i64 s = base; s < o.t; ++s) if (!H[s & 63].ok) haveBase = false;
        if (d > 0 && haveBase) {
            const Hist& hb = H[base & 63];
            for (int i = 0; i < n; ++i) if (o.ally(i)) bo.p[i] = hb.p[i];
            bo.objs.clear();
            for (const Obj& w : hb.objs) bo.objs.push_back(w);
            for (const Obj& w : o.objs) if (!o.ally((int)w.owner)) bo.objs.push_back(w);
        } else d = 0;
        bo.t = base;
        Game baseG(gi, bo);
        baseG.t = d > 0 ? base : o.t;

        // enemy hypotheses for catch-up
        struct Hyp { int basePol; i64 act, my, mx; int at; double prior; };
        std::vector<Hyp> hyps;
        hyps.push_back({PL_WAIT, 0, 0, 0, 0, 1.0});
        hyps.push_back({PL_TOWARD, 0, 0, 0, 0, 1.0});
        if (d > 0) {
            hyps.push_back({PL_AWAY, 0, 0, 0, 0, 0.4});
            hyps.push_back({PL_GUARD, 0, 0, 0, 0, 0.6});
            hyps.push_back({PL_WAIT, A_LIGHT, 0, 0, 0, 0.35});
            hyps.push_back({PL_TOWARD, A_LIGHT, 0, 0, 2, 0.35});
            hyps.push_back({PL_TOWARD, A_LIGHT, 0, 0, 4, 0.3});
            hyps.push_back({PL_TOWARD, A_THROW, 0, 0, 1, 0.3});
            hyps.push_back({PL_TOWARD, A_THROW, 0, 0, 4, 0.25});
            hyps.push_back({PL_TOWARD, 0, 1, 1, 0, 0.3});
            hyps.push_back({PL_WAIT, A_HEAVY, 0, 0, 0, 0.15});
            hyps.push_back({PL_WAIT, A_SKILL, 0, 0, 0, 0.3});
            hyps.push_back({PL_WAIT, A_SUPER, 0, 0, 0, 0.5});
            hyps.push_back({PL_TOWARD, A_DASH, 0, 1, 0, 0.15});
            hyps.push_back({PL_JUMPIN, 0, 0, 0, 0, 0.4});
        }
        struct Root { Game g; double w; };
        std::vector<Root> roots;
        Action acts[MAXP];
        for (const Hyp& h : hyps) {
            Game g = baseG;
            for (int s = 0; s < d; ++s) {
                for (int i = 0; i < n; ++i) {
                    if (i == me) acts[i] = H[(base + s) & 63].a;
                    else if (o.ally(i)) acts[i] = policy(g, i, PL_DEFAULT, s);
                    else {
                        int pk = h.basePol;
                        if (i != tgt) pk = PL_AGG;
                        // keep guarding if he was guarding
                        if (pk == PL_WAIT && g.p[i].st == S_GUARD) pk = PL_GUARD;
                        acts[i] = policy(g, i, pk, s);
                        if (i == tgt && s == h.at && (h.act || h.my)) {
                            i64 dir = g.p[me].x >= g.p[i].x ? 1 : -1;
                            acts[i].act = h.act; acts[i].my = h.my;
                            acts[i].mx = h.mx * dir; acts[i].face = dir;
                        }
                    }
                }
                g.step(acts);
                if (g.over) break;
            }
            double w = h.prior;
            if (d > 0) {
                const Player& pm = g.p[me];
                if (pm.hp != self.hp) w *= 0.03;
                if (pm.st != self.st) w *= 0.2;
                else if (pm.f != self.f) w *= 0.6;
                if (iabs(pm.x - self.x) > 200) w *= 0.5;
            }
            // overwrite allies with actual current
            Obs so;
            so.grouped = o.grouped; std::memcpy(so.side, o.side, sizeof(so.side));
            so.t = o.t; so.seat = me; so.n = n;
            for (int i = 0; i < n; ++i) so.p[i] = o.ally(i) ? o.p[i] : g.p[i];
            for (const Obj& w2 : o.objs) if (o.ally((int)w2.owner)) so.objs.push_back(w2);
            for (int k = 0; k < g.no; ++k) if (!o.ally((int)g.o[k].owner)) so.objs.push_back(g.o[k]);
            Root rt{Game(gi, so), w};
            // dedupe
            bool dup = false;
            for (Root& r2 : roots) {
                const Player& a1 = r2.g.p[tgt]; const Player& b1 = rt.g.p[tgt];
                if (a1.x == b1.x && a1.y == b1.y && a1.st == b1.st && a1.f == b1.f && a1.hp == b1.hp) { r2.w += w; dup = true; break; }
            }
            if (!dup) roots.push_back(rt);
        }
        std::sort(roots.begin(), roots.end(), [](const Root& a, const Root& b) { return a.w > b.w; });
        if (roots.size() > 4) roots.resize(4);
        double wsum = 0; for (auto& r : roots) wsum += r.w;

        // ---------- candidate plans ----------
        const Player& op0 = roots[0].g.p[tgt];
        i64 dir = op0.x >= self.x ? 1 : -1;
        std::vector<Plan> plans;
        int pid = 0;
        auto add = [&](Action a, int hold, int cont, bool nav = false) { plans.push_back({a, hold, cont, nav, pid++}); };
        if (free_ && onGround(self)) {
            add(mk(0, 0, 0, dir), 1, PL_DEFAULT);
            add(mk(0, 0, A_GUARD, dir), 6, PL_DEFAULT);
            add(mk(dir, 0, 0, dir), 6, PL_DEFAULT);
            add(mk(-dir, 0, 0, dir), 6, PL_DEFAULT);
            add(Action(), 20, PL_NAV, true);
            add(mk(0, 0, A_LIGHT, dir), 1, PL_DEFAULT);
            add(mk(0, 0, A_HEAVY, dir), 1, PL_DEFAULT);
            add(mk(0, 1, A_HEAVY, dir), 1, PL_DEFAULT);
            add(mk(0, 0, A_THROW, dir), 1, PL_DEFAULT);
            if (self.dcd == 0) {
                add(mk(dir, 0, A_DASH, dir), 1, PL_DEFAULT);
                add(mk(-dir, 0, A_DASH, dir), 1, PL_DEFAULT);
            }
            add(mk(dir, 1, 0, dir), 1, PL_DEFAULT);
            add(mk(0, 1, 0, dir), 1, PL_DEFAULT);
            add(mk(-dir, 1, 0, dir), 1, PL_DEFAULT);
            if (self.plat >= 0) add(mk(0, -1, 0, dir), 1, PL_DEFAULT);
            if (self.en >= cf.en_bar && self.scd == 0) add(mk(0, 0, A_SKILL, dir), 1, PL_AGG);
            if (self.en >= 3 * cf.en_bar) add(mk(0, 0, A_SUPER, dir), 1, PL_AGG);
            add(mk(0, 0, A_LIGHT, dir), 1, PL_AGG);
            add(mk(dir, 0, 0, dir), 3, PL_AGG);
            add(mk(dir, 0, 0, dir), 3, PL_THROWER);
            add(mk(dir, 1, 0, dir), 1, PL_JUMPIN);
            if (self.dcd == 0) add(mk(dir, 0, A_DASH, dir), 1, PL_THROWER);
        } else if (free_) {  // airborne
            add(mk(0, 0, 0, dir), 1, PL_DEFAULT);
            add(mk(dir, 0, 0, dir), 4, PL_DEFAULT);
            add(mk(-dir, 0, 0, dir), 4, PL_DEFAULT);
            add(Action(), 20, PL_NAV, true);
            add(mk(dir, 0, A_LIGHT, dir), 1, PL_DEFAULT);
            add(mk(dir, 0, A_HEAVY, dir), 1, PL_DEFAULT);
            add(mk(0, -1, A_HEAVY, dir), 1, PL_DEFAULT);
            if (self.jumps == 0 && self.jt >= 4) add(mk(dir, 1, 0, dir), 1, PL_DEFAULT);
            add(mk(dir, 0, 0, dir), 2, PL_JUMPIN);
            if (self.en >= cf.en_bar && self.scd == 0) add(mk(0, 0, A_SKILL, dir), 1, PL_AGG);
            if (self.en >= 3 * cf.en_bar) add(mk(0, 0, A_SUPER, dir), 1, PL_AGG);
        } else if (inAttack) {
            add(mk(0, 0, 0, 0), 1, PL_IDLE);
            add(mk(0, 0, A_LIGHT, 0), 1, PL_DEFAULT);
            add(mk(0, 0, A_HEAVY, 0), 1, PL_DEFAULT);
            add(mk(0, 1, A_HEAVY, 0), 1, PL_DEFAULT);
            add(mk(0, -1, A_HEAVY, 0), 1, PL_DEFAULT);
            if (self.en >= cf.en_bar && self.scd == 0) add(mk(0, 0, A_SKILL, 0), 1, PL_DEFAULT);
            if (self.en >= 3 * cf.en_bar) add(mk(0, 0, A_SUPER, 0), 1, PL_DEFAULT);
        } else {  // hurt with energy
            add(mk(0, 0, 0, 0), 1, PL_DEFAULT);
            add(mk(0, 0, A_BURST, 0), 1, PL_DEFAULT);
        }

        // ---------- evaluate ----------
        const int HZ = 18;
        const int NR = 5;
        const int rpol[NR] = {PL_AGG, PL_GUARD, PL_THROWER, PL_WAIT, PL_JUMPIN};
        const double rq[NR] = {0.3, 0.17, 0.17, 0.2, 0.16};
        std::vector<double> val(plans.size(), -1e18);
        std::vector<char> done(plans.size(), 0);
        double budget_ms = n >= 5 ? 3.5 : (n >= 3 ? 4.0 : 5.0);
        bool abortAll = false;
        for (size_t pi = 0; pi < plans.size(); ++pi) {
            const Plan& P = plans[pi];
            double tot = 0;
            for (size_t ri = 0; ri < roots.size(); ++ri) {
                double mn = 1e18, mean = 0;
                for (int r = 0; r < NR; ++r) {
                    Game g = roots[ri].g;
                    int hz = HZ + ((P.first.act == A_SUPER) ? 14 : 0);
                    if (n >= 5) hz -= 6;
                    for (int s = 0; s < hz; ++s) {
                        for (int i = 0; i < n; ++i) {
                            if (i == me) {
                                if (P.nav) acts[i] = policy(g, i, PL_NAV, s);
                                else if (s < P.hold) {
                                    acts[i] = P.first;
                                    if (P.first.face == 0 || true) {
                                        // keep facing target when free
                                        int nt = g.nearest(i);
                                        if (nt >= 0 && P.first.act != A_DASH && !(P.first.mx != 0 && P.first.my == 0 && P.first.act == 0))
                                            acts[i].face = g.p[nt].x >= g.p[i].x ? 1 : -1;
                                    }
                                } else acts[i] = policy(g, i, P.cont, s);
                            } else if (o.ally(i)) acts[i] = policy(g, i, PL_DEFAULT, s);
                            else if (i == tgt) {
                                int pk = rpol[r];
                                if (pk == PL_GUARD && s >= 10) pk = PL_AGG;
                                acts[i] = policy(g, i, pk, s);
                            } else acts[i] = policy(g, i, PL_AGG, s);
                        }
                        g.step(acts);
                        if (g.over) break;
                    }
                    double v = evalState(g, roots[ri].g, me);
                    mean += rq[r] * v;
                    mn = std::min(mn, v);
                    if (pi > 0 && std::chrono::duration<double, std::milli>(Clk::now() - t0).count() > budget_ms + 2.0) { abortAll = true; break; }
                }
                if (abortAll) break;
                tot += roots[ri].w * (0.4 * mean + 0.6 * mn);
                if (ri > 0 && std::chrono::duration<double, std::milli>(Clk::now() - t0).count() > budget_ms + 1.5) break;
            }
            if (abortAll) break;
            val[pi] = tot / (wsum > 0 ? wsum : 1);
            {   // whiff penalty: pressing a melee button with nobody near
                i64 a0 = P.first.act;
                if (free_ && !onGround(self) && (a0 == A_LIGHT || a0 == A_HEAVY)) {
                    i64 bd = -1;
                    for (int i = 0; i < n; ++i) if (!o.ally(i) && roots[0].g.alive(i)) {
                        const Player& q = roots[0].g.p[i];
                        i64 dd = iabs(q.x - self.x) + (P.first.my < 0 ? 0 : iabs(q.y - self.y));
                        if (bd < 0 || dd < bd) bd = dd;
                    }
                    if (bd > 1600) val[pi] -= 12;
                }
                if ((a0 == A_LIGHT || a0 == A_HEAVY || a0 == A_THROW) && free_ && onGround(self)) {
                    i64 bd = -1;
                    for (int i = 0; i < n; ++i) if (!o.ally(i) && roots[0].g.alive(i)) {
                        i64 dd = iabs(roots[0].g.p[i].x - self.x) + iabs(roots[0].g.p[i].y - self.y);
                        if (bd < 0 || dd < bd) bd = dd;
                    }
                    if (bd > 1800) val[pi] -= 10;
                }
            }
            done[pi] = 1;
            double el = std::chrono::duration<double, std::milli>(Clk::now() - t0).count();
            if (el > budget_ms) break;
        }
        int bi = 0;
        for (size_t pi = 0; pi < plans.size(); ++pi) if (done[pi] && val[pi] > val[bi]) bi = (int)pi;
        const Plan& B = plans[bi];
        if (B.nav) out = withText(navTo(roots[0].g, me, op0.x, op0.y), out);
        else out = withText(B.first, out);
        if (out.face == 0 && canAct(self)) out.face = dir;
        if (o.grouped) { out.msg.intent = 1; out.msg.side = 0; out.msg.target = tgt; }
        cur.a = out;
        return finish(out, o);
    }

    Action withText(Action a, const Action& txt) {
        a.say = txt.say; a.last_words = txt.last_words; a.victory = txt.victory; return a;
    }
    Action finish(Action a, const Obs& o) {
        const Player& s = o.me();
        if (s.st == S_SUPER && s.f == 1) a.say = "锁链狱·五连斩";
        if (o.grouped && a.msg.intent == 0) { int k = o.nearest(); if (k >= 0) { a.msg.intent = 1; a.msg.target = k; } }
        H[o.t & 63].a = a;
        return a;
    }
};

FIGHT_MAIN(Bot)
