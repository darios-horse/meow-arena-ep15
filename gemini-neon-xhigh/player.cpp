#include "fight.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace fight;

namespace {

using Clock = std::chrono::steady_clock;

// ------------------------------------------------------------------ UTF-8 台词工具
inline std::string utf8_trunc(const std::string& s, int max_cp) {
    std::string out;
    int cp = 0;
    for (size_t i = 0; i < s.size() && cp < max_cp;) {
        unsigned char c = (unsigned char)s[i];
        int len = c < 128 ? 1 : (c >= 194 && c <= 223) ? 2 : (c >= 224 && c <= 239) ? 3 : (c >= 240 && c <= 244) ? 4 : 1;
        if (i + (size_t)len > s.size()) break;
        if (c == '|' || c < 32) { i += (size_t)len; continue; }
        out.append(s, i, (size_t)len);
        i += (size_t)len;
        ++cp;
    }
    return out;
}

inline std::string make_line(const std::string& pre, const std::string& name, const std::string& post) {
    auto count_cp = [](const std::string& s) {
        int cp = 0;
        for (size_t i = 0; i < s.size();) {
            unsigned char c = (unsigned char)s[i];
            int len = c < 128 ? 1 : (c >= 194 && c <= 223) ? 2 : (c >= 224 && c <= 239) ? 3 : (c >= 240 && c <= 244) ? 4 : 1;
            i += (size_t)len;
            ++cp;
        }
        return cp;
    };
    int used = count_cp(pre) + count_cp(post);
    int allow = 20 - used;
    if (allow <= 0) return utf8_trunc(pre + post, 20);
    std::string nm = utf8_trunc(name, allow);
    std::string full = pre + nm + post;
    if (display_text(full)) return full;
    std::string fallback = utf8_trunc(pre + post, 20);
    return display_text(fallback) ? fallback : "";
}

// 黄金能量曲线（自博弈验证最优）：1 格=135（敢在近身连招第 1 下交替身保命并积极出链），2 格=300，3 格=500（必中大招稳定出手）
inline double energy_value(i64 en, const Config& cf) {
    const double bar = (double)imax((i64)1, cf.en_bar);
    double b = (double)en / bar;
    if (b <= 1.0) return b * 135.0;
    if (b <= 2.0) return 135.0 + (b - 1.0) * 165.0;
    double v = 300.0 + (b - 2.0) * 195.0;
    if (en >= 3 * cf.en_bar) v += 15.0;
    return v;
}

// ------------------------------------------------------------------ 通用平台导航图
struct NavGraph {
    struct Edge {
        int to = -1;
        int kind = 0;  // 0=drop/walk, 1=jump1, 2=jump2
        i64 takeoff_x0 = 0, takeoff_x1 = 0;
        i64 land_x = 0;
        i64 cost = 1000;
    };
    int num_nodes = 1;  // 0 = ground, 1..P = plat k-1
    i64 map_w = 24000, map_h = 12000;
    i64 jump1_h = 3000, jump2_h = 5200;
    std::vector<Plat> nodes;
    std::vector<std::vector<Edge>> adj;
    std::vector<std::vector<i64>> dist;
    std::vector<std::vector<int>> next_hop;

    void build(const GameInfo& gi) {
        const Map& M = gi.M();
        const Config& cf = gi.cf;
        map_w = M.w;
        map_h = M.h;
        auto max_rise = [&](i64 v0) {
            i64 h = 0, v = v0;
            while (v > cf.grav) { v -= cf.grav; h += v; }
            return h;
        };
        jump1_h = max_rise(cf.jump_v);
        jump2_h = jump1_h + max_rise(cf.jump2_v);

        nodes.clear();
        nodes.push_back({0, M.w, 0});
        for (const Plat& p : M.plats) nodes.push_back(p);
        num_nodes = (int)nodes.size();
        adj.assign(num_nodes, {});

        for (int u = 0; u < num_nodes; ++u) {
            for (int v = 0; v < num_nodes; ++v) {
                if (u == v) continue;
                const Plat& A = nodes[u];
                const Plat& B = nodes[v];
                i64 dy = B.y - A.y;
                if (dy < 0) {
                    i64 hx = 0;
                    if (A.x1 < B.x0) hx = B.x0 - A.x1;
                    else if (B.x1 < A.x0) hx = A.x0 - B.x1;
                    if (hx <= 3900) {
                        Edge e;
                        e.to = v; e.kind = 0;
                        i64 ov0 = imax(A.x0, B.x0), ov1 = imin(A.x1, B.x1);
                        if (ov0 <= ov1) {
                            e.takeoff_x0 = ov0; e.takeoff_x1 = ov1; e.land_x = (ov0 + ov1) / 2;
                        } else if (A.x1 < B.x0) {
                            e.takeoff_x0 = imax(A.x0, A.x1 - 500); e.takeoff_x1 = A.x1;
                            e.land_x = imin(B.x1, B.x0 + 500);
                        } else {
                            e.takeoff_x0 = A.x0; e.takeoff_x1 = imin(A.x1, A.x0 + 500);
                            e.land_x = imax(B.x0, B.x1 - 500);
                        }
                        e.cost = hx + (-dy) / 2 + 360;
                        adj[u].push_back(e);
                    }
                } else {
                    if (dy <= jump1_h - 120) {
                        i64 max_hx = (dy <= 500) ? 4000 : 3000;
                        i64 hx = 0;
                        if (A.x1 < B.x0) hx = B.x0 - A.x1;
                        else if (B.x1 < A.x0) hx = A.x0 - B.x1;
                        if (hx <= max_hx) {
                            Edge e;
                            e.to = v; e.kind = 1;
                            i64 ov0 = imax(A.x0, B.x0), ov1 = imin(A.x1, B.x1);
                            if (ov0 <= ov1) {
                                e.takeoff_x0 = ov0; e.takeoff_x1 = ov1; e.land_x = (ov0 + ov1) / 2;
                            } else if (A.x1 < B.x0) {
                                e.takeoff_x0 = imax(A.x0, A.x1 - 600); e.takeoff_x1 = A.x1;
                                e.land_x = imin(B.x1, B.x0 + 550);
                            } else {
                                e.takeoff_x0 = A.x0; e.takeoff_x1 = imin(A.x1, A.x0 + 600);
                                e.land_x = imax(B.x0, B.x1 - 550);
                            }
                            e.cost = hx + dy + 620;
                            adj[u].push_back(e);
                        }
                    } else if (dy <= jump2_h - 220) {
                        i64 max_hx = 3400;
                        i64 hx = 0;
                        if (A.x1 < B.x0) hx = B.x0 - A.x1;
                        else if (B.x1 < A.x0) hx = A.x0 - B.x1;
                        if (hx <= max_hx) {
                            Edge e;
                            e.to = v; e.kind = 2;
                            i64 ov0 = imax(A.x0, B.x0), ov1 = imin(A.x1, B.x1);
                            if (ov0 <= ov1) {
                                e.takeoff_x0 = ov0; e.takeoff_x1 = ov1; e.land_x = (ov0 + ov1) / 2;
                            } else if (A.x1 < B.x0) {
                                e.takeoff_x0 = imax(A.x0, A.x1 - 600); e.takeoff_x1 = A.x1;
                                e.land_x = imin(B.x1, B.x0 + 550);
                            } else {
                                e.takeoff_x0 = A.x0; e.takeoff_x1 = imin(A.x1, A.x0 + 600);
                                e.land_x = imax(B.x0, B.x1 - 550);
                            }
                            e.cost = hx + dy + 1200;
                            adj[u].push_back(e);
                        }
                    }
                }
            }
        }

        const i64 INF = (i64)1e15;
        dist.assign(num_nodes, std::vector<i64>(num_nodes, INF));
        next_hop.assign(num_nodes, std::vector<int>(num_nodes, -1));
        for (int i = 0; i < num_nodes; ++i) dist[i][i] = 0;
        for (int u = 0; u < num_nodes; ++u)
            for (const Edge& e : adj[u])
                if (e.cost < dist[u][e.to]) { dist[u][e.to] = e.cost; next_hop[u][e.to] = e.to; }
        for (int k = 0; k < num_nodes; ++k)
            for (int i = 0; i < num_nodes; ++i)
                if (dist[i][k] < INF)
                    for (int j = 0; j < num_nodes; ++j)
                        if (dist[k][j] < INF && dist[i][k] + dist[k][j] < dist[i][j]) {
                            dist[i][j] = dist[i][k] + dist[k][j];
                            next_hop[i][j] = next_hop[i][k];
                        }
    }

    int node_of(const Player& P) const {
        if (P.plat == -1) return 0;
        if (P.plat >= 0 && P.plat + 1 < num_nodes) return (int)P.plat + 1;
        int best = 0;
        i64 best_y = 0;
        for (int k = 1; k < num_nodes; ++k) {
            if (P.x >= nodes[k].x0 && P.x <= nodes[k].x1 && nodes[k].y <= P.y + 300 && nodes[k].y > best_y) {
                best_y = nodes[k].y;
                best = k;
            }
        }
        return best;
    }

    Action steer(const Player& me, i64 tx, i64 ty, int tnode, i64 wlo, i64 whi, const Config& cf) const {
        Action a;
        i64 dx = tx - me.x;
        i64 dy = ty - me.y;
        a.face = dx >= 0 ? 1 : -1;
        i64 lo = wlo + cf.half_w, hi = whi - cf.half_w;
        tx = iclamp(tx, lo, hi);

        if (me.plat == -2) {
            a.mx = (iabs(tx - me.x) > 150) ? isign(tx - me.x) : 0;
            if (!me.jumps && me.jt >= cf.jump2_gap && ty > me.y + 300 && me.vy <= 120) a.my = 1;
            return a;
        }

        int unode = node_of(me);
        if (unode == tnode || tnode < 0) {
            a.mx = (iabs(tx - me.x) > 300) ? isign(tx - me.x) : 0;
            if (dy > 1100 && iabs(tx - me.x) < 2500) a.my = 1;
            return a;
        }

        int nxt = (unode < num_nodes && tnode < num_nodes) ? next_hop[unode][tnode] : -1;
        if (nxt < 0) {
            a.mx = isign(tx - me.x);
            if (dy > 900) a.my = 1;
            else if (dy < -900 && me.plat >= 0) a.my = -1;
            return a;
        }

        const Edge* best_e = nullptr;
        for (const Edge& e : adj[unode])
            if (e.to == nxt) { best_e = &e; break; }
        if (!best_e) { a.mx = isign(tx - me.x); return a; }

        i64 tk0 = iclamp(best_e->takeoff_x0, lo, hi);
        i64 tk1 = iclamp(best_e->takeoff_x1, lo, hi);
        if (tk0 > tk1) tk0 = tk1 = iclamp((best_e->takeoff_x0 + best_e->takeoff_x1) / 2, lo, hi);

        i64 goal_x = iclamp(tx, tk0, tk1);
        if (me.x < tk0 - 150) { a.mx = 1; return a; }
        if (me.x > tk1 + 150) { a.mx = -1; return a; }

        if (best_e->kind == 0) {
            if (me.plat >= 0 && nodes[nxt].x0 <= me.x && me.x <= nodes[nxt].x1) {
                a.my = -1;
                a.mx = isign(tx - me.x);
            } else {
                a.mx = isign(best_e->land_x - me.x);
            }
        } else {
            a.my = 1;
            i64 aim_x = (nodes[nxt].x0 <= me.x && me.x <= nodes[nxt].x1) ? goal_x : best_e->land_x;
            a.mx = (iabs(aim_x - me.x) > 200) ? isign(aim_x - me.x) : 0;
        }
        return a;
    }

