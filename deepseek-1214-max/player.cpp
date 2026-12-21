#include "fight.hpp"
using namespace fight;

static inline i64 sg(i64 v) { return (v > 0) - (v < 0); }
static inline i64 clampi(i64 v, i64 lo, i64 hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Bot {
    static const int SKILL = K_BLINK;

    struct EP {
        i64 x = 0, y = 0;
        int st = 0, skill = 0;
        i64 f = 0, len = 0, face = 1, plat = -1;
        bool busy = false, vuln = true, guard = false;
    };

    u64 rng = 0x243F6A8885A308D3ULL;
    i64 rnd() {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        return (i64)((rng >> 11) & 0x7fffffff);
    }

    int prev_st = -1;
    int just_guard = 0;

    void init(const GameInfo& gi) { (void)gi; }

    EP est(const Obs& o, int j, const Config& cf, const Player& me) {
        const Player& q = o.p[j];
        EP e;
        e.x = q.x; e.y = q.y; e.st = (int)q.st; e.f = q.f; e.len = q.len;
        e.face = q.face; e.plat = q.plat; e.skill = (int)q.skill;
        const i64 D = cf.delay;
        const Map& M = info().M();
        const i64 lo = cf.half_w, hi = M.w - cf.half_w;
        const i64 nf = q.f + D;

        if (q.st == S_SKILL && q.skill == K_BLINK && q.f <= cf.mv[M_BLINK].s) {
            // blink teleports behind me within the delay window
            const MoveData& m = cf.mv[M_BLINK];
            i64 nx = me.x - me.face * m.rng;
            if (nx < lo || nx > hi) nx = me.x + me.face * m.rng;
            e.x = clampi(nx, lo, hi);
            e.y = me.y; e.plat = me.plat;
            e.face = (e.x <= me.x ? 1 : -1);
            if (me.plat >= 0) {
                const Plat& pl = M.plats[me.plat];
                if (e.x < pl.x0 || e.x > pl.x1) e.plat = -2;
            }
            e.f = nf;
        } else if (q.st == S_IDLE && q.plat >= -1) {
            e.x = q.x + q.vx * D;
        } else if (q.st == S_JUMPSQ) {
            i64 x = q.x, y = q.y, vx = 0, vy = 0;
            const i64 A = nf - cf.jump_pre;
            for (i64 s = 1; s <= A; ++s) {
                vy = cf.jump_v - cf.grav * s;
                if (vy < -cf.fall_max) vy = -cf.fall_max;
                vx += clampi(q.aux * cf.air_v - vx, -cf.air_acc, cf.air_acc);
                x += vx; y += vy;
            }
            e.x = clampi(x, lo, hi); e.y = y; e.plat = -2; e.st = S_IDLE; e.f = 1; e.len = 0;
        } else if (q.st == S_DASH) {
            const i64 rem = imax(0, cf.dash_t - q.f + 1);
            e.x = q.x + q.aux * cf.dash_v * imin(D, rem);
            if (rem <= D) { e.st = S_IDLE; e.f = 1; e.len = 0; }
            else e.f = nf;
        } else if (q.st == S_SKILL && q.skill == K_RUSH) {
            const MoveData& m = cf.mv[M_RUSH];
            if (q.f > m.s && q.f <= m.s + m.a) {
                const i64 rem = m.s + m.a - q.f + 1;
                e.x = q.x + q.face * m.v * imin(D, rem);
            }
            e.f = nf;
        } else if (q.st == S_SLAM) {
            const MoveData& m = cf.mv[M_SLAM];
            if (nf <= m.s) { e.f = nf; }
            else {
                const i64 dive = nf - imax(q.f, m.s);
                e.x = q.x + q.face * 100 * dive;
                e.y = q.y - m.v * dive;
                e.f = nf;
                if (e.y <= 0) { e.y = 0; e.plat = -1; e.st = S_LAND; e.f = 1; e.len = m.r; }
            }
        } else if (q.plat == -2 && q.st != S_SUPER && q.st != S_LOCKED && q.st != S_PULLED && q.st != S_THROWN && q.st != S_KO) {
            // generic airborne simulation
            i64 x = q.x, y = q.y, vx = q.vx, vy = q.vy;
            int st = (int)q.st;
            i64 f = q.f, len = q.len;
            const i64 g = (st == S_AIRHIT) ? cf.juggle_g : cf.grav;
            for (i64 s = 0; s < D; ++s) {
                if (st == S_IDLE) vx += clampi(q.aux * cf.air_v - vx, -cf.air_acc, cf.air_acc);
                vy = imax(vy - g, -cf.fall_max);
                x += vx; y += vy;
                if (st != S_IDLE) ++f;
                if (st == S_AIRHIT && !q.kd && len > 0 && f > len) { st = S_IDLE; f = 1; len = 0; }
                if (y <= 0) {
                    y = 0; vy = 0;
                    if (st == S_AIRL || st == S_AIRH) { st = S_LAND; f = 1; len = cf.land_t; }
                    else if (st == S_AIRHIT) { st = S_DOWN; f = 1; len = cf.down_t; }
                    else if (st == S_IDLE) { st = S_LAND; f = 1; len = cf.jump_land; }
                    break;
                }
            }
            e.x = clampi(x, lo, hi); e.y = y; e.plat = (y <= 0 ? -1 : -2); e.st = st; e.f = f; e.len = len;
            if (y <= 0) e.plat = -1;
        } else {
            e.f = nf;
        }
        e.x = clampi(e.x, lo, hi);
        e.busy = is_attack(e.st) || e.st == S_THROW || e.st == S_THROWING || e.st == S_SKILL ||
                 e.st == S_SUPER || e.st == S_COUNTER || e.st == S_DASH;
        if (e.busy && e.len > 0 && e.f > e.len) { e.st = S_IDLE; e.f = 1; e.len = 0; e.busy = false; }
        if (e.st == S_LAND && e.len > 0 && e.f > e.len) { e.st = S_IDLE; e.f = 1; e.len = 0; }
        if (e.st == S_DOWN && e.f > cf.down_t) { e.f -= cf.down_t; e.st = S_GETUP; e.len = cf.getup_t; }
        if (e.st == S_GETUP && e.f > cf.getup_t) { e.st = S_IDLE; e.f = 1; e.len = 0; }
        if ((e.st == S_HIT || e.st == S_AIRHIT || e.st == S_GSTUN || e.st == S_BURST) && e.len > 0 && e.f > e.len) {
            if (!(e.st == S_AIRHIT && e.plat == -2)) { e.st = S_IDLE; e.f = 1; e.len = 0; }
        }
        e.vuln = !(q.inv > 0 || e.st == S_DOWN || e.st == S_GETUP || e.st == S_THROWN ||
                   e.st == S_THROWING || e.st == S_COUNTER || e.st == S_BURST || e.st == S_KO ||
                   e.st == S_LOCKED);
        if (q.st == S_DASH && q.f + D <= cf.dash_inv) e.vuln = false;
        if (q.st == S_SUPER) {
            const MoveData& m = cf.mv[M_XBLINK + q.skill];
            if (q.f + D <= m.s || q.sub == 3) e.vuln = false;
            if (q.skill == K_COUNTER && q.f + D <= m.s + m.a) e.vuln = false;
        }
        if (q.st == S_SKILL && q.skill == K_BLINK && q.f + D <= cf.mv[M_BLINK].s) e.vuln = false;
        e.guard = (e.st == S_GUARD || e.st == S_GSTUN);
        return e;
    }

    bool boxhit(i64 px, i64 py, i64 pface, const MoveData& m, i64 f, const Player& me, const Config& cf) {
        if (f <= m.s || f > m.s + m.a) return false;
        i64 ax0 = px + pface * m.x0, ax1 = px + pface * m.x1;
        if (ax0 > ax1) { i64 t = ax0; ax0 = ax1; ax1 = t; }
        const i64 ay0 = py + m.y0, ay1 = py + m.y1;
        const i64 bx0 = me.x - cf.half_w, bx1 = me.x + cf.half_w, by0 = me.y, by1 = me.y + cf.body_h;
        return ax0 <= bx1 && bx0 <= ax1 && ay0 <= by1 && by0 <= ay1;
    }

    bool ally_in_box(const Obs& o, i64 x0, i64 x1, i64 y0, i64 y1, const Config& cf, int exclude) {
        if (!o.grouped) return false;
        for (int j = 0; j < o.n; ++j) {
            if (j == exclude || j == o.seat || !o.ally(j) || !o.alive(j)) continue;
            const Player& q = o.p[j];
            if (x0 <= q.x + cf.half_w && q.x - cf.half_w <= x1 && y0 <= q.y + cf.body_h && q.y <= y1) return true;
        }
        return false;
    }

    Action decide(const Obs& o) {
        Action a = decide0(o);
        a.last_words = "残影未散……";
        a.victory = "承让，下次记得看身后。";
        if (o.t == 0) a.say = "天下武功，唯快不破。";
        else if (a.act == A_SUPER) a.say = "瞬影·无间！";
        return a;
    }

    Action decide0(const Obs& o) {
        const Config& cf = info().cf;
        const Player& me = o.me();
        Action a;
        const int k = o.nearest();
        if (me.st == S_KO || me.hp <= 0) return a;
        if (k < 0) return a;

        {
            const bool free_now = (me.st == S_IDLE || me.st == S_GUARD);
            if (free_now && (prev_st == S_GSTUN || prev_st == S_HIT || prev_st == S_AIRHIT || prev_st == S_GETUP || prev_st == S_BREAK))
                just_guard = 8;
            if (just_guard > 0 && free_now) --just_guard;
            prev_st = (int)me.st;
        }

        EP e = est(o, k, cf, me);
        {
            i64 fd = sg(e.x - me.x);
            a.face = fd ? fd : me.face;
        }

        // 1) burst out of combos / pulls / enemy super lock
        if ((me.st == S_HIT || me.st == S_AIRHIT || me.st == S_PULLED) && me.kd == 0 &&
            me.combo >= 1 && me.en >= cf.en_bar) {
            bool enemy_super_ready = false, enemy_super_lock = false;
            for (int j = 0; j < o.n; ++j) {
                if (o.ally(j) || !o.alive(j)) continue;
                if (o.p[j].en >= 3 * cf.en_bar) enemy_super_ready = true;
                if (o.p[j].st == S_SUPER && o.p[j].sub == 3) enemy_super_lock = true;
            }
            if (enemy_super_lock || me.combo >= 3 || me.st == S_PULLED || (me.hp <= 320 && me.combo >= 2) ||
                (me.combo >= 1 && enemy_super_ready)) { a.act = A_BURST; return a; }
        }

        // 1b) enemy supers
        {
            const bool free_act = (me.st == S_IDLE || me.st == S_GUARD);
            for (int j = 0; j < o.n; ++j) {
                if (o.ally(j) || !o.alive(j)) continue;
                const Player& q = o.p[j];
                if (q.st != S_SUPER || !(q.tg == o.seat || q.tg < 0)) continue;
                if (q.skill == K_RUSH) {
                    const MoveData& m = cf.mv[M_XRUSH];
                    const i64 ef = q.f + cf.delay;
                    const i64 R = m.v * clampi(m.s + m.a - ef, 0, m.a);
                    if (R > 0) {
                        const i64 adv = clampi(ef - m.s, 0, m.a);
                        const i64 ex = clampi(q.x + q.face * m.v * adv, cf.half_w, info().M().w - cf.half_w);
                        const i64 gap = (me.x - ex) * q.face;
                        if (gap > -400 && gap <= R + 1250) {
                            const bool dash_ok = (me.dcd == 0 && me.plat >= -1 && free_act);
                            if (gap < 4900 && dash_ok) {
                                a.act = A_DASH; a.mx = (me.x < ex ? 1 : -1); a.face = 0; return a;
                            }
                            if (gap >= 6600 && me.st == S_IDLE && me.plat >= -1) {
                                a.my = 1; a.mx = 0; return a;
                            }
                            if (dash_ok) {
                                a.act = A_DASH; a.mx = (gap > 4900 ? -q.face : (me.x < ex ? 1 : -1)); a.face = 0; return a;
                            }
                            if (me.st == S_IDLE && me.plat >= -1) { a.my = 1; a.mx = 0; return a; }
                        }
                    }
                } else if (q.skill == K_BLINK) {
                    const MoveData& m = cf.mv[M_XBLINK];
                    const i64 fnow = q.f + cf.delay;
                    if (fnow <= m.s + 1) {
                        const i64 ttl = (m.s + 1) - fnow;
                        if (iabs(q.x - me.x) <= 7400) {
                            if (ttl <= 3 && me.dcd == 0 && me.plat >= -1 && free_act) {
                                a.act = A_DASH; a.mx = (me.x <= q.x ? -1 : 1); a.face = 0;
                                return a;
                            }
                            if (ttl == 4 && free_act) { a.act = A_GUARD; return a; }
                        }
                    }
                } else if (q.skill == K_WAVE) {
                    const MoveData& m = cf.mv[M_XWAVE];
                    const i64 ef = q.f + cf.delay;
                    if (ef <= m.s + m.a) {
                        const i64 gap = (me.x - q.x) * q.face;
                        if (gap > -300) {
                            const i64 t0 = (m.s + 1) - ef;
                            if (t0 >= 6) {
                                if (me.plat >= -1 && (me.st == S_IDLE || me.st == S_GUARD) && me.y < 400) {
                                    a.my = 1; a.mx = 0; return a;
                                }
                            } else if (t0 >= 1) {
                                if (ef >= 7 && gap <= 1250 && me.st == S_IDLE && me.y < 400) { a.act = A_LIGHT; return a; }
                                if (me.dcd == 0 && me.plat >= -1 && free_act && gap <= 2100 && me.y < 400) {
                                    a.act = A_DASH; a.mx = (me.x < q.x ? 1 : -1); a.face = 0; return a;
                                }
                            } else {
                                if (me.dcd == 0 && me.plat >= -1 && free_act && gap <= 2100 && gap > -100 && me.y < 400) {
                                    a.act = A_DASH; a.mx = (me.x < q.x ? 1 : -1); a.face = 0; return a;
                                }
                            }
                        }
                    }
                }
            }
        }

        // 2) combo cancels
        if (is_attack(me.st) && me.hit && me.f > cf.mv[attack_move(me.st)].s) {
            const int mk = attack_move(me.st);
            if (mk == M_UPPER) {
                if (me.hit == 1 && me.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a) { a.my = 1; a.mx = 0; return a; }
                return a;
            }
            const i64 adx = iabs(e.x - me.x);
            bool third_near = false;
            if (o.n > 2 && !o.grouped) {
                for (int j = 0; j < o.n; ++j) {
                    if (j == k || j == o.seat || o.ally(j) || !o.alive(j)) continue;
                    const Player& q = o.p[j];
                    if (iabs(q.x - me.x) < 1500 && iabs(q.y - me.y) < 700) { third_near = true; break; }
                }
            }
            const bool superok = me.en >= 3 * cf.en_bar && adx <= 6800 && e.vuln && !third_near;
            if (me.hit == 1) {
                if (mk == M_L1) { a.act = A_LIGHT; return a; }
                if (mk == M_L2) { a.act = superok ? A_SUPER : A_LIGHT; return a; }
                if (mk == M_L3) { if (superok) a.act = A_SUPER; return a; }
                if (mk == M_AIRL) { a.act = A_HEAVY; return a; }
            } else {
                if (mk == M_L1 || mk == M_L2) { a.act = A_LIGHT; return a; }
            }
        }

        if (me.st != S_IDLE && me.st != S_GUARD) return a;

        const bool on_ground = me.plat >= -1;
        const i64 dx = e.x - me.x, adx = iabs(dx);
        const i64 dy = e.y - me.y, ady = iabs(dy);
        const bool same_layer = ady < 700;
        const i64 edir = sg(dx) ? sg(dx) : me.face;
        const bool enemy_air = (e.plat == -2) || (o.p[k].plat == -2 && adx < 1700);

        // 1c) frame-advantage state after blockstun / hitstun / wakeup
        if (just_guard > 0) {
            int mk2 = -1;
            if (e.vuln && adx <= 1250 && ady < 900) {
                if (is_attack(e.st)) mk2 = attack_move(e.st);
                else if (e.st == S_SKILL && e.skill == K_RUSH) mk2 = M_RUSH;
                else if (e.st == S_SKILL && e.skill == K_BLINK) mk2 = -2;
                else if (e.st == S_LAND) mk2 = -3;
            }
            if (mk2 >= 0) {
                const MoveData& m = cf.mv[mk2];
                const i64 mend = m.s + m.a;
                const i64 rem = e.len - e.f + 1;
                const bool cancelable = (mk2 == M_L1 || mk2 == M_L2) && o.p[k].hit != 0;
                if (e.f > mend && !cancelable && rem >= 1 &&
                    !ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k)) {
                    a.act = A_LIGHT; return a;
                }
            } else if (mk2 == -2) {
                if (e.f >= 6 && (e.len - e.f + 1) >= 1) {
                    if (!ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k)) {
                        a.act = A_LIGHT; return a;
                    }
                }
            } else if (mk2 == -3) {
                if (e.f >= 1 && e.len - e.f + 1 >= 2) {
                    if (!ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k)) {
                        a.act = A_LIGHT; return a;
                    }
                }
            }
            if (adx < 1750 && same_layer) { a.act = A_GUARD; return a; }
        }

        // 2b) multi-enemy threats (FFA / team / boss): guard against any incoming attack, step out of landing zones, punish recoveries
        if (o.n > 2 && on_ground) {
            for (int j = 0; j < o.n; ++j) {
                if (j == k || j == o.seat || o.ally(j) || !o.alive(j)) continue;
                const Player& q = o.p[j];
                EP ej = est(o, j, cf, me);
                const i64 jdx = ej.x - me.x, jadx = iabs(jdx);
                const i64 jdir = sg(jdx) ? sg(jdx) : me.face;
                if ((ej.plat == -2 || (q.plat == -2 && jadx < 1700)) && ej.st != S_AIRHIT && ej.y > me.y + 150 && jadx < 1700) {
                    const i64 zone = ej.x + q.face * 350;
                    const i64 distz = me.x - zone;
                    if (iabs(distz) < 1700) {
                        i64 dir = sg(distz) ? sg(distz) : -q.face;
                        const i64 nx = me.x + dir * 400;
                        if (nx >= cf.half_w + 50 && nx <= info().M().w - cf.half_w - 50) {
                            if (me.dcd == 0 && iabs(distz) < 550 && ej.y < me.y + 2200) {
                                a.act = A_DASH; a.mx = dir; a.face = 0; return a;
                            }
                            a.face = jdir; a.mx = dir; return a;
                        }
                    }
                }
                if (ej.vuln && iabs(ej.y - me.y) < 2800) {
                    int mk = -1;
                    if (ej.st == S_THROW) mk = M_THROW;
                    else if (ej.st == S_SKILL && ej.skill == K_RUSH) mk = M_RUSH;
                    else if (is_attack(ej.st)) mk = attack_move(ej.st);
                    if (mk >= 0) {
                        const MoveData& m = cf.mv[mk];
                        const i64 ms = m.s + 1, me2 = m.s + m.a;
                        if (ej.f <= me2 + 1 && ej.f + 2 >= ms && jadx < 2300) {
                            bool hit = false;
                            if (mk == M_RUSH) { if (jadx < 6200 && (me.x - ej.x) * ej.face > -500) hit = true; }
                            else for (i64 ff = imax(ej.f, ms); ff <= imin(me2, ej.f + 3); ++ff)
                                if (boxhit(ej.x, ej.y, ej.face, m, ff, me, cf)) hit = true;
                            if (!hit && mk == M_THROW && jadx <= 1150) hit = true;
                            if (hit) { a.face = jdir; a.act = A_GUARD; return a; }
                        }
                        if (ej.busy && ej.f > me2 && jadx <= 1250 && !((mk == M_L1 || mk == M_L2) && q.hit != 0)) {
                            if (!ally_in_box(o, me.x + jdir * 200, me.x + jdir * 950, me.y + 500, me.y + 1600, cf, j)) {
                                a.face = jdir; a.act = A_LIGHT; return a;
                            }
                        }
                    }
                }
            }
        }

        // airborne steering: stay away from grounded enemies ready to anti-air
        if (!on_ground) {
            const bool super_wave = (o.p[k].st == S_SUPER && o.p[k].skill == K_WAVE);
            if (super_wave) {
                if (!me.jumps && me.jt >= cf.jump2_gap && me.vy < 100) { a.my = 1; a.mx = 0; return a; }
                return a;
            }
            if (e.vuln && adx < 1050 && e.y >= me.y - 200 && e.y <= me.y + 1400 &&
                (e.y > me.y + 100 || e.y > 500 || e.busy || e.guard)) {
                a.act = A_LIGHT; return a;
            }
            if (e.plat >= -1 && e.y <= me.y + 100 && adx < 2800 && me.vy < 0 && !(e.busy && e.vuln)) {
                i64 fd = sg(e.x - me.x);
                if (!fd) fd = -me.face;
                a.mx = (me.vx != 0 ? sg(me.vx) : -fd);
                return a;
            }
            if (e.y > me.y + 300 && !me.jumps && me.jt >= cf.jump2_gap) { a.my = 1; a.mx = edir; return a; }
            if (adx > 700) { a.mx = edir; return a; }
            return a;
        }

        // 3) wave danger -> guard
        for (const Obj& w : o.objs) {
            if (o.ally((int)w.owner) || w.kind != O_WAVE) continue;
            i64 px = w.x + w.vx * cf.delay;
            if (iabs(px - me.x) < 1900 && iabs(w.y - (me.y + 900)) < 1100) {
                a.act = A_GUARD; return a;
            }
        }
        // predicted wave from observed enemy skill
        if (o.p[k].st == S_SKILL && o.p[k].skill == K_WAVE) {
            const MoveData& m = cf.mv[M_WAVE];
            const i64 ef = o.p[k].f + cf.delay;
            if (ef >= m.s + 1 && ef <= m.s + m.a + 40) {
                const i64 wx = o.p[k].x + o.p[k].face * (m.x0 + m.v * (ef - (m.s + 1)));
                if (iabs(wx - me.x) < 1900 && iabs((o.p[k].y + m.y0) - (me.y + 900)) < 1100) {
                    a.act = A_GUARD; return a;
                }
            }
        }

        // 4) enemy airborne near me: step out of the landing zone (SLAM drift / jump-in); cornered -> guard
        if (enemy_air && e.st != S_AIRHIT && e.y > me.y + 150) {
            const i64 fe = o.p[k].face;
            const i64 zone = e.x + fe * 350;
            const i64 distz = me.x - zone;
            if (iabs(distz) < 1700) {
                i64 dir = sg(distz) ? sg(distz) : -fe;
                const i64 nx = me.x + dir * 400;
                if (nx < cf.half_w + 50 || nx > info().M().w - cf.half_w - 50) {
                    a.act = A_GUARD; return a;
                }
                if (me.dcd == 0 && iabs(distz) < 550 && e.y < me.y + 2200) {
                    a.act = A_DASH; a.mx = dir; a.face = 0; return a;
                }
                a.mx = dir; return a;
            }
        }

        // 5) enemy move analysis
        int mvk = -1;
        if (e.st == S_THROW) mvk = M_THROW;
        else if (e.st == S_SKILL && e.skill == K_RUSH) mvk = M_RUSH;
        else if (e.st == S_SKILL && e.skill == K_BLINK) mvk = M_BLINK;
        else if (is_attack(e.st)) mvk = attack_move(e.st);
        i64 mstart = 1, mend = 0;
        if (mvk >= 0) {
            mstart = cf.mv[mvk].s + 1;
            mend = cf.mv[mvk].s + cf.mv[mvk].a;
            if (mvk == M_BLINK) mend = mstart;  // teleport at s+1, then recovery
        }

        // counter stance (normal or super): never attack; punish recovery only
        if (e.st == S_COUNTER || (e.st == S_SUPER && e.skill == K_COUNTER)) {
            const i64 endf = (e.st == S_COUNTER) ? cf.mv[M_COUNTER].s + cf.mv[M_COUNTER].a : cf.mv[M_XCOUNTER].s + cf.mv[M_XCOUNTER].a;
            if (e.f > endf && adx <= 1250 && ady < 900 && e.vuln) {
                if (!ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k)) {
                    a.act = A_LIGHT; return a;
                }
            }
            a.mx = -edir; return a;
        }

        // enemy attack active or about to be active and would hit me -> guard
        if (mvk >= 0 && mvk != M_BLINK && e.f <= mend + 1 && e.f + 2 >= mstart && e.vuln) {
            const MoveData& m = cf.mv[mvk];
            bool hitme = false;
            if (adx < 2300 && ady < 1000) {
                if (mvk == M_RUSH) {
                    if (adx < 6200 && (me.x - e.x) * e.face > -500) hitme = true;
                } else {
                    for (i64 ff = imax(e.f, mstart); ff <= imin(mend, e.f + 3); ++ff)
                        if (boxhit(e.x, e.y, e.face, m, ff, me, cf)) hitme = true;
                }
            }
            if (!hitme && mvk == M_THROW && adx <= 1150 && ady <= 300) hitme = true;
            if (hitme) { a.act = A_GUARD; return a; }
        }

        // enemy in recovery and in range -> punish
        if (e.busy && e.vuln && mvk >= 0 && e.f > mend && adx <= 1250 && ady < 900) {
            if (!ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k)) {
                const i64 erec = (e.len > 0) ? (e.len - e.f + 1) : 0;
                const bool cancelable = (mvk == M_L1 || mvk == M_L2) && o.p[k].hit != 0;
                if (!cancelable) {
                    if (erec >= 9 && adx <= 1100) { a.my = 1; a.act = A_HEAVY; return a; }
                    if (erec >= 1) { a.act = A_LIGHT; return a; }
                }
            }
        }
        // enemy slam landing lag
        if (e.st == S_LAND && e.vuln && adx <= 1250 && ady < 900 && e.len - e.f + 1 >= 2) {
            if (!ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k)) {
                a.act = A_LIGHT; return a;
            }
        }

        // enemy recovering to neutral inside the blind window: hold guard and see what they do
        {
            const int os = (int)o.p[k].st;
            const bool obs_free = (os == S_IDLE || os == S_GUARD) && o.p[k].plat >= -1;
            if (!obs_free && e.st == S_IDLE && e.plat >= -1 && adx < 1700 && ady < 900) {
                a.act = A_GUARD; return a;
            }
        }

        // enemy down / getting up (invulnerable): set up meaty L1 timed to their wakeup
        if (e.st == S_DOWN || e.st == S_GETUP) {
            const i64 rem = (e.st == S_DOWN) ? (e.len - e.f + 1 + cf.getup_t) : (e.len - e.f + 1);
            if (rem <= 4) {
                if (adx <= 1150 && ady < 900 && me.plat == e.plat) {
                    if (!ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k)) {
                        a.act = A_LIGHT; return a;
                    }
                }
                if (adx > 1150) { a.mx = edir; return a; }
                a.act = A_GUARD; return a;
            }
            if (adx > 1150) { a.mx = edir; return a; }
            if (adx < 900) { a.mx = -edir; return a; }
            a.act = A_GUARD; return a;
        }

        // enemy invulnerable in other ways (burst, dash iframes, super startup): do not attack
        if (!e.vuln) {
            if (on_ground && adx < 2200) { a.act = A_GUARD; return a; }
            a.mx = -edir; return a;
        }

        // enemy guarding -> throw if in throw range
        if (e.guard && adx <= 1050 && ady <= 280 && me.plat == e.plat) {
            a.act = A_THROW; a.mx = edir; return a;
        }

        // 6) vertical navigation
        if (!same_layer) {
            if (e.y > me.y + 600) {
                if (on_ground) { a.my = 1; a.mx = edir; return a; }
                a.mx = edir; return a;
            } else {
                if (me.plat >= 0) {
                    if (adx > 2400) { a.my = -1; return a; }
                    const Plat& q = info().M().plats[me.plat];
                    const i64 nx = me.x - edir * 400;
                    if (nx >= q.x0 + cf.half_w && nx <= q.x1 - cf.half_w) { a.mx = -edir; return a; }
                    a.my = -1; return a;
                }
                a.mx = edir; return a;
            }
        }

        // 7) approach
        if (adx > 1400) {
            if (adx > 2600 && me.dcd == 0 && on_ground && adx < 6000) {
                a.act = A_DASH; a.mx = edir; return a;
            }
            a.mx = edir; return a;
        }

        // 8) close range mix
        const bool in_throw = adx <= 1050 && ady <= 280 && on_ground;
        const bool can_atk = adx <= 1000 && ady < 900 && on_ground &&
            !ally_in_box(o, me.x + me.face * 200, me.x + me.face * 950, me.y + 500, me.y + 1600, cf, k);
        const i64 hp_adv = me.hp - o.p[k].hp;
        const i64 roll = rnd() % 100;
        bool other_near = false;
        if (o.n > 2 && !o.grouped) {
            for (int j = 0; j < o.n; ++j) {
                if (j == k || j == o.seat || o.ally(j) || !o.alive(j)) continue;
                const Player& q = o.p[j];
                if (iabs(q.x - me.x) < 1500 && iabs(q.y - me.y) < 700) { other_near = true; break; }
            }
        }
        int aggr = (hp_adv > 150) ? 28 : 38;
        if (other_near) aggr = 22;
        const int gcut = aggr + (other_near ? 56 : 40);
        if (roll < aggr && can_atk) { a.act = A_LIGHT; return a; }
        if (roll < gcut) { a.act = A_GUARD; return a; }
        if (roll < gcut + 6 && in_throw) { a.act = A_THROW; a.mx = edir; return a; }
        if (roll < gcut + 12 && me.dcd == 0 && on_ground) { a.act = A_DASH; a.mx = edir; return a; }
        if (can_atk) { a.act = A_LIGHT; return a; }
        a.mx = edir; return a;
    }
};
FIGHT_MAIN(Bot)