    i64 approx_dist(const Player& A, const Player& B) const {
        int u = node_of(A), v = node_of(B);
        i64 direct = iabs(A.x - B.x) + iabs(A.y - B.y);
        if (u == v) return direct;
        if (u >= 0 && u < num_nodes && v >= 0 && v < num_nodes && dist[u][v] < (i64)1e14) {
            return imin(direct + 1500, dist[u][v] + iabs(A.x - B.x) / 2);
        }
        return direct + 2000;
    }
};

// ------------------------------------------------------------------ 精确动作反推
inline Action infer_action(const Player& prev, const Player& curr, const Config& cf) {
    Action a;
    if (prev.st == S_KO) return a;
    a.face = curr.face;
    if (curr.st == S_BURST && prev.st != S_BURST) { a.act = A_BURST; return a; }
    if (curr.st == S_SKILL && prev.st != S_SKILL) { a.act = A_SKILL; return a; }
    if (curr.st == S_SUPER && prev.st != S_SUPER) { a.act = A_SUPER; return a; }
    if (curr.st == S_DASH && prev.st != S_DASH) { a.act = A_DASH; a.mx = curr.aux; return a; }
    if (curr.st == S_THROW && prev.st != S_THROW) { a.act = A_THROW; a.mx = curr.aux; return a; }
    if (curr.st != prev.st) {
        if (curr.st == S_L1 || curr.st == S_L2 || curr.st == S_L3 || curr.st == S_AIRL) { a.act = A_LIGHT; return a; }
        if (curr.st == S_HEAVY || curr.st == S_AIRH) { a.act = A_HEAVY; return a; }
        if (curr.st == S_UPPER) { a.act = A_HEAVY; a.my = 1; return a; }
        if (curr.st == S_SLAM) { a.act = A_HEAVY; a.my = -1; return a; }
        if (curr.st == S_JUMPSQ) { a.my = 1; a.mx = curr.aux; return a; }
    }
    if (curr.st == S_GUARD) { a.act = A_GUARD; return a; }
    if (prev.st == S_UPPER && prev.hit == 1 && curr.st == S_IDLE && curr.plat == -2 && prev.plat >= -1) {
        a.my = 1; a.mx = curr.aux; return a;
    }
    if (prev.plat >= 0 && curr.plat == -2 && curr.dropt == cf.drop_t - 1) {
        a.my = -1; a.mx = curr.aux; return a;
    }
    if (prev.plat == -2 && curr.jumps == 1 && prev.jumps == 0) {
        a.my = 1; a.mx = curr.aux; return a;
    }
    if (curr.st == S_IDLE) { a.mx = curr.aux; return a; }
    return a;
}

// ------------------------------------------------------------------ 在线对手画像
struct OppModel {
    double n_free = 10.0;
    double c_guard = 1.6;
    double c_atk = 3.5;
    double c_throw = 1.1;
    double c_jump = 1.8;
    double c_dash = 1.0;
    double c_skill = 1.5;
    double c_retreat = 1.2;
    double n_burstable = 4.0;
    double c_burst = 2.0;

    void observe(const Player& prev, const Player& curr, const Player& ref_target, const Config& cf) {
        if (prev.st == S_KO || curr.st == S_KO) return;
        const double decay = 0.992;
        if ((prev.st == S_HIT || prev.st == S_AIRHIT || prev.st == S_PULLED) && !prev.kd && prev.en >= cf.en_bar && prev.combo >= 1) {
            n_burstable = n_burstable * 0.97 + 1.0;
            c_burst = c_burst * 0.97 + (curr.st == S_BURST ? 1.0 : 0.0);
            return;
        }
        if (prev.st != S_IDLE && prev.st != S_GUARD) return;
        i64 dx = iabs(prev.x - ref_target.x), dy = iabs(prev.y - ref_target.y);
        if (dx > 5200 || dy > 2600) return;

        n_free = n_free * decay + 1.0;
        c_guard *= decay; c_atk *= decay; c_throw *= decay;
        c_jump *= decay; c_dash *= decay; c_skill *= decay; c_retreat *= decay;

        Action a = infer_action(prev, curr, cf);
        if (a.act == A_GUARD) c_guard += 1.0;
        else if (a.act == A_LIGHT || a.act == A_HEAVY) c_atk += 1.0;
        else if (a.act == A_THROW) c_throw += 1.0;
        else if (a.act == A_DASH) c_dash += 1.0;
        else if (a.act == A_SKILL || a.act == A_SUPER) c_skill += 1.0;
        else if (a.my > 0) c_jump += 1.0;
        else if (a.mx != 0 && a.mx * (ref_target.x - prev.x) < 0) c_retreat += 1.0;
    }

    static double clamp_d(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
    double p_guard() const { return clamp_d(c_guard / n_free, 0.06, 0.55); }
    double p_atk() const { return clamp_d(c_atk / n_free, 0.14, 0.65); }
    double p_throw() const { return clamp_d(c_throw / n_free, 0.05, 0.38); }
    double p_skill() const { return clamp_d(c_skill / n_free, 0.06, 0.36); }
    double p_evade() const { return clamp_d((c_jump + c_dash + c_retreat) / n_free, 0.08, 0.45); }
    double p_burst() const { return clamp_d(c_burst / n_burstable, 0.10, 0.92); }
};

// ------------------------------------------------------------------ 敌人模拟策略
enum EnemyPolicy {
    EP_AGGRO = 0,
    EP_REACT,
    EP_THROW,
    EP_SKILL,
    EP_EVADE,
    EP_HEAVY_AA,
    EP_NEUTRAL,
    EP_BURST,
    EP_COUNT
};

inline int sim_target(const Game& g, int i, int prefer = -1) {
    if (prefer >= 0 && prefer < g.n && g.alive(prefer) && team(g.cf, i) != team(g.cf, prefer)) return prefer;
    return g.nearest(i);
}

inline bool is_safe_punishable(const Game& g, const Player& Q, i64 min_frames = 5) {
    const Config& cf = g.cf;
    if (Q.st == S_BREAK || Q.st == S_LAND) return frames_left(Q) >= min_frames;
    if (Q.st == S_THROW && Q.f > cf.mv[M_THROW].s) return frames_left(Q) >= min_frames;
    if ((Q.st == S_SKILL || Q.st == S_SUPER) && Q.sub == 2) return frames_left(Q) >= min_frames;
    if (is_attack(Q.st)) {
        int mk = attack_move(Q.st);
        if (mk < 0 || Q.f <= cf.mv[mk].s + cf.mv[mk].a) return false;
        if (Q.hit == 0) return frames_left(Q) >= min_frames;
        if (Q.st == S_L1 || Q.st == S_L2 || Q.st == S_AIRL) return false;
        if (Q.en >= cf.en_bar && (Q.scd == 0 || Q.en >= 3 * cf.en_bar)) return false;
        return frames_left(Q) >= min_frames;
    }
    return false;
}

inline Action enemy_policy_action(const Game& g, int i, EnemyPolicy pol, int prefer_tgt = -1, bool for_future = false) {
    Action a;
    const Player& P = g.p[i];
    if (!g.alive(i)) return a;
    const Config& cf = g.cf;
    const int ti = sim_target(g, i, prefer_tgt);
    if (ti < 0) return a;
    const Player& Q = g.p[ti];
    const i64 dx = Q.x - P.x;
    const i64 adx = iabs(dx);
    const i64 dy = Q.y - P.y;
    const i64 dir = dx >= 0 ? 1 : -1;
    const bool gr = g.ground(P);
    a.face = dir;

    if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd && P.en >= cf.en_bar && P.combo >= 1) {
        if (pol == EP_BURST) { a.act = A_BURST; return a; }
        if (for_future && (P.st == S_PULLED || P.hp <= 220 || (P.combo >= 2 && adx <= 1800))) {
            a.act = A_BURST;
            return a;
        }
        return a;
    }

    if (g.can_cancel(P)) {
        if (P.hit == 1) {
            if (P.st == S_L1) { a.act = A_LIGHT; return a; }
            if (P.st == S_L2) {
                if (P.en >= 3 * cf.en_bar && (gr || g.skill_air_ok((int)P.skill, true)) && P.skill != K_COUNTER) {
                    a.act = A_SUPER;
                    return a;
                }
                a.act = A_LIGHT;
                return a;
            }
            if (P.st == S_AIRL) {
                a.act = A_HEAVY;
                if (Q.y <= P.y + 400) a.my = -1;
                return a;
            }
            if ((P.st == S_L3 || P.st == S_HEAVY) && P.en >= 3 * cf.en_bar &&
                (P.skill == K_CHAIN || P.skill == K_RUSH || P.skill == K_BLINK)) {
                a.act = A_SUPER;
                return a;
            }
        } else if (P.hit == 2 && (pol == EP_AGGRO || pol == EP_BURST)) {
            if (P.st == S_L1) { a.act = A_LIGHT; return a; }
        }
        return a;
    }

    if (P.st == S_UPPER && P.hit == 1 && P.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a) {
        a.my = 1; a.mx = dir; return a;
    }

    if (!can_act(P)) return a;

    if (pol == EP_NEUTRAL) {
        a.mx = (P.st == S_IDLE) ? P.aux : 0;
        if (P.st == S_GUARD) a.act = A_GUARD;
        return a;
    }

    if (pol == EP_REACT) {
        if (gr && is_safe_punishable(g, Q, 5) && adx <= 1350 && iabs(dy) <= 1100 && !g.invul(Q)) {
            a.act = A_LIGHT;
            return a;
        }
        if (gr && P.dcd == 0 && (Q.st == S_SUPER || (Q.st == S_SKILL && Q.skill == K_CHAIN)) && adx <= 7000) {
            a.act = A_DASH;
            a.mx = -dir;
            return a;
        }
        if (gr && (adx <= 3200 || g.no > 0)) {
            a.act = A_GUARD;
            return a;
        }
        a.mx = (adx > 2200) ? dir : 0;
        return a;
    }

    if (pol == EP_SKILL) {
        if (P.en >= 3 * cf.en_bar && (gr || g.skill_air_ok((int)P.skill, true))) {
            bool good = false;
            if (P.skill == K_BLINK) good = adx <= cf.mv[M_XBLINK].rng;
            else if (P.skill == K_WAVE) good = iabs(dy) <= 1300;
            else if (P.skill == K_RUSH) good = adx <= 8000 && iabs(dy) <= 1200;
            else if (P.skill == K_CHAIN) good = adx >= 950 && adx <= 12500 && dy >= -1200 && dy <= 1600;
            else if (P.skill == K_MINE) good = adx <= 8000 && iabs(dy) <= 1500;
            else if (P.skill == K_COUNTER) good = adx <= 2500 && iabs(dy) <= 1500;
            if (good && !g.invul(Q)) { a.act = A_SUPER; return a; }
        }
        if (P.en >= cf.en_bar && P.scd == 0 && (gr || g.skill_air_ok((int)P.skill, false))) {
            bool good = false;
            if (P.skill == K_BLINK) good = adx + iabs(dy) <= cf.mv[M_BLINK].x1 && adx >= 1100;
            else if (P.skill == K_WAVE) good = iabs(dy) <= 900 && adx >= 1500;
            else if (P.skill == K_RUSH) good = adx <= 6500 && iabs(dy) <= 1000;
            else if (P.skill == K_CHAIN) good = adx >= 850 && adx <= 9800 && dy >= -1200 && dy <= 1600;
            else if (P.skill == K_MINE) good = adx <= 3500;
            else if (P.skill == K_COUNTER) good = adx <= 2000 && iabs(dy) <= 1400;
            if (good) { a.act = A_SKILL; return a; }
        }
        pol = EP_AGGRO;
    }

    if (pol == EP_EVADE) {
        if (gr && P.dcd == 0 && adx <= 2200) { a.act = A_DASH; a.mx = -dir; return a; }
        if (gr && adx <= 2000 && (P.x - g.xmin() < 1500 || g.xmax() - P.x < 1500)) {
            a.my = 1; a.mx = (P.x * 2 < g.M().w) ? 1 : -1; return a;
        }
        a.mx = -dir;
        return a;
    }

    if (pol == EP_THROW) {
        if (gr && g.ground(Q) && adx <= cf.mv[M_THROW].x1 && iabs(dy) <= 300 && Q.tprot == 0 && !g.invul(Q)) {
            a.act = A_THROW; a.mx = dir; return a;
        }
        if (gr && P.dcd == 0 && adx > 1300 && adx <= 3600 && iabs(dy) <= 400) {
            a.act = A_DASH; a.mx = dir; return a;
        }
        a.mx = dir;
        if (dy > 1300 && gr) a.my = 1;
        else if (dy < -1300 && P.plat >= 0) a.my = -1;
        return a;
    }

    if (pol == EP_HEAVY_AA) {
        if (gr && adx <= 1450 && dy >= 300 && dy <= 2700 && !g.invul(Q)) {
            a.act = A_HEAVY; a.my = 1; return a;
        }
        if (!gr && adx <= 1250 && dy <= 300 && dy >= -2400 && !g.invul(Q)) {
            a.act = A_HEAVY; a.my = -1; return a;
        }
        if (gr && adx <= 1650 && iabs(dy) <= 1200 && !g.invul(Q)) {
            a.act = A_HEAVY; return a;
        }
        a.mx = dir;
        return a;
    }

    if (pol == EP_BURST) {
        if (gr && P.dcd == 0 && adx > 1400 && adx <= 4200 && iabs(dy) <= 600) {
            a.act = A_DASH; a.mx = dir; return a;
        }
    }

    if (gr) {
        if (adx <= 1280 && iabs(dy) <= 1200 && !g.invul(Q)) { a.act = A_LIGHT; return a; }
        if (dy > 1300 && adx <= 3000) { a.my = 1; a.mx = dir; return a; }
        if (dy < -1300 && P.plat >= 0) { a.my = -1; a.mx = dir; return a; }
        a.mx = dir;
    } else {
        if (adx <= 1180 && dy >= -1400 && dy <= 1100 && !g.invul(Q)) { a.act = A_LIGHT; return a; }
        a.mx = dir;
        if (!P.jumps && P.jt >= cf.jump2_gap && dy > 500 && P.vy < 120) a.my = 1;
    }
    return a;
}

// ------------------------------------------------------------------ 战术宏计划
enum PlanType {
    PL_RAW = 0,
    PL_WAIT_DASH,
    PL_COMBO_UPPER,
    PL_COMBO_HEAVY,
    PL_COMBO_L3,
    PL_COMBO_SKILL,
    PL_WAIT_THROW,
    PL_HOLD_GUARD,
    PL_MEATY_L1,
};

struct CandidatePlan {
    Action first;
    PlanType type = PL_RAW;
    int param = 0;
    i64 extra_dir = 0;
};

inline bool ally_in_front_line(const Game& g, int me_seat, i64 face, i64 max_dist, i64 y_lo, i64 y_hi) {
    if (g.cf.mode != 2) return false;
    const Player& me = g.p[me_seat];
    for (int j = 0; j < g.n; ++j) {
        if (j == me_seat || !g.alive(j) || team(g.cf, j) != team(g.cf, me_seat)) continue;
        const Player& al = g.p[j];
        i64 dx = (al.x - me.x) * face;
        if (dx >= -200 && dx <= max_dist && al.y + g.cf.body_h >= me.y + y_lo && al.y <= me.y + y_hi) return true;
    }
    return false;
}

inline bool ally_blocks_target(const Game& g, int me_seat, int tgt, i64 face, i64 y_lo, i64 y_hi) {
    if (g.cf.mode != 2 || tgt < 0) return false;
    const Player& me = g.p[me_seat];
    const i64 tgt_dx = (g.p[tgt].x - me.x) * face;
    if (tgt_dx <= 0) return false;
    for (int j = 0; j < g.n; ++j) {
        if (j == me_seat || !g.alive(j) || team(g.cf, j) != team(g.cf, me_seat)) continue;
        const Player& al = g.p[j];
        i64 adx = (al.x - me.x) * face;
        if (adx >= -200 && adx <= tgt_dx + 400 && al.y + g.cf.body_h >= me.y + y_lo && al.y <= me.y + y_hi) return true;
    }
    return false;
}

inline Action plan_followup(const Game& g, int me_seat, const CandidatePlan& pl, int step_k, int focus_tgt, const NavGraph& nav) {
    const Player& me = g.p[me_seat];
    const Config& cf = g.cf;
    Action a;
    if (!g.alive(me_seat)) return a;

    int ti = sim_target(g, me_seat, focus_tgt);
    if (ti < 0) return a;
    const Player& Q = g.p[ti];
    i64 dx = Q.x - me.x;
    i64 adx = iabs(dx);
    i64 dy = Q.y - me.y;
    i64 dir = dx >= 0 ? 1 : -1;
    bool gr = g.ground(me);
    a.face = dir;

    // 1. 高手防连招替身：近距离挨打或被锁链拉果断交，远距离挨孤立气功波绝不乱交！
    if ((me.st == S_HIT || me.st == S_AIRHIT || me.st == S_PULLED) && !me.kd && me.en >= cf.en_bar && me.combo >= 1) {
        bool close_danger = (adx <= 2100 && iabs(dy) <= 1800);
        bool urgent = (me.st == S_PULLED) || (me.hp <= 240) ||
                      (Q.en >= 2800 && adx <= 3500 && me.combo >= 1);
        bool worth = close_danger && (me.combo >= 1 && me.combo < cf.combo_max - 1 && me.en < 2600);
        if (urgent || worth) { a.act = A_BURST; return a; }
        return a;
    }

    // 2. 实时命中 / 被挡取消
    if (g.can_cancel(me)) {
        if (me.hit == 1) {
            bool can_sup = me.en >= 3 * cf.en_bar && (gr || g.skill_air_ok((int)me.skill, true)) && me.skill != K_COUNTER;
            if (can_sup && !g.invul(Q) && !ally_blocks_target(g, me_seat, ti, me.face, -1200, 1900)) {
                bool sup_ok = false;
                if (me.skill == K_CHAIN) sup_ok = (me.st == S_HEAVY || me.st == S_L3 || me.st == S_SLAM || me.st == S_AIRH ||
                                                   (me.st == S_L2 && adx >= 960));
                else if (me.skill == K_BLINK) sup_ok = (me.st == S_L2 || me.st == S_L3 || me.st == S_AIRH) && adx <= cf.mv[M_XBLINK].rng;
                else if (me.skill == K_RUSH) sup_ok = (me.st == S_L2 || me.st == S_L3) && gr;
                else if (me.skill == K_WAVE) sup_ok = (me.st == S_L2 || me.st == S_L3) && gr && iabs(dy) <= 1000;
                else if (me.skill == K_MINE) sup_ok = (me.st == S_L2) && gr;
                if (sup_ok) { a.act = A_SUPER; return a; }
            }

            // SLAM / HEAVY / L3 / AIRH 命中后取消接锁链（286~303 伤 + 取消 SLAM 12f 落地硬直！）
            if (me.skill == K_CHAIN && me.en >= cf.en_bar && me.scd == 0 && me.en < 2500 &&
                (me.st == S_SLAM || me.st == S_HEAVY || me.st == S_L3 || me.st == S_AIRH) &&
                !ally_blocks_target(g, me_seat, ti, me.face, -1200, 1800)) {
                a.act = A_SKILL;
                return a;
            }

            if (me.st == S_L1) {
                // 只有对手没能量替身时才走 L1 -> HEAVY -> CHAIN/XCHAIN（避免对手替身后重击 31 帧大硬直挨反打！）
                if (gr && pl.type == PL_COMBO_HEAVY && Q.en < cf.en_bar &&
                    !ally_in_front_line(g, me_seat, me.face, 1650, 0, 1800)) {
                    a.act = A_HEAVY;
                    return a;
                }
                a.act = A_LIGHT;
                return a;
            }
            if (me.st == S_L2) {
                if (pl.type == PL_COMBO_SKILL && me.en >= cf.en_bar && me.scd == 0 && (gr || g.skill_air_ok((int)me.skill, false))) {
                    if ((me.skill == K_RUSH || me.skill == K_WAVE) && !ally_blocks_target(g, me_seat, ti, me.face, 0, 1700)) {
                        a.act = A_SKILL; return a;
                    }
                    if (me.skill == K_CHAIN && adx >= 870 && !ally_blocks_target(g, me_seat, ti, me.face, -1200, 1700)) {
                        a.act = A_SKILL; return a;
                    }
                }
                if (pl.type == PL_COMBO_L3 || (me.en >= 3 * cf.en_bar && (me.skill == K_CHAIN || me.skill == K_RUSH))) {
                    a.act = A_LIGHT;
                    return a;
                }
                if (gr && adx <= 1320 && !ally_in_front_line(g, me_seat, me.face, 1400, 0, 2700)) {
                    a.act = A_HEAVY; a.my = 1; return a;
                }
                a.act = A_LIGHT;
                return a;
            }
            if (me.st == S_AIRL) {
                if (Q.y <= me.y + 600) { a.act = A_HEAVY; a.my = -1; }
                else { a.act = A_HEAVY; }
                return a;
            }
        } else if (me.hit == 2) {
            if (me.st == S_L1) {
                if (pl.type == PL_COMBO_UPPER && gr && adx <= 1250) { a.act = A_HEAVY; a.my = 1; return a; }
                a.act = A_LIGHT;
                return a;
            }
            if (me.st == S_L2 && me.en >= cf.en_bar && me.scd == 0) {
                if (me.skill == K_WAVE && !ally_blocks_target(g, me_seat, ti, me.face, 0, 1600)) { a.act = A_SKILL; return a; }
                if (me.skill == K_BLINK) { a.act = A_SKILL; return a; }
                if (me.skill == K_CHAIN && adx >= 870 && !ally_blocks_target(g, me_seat, ti, me.face, -500, 1600)) { a.act = A_SKILL; return a; }
            }
        }
        return a;
    }

    // 3. 挑飞打中瞬发跳取消
    if (me.st == S_UPPER && me.hit == 1 && me.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a) {
        a.my = 1; a.mx = dir; return a;
    }

    if (!can_act(me)) return a;

    // 4. 宏计划触发
    if (pl.type == PL_WAIT_DASH) {
        if (step_k == pl.param && gr && me.dcd == 0) {
            a.act = A_DASH; a.mx = pl.extra_dir ? pl.extra_dir : -dir; return a;
        }
        if (step_k < pl.param && gr) { a.act = A_GUARD; return a; }
    } else if (pl.type == PL_WAIT_THROW) {
        if (step_k >= pl.param && gr && g.ground(Q) && adx <= cf.mv[M_THROW].x1 && iabs(dy) <= 300 && Q.tprot == 0 && !g.invul(Q)) {
            a.act = A_THROW; a.mx = pl.extra_dir ? pl.extra_dir : dir; return a;
        }
        if (step_k < pl.param && gr) {
            a.mx = (adx > 950) ? dir : 0;
            if (adx <= 1200) a.act = A_GUARD;
            return a;
        }
    } else if (pl.type == PL_MEATY_L1) {
        if (step_k == pl.param && gr && adx <= 1350 && iabs(dy) <= 1000) { a.act = A_LIGHT; return a; }
        if (step_k < pl.param && gr) { a.mx = (adx > 1050) ? dir : 0; return a; }
    } else if (pl.type == PL_HOLD_GUARD && step_k < pl.param && gr) {
        if (is_safe_punishable(g, Q, 5) && adx <= 1320 && iabs(dy) <= 1050 && !g.invul(Q) &&
            !ally_in_front_line(g, me_seat, dir, 1400, 0, 1800)) {
            a.act = A_LIGHT;
            return a;
        }
        a.act = A_GUARD;
        return a;
    }

    // 5. 空中追打浮空对手
    if (!gr) {
        if (!g.invul(Q) && adx <= 1180 && dy >= -1400 && dy <= 1000 && !ally_in_front_line(g, me_seat, dir, 1300, -700, 1600)) {
            if (Q.st == S_AIRHIT && Q.kd == 1 && Q.en >= cf.en_bar && dy <= 550) {
                a.act = A_HEAVY; a.my = -1; return a;
            }
            a.act = A_LIGHT;
            return a;
        }
        if (Q.st == S_AIRHIT && !me.jumps && me.jt >= cf.jump2_gap && dy > 400 && me.vy < 140) {
            a.my = 1; a.mx = dir; return a;
        }
        a.mx = (adx > 250) ? dir : 0;
        return a;
    }

    // 6. 锁链拉人 / 破防 / 真实硬直确反
    if (gr && !g.invul(Q) && !ally_in_front_line(g, me_seat, dir, 1500, 0, 1800)) {
        if ((Q.st == S_PULLED && Q.sub == 1 && frames_left(Q) >= 8) || (Q.st == S_BREAK && frames_left(Q) >= 10)) {
            if (adx <= 1320 && iabs(dy) <= 1000) {
                if (Q.st == S_PULLED && Q.en >= cf.en_bar) {
                    a.act = A_HEAVY; a.my = 1;
                    return a;
                }
                a.act = A_LIGHT;
                return a;
            }
        }
        if (adx <= 1300 && iabs(dy) <= 1050 && (Q.st == S_HIT || is_safe_punishable(g, Q, 5))) {
            a.act = A_LIGHT;
            return a;
        }
    }

    // 7. 对空挑飞 / 防御近身威胁 / 导航
    if (gr && Q.plat == -2 && Q.y > me.y + 300 && adx <= 1250 && dy <= 2400 && !g.invul(Q) &&
        !ally_in_front_line(g, me_seat, dir, 1300, 0, 2600)) {
        a.act = A_HEAVY; a.my = 1; return a;
    }
    bool enemy_active_close = (adx <= 1700 && iabs(dy) <= 1300 && (is_attack(Q.st) || Q.st == S_SKILL || Q.st == S_SUPER));
    if (enemy_active_close && gr) { a.act = A_GUARD; return a; }
    if (adx > 1300 || iabs(dy) > 1000) {
        return nav.steer(me, Q.x, Q.y, nav.node_of(Q), g.wall_lo(), g.wall_hi(), cf);
    }
    a.mx = (adx > 850) ? dir : 0;
    return a;
}

// ------------------------------------------------------------------ 局面评估
struct EvalCtx {
    int me_seat = 0;
    int focus_tgt = -1;
    i64 init_hp[MAXP] = {};
    i64 init_my_hp = 1000;
    i64 init_my_en = 0;
    bool is_boss = false;
    bool vs_boss = false;
    int boss_seat = -1;
};

inline i64 pending_lock_dmg(const Game& g, int victim) {
    const Player& V = g.p[victim];
    if (V.st != S_LOCKED) return 0;
    int att = (int)V.lk;
    if (att < 0 || att >= g.n) return 0;
    const Player& A = g.p[att];
    if (A.st != S_SUPER || A.sub != 3) return 0;
    const MoveData& m = g.mv(M_XBLINK + (int)A.skill);
    i64 rem = imax((i64)0, m.n - A.aux);
    i64 total = 0;
    i64 c = V.combo;
    for (i64 k = 0; k < rem; ++k) {
        ++c;
        i64 sc = imax(g.cf.super_min, 100 - g.cf.scale_step * (c - 1));
        if (sc > 100) sc = 100;
        total += rdiv(m.dmg * sc, 100);
    }
    return imin(V.hp, total);
}

inline double evaluate_state(const Game& g, const EvalCtx& ctx, const NavGraph& nav) {
    const Config& cf = g.cf;
    const int me_i = ctx.me_seat;
    const Player& me = g.p[me_i];
    const int mode = (int)cf.mode;
    const bool late_game = g.t >= cf.steps - 390;

    double score = 0.0;

    // 1. 终局胜负
    if (g.over) {
        if (mode == 2) {
            if (g.winner_team == team(cf, me_i)) score += 15000.0;
            else if (g.winner_team >= 0) score -= 15000.0;
        } else if (mode == 0) {
            if (g.winner == me_i) score += 15000.0;
            else if (g.winner >= 0) score -= 15000.0;
        } else {
            if (g.winner == me_i) score += 15000.0;
            else if (!g.alive(me_i)) score -= 9000.0;
        }
    }
    if (!g.alive(me_i)) score -= 7500.0;

    // 2. 血量变化
    const i64 my_pend = pending_lock_dmg(g, me_i);
    const i64 my_eff_hp = imax((i64)0, me.hp - my_pend);
    const i64 my_hp_delta = my_eff_hp - ctx.init_my_hp;
    double my_hp_w = 2.05;
    if (mode == 1) my_hp_w = 2.60;
    else if (ctx.is_boss) my_hp_w = 2.0 * (double)cf.hp / (double)imax((i64)1, max_hp(cf, me_i)) * 1.15;
    else if (late_game) my_hp_w = 2.95;

    score += my_hp_delta * my_hp_w;
    if (my_eff_hp == 0 && me.hp > 0) score -= 5000.0;

    int alive_enemies = 0;
    int healthy_close = 0;
    i64 sum_ally_hp = 0, sum_enemy_hp = 0;
    int left_enemies = 0, right_enemies = 0;

    for (int j = 0; j < g.n; ++j) {
        if (j == me_i) continue;
        const Player& P = g.p[j];
        const i64 pend = pending_lock_dmg(g, j);
        const i64 eff_hp = imax((i64)0, P.hp - pend);
        const i64 dhp = eff_hp - ctx.init_hp[j];
        const bool is_ally = (mode == 2 && team(cf, j) == team(cf, me_i));

        if (is_ally) {
            if (eff_hp > 0 && g.alive(j)) sum_ally_hp += eff_hp;
            if (dhp < 0) {
                bool by_me = (g.lasthit[j] == me_i || (P.st == S_LOCKED && P.lk == me_i) || (P.st == S_PULLED && P.lk == me_i));
                double pen = by_me ? 4.2 : 1.8;
                score += dhp * pen;
                if (by_me && eff_hp <= 0) score -= 3000.0;
                else if (by_me && (hurt_state(P.st) || P.st == S_DOWN)) score -= 260.0;
            }
            if (!g.alive(j) && ctx.init_hp[j] > 0) score -= 950.0;
        } else {
            if (g.alive(j) && eff_hp > 0) {
                ++alive_enemies;
                sum_enemy_hp += eff_hp;
                i64 rdx = P.x - me.x;
                i64 rdy = iabs(P.y - me.y);
                if (iabs(rdx) <= 5000 && rdy <= 2600) {
                    if (rdx < -300) ++left_enemies;
                    else if (rdx > 300) ++right_enemies;
                }
                if (eff_hp > 480 && iabs(rdx) <= 2800 && rdy <= 1800) ++healthy_close;
            }
            if (dhp < 0) {
                double ew = 2.20;
                if (mode == 1) {
                    ew = (ctx.init_hp[j] <= 360) ? 3.45 : 1.70;
                    if (g.lasthit[j] == me_i || (P.st == S_LOCKED && P.lk == me_i)) ew *= 1.25;
                } else if (ctx.is_boss) {
                    ew = (ctx.init_hp[j] <= 380) ? 3.55 : 2.35;
                } else if (ctx.vs_boss) {
                    ew = 2.0 * (double)cf.hp / (double)imax((i64)1, max_hp(cf, j)) * 1.48;
                }
                score -= dhp * ew;
            }
            bool killed_now = (!g.alive(j) || eff_hp <= 0) && ctx.init_hp[j] > 0;
            if (killed_now) {
                bool by_me = (g.killer[j] == me_i || g.lasthit[j] == me_i || (P.st == S_LOCKED && P.lk == me_i));
                if (mode == 1) score += by_me ? 3200.0 : 400.0;
                else if (mode == 2) score += ctx.is_boss ? 2100.0 : 1600.0;
                else score += 4800.0;
            }
        }
    }

    // 3. 能量与防御值
    score += energy_value(me.en, cf) - energy_value(ctx.init_my_en, cf);
    if (me.st == S_SUPER && me.sub == 3) score += (alive_enemies >= 2 ? 120.0 : 50.0);
    if (me.gd < 350) score -= (350 - me.gd) * 0.45;
    score += me.gd * 0.035;

    // 4. 状态优势
    if (me.st == S_HIT || me.st == S_AIRHIT) score -= 115.0 + imin(frames_left(me), (i64)28) * 4.0;
    else if (me.st == S_PULLED) score -= 240.0;
    else if (me.st == S_THROWN) score -= 160.0;
    else if (me.st == S_BREAK) score -= 380.0;
    else if (me.st == S_DOWN) score -= 75.0;
    else if (me.st == S_GSTUN) score -= 12.0 + frames_left(me) * 1.8;

    int ti = sim_target(g, me_i, ctx.focus_tgt);
    if (ti >= 0) {
        const Player& Q = g.p[ti];
        const i64 adx = iabs(Q.x - me.x);
        const i64 ady = iabs(Q.y - me.y);

        if (Q.st == S_PULLED) score += (Q.en >= cf.en_bar ? 215.0 : 350.0);
        else if (Q.st == S_BREAK) score += 360.0;
        else if (Q.st == S_AIRHIT) score += 110.0 + imin(frames_left(Q), (i64)30) * 3.2;
        else if (Q.st == S_HIT) score += 90.0 + frames_left(Q) * 3.8;
        else if (Q.st == S_THROWN) score += 135.0;
        else if (Q.st == S_DOWN) score += 60.0;
        else if (Q.st == S_GSTUN) score += 16.0;

        if (Q.gd < 350) score += (350 - Q.gd) * 0.32;
        score -= Q.en * 0.045;

        const bool enemy_can_punish = (adx <= 2500 && ady <= 1500 &&
                                       (can_act(Q) || Q.st == S_GSTUN || Q.st == S_DASH || is_attack(Q.st)));
        if (enemy_can_punish) {
            i64 my_rec = 0;
            if (me.st == S_THROW && me.f > cf.mv[M_THROW].s) my_rec = frames_left(me);
            else if (me.st == S_LAND) my_rec = frames_left(me);
            else if (is_attack(me.st) && me.hit == 0 && me.f > cf.mv[attack_move(me.st)].s) my_rec = frames_left(me);
            else if (is_attack(me.st) && me.hit == 2) my_rec = imax((i64)0, frames_left(me) - frames_left(Q));
            else if (me.st == S_SKILL && me.sub == 2) my_rec = frames_left(me);
            else if (me.st == S_SUPER && me.sub == 2) my_rec = frames_left(me);
            if (my_rec >= 3) score -= my_rec * 19.0;

            i64 op_rec = 0;
            if (Q.st == S_THROW && Q.f > cf.mv[M_THROW].s) op_rec = frames_left(Q);
            else if (Q.st == S_LAND) op_rec = frames_left(Q);
            else if (Q.st == S_SKILL && Q.sub == 2) op_rec = frames_left(Q);
            else if (Q.st == S_SUPER && Q.sub == 2) op_rec = frames_left(Q);
            if (op_rec >= 4) score += op_rec * 9.5;
        }

        bool want_stall = false;
        if (late_game) {
            if (mode == 0 && me.hp > Q.hp + 110) want_stall = true;
            else if (mode == 2 && (me.hp + sum_ally_hp) > sum_enemy_hp + 200) want_stall = true;
        }
        i64 ndist = nav.approx_dist(me, Q);
        if (want_stall) {
            score += imin(ndist, (i64)6500) * 0.010;
        } else {
            i64 ideal = (me.skill == K_CHAIN && me.en >= cf.en_bar && me.scd == 0) ? 1650 :
                        (me.skill == K_WAVE && me.en >= cf.en_bar && me.scd == 0) ? 2100 : 880;
            if (mode == 1 && alive_enemies >= 2 && Q.hp > 500) ideal = 2500;
            i64 excess = imax((i64)0, ndist - ideal);
            score -= excess * 0.012;
            score -= imin(ady, (i64)4000) * 0.005;
        }
        if ((Q.x - me.x) * me.face > 0) score += 6.0;
    }

    // 5. 多人防夹击 + 混战防扎堆 + Boss 诱发友伤
    if (left_enemies > 0 && right_enemies > 0) {
        score -= (ctx.is_boss ? 140.0 : 115.0) * (left_enemies + right_enemies - 1);
    } else if (ctx.is_boss && (left_enemies + right_enemies >= 2)) {
        score += 46.0;
    }
    if (mode == 1 && alive_enemies >= 2 && healthy_close >= 2) {
        score -= 36.0 * (healthy_close - 1);
    }

    // 6. 墙角意识
    i64 dwall = imin(me.x - g.xmin(), g.xmax() - me.x);
    if (dwall < 1200 && (left_enemies + right_enemies > 0)) {
        score -= (1200 - dwall) * 0.025;
    }

    // 7. 避开敌方地雷 / 波
    for (int k = 0; k < g.no; ++k) {
        const Obj& w = g.o[k];
        if (w.owner == me_i) continue;
        if (w.kind == O_MINE) {
            i64 mdx = iabs(me.x - w.x), mdy = me.y - w.y;
            if (mdx <= 900 && mdy >= -150 && mdy <= 650) score -= (w.arg ? 95.0 : 35.0);
        } else if (w.kind == O_WAVE) {
            i64 dxw = me.x - w.x;
            if (dxw * w.vx > 0 && iabs(dxw) < 3200 && iabs(me.y + 900 - w.y) < 1100) score -= 26.0;
        }
    }

    // 8. 组队站位防重叠误伤 + 围攻 Boss 异侧夹击
    if (mode == 2 && ti >= 0) {
        const Player& Q = g.p[ti];
        for (int j = 0; j < g.n; ++j) {
            if (j == me_i || !g.alive(j) || team(cf, j) != team(cf, me_i)) continue;
            const Player& al = g.p[j];
            if (iabs(me.x - al.x) < 1150 && iabs(me.y - al.y) < 900) score -= 24.0;
            if (ctx.vs_boss && iabs(Q.x - al.x) < 2600 && iabs(Q.x - me.x) < 2600 && iabs(me.y - al.y) < 1200) {
                if (isign(me.x - Q.x) == isign(al.x - Q.x)) score -= 22.0;
                else score += 20.0;
            }
        }
    }

    return score;
}

// ------------------------------------------------------------------ 信念状态
struct BeliefState {
    Game g;
    double weight = 1.0;
    int tag = 0;
};

// ------------------------------------------------------------------ 主 Bot
struct Bot {
    static constexpr int HIST_SZ = 32;

    GameInfo gi;
    NavGraph nav;
    Obs obs_hist[HIST_SZ];
    bool obs_valid[HIST_SZ] = {};
    Action my_act_hist[HIST_SZ];
    OppModel opp_mod[MAXP];
    int lasthit_est[MAXP] = {-1, -1, -1, -1, -1, -1};
    i64 prev_hp_seen[MAXP] = {};
    bool have_prev_obs = false;

    int chosen_skill = K_CHAIN;
    int my_kills = 0;
    std::string last_ko_victim;

    int choose_skill(const GameInfo& ginfo) {
        (void)ginfo;
        chosen_skill = K_CHAIN;
        return chosen_skill;
    }

    void init(const GameInfo& ginfo) {
        gi = ginfo;
        nav.build(gi);
        for (int i = 0; i < MAXP; ++i) {
            lasthit_est[i] = -1;
            prev_hp_seen[i] = (i < gi.n) ? gi.initial_hp(i) : 0;
        }
        have_prev_obs = false;
        for (int i = 0; i < HIST_SZ; ++i) obs_valid[i] = false;
    }

    int pick_focus_target(const Obs& o) const {
        const Player& me = o.me();
        const int mode = (int)gi.cf.mode;
        if (mode == 0) return 1 - o.seat;
        if (gi.boss() >= 0 && gi.boss() != o.seat) return gi.boss();

        int ally_call_tgt = -1;
        if (mode == 2) {
            for (int j = 0; j < o.n; ++j) {
                if (j != o.seat && o.ally(j) && o.alive(j)) {
                    const Message& m = o.inbox[j];
                    if ((m.intent == 1 || m.intent == 3) && m.target >= 0 && m.target < o.n &&
                        !o.ally(m.target) && o.alive(m.target)) {
                        ally_call_tgt = m.target;
                    }
                }
            }
        }

        int best = -1;
        double best_val = -1e18;
        for (int j = 0; j < o.n; ++j) {
            if (o.ally(j) || !o.alive(j)) continue;
            const Player& E = o.p[j];
            i64 nd = nav.approx_dist(me, E);
            double v = -0.001 * (double)nd;
            if (mode == 1) {
                if (E.hp <= 320) v += 6.2;
                else if (E.hp <= 500) v += 2.8;
                v -= 0.0022 * (double)E.hp;
                if (E.st == S_BREAK || E.st == S_HIT || E.st == S_AIRHIT) v += 1.8;
            } else if (gi.boss() == o.seat) {
                if (E.hp <= 360) v += 6.8;
                else if (E.hp <= 580) v += 3.0;
                v -= 0.0032 * (double)E.hp;
            } else if (mode == 2) {
                if (E.hp <= 340) v += 5.0;
                v -= 0.0022 * (double)E.hp;
                if (j == ally_call_tgt && nd < 9000) v += 1.9;
            }
            if (v > best_val) { best_val = v; best = j; }
        }
        return best;
    }

    void update_history_and_models(const Obs& o) {
        const i64 d = gi.cf.delay;
        const int idx = (int)(o.t % HIST_SZ);
        if (have_prev_obs && o.t > d) {
            const Obs& prev = obs_hist[(int)((o.t - 1) % HIST_SZ)];
            const i64 tt_prev = o.t - 1 - d;
            const Obs& self_at_tt = obs_valid[(int)(tt_prev % HIST_SZ)] ? obs_hist[(int)(tt_prev % HIST_SZ)] : prev;
            for (int j = 0; j < o.n; ++j) {
                if (o.ally(j)) continue;
                opp_mod[j].observe(prev.p[j], o.p[j], self_at_tt.p[o.seat], gi.cf);
            }
        }
        if (have_prev_obs) {
            for (int j = 0; j < o.n; ++j) {
                if (o.p[j].hp < prev_hp_seen[j]) {
                    int att = -1;
                    i64 bd = (i64)1e15;
                    for (int k = 0; k < o.n; ++k) {
                        if (k == j || !o.alive(k)) continue;
                        i64 dist = iabs(o.p[k].x - o.p[j].x) + iabs(o.p[k].y - o.p[j].y);
                        if (dist < bd) { bd = dist; att = k; }
                    }
                    if (att >= 0) lasthit_est[j] = att;
                }
                if (o.p[j].hp <= 0 && prev_hp_seen[j] > 0 && !o.ally(j)) {
                    if (lasthit_est[j] == o.seat) {
                        ++my_kills;
                        last_ko_victim = gi.name[j];
                    }
                }
                prev_hp_seen[j] = o.p[j].hp;
            }
        }
        obs_hist[idx] = o;
        obs_valid[idx] = true;
        have_prev_obs = true;
    }

    std::vector<BeliefState> build_beliefs(const Obs& o, int focus_tgt, int active_n) {
        const i64 d = gi.cf.delay;
        const i64 tt = imax((i64)0, o.t - d);
        const int steps_fwd = (int)(o.t - tt);

        Game base(gi, o);
        base.t = tt;
        base.no = 0;
        const bool have_tt = obs_valid[(int)(tt % HIST_SZ)] && obs_hist[(int)(tt % HIST_SZ)].t == tt;
        const Obs& h_tt = have_tt ? obs_hist[(int)(tt % HIST_SZ)] : o;
        for (int j = 0; j < o.n; ++j) {
            if (o.ally(j)) base.p[j] = h_tt.p[j];
            else base.p[j] = o.p[j];
            base.lasthit[j] = lasthit_est[j];
        }
        for (const Obj& w : h_tt.objs)
            if (o.ally((int)w.owner)) base.add_obj(w);
        for (const Obj& w : o.objs)
            if (!o.ally((int)w.owner)) base.add_obj(w);

        Action ally_acts[16][MAXP];
        for (int s = 0; s < steps_fwd && s < 16; ++s) {
            i64 ts = tt + s;
            const Obs& cur_s = obs_hist[(int)(ts % HIST_SZ)];
            const Obs& nxt_s = obs_hist[(int)((ts + 1) % HIST_SZ)];
            for (int j = 0; j < o.n; ++j) {
                if (j == o.seat) ally_acts[s][j] = my_act_hist[(int)(ts % HIST_SZ)];
                else if (o.ally(j)) ally_acts[s][j] = infer_action(cur_s.p[j], nxt_s.p[j], gi.cf);
            }
        }

        const int main_e = (focus_tgt >= 0 && !o.ally(focus_tgt)) ? focus_tgt : o.nearest();
        if (main_e < 0 || steps_fwd == 0) {
            Game g = base;
            for (int j = 0; j < o.n; ++j) if (o.ally(j)) g.p[j] = o.p[j];
            return {{g, 1.0, 0}};
        }

        const OppModel& om = opp_mod[main_e];
        const double sup_boost = (base.p[main_e].en >= 2700) ? 2.0 : 1.0;
        std::vector<std::pair<EnemyPolicy, double>> hyps;
        if (active_n <= 2) {
            hyps.push_back({EP_AGGRO, om.p_atk() + 0.16});
            hyps.push_back({EP_REACT, om.p_guard() + 0.12});
            hyps.push_back({EP_THROW, om.p_throw() + 0.08});
            hyps.push_back({EP_SKILL, (om.p_skill() + 0.14) * sup_boost});
            hyps.push_back({EP_EVADE, om.p_evade() + 0.09});
            hyps.push_back({EP_HEAVY_AA, 0.12});
            hyps.push_back({EP_NEUTRAL, 0.07});
            hyps.push_back({EP_BURST, om.p_burst() * 0.45 + 0.06});
        } else {
            hyps.push_back({EP_AGGRO, om.p_atk() + 0.24});
            hyps.push_back({EP_SKILL, (om.p_skill() + 0.18) * sup_boost});
            hyps.push_back({EP_REACT, om.p_guard() + 0.12});
            hyps.push_back({EP_HEAVY_AA, 0.10});
            hyps.push_back({EP_BURST, om.p_burst() * 0.35 + 0.06});
        }

        std::vector<BeliefState> raw;
        raw.reserve(hyps.size());
        double max_lik = 0.0;

        for (auto& [pol, prior] : hyps) {
            Game g = base;
            double lik = 1.0;
            for (int s = 0; s < steps_fwd; ++s) {
                Action acts[MAXP];
                for (int j = 0; j < g.n; ++j) {
                    if (o.ally(j)) acts[j] = ally_acts[s][j];
                    else if (j == main_e) acts[j] = enemy_policy_action(g, j, pol, o.seat, false);
                    else acts[j] = enemy_policy_action(g, j, (pol == EP_SKILL ? EP_SKILL : EP_AGGRO), -1, false);
                }
                g.step(acts);

                const i64 ts_next = tt + s + 1;
                if (obs_valid[(int)(ts_next % HIST_SZ)] && obs_hist[(int)(ts_next % HIST_SZ)].t == ts_next) {
                    const Obs& real_obs = obs_hist[(int)(ts_next % HIST_SZ)];
                    const Player& sim_me = g.p[o.seat];
                    const Player& real_me = real_obs.p[o.seat];
                    if (sim_me.hp != real_me.hp) lik *= 0.015;
                    if (sim_me.st != real_me.st) lik *= 0.04;
                    if (sim_me.hit != real_me.hit) lik *= 0.03;
                    if (sim_me.gd != real_me.gd) lik *= 0.08;
                    if (sim_me.sub != real_me.sub) lik *= 0.02;
                    if (sim_me.len != real_me.len) lik *= 0.03;
                    if (sim_me.tg != real_me.tg) lik *= 0.05;
                    if (iabs(sim_me.en - real_me.en) > 12) lik *= 0.02;
                    i64 pos_err = iabs(sim_me.x - real_me.x) + iabs(sim_me.y - real_me.y);
                    if (pos_err > 120) lik *= 0.10;
                    else if (pos_err > 20) lik *= 0.45;
                }
            }

            g.t = o.t;
            for (int j = 0; j < g.n; ++j) {
                if (o.ally(j)) g.p[j] = o.p[j];
                g.lasthit[j] = lasthit_est[j];
            }
            Obj kept[MAXOBJ];
            int nk = 0;
            for (int k = 0; k < g.no && nk < MAXOBJ; ++k)
                if (!o.ally((int)g.o[k].owner)) kept[nk++] = g.o[k];
            for (const Obj& w : o.objs)
                if (o.ally((int)w.owner) && nk < MAXOBJ) kept[nk++] = w;
            g.no = nk;
            for (int k = 0; k < nk; ++k) g.o[k] = kept[k];

            double w = prior * lik;
            if (w > max_lik) max_lik = w;
            raw.push_back({g, w, (int)pol});
        }

        std::vector<BeliefState> merged;
        double sum_w = 0.0;
        for (auto& bs : raw) {
            if (max_lik > 1e-8 && bs.weight < max_lik * 0.01) continue;
            bool found = false;
            for (auto& m : merged) {
                const Player& A = bs.g.p[main_e];
                const Player& B = m.g.p[main_e];
                if (A.st == B.st && A.f == B.f && A.face == B.face && A.hp == B.hp &&
                    A.sub == B.sub && iabs(A.x - B.x) <= 80 && iabs(A.y - B.y) <= 80 && bs.g.no == m.g.no) {
                    m.weight += bs.weight;
                    found = true;
                    break;
                }
            }
            if (!found) merged.push_back(bs);
        }
        if (merged.empty()) merged.push_back(raw[0]);

        std::sort(merged.begin(), merged.end(), [](const BeliefState& a, const BeliefState& b) {
            return a.weight > b.weight;
        });
        const size_t max_b = (active_n <= 2) ? 4 : (active_n <= 4 ? 2 : 1);
        if (merged.size() > max_b) merged.resize(max_b);
        for (auto& m : merged) sum_w += m.weight;
        if (sum_w <= 0.0) sum_w = 1.0;
        for (auto& m : merged) m.weight /= sum_w;
        return merged;
    }

    std::vector<CandidatePlan> generate_candidates(const Game& g0, int me_seat, int focus_tgt) const {
        std::vector<CandidatePlan> cands;
        cands.reserve(38);
        const Player& me = g0.p[me_seat];
        const Config& cf = g0.cf;
        const int ti = sim_target(g0, me_seat, focus_tgt);
        if (ti < 0) { cands.push_back({Action(), PL_RAW, 0, 0}); return cands; }
        const Player& Q = g0.p[ti];

        const i64 dx = Q.x - me.x;
        const i64 adx = iabs(dx);
        const i64 dy = Q.y - me.y;
        const i64 dir = dx >= 0 ? 1 : -1;
        const bool gr = g0.ground(me);

        auto add = [&](Action a, PlanType pt = PL_RAW, int param = 0, i64 edir = 0) {
            for (const auto& c : cands) {
                if (c.type == pt && c.param == param && c.extra_dir == edir &&
                    c.first.mx == a.mx && c.first.my == a.my && c.first.act == a.act && c.first.face == a.face)
                    return;
            }
            cands.push_back({a, pt, param, edir});
        };

        // Case 1: 智能替身（近身连招第 1 下允许替身防 250+ 伤爆发，但严格禁止远距离挨孤立波白交替身！）
        if ((me.st == S_HIT || me.st == S_AIRHIT || me.st == S_PULLED) && !me.kd && me.en >= cf.en_bar && me.combo >= 1) {
            add(Action{0, 0, A_NONE, 0});
            i64 near_d = (i64)1e15;
            bool enemy_super_near = false;
            for (int j = 0; j < g0.n; ++j) {
                if (j == me_seat || !g0.alive(j) || team(cf, j) == team(cf, me_seat)) continue;
                i64 d2 = iabs(g0.p[j].x - me.x) + iabs(g0.p[j].y - me.y);
                if (d2 < near_d) near_d = d2;
                if (d2 <= 3800 && g0.p[j].en >= 2800) enemy_super_near = true;
            }
            bool allow_burst = (me.st == S_PULLED) || (me.hp <= 260) || enemy_super_near || (near_d <= 2200);
            if (me.combo >= cf.combo_max - 1 && me.hp > 170 && me.st != S_PULLED) allow_burst = false;
            if (allow_burst) add(Action{0, 0, A_BURST, 0});
            return cands;
        }

        // Case 2: 挑飞打中瞬发跳取消
        if (me.st == S_UPPER && me.hit == 1 && me.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a) {
            add(Action{dir, 1, A_NONE, dir});
            add(Action{0, 1, A_NONE, dir});
            add(Action{0, 0, A_NONE, dir});
            return cands;
        }

        // Case 3: 连段 / 被挡取消窗口
        if (g0.can_cancel(me)) {
            if (me.en >= 3 * cf.en_bar && (gr || g0.skill_air_ok((int)me.skill, true))) {
                add(Action{0, 0, A_SUPER, 0}, PL_COMBO_SKILL);
            }
            if (me.st == S_L1) {
                add(Action{0, 0, A_LIGHT, 0}, PL_COMBO_UPPER);
                add(Action{0, 0, A_LIGHT, 0}, PL_COMBO_L3);
                if (gr && me.hit == 1 && Q.en < cf.en_bar) add(Action{0, 0, A_HEAVY, 0}, PL_COMBO_HEAVY);
                if (gr) add(Action{0, 1, A_HEAVY, 0}, PL_COMBO_UPPER);
            } else if (me.st == S_L2) {
                if (gr) add(Action{0, 1, A_HEAVY, 0}, PL_COMBO_UPPER);
                add(Action{0, 0, A_LIGHT, 0}, PL_COMBO_L3);
                if (gr && me.hit == 1 && Q.en < cf.en_bar) add(Action{0, 0, A_HEAVY, 0}, PL_COMBO_HEAVY);
            } else if (me.st == S_AIRL) {
                add(Action{0, -1, A_HEAVY, 0});
                add(Action{0, 0, A_HEAVY, 0});
            }
            if (me.en >= cf.en_bar && me.scd == 0 && (gr || g0.skill_air_ok((int)me.skill, false))) {
                add(Action{0, 0, A_SKILL, 0}, PL_COMBO_SKILL);
            }
            add(Action{0, 0, A_NONE, 0});
            return cands;
        }

        if (!can_act(me)) {
            add(Action{0, 0, A_NONE, 0});
            return cands;
        }

        // Case 5: 自由 / 防御态
        if (gr) {
            if (adx <= 1450 && iabs(dy) <= 1400) {
                add(Action{0, 0, A_LIGHT, dir}, PL_COMBO_UPPER);
                add(Action{0, 0, A_LIGHT, dir}, PL_COMBO_L3);
                if (Q.en < cf.en_bar && me.skill == K_CHAIN && me.en >= cf.en_bar && me.scd == 0) {
                    add(Action{0, 0, A_LIGHT, dir}, PL_COMBO_HEAVY);
                }
            }
            if (adx <= 5200 || g0.no > 0) {
                add(Action{0, 0, A_GUARD, dir}, PL_HOLD_GUARD, 6);
                for (int k = 0; k < g0.no; ++k) {
                    const Obj& w = g0.o[k];
                    if (w.kind == O_WAVE && w.owner != me_seat && (me.x - w.x) * w.vx > 0 && iabs(me.x - w.x) < 4000) {
                        add(Action{0, 0, A_GUARD, -isign(w.vx)}, PL_HOLD_GUARD, 6);
                    }
                }
                if (g0.n > 2 || Q.skill == K_BLINK) add(Action{0, 0, A_GUARD, -dir}, PL_HOLD_GUARD, 6);
            }
            if (adx <= 1500 && dy >= -200 && dy <= 2800) {
                add(Action{0, 1, A_HEAVY, dir}, PL_COMBO_UPPER);
            }
        }

        // 技能 & 大招
        if (me.en >= 3 * cf.en_bar && (gr || g0.skill_air_ok((int)me.skill, true))) {
            bool worth_sup = true;
            if (me.skill == K_CHAIN && g0.n == 2 && (adx < 940 || adx > 13400 || dy < -1400 || dy > 1800)) worth_sup = false;
            if (worth_sup && !ally_blocks_target(g0, me_seat, ti, dir, -1200, 1900)) add(Action{0, 0, A_SUPER, dir});
            if (g0.n > 2) add(Action{0, 0, A_SUPER, -dir});
        }
        if (me.en >= cf.en_bar && me.scd == 0 && (gr || g0.skill_air_ok((int)me.skill, false))) {
            bool worth_try = true;
            if (me.skill == K_CHAIN && g0.n == 2 && (adx < 840 || adx > 10500 || dy < -1400 || dy > 1800)) worth_try = false;
            if (worth_try && !ally_blocks_target(g0, me_seat, ti, dir, -1200, 1800)) add(Action{0, 0, A_SKILL, dir});
            if (g0.n > 2) add(Action{0, 0, A_SKILL, -dir});
        }

        // 导航与位移
        Action nav_a = nav.steer(me, Q.x, Q.y, nav.node_of(Q), g0.wall_lo(), g0.wall_hi(), cf);
        add(nav_a);
        add(Action{dir, 0, A_NONE, dir});
        add(Action{-dir, 0, A_NONE, dir});
        add(Action{0, 0, A_NONE, dir});

        if (gr) {
            if (me.dcd == 0) {
                add(Action{dir, 0, A_DASH, dir});
                add(Action{-dir, 0, A_DASH, dir});
                bool big_threat = (g0.no > 0);
                for (int j = 0; j < g0.n && !big_threat; ++j) {
                    if (j == me_seat || !g0.alive(j) || team(cf, j) == team(cf, me_seat)) continue;
                    if (g0.p[j].st == S_SUPER || g0.p[j].st == S_SKILL || g0.p[j].st == S_HEAVY) big_threat = true;
                }
                if (big_threat) {
                    add(Action{0, 0, A_GUARD, dir}, PL_WAIT_DASH, 1, -dir);
                    add(Action{0, 0, A_GUARD, dir}, PL_WAIT_DASH, 1, dir);
                    add(Action{0, 0, A_GUARD, dir}, PL_WAIT_DASH, 2, -dir);
                    add(Action{0, 0, A_GUARD, dir}, PL_WAIT_DASH, 2, dir);
                    add(Action{0, 0, A_GUARD, dir}, PL_WAIT_DASH, 3, -dir);
                }
            }

            if (adx <= 1350 && iabs(dy) <= 500) {
                if (Q.tprot == 0) {
                    add(Action{dir, 0, A_THROW, dir});
                    add(Action{-dir, 0, A_THROW, dir});
                } else if (Q.tprot <= 6) {
                    add(Action{0, 0, A_GUARD, dir}, PL_WAIT_THROW, (int)Q.tprot, dir);
                }
            }

            add(Action{dir, 1, A_NONE, dir});
            add(Action{-dir, 1, A_NONE, dir});
            add(Action{0, 1, A_NONE, dir});
            if (me.plat >= 0) {
                add(Action{dir, -1, A_NONE, dir});
                add(Action{-dir, -1, A_NONE, dir});
            }

            if ((Q.st == S_DOWN || Q.st == S_GETUP) && adx <= 1450 && iabs(dy) <= 600) {
                i64 wake_in = (Q.st == S_GETUP) ? frames_left(Q) : (frames_left(Q) + cf.getup_t);
                if (wake_in >= 4 && wake_in <= 10) {
                    int delay_k = (int)(wake_in - cf.mv[M_L1].s);
                    if (delay_k >= 1 && delay_k <= 6) add(Action{0, 0, A_NONE, dir}, PL_MEATY_L1, delay_k);
                }
            }

            bool opp_heavy_ok = (Q.st == S_PULLED || Q.st == S_BREAK || Q.st == S_HIT ||
                                 is_safe_punishable(g0, Q, 9));
            if (opp_heavy_ok && adx <= 1700 && iabs(dy) <= 1400) {
                add(Action{0, 0, A_HEAVY, dir}, PL_COMBO_HEAVY);
            }

            for (int j = 0; j < g0.n; ++j) {
                if (j == me_seat || !g0.alive(j) || team(cf, j) == team(cf, me_seat)) continue;
                i64 d2 = g0.p[j].x - me.x;
                if (iabs(d2) <= 1450 && iabs(g0.p[j].y - me.y) <= 1400 && isign(d2) != dir) {
                    add(Action{0, 0, A_LIGHT, isign(d2)}, PL_COMBO_UPPER);
                    break;
                }
            }
        } else {
            if (adx <= 1450 && iabs(dy) <= 1700) {
                add(Action{dir, 0, A_LIGHT, dir});
                add(Action{dir, 0, A_HEAVY, dir});
            }
            if (adx <= 1350 && dy <= 400 && dy >= -2400) {
                add(Action{dir, -1, A_HEAVY, dir});
            }
            if (!me.jumps && me.jt >= cf.jump2_gap) {
                add(Action{dir, 1, A_NONE, dir});
                add(Action{-dir, 1, A_NONE, dir});
            }
        }

        return cands;
    }

    void attach_msg_and_lines(const Obs& o, Action& a, int focus_tgt) {
        const Player& me = o.me();
        const int mode = (int)gi.cf.mode;

        if (mode == 2 && o.alive(o.seat)) {
            if (focus_tgt >= 0 && !o.ally(focus_tgt) && o.alive(focus_tgt)) {
                const Player& Q = o.p[focus_tgt];
                int my_side = (me.x >= Q.x) ? 1 : -1;
                if (me.hp < gi.max_hp(o.seat) / 4 && gi.boss() != o.seat) {
                    a.msg = Message{2, -my_side, focus_tgt};
                } else {
                    bool ally_same_side = false;
                    for (int j = 0; j < o.n; ++j) {
                        if (j != o.seat && o.ally(j) && o.alive(j) && iabs(o.p[j].x - Q.x) < 2500 &&
                            isign(o.p[j].x - Q.x) == my_side) {
                            ally_same_side = true;
                        }
                    }
                    if (ally_same_side && gi.boss() != o.seat) a.msg = Message{3, -my_side, focus_tgt};
                    else a.msg = Message{1, my_side, focus_tgt};
                }
            }
        }

        if (o.t == 0) {
            if (mode == 0) {
                std::string op_name = gi.name[1 - o.seat];
                a.say = make_line("请赐教，", op_name, "，小心天锁！");
                a.victory = make_line("", op_name, "，天锁之下无虚发！");
                a.last_words = "好身手，下局再分高下！";
            } else if (mode == 1) {
                a.say = "群雄并起，天锁伺候！";
                a.victory = "力克群雄，天锁登顶！";
                a.last_words = "混战凶险，暂且告退！";
            } else if (gi.boss() == o.seat) {
                a.say = "尽管并肩上，一个都别跑！";
                a.victory = "以一敌众，不过如此！";
                a.last_words = "好汉难敌群殴，痛快！";
            } else if (gi.boss() >= 0) {
                std::string bname = gi.name[gi.boss()];
                a.say = make_line("莫误伤队友，齐擒", bname, "！");
                a.victory = make_line("同心破", bname, "，痛快！");
                a.last_words = "队友保重，莫中友伤！";
            } else {
                a.say = "背靠背，莫误伤，破敌！";
                a.victory = "配合无间，完胜收官！";
                a.last_words = "队友接力，稳住能赢！";
            }
            return;
        }

        if (a.act == A_SUPER) {
            static const char* sup_lines[NSKILL] = {
                "瞬影绝杀，无处可逃！",
                "破空一击，接招吧！",
                "以静制动，反手定乾坤！",
                "疾风连斩，一往无前！",
                "天锁绝命，无处可逃！",
                "地动山摇，灰飞烟灭！"
            };
            a.say = sup_lines[me.skill % NSKILL];
        } else if (focus_tgt >= 0 && o.alive(focus_tgt) && o.p[focus_tgt].hp <= 180 &&
                   (a.act == A_LIGHT || a.act == A_HEAVY || a.act == A_THROW || a.act == A_SKILL)) {
            a.say = make_line("锁魂收招，", gi.name[focus_tgt], "承让！");
        }

        if (!last_ko_victim.empty() && mode == 1 && (o.t % 60 == 0)) {
            a.victory = make_line("锁斩", last_ko_victim, "夺魁，痛快！");
        }
    }

    Action decide(const Obs& o) {
        const auto t_start = Clock::now();
        update_history_and_models(o);

        const Player& me = o.me();
        if (!o.alive(o.seat)) return Action();

        const int focus_tgt = pick_focus_target(o);
        if (focus_tgt < 0) return Action();

        int active_n = 0;
        for (int j = 0; j < o.n; ++j) if (o.alive(j)) ++active_n;

        std::vector<BeliefState> beliefs = build_beliefs(o, focus_tgt, active_n);
        std::vector<CandidatePlan> cands = generate_candidates(beliefs[0].g, o.seat, focus_tgt);
        if (cands.size() == 1) {
            Action best = cands[0].first;
            attach_msg_and_lines(o, best, focus_tgt);
            my_act_hist[(int)(o.t % HIST_SZ)] = best;
            return best;
        }

        const int n = o.n;
        const int horizon = (active_n <= 2) ? 20 : (active_n <= 4 ? 14 : 11);
        const int max_ext = (active_n <= 2) ? 16 : 10;
        const double time_budget_ms = (n <= 2) ? 3.8 : (n <= 4 ? 3.1 : 2.4);
        const int max_sim_steps = (active_n <= 2) ? 8500 : (active_n <= 4 ? 3200 : 1750);

        std::vector<std::pair<EnemyPolicy, double>> fut_pols;
        const OppModel& om = opp_mod[focus_tgt];
        const Player& Q0 = beliefs[0].g.p[focus_tgt];
        const bool any_air = (me.plat == -2 || Q0.plat == -2 || iabs(Q0.y - me.y) > 400);
        const double sup_w = (Q0.en >= 2700) ? 2.0 : 1.0;
        const double grd_w = (Q0.st == S_GUARD || Q0.st == S_GSTUN) ? 1.8 : 1.0;

        if (active_n <= 2) {
            fut_pols.push_back({EP_AGGRO, om.p_atk() + 0.24});
            fut_pols.push_back({EP_REACT, (om.p_guard() + 0.24) * grd_w});
            if (any_air) fut_pols.push_back({EP_HEAVY_AA, 0.20});
            else fut_pols.push_back({EP_THROW, om.p_throw() + 0.14});
            fut_pols.push_back({EP_SKILL, (om.p_skill() + 0.12) * sup_w});
        } else {
            fut_pols.push_back({EP_AGGRO, 0.62});
            fut_pols.push_back({EP_REACT, 0.24 * grd_w});
            fut_pols.push_back({any_air ? EP_HEAVY_AA : EP_SKILL, 0.14 * sup_w});
        }
        double fsum = 0.0;
        for (auto& fp : fut_pols) fsum += fp.second;
        for (auto& fp : fut_pols) fp.second /= fsum;

        EvalCtx ctx;
        ctx.me_seat = o.seat;
        ctx.focus_tgt = focus_tgt;
        ctx.init_my_hp = me.hp;
        ctx.init_my_en = me.en;
        ctx.boss_seat = gi.boss();
        ctx.is_boss = (gi.cf.mode == 2 && gi.boss() == o.seat);
        ctx.vs_boss = (gi.cf.mode == 2 && gi.boss() >= 0 && gi.boss() != o.seat);

        int sim_steps_used = 0;
        int best_idx = 0;
        double best_score = -1e18;

        for (size_t ci = 0; ci < cands.size(); ++ci) {
            if (ci > 0) {
                if (sim_steps_used >= max_sim_steps) break;
                double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - t_start).count();
                if (elapsed >= time_budget_ms) break;
            }

            const CandidatePlan& pl = cands[ci];
            double exp_val = 0.0;
            double worst_val = 1e18;
            double w_acc = 0.0;

            for (size_t bi = 0; bi < beliefs.size(); ++bi) {
                const BeliefState& bs = beliefs[bi];
                for (int j = 0; j < n; ++j) ctx.init_hp[j] = bs.g.p[j].hp;

                const size_t n_fut = (bi == 0) ? fut_pols.size() : (bi == 1 && active_n <= 2 ? 2 : 1);
                double fut_w_sum = 0.0;
                for (size_t fi = 0; fi < n_fut; ++fi) fut_w_sum += fut_pols[fi].second;

                double b_exp = 0.0;
                for (size_t fi = 0; fi < n_fut; ++fi) {
                    Game g = bs.g;
                    const EnemyPolicy fpol = fut_pols[fi].first;
                    const double fw = fut_pols[fi].second / fut_w_sum;
                    const double comb_w = bs.weight * fw;

                    auto run_step = [&](int k) {
                        Action acts[MAXP];
                        for (int j = 0; j < n; ++j) {
                            if (j == o.seat) acts[j] = (k == 0) ? pl.first : plan_followup(g, o.seat, pl, k, focus_tgt, nav);
                            else if (gi.cf.mode == 2 && team(gi.cf, j) == team(gi.cf, o.seat)) {
                                int al_tgt = (o.inbox[j].target >= 0 && !o.ally(o.inbox[j].target)) ? o.inbox[j].target : -1;
                                acts[j] = enemy_policy_action(g, j, EP_AGGRO, al_tgt, true);
                            } else if (j == focus_tgt)
                                acts[j] = enemy_policy_action(g, j, fpol, o.seat, true);
                            else
                                acts[j] = enemy_policy_action(g, j, EP_AGGRO, -1, true);
                        }
                        g.step(acts);
                        ++sim_steps_used;
                    };

                    for (int k = 0; k < horizon && !g.over; ++k) run_step(k);

                    for (int e = 0; e < max_ext && !g.over; ++e) {
                        const Player& m = g.p[o.seat];
                        const Player& q = g.p[focus_tgt];
                        bool noisy = (m.st == S_SKILL && m.sub == 3) || (m.st == S_SUPER && m.sub == 1) ||
                                     (q.st == S_PULLED) || (m.st == S_UPPER && m.hit == 1);
                        if (!noisy) break;
                        run_step(horizon + e);
                    }

                    double sc = evaluate_state(g, ctx, nav);
                    b_exp += fw * sc;
                    exp_val += comb_w * sc;
                    if (sc < worst_val) worst_val = sc;
                    w_acc += comb_w;
                }

                if (bi == 0 && best_score > -1e17 && b_exp < best_score - 450.0) break;
            }

            if (w_acc > 0.0) exp_val /= w_acc;
            const double risk_alpha = (active_n <= 2) ? 0.24 : 0.16;
            double total_sc = (1.0 - risk_alpha) * exp_val + risk_alpha * worst_val;
            if (pl.first.act == A_NONE && pl.first.mx == 0 && pl.first.my == 0) total_sc -= 1.0;

            if (total_sc > best_score) {
                best_score = total_sc;
                best_idx = (int)ci;
            }
        }

        Action best = cands[best_idx].first;
        attach_msg_and_lines(o, best, focus_tgt);
        my_act_hist[(int)(o.t % HIST_SZ)] = best;
        return best;
    }
};

}  // namespace

FIGHT_MAIN(Bot)
