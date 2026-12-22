// player.cpp —— v7 "无相观微" (HeliumX) —— 《格斗对决》武林大会参赛程序
// v5 核心升级（基于 v4 6x6 自博弈循环赛与全模式回放证据）：
// 1. 补齐 XBLINK/XWAVE/XMINE rem==4 防御空窗漏洞 + 全技能迎面气功波反应防御/反弹
// 2. 精细化 Belief Filter：state_mismatch 纳入 f/len/vx/vy/face/tprot + 新增 DELAY4/DELAY2_THROW/纯走位/下平台假设
// 3. 破防与大招惩戒增强：敌方 gd<=330 时 L1/L2 被挡必接突进斩破防；远距离大招惩戒；XMINE 遥控双爆 + 防敌方满能未熟地雷
// 4. 多人局启用 Stage 2 近身对抗精炼 + 1v1 近身强制覆盖 RPS 三角（轻/防/投/后撤）+ 视野加深至 24/20/16 步
// 5. 由 v4 全模式循环赛数据敲定最优技能分配：1v1/组队/围攻Boss = 突进斩(K_RUSH)；混战/当Boss = 地雷(K_MINE)

#include "fight.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <string>
#include <vector>

using namespace fight;

namespace hx {

static inline u64 hash64(u64 x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

static inline Action mk_act(i64 mx, i64 my, i64 act, i64 face) {
    Action a;
    a.mx = iclamp(mx, -1, 1);
    a.my = iclamp(my, -1, 1);
    a.act = (act >= 0 && act < NACT) ? act : 0;
    a.face = iclamp(face, -1, 1);
    return a;
}

static inline bool same_basic_action(const Action& a, const Action& b) {
    return a.mx == b.mx && a.my == b.my && a.act == b.act && a.face == b.face;
}

static inline i64 manhattan(const Player& a, const Player& b) {
    return iabs(a.x - b.x) + iabs(a.y - b.y);
}

static inline i64 ground_surf_idx(const Map& M, i64 x, i64 y) {
    i64 best = -1, by = 0;
    for (size_t k = 0; k < M.plats.size(); ++k) {
        const Plat& q = M.plats[k];
        if (x >= q.x0 && x <= q.x1 && q.y <= y && q.y >= by) {
            best = (i64)k;
            by = q.y;
        }
    }
    return best;
}

static inline i64 surf_y_of(const Map& M, i64 idx) {
    if (idx < 0 || idx >= (i64)M.plats.size()) return 0;
    return M.plats[(size_t)idx].y;
}

// ------------------------------------------------------------------ 平台连通图（适配任意未知场地）
struct PlatEdge {
    int to = -1;
    int type = 0; // 0=drop, 1=single_jump, 2=double_jump
    i64 sx = 0, tx = 0;
    int cost = 100;
};

struct PlatNav {
    int np = 0;
    std::vector<std::vector<PlatEdge>> adj;
    std::vector<std::vector<int>> dist;
    std::vector<std::vector<int>> next_edge;
    i64 single_h = 3000, double_h = 5200;

    static i64 max_jump_height(i64 v0, i64 g) {
        i64 h = 0, v = v0;
        while (v > g) { v -= g; h += v; }
        return h;
    }

    void build(const GameInfo& gi) {
        const Map& M = gi.M();
        const Config& cf = gi.cf;
        np = (int)M.plats.size() + 1;
        adj.assign((size_t)np, {});
        single_h = max_jump_height(cf.jump_v, cf.grav);
        double_h = single_h + max_jump_height(cf.jump2_v, cf.grav);
        i64 air_v = cf.air_v;

        auto node_span = [&](int u, i64& x0, i64& x1, i64& y) {
            if (u == 0) { x0 = cf.half_w; x1 = M.w - cf.half_w; y = 0; }
            else { const Plat& q = M.plats[(size_t)(u - 1)]; x0 = q.x0; x1 = q.x1; y = q.y; }
        };

        auto air_time_to_dy = [&](i64 dy, bool dbl) -> i64 {
            i64 y = 0, vy = cf.jump_v, best_t = -1;
            bool used2 = false;
            for (i64 t = 1; t <= 90; ++t) {
                if (dbl && !used2 && t >= cf.jump2_gap && vy <= cf.grav) { vy = cf.jump2_v; used2 = true; }
                vy = imax(vy - cf.grav, -cf.fall_max);
                y += vy;
                if (vy <= 0 && y >= dy) best_t = t;
                if (y < dy && vy <= 0 && best_t > 0) return best_t;
                if (y < 0 && t > 5) break;
            }
            return best_t;
        };

        for (int u = 0; u < np; ++u) {
            i64 ux0, ux1, uy;
            node_span(u, ux0, ux1, uy);
            for (int v = 0; v < np; ++v) {
                if (u == v) continue;
                i64 vx0, vx1, vy;
                node_span(v, vx0, vx1, vy);
                i64 dy = vy - uy;
                if (u > 0 && dy < 0) {
                    i64 ox0 = imax(ux0, vx0), ox1 = imin(ux1, vx1);
                    if (ox0 <= ox1) {
                        i64 cx = (ox0 + ox1) / 2;
                        i64 fall_t = (i64)std::sqrt((double)imax(0, -dy) * 2.0 / (double)cf.grav) + 3;
                        adj[(size_t)u].push_back({v, 0, cx, cx, (int)fall_t});
                        continue;
                    }
                }
                i64 sx, tx;
                if (ux1 < vx0) { sx = ux1; tx = vx0; }
                else if (vx1 < ux0) { sx = ux0; tx = vx1; }
                else { sx = tx = (imax(ux0, vx0) + imin(ux1, vx1)) / 2; }
                i64 hgap = iabs(tx - sx);
                if (dy <= single_h - 100) {
                    i64 air_t = air_time_to_dy(dy, false);
                    if (air_t > 0 && hgap <= air_t * air_v - 100) {
                        adj[(size_t)u].push_back({v, 1, sx, tx, (int)(cf.jump_pre + air_t + 4)});
                        continue;
                    }
                }
                if (dy <= double_h - 150) {
                    i64 air_t = air_time_to_dy(dy, true);
                    if (air_t > 0 && hgap <= air_t * air_v - 150) {
                        adj[(size_t)u].push_back({v, 2, sx, tx, (int)(cf.jump_pre + air_t + 6)});
                    }
                }
            }
        }
        const int INF = 1000000;
        dist.assign((size_t)np, std::vector<int>((size_t)np, INF));
        next_edge.assign((size_t)np, std::vector<int>((size_t)np, -1));
        for (int s = 0; s < np; ++s) {
            dist[(size_t)s][(size_t)s] = 0;
            using P = std::pair<int, int>;
            std::priority_queue<P, std::vector<P>, std::greater<P>> pq;
            pq.push({0, s});
            std::vector<int> first_e((size_t)np, -1);
            while (!pq.empty()) {
                auto [d, u] = pq.top(); pq.pop();
                if (d != dist[(size_t)s][(size_t)u]) continue;
                for (size_t ei = 0; ei < adj[(size_t)u].size(); ++ei) {
                    const PlatEdge& e = adj[(size_t)u][ei];
                    int nd = d + e.cost + 8;
                    if (nd < dist[(size_t)s][(size_t)e.to]) {
                        dist[(size_t)s][(size_t)e.to] = nd;
                        first_e[(size_t)e.to] = (u == s) ? (int)ei : first_e[(size_t)u];
                        pq.push({nd, e.to});
                    }
                }
            }
            next_edge[(size_t)s] = first_e;
        }
    }

    void steer(const Map& M, const Config& cf, i64 wlo, i64 whi,
               const Player& me, const Player& target,
               i64& out_mx, i64& out_my, bool& need_dbl_jump) const {
        need_dbl_jump = false;
        int su = (me.plat >= -1) ? (int)(me.plat + 1) : (int)(ground_surf_idx(M, me.x, me.y) + 1);
        int tu = (target.plat >= -1) ? (int)(target.plat + 1) : (int)(ground_surf_idx(M, target.x, target.y) + 1);
        su = (int)iclamp(su, 0, np - 1);
        tu = (int)iclamp(tu, 0, np - 1);
        i64 dx = target.x - me.x, dy = target.y - me.y;
        out_mx = dx > 0 ? 1 : (dx < 0 ? -1 : 0);
        out_my = 0;
        if (su == tu || (me.plat == -2 && dy < 400 && dy > -1000)) {
            if (me.plat >= -1 && dy > 900 && iabs(dx) < 2800) out_my = 1;
            else if (me.plat == -2 && dy > 500 && !me.jumps && me.jt >= cf.jump2_gap && me.vy <= cf.grav * 2) {
                out_my = 1; need_dbl_jump = true;
            }
            return;
        }
        int ei = next_edge[(size_t)su][(size_t)tu];
        if (ei < 0) {
            if (dy > 1000 && me.plat >= -1) out_my = 1;
            else if (dy > 700 && me.plat == -2 && !me.jumps && me.jt >= cf.jump2_gap && me.vy <= cf.grav) out_my = 1;
            else if (dy < -1000 && me.plat >= 0) out_my = -1;
            return;
        }
        const PlatEdge& e = adj[(size_t)su][(size_t)ei];
        i64 gx = iclamp(e.sx, wlo + cf.half_w, whi - cf.half_w);
        i64 gtx = iclamp(e.tx, wlo + cf.half_w, whi - cf.half_w);
        if (e.type == 0) {
            if (me.plat >= 0) {
                if (iabs(me.x - gx) > 500 && target.x >= wlo && target.x <= whi) {
                    i64 pref = iclamp(target.x, M.plats[(size_t)me.plat].x0 + 200, M.plats[(size_t)me.plat].x1 - 200);
                    out_mx = pref >= me.x ? 1 : -1;
                } else out_my = -1;
            }
        } else {
            if (me.plat >= -1) {
                if (iabs(me.x - gx) > 650) { out_mx = gx > me.x ? 1 : -1; out_my = 0; }
                else { out_mx = gtx > me.x ? 1 : (gtx < me.x ? -1 : out_mx); out_my = 1; }
            } else {
                out_mx = gtx > me.x ? 1 : (gtx < me.x ? -1 : out_mx);
                if (!me.jumps && me.jt >= cf.jump2_gap && me.vy <= cf.grav) {
                    i64 ty = surf_y_of(M, e.to - 1);
                    if (me.y < ty + 250 && (e.type == 2 || dy > 300)) {
                        out_my = 1; need_dbl_jump = true;
                    }
                }
            }
        }
    }
};

// ------------------------------------------------------------------ 在线对手行为模型
enum OppIntent {
    OI_IDLE = 0, OI_WALK_IN, OI_WALK_OUT, OI_GUARD, OI_L1, OI_HEAVY, OI_UPPER, OI_THROW,
    OI_DASH_IN, OI_DASH_OUT, OI_JUMP_IN, OI_JUMP_OUT, OI_DROP, OI_SKILL, OI_SUPER, OI_SLAM, NOI
};

enum OppCtx { CTX_CLOSE = 0, CTX_MID, CTX_FAR, CTX_WAKE, CTX_ANTIAIR, NCTX };

struct OppModel {
    double cnt[NCTX][NOI];
    double tot[NCTX];
    double hit_canc_l2 = 4.0, hit_canc_h = 1.0, hit_canc_sk = 1.0, hit_canc_sup = 2.0, hit_canc_stop = 0.5;
    double blk_canc_next = 2.0, blk_canc_h = 0.8, blk_canc_sk = 1.0, blk_canc_stop = 2.5;
    double burst_yes = 2.0, burst_no = 2.5;
    bool has_prev = false;
    Player prev;
    i64 prev_t = -1;
    i64 wake_timer = 0;

    OppModel() { init_priors(); }

    void init_priors() {
        for (int c = 0; c < NCTX; ++c) {
            for (int a = 0; a < NOI; ++a) cnt[c][a] = 0.05;
            tot[c] = 0.0;
        }
        cnt[CTX_CLOSE][OI_L1] = 3.6;
        cnt[CTX_CLOSE][OI_WALK_IN] = 1.1;
        cnt[CTX_CLOSE][OI_WALK_OUT] = 0.8;
        cnt[CTX_CLOSE][OI_GUARD] = 1.2;
        cnt[CTX_CLOSE][OI_THROW] = 1.0;
        cnt[CTX_CLOSE][OI_HEAVY] = 0.9;
        cnt[CTX_CLOSE][OI_UPPER] = 0.6;
        cnt[CTX_CLOSE][OI_DASH_IN] = 0.5;
        cnt[CTX_CLOSE][OI_DASH_OUT] = 0.7;
        cnt[CTX_CLOSE][OI_JUMP_IN] = 0.4;
        cnt[CTX_CLOSE][OI_JUMP_OUT] = 0.5;
        cnt[CTX_CLOSE][OI_SKILL] = 1.3;
        cnt[CTX_CLOSE][OI_SUPER] = 0.6;
        cnt[CTX_CLOSE][OI_SLAM] = 0.5;

        cnt[CTX_MID][OI_WALK_IN] = 3.5;
        cnt[CTX_MID][OI_WALK_OUT] = 0.6;
        cnt[CTX_MID][OI_DASH_IN] = 1.3;
        cnt[CTX_MID][OI_DASH_OUT] = 0.4;
        cnt[CTX_MID][OI_JUMP_IN] = 1.2;
        cnt[CTX_MID][OI_SKILL] = 1.8;
        cnt[CTX_MID][OI_SUPER] = 0.5;
        cnt[CTX_MID][OI_GUARD] = 0.4;

        cnt[CTX_FAR][OI_WALK_IN] = 4.5;
        cnt[CTX_FAR][OI_DASH_IN] = 1.2;
        cnt[CTX_FAR][OI_JUMP_IN] = 1.0;
        cnt[CTX_FAR][OI_SKILL] = 1.6;

        cnt[CTX_WAKE][OI_GUARD] = 2.0;
        cnt[CTX_WAKE][OI_L1] = 2.2;
        cnt[CTX_WAKE][OI_HEAVY] = 0.8;
        cnt[CTX_WAKE][OI_DASH_OUT] = 1.2;
        cnt[CTX_WAKE][OI_JUMP_OUT] = 0.7;
        cnt[CTX_WAKE][OI_THROW] = 0.6;
        cnt[CTX_WAKE][OI_SKILL] = 0.9;
        cnt[CTX_WAKE][OI_SUPER] = 0.5;

        cnt[CTX_ANTIAIR][OI_UPPER] = 1.8;
        cnt[CTX_ANTIAIR][OI_GUARD] = 0.8;
        cnt[CTX_ANTIAIR][OI_DASH_OUT] = 1.0;
        cnt[CTX_ANTIAIR][OI_JUMP_IN] = 1.0;
        cnt[CTX_ANTIAIR][OI_WALK_IN] = 1.5;
        cnt[CTX_ANTIAIR][OI_SKILL] = 0.9;

        for (int c = 0; c < NCTX; ++c) {
            double s = 0;
            for (int a = 0; a < NOI; ++a) s += cnt[c][a];
            tot[c] = s;
        }
    }

    double prob(int c, int a) const { return cnt[c][a] / (tot[c] + 1e-9); }

    void add_obs(int c, int a, double w = 1.0) {
        const double decay = 0.985;
        for (int i = 0; i < NOI; ++i) cnt[c][i] = cnt[c][i] * decay + 0.002;
        cnt[c][a] += w;
        double s = 0;
        for (int i = 0; i < NOI; ++i) s += cnt[c][i];
        tot[c] = s;
    }

    void observe_transition(const Config& cf, const Player& cur, i64 cur_t, const Player& target_at_prev) {
        if (!has_prev || cur_t != prev_t + 1 || cur.st == S_KO || prev.st == S_KO) {
            prev = cur; prev_t = cur_t; has_prev = true; return;
        }
        const bool was_stun = (prev.st == S_HIT || prev.st == S_GSTUN || prev.st == S_GETUP || prev.st == S_LAND || prev.st == S_BREAK);
        if (was_stun && cur.st == S_IDLE) wake_timer = 3;
        else if (wake_timer > 0) --wake_timer;

        const i64 dir_to_tg = target_at_prev.x >= prev.x ? 1 : -1;
        const i64 dx = iabs(target_at_prev.x - prev.x);
        const i64 dy = target_at_prev.y - prev.y;

        if ((prev.st == S_HIT || prev.st == S_AIRHIT || prev.st == S_PULLED) && !prev.kd &&
            prev.en >= cf.en_bar && prev.combo >= 1) {
            if (cur.st == S_BURST) { burst_yes = burst_yes * 0.95 + 1.0; burst_no = burst_no * 0.95 + 0.02; }
            else if (cur.st == prev.st) { burst_no = burst_no * 0.95 + 0.15; burst_yes = burst_yes * 0.95 + 0.02; }
        }

        const int pm = attack_move(prev.st);
        if (pm >= 0 && prev.hit > 0 && prev.f > cf.mv[pm].s) {
            if (prev.hit == 1) {
                hit_canc_l2 *= 0.97; hit_canc_h *= 0.97; hit_canc_sk *= 0.97; hit_canc_sup *= 0.97; hit_canc_stop *= 0.97;
                if (cur.st == S_L2 || cur.st == S_L3 || cur.st == S_AIRH) hit_canc_l2 += 1.0;
                else if (cur.st == S_HEAVY || cur.st == S_UPPER || cur.st == S_SLAM) hit_canc_h += 1.0;
                else if (cur.st == S_SKILL) hit_canc_sk += 1.0;
                else if (cur.st == S_SUPER) hit_canc_sup += 1.0;
                else if (cur.st == prev.st) hit_canc_stop += 0.35;
            } else if (prev.hit == 2) {
                blk_canc_next *= 0.97; blk_canc_h *= 0.97; blk_canc_sk *= 0.97; blk_canc_stop *= 0.97;
                if (cur.st == S_L2 || cur.st == S_L3) blk_canc_next += 1.0;
                else if (cur.st == S_HEAVY || cur.st == S_UPPER) blk_canc_h += 1.0;
                else if (cur.st == S_SKILL || cur.st == S_SUPER) blk_canc_sk += 1.0;
                else if (cur.st == prev.st) blk_canc_stop += 0.35;
            }
        }

        if (prev.st == S_IDLE || prev.st == S_GUARD) {
            int ctx = CTX_MID;
            if (wake_timer > 0 && dx <= 2800) ctx = CTX_WAKE;
            else if (prev.plat >= -1 && dy > 1000 && dx <= 2600 && target_at_prev.plat == -2) ctx = CTX_ANTIAIR;
            else if (dx <= 1750 && iabs(dy) <= 1400) ctx = CTX_CLOSE;
            else if (dx > 6500) ctx = CTX_FAR;

            int oi = -1;
            if (cur.st != prev.st) {
                if (cur.st == S_L1 || cur.st == S_AIRL) oi = OI_L1;
                else if (cur.st == S_HEAVY || cur.st == S_AIRH) oi = OI_HEAVY;
                else if (cur.st == S_SLAM) oi = OI_SLAM;
                else if (cur.st == S_UPPER) oi = OI_UPPER;
                else if (cur.st == S_THROW) oi = OI_THROW;
                else if (cur.st == S_DASH) oi = (cur.aux * dir_to_tg >= 0) ? OI_DASH_IN : OI_DASH_OUT;
                else if (cur.st == S_GUARD) oi = OI_GUARD;
                else if (cur.st == S_JUMPSQ) oi = (cur.aux * dir_to_tg >= 0) ? OI_JUMP_IN : OI_JUMP_OUT;
                else if (cur.st == S_SKILL) oi = OI_SKILL;
                else if (cur.st == S_SUPER) oi = OI_SUPER;
                else if (cur.st == S_IDLE && prev.st == S_GUARD) {
                    oi = (cur.vx * dir_to_tg > 0) ? OI_WALK_IN : (cur.vx * dir_to_tg < 0 ? OI_WALK_OUT : OI_IDLE);
                }
            } else if (cur.st == S_GUARD) oi = OI_GUARD;
            else if (cur.st == S_IDLE) {
                if (prev.plat >= 0 && cur.plat == -2 && cur.dropt > 0) oi = OI_DROP;
                else if (prev.plat == -2 && cur.vy > prev.vy + 100) oi = (cur.vx * dir_to_tg >= 0) ? OI_JUMP_IN : OI_JUMP_OUT;
                else if (iabs(cur.vx) > 20) oi = (cur.vx * dir_to_tg > 0) ? OI_WALK_IN : OI_WALK_OUT;
                else oi = OI_IDLE;
            }
            if (oi >= 0) add_obs(ctx, oi, 1.0);
        }
        prev = cur; prev_t = cur_t;
    }

    double burst_prob() const { return burst_yes / (burst_yes + burst_no + 1e-9); }

    Action continuation(const Game& g, int seat, int target_idx, int mode_bias) const {
        const Config& cf = g.cf;
        const Player& P = g.p[seat];
        if (P.st == S_KO || target_idx < 0 || target_idx >= g.n) return Action();
        const Player& T = g.p[target_idx];
        const i64 dx = iabs(T.x - P.x), dy = T.y - P.y;
        const i64 dir = T.x >= P.x ? 1 : -1;
        const bool gr = g.ground(P);

        if ((P.st == S_HIT || P.st == S_AIRHIT || P.st == S_PULLED) && !P.kd &&
            P.en >= cf.en_bar && P.combo >= 1) {
            if (mode_bias == 1 || (P.combo >= 2 && burst_prob() > 0.55) || P.st == S_PULLED)
                return mk_act(0, 0, A_BURST, 0);
            return Action();
        }
        if (g.can_cancel(P)) {
            if (P.hit == 1) {
                if (P.st == S_L1) return mk_act(0, 0, A_LIGHT, 0);
                if (P.st == S_L2) {
                    if (P.en >= 3 * cf.en_bar && (gr || g.skill_air_ok((int)P.skill, true)) && dx < 1800)
                        return mk_act(0, 0, A_SUPER, 0);
                    if (gr && dx < 1550) return mk_act(0, 0, A_HEAVY, 0);
                    return mk_act(0, 0, A_LIGHT, 0);
                }
                if (P.st == S_AIRL) return mk_act(0, 0, A_HEAVY, 0);
            } else if (P.hit == 2) {
                if ((P.st == S_HEAVY || P.st == S_UPPER) && P.skill == K_CHAIN && P.en >= cf.en_bar && P.scd == 0)
                    return mk_act(0, 0, A_SKILL, 0);
                if (P.skill == K_RUSH && P.en >= cf.en_bar && P.scd == 0 && gr && T.gd <= 330)
                    return mk_act(0, 0, A_SKILL, 0);
                if (mode_bias == 2 && P.st == S_L1) return mk_act(0, 0, A_LIGHT, 0);
                if (blk_canc_sk > blk_canc_stop && P.en >= cf.en_bar && P.scd == 0 && gr) return mk_act(0, 0, A_SKILL, 0);
                if (blk_canc_next > blk_canc_stop && P.st == S_L1) return mk_act(0, 0, A_LIGHT, 0);
                return Action();
            }
        }
        if (P.st == S_UPPER && P.hit == 1 && P.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a)
            return mk_act(dir, 1, A_NONE, dir);
        if (P.st != S_IDLE && P.st != S_GUARD) return Action();

        if (mode_bias == 5) {
            if (gr && P.dcd == 0 && dx < 2800) return mk_act(-dir, 0, A_DASH, dir);
            if (gr && dx < 2400) return mk_act(-dir, 1, A_NONE, dir);
            return mk_act(-dir, 0, A_NONE, dir);
        }
        if (mode_bias == 4 && gr && dx <= 1250 && iabs(dy) <= 450 && T.tprot == 0)
            return mk_act(dir, 0, A_THROW, dir);

        if (g.stance(T) == 1 && gr && dx <= 1250 && iabs(dy) <= 400 && T.tprot == 0)
            return mk_act(dir, 0, A_THROW, dir);
        if (g.stance(T) != 0) return mk_act(-dir, 0, A_NONE, dir);

        const bool incoming_attack = (is_attack(T.st) && T.hit == 0 && dx <= 1700 && iabs(dy) <= 1850) ||
                                     (T.st == S_SKILL && T.skill == K_RUSH && dx <= 5500 && iabs(dy) <= 1600);
        if (gr && incoming_attack && mode_bias != 2) {
            if (P.gd < 340 && P.dcd == 0) return mk_act(-dir, 0, A_DASH, dir);
            if (P.skill == K_COUNTER && P.en >= cf.en_bar && P.scd == 0 && mode_bias == 3)
                return mk_act(0, 0, A_SKILL, dir);
            return mk_act(0, 0, A_GUARD, dir);
        }
        if (mode_bias == 3 && gr && dx <= 1900 && P.gd >= 340) return mk_act(0, 0, A_GUARD, dir);

        if (gr && dx <= 1250 && iabs(dy) <= 500) {
            if (T.st == S_DOWN || T.st == S_GETUP) return mk_act(0, 0, A_GUARD, dir);
            if (mode_bias == 2) return mk_act(0, 0, A_LIGHT, dir);
            if (T.st == S_GUARD && cnt[CTX_CLOSE][OI_THROW] > 0.45) return mk_act(dir, 0, A_THROW, dir);
            if (cnt[CTX_CLOSE][OI_GUARD] > cnt[CTX_CLOSE][OI_L1] * 0.9 && P.gd >= 340) return mk_act(0, 0, A_GUARD, dir);
            return mk_act(0, 0, A_LIGHT, dir);
        }
        if (!gr && dx <= 1150 && dy <= 0 && dy >= -2200 && (T.st == S_IDLE || T.st == S_GUARD || T.st == S_LAND) && mode_bias == 2)
            return mk_act(0, -1, A_HEAVY, dir);
        if (gr && dy > 1400 && dx < 2600) return mk_act(dir, 1, A_NONE, dir);
        if (P.plat >= 0 && dy < -1200) return mk_act(0, -1, A_NONE, dir);
        if (dx > 2200 && iabs(dy) < 900 && P.skill == K_WAVE && P.en >= cf.en_bar && P.scd == 0 && mode_bias != 3)
            return mk_act(0, 0, A_SKILL, dir);
        if (dx > 1800 && dx < 9500 && iabs(dy) < 1200 && P.skill == K_CHAIN && P.en >= cf.en_bar && P.scd == 0 && mode_bias == 2)
            return mk_act(0, 0, A_SKILL, dir);
        return mk_act(dir, 0, A_NONE, dir);
    }
};

struct HistRec {
    bool valid = false;
    i64 t = -1;
    Player p[MAXP];
    std::vector<Obj> ally_objs;
    Action my_act;
    Action inferred_ally_act[MAXP];
};

struct Hyp {
    Game g;
    double w = 1.0;
    double err = 0.0;
    int primary_tag = 0;
};

// ------------------------------------------------------------------ 主 Bot
struct Bot {
    GameInfo gi;
    PlatNav nav;
    OppModel om[MAXP];
    std::array<HistRec, 32> hist;
    int lasthit[MAXP] = {-1, -1, -1, -1, -1, -1};
    Player last_obs_p[MAXP];
    bool has_last_obs = false;
    i64 last_obs_t = -1;
    i64 last_enemy_ko_say_t = -999;
    i64 prev_hp[MAXP] = {};
    int prev_alive_cnt = 0;
    i64 prev_counter_inv = -100;
    i64 last_throw_whiff_t = -200;
    i64 last_throw_check_t = -1;
    int chosen_skill = K_RUSH;

    // 由 v4 全模式循环赛实验确定的最优技能选择：
    //   一对一(0)   -> 突进斩 K_RUSH（6x6 自博弈 71.0% 全场第一，通吃全部 5 个其他技能！）
    //   个人混战(1) -> 地雷   K_MINE（三图对 3 strong 4.14 分第 1，两次自博弈均第 1！）
    //   当 Boss(2)  -> 地雷   K_MINE（2400 血对 3 strong 胜率 75.0%，显著高于其他 5 技能！）
    //   组队/围攻   -> 突进斩 K_RUSH（2v2 对 2 strong 20-0 全胜，且大招零友伤！）
    int choose_skill(const GameInfo& ginfo) {
        gi = ginfo;
        if (gi.cf.mode == 2) {
            if (gi.boss() == gi.seat) return K_MINE;
            return K_RUSH;
        }
        if (gi.cf.mode == 1) return K_MINE;
        return K_RUSH;
    }

    void init(const GameInfo& ginfo) {
        gi = ginfo;
        chosen_skill = gi.skill[gi.seat];
        nav.build(gi);
        for (int i = 0; i < MAXP; ++i) {
            om[i] = OppModel();
            lasthit[i] = -1;
            prev_hp[i] = (i < gi.n) ? gi.initial_hp(i) : 0;
        }
        for (auto& h : hist) h = HistRec();
        has_last_obs = false;
        prev_alive_cnt = gi.n;
        last_throw_whiff_t = -200;
        last_throw_check_t = -1;
    }

    Action infer_ally_act(const Player& p0, const Player& p1) const {
        if (p0.st == S_KO || p1.st == S_KO) return Action();
        if (p1.st == S_BURST && p0.st != S_BURST) return mk_act(0, 0, A_BURST, 0);
        if (p1.st == S_GUARD) return mk_act(0, 0, A_GUARD, p1.face);
        if (p1.st != p0.st) {
            if (p1.st == S_L1 || p1.st == S_L2 || p1.st == S_L3 || p1.st == S_AIRL) return mk_act(0, 0, A_LIGHT, p1.face);
            if (p1.st == S_HEAVY || p1.st == S_AIRH) return mk_act(0, 0, A_HEAVY, p1.face);
            if (p1.st == S_UPPER) return mk_act(0, 1, A_HEAVY, p1.face);
            if (p1.st == S_SLAM) return mk_act(0, -1, A_HEAVY, p1.face);
            if (p1.st == S_THROW) return mk_act(p1.aux, 0, A_THROW, p1.face);
            if (p1.st == S_DASH) return mk_act(p1.aux, 0, A_DASH, p1.face);
            if (p1.st == S_SKILL) return mk_act(0, 0, A_SKILL, p1.face);
            if (p1.st == S_SUPER) return mk_act(0, 0, A_SUPER, p1.face);
            if (p1.st == S_JUMPSQ) return mk_act(p1.aux, 1, A_NONE, p1.face);
        }
        if (p0.plat >= 0 && p1.plat == -2 && p1.dropt > 0) return mk_act(0, -1, A_NONE, p1.face);
        if (p0.plat == -2 && p1.vy > p0.vy + 100) return mk_act(isign(p1.vx), 1, A_NONE, p1.face);
        if (p1.st == S_IDLE) return mk_act(isign(p1.vx), 0, A_NONE, p1.face);
        return Action();
    }

    void pick_targets(const Obs& o, int& focus, int& threat) const {
        const Player& me = o.me();
        const int n = gi.n;
        const int boss = gi.boss();
        focus = -1; threat = -1;
        double best_f = -1e18, best_t = 1e18;

        int ally_target_votes[MAXP] = {};
        int hurt_ally = -1;
        if (o.grouped) {
            for (int j = 0; j < n; ++j) {
                if (j != gi.seat && o.ally(j) && o.alive(j)) {
                    const Message& m = o.inbox[j];
                    if (m.target >= 0 && m.target < n && !o.ally(m.target) && o.alive(m.target)) ally_target_votes[m.target]++;
                    if (hurt_state(o.p[j].st) && o.p[j].hp < gi.max_hp(j) / 2) hurt_ally = j;
                }
            }
        }

        for (int j = 0; j < n; ++j) {
            if (o.ally(j) || !o.alive(j)) continue;
            const Player& E = o.p[j];
            const i64 d = manhattan(me, E);

            double td = (double)d + iabs(E.y - me.y) * 0.4;
            if (E.st == S_SUPER || is_attack(E.st) || E.st == S_SKILL) td -= 900.0;
            if (E.en >= 3 * gi.cf.en_bar && d < 6500) td -= 500.0;
            if (E.st == S_DOWN || E.st == S_GETUP) td += 1100.0;
            if (E.st == S_BREAK) td -= 300.0;
            if (td < best_t) { best_t = td; threat = j; }

            double sc = -d * 0.0012;
            const double hp_frac = (double)E.hp / (double)imax(1, gi.max_hp(j));
            if (gi.cf.mode == 1) {
                sc += (1.0 - hp_frac) * 6.5;
                if (E.hp <= 240) sc += 6.0;
                if (o.p[j].hp > 700 && me.hp > 600) {
                    int crowd = 0;
                    for (int k = 0; k < n; ++k) if (k != j && k != gi.seat && o.alive(k) && manhattan(o.p[k], E) < 2800) ++crowd;
                    if (crowd >= 2) sc -= 1.8;
                }
            } else if (gi.cf.mode == 2) {
                if (boss == gi.seat) {
                    sc += (1.0 - hp_frac) * 7.5;
                    if (E.hp <= 280) sc += 6.0;
                    if (d < 2200) sc += 2.2;
                } else if (boss == j) {
                    sc += 4.8;
                } else {
                    sc += (1.0 - hp_frac) * 6.2;
                    if (E.hp <= 260) sc += 5.0;
                }
                sc += ally_target_votes[j] * 1.1;
                if (hurt_ally >= 0 && manhattan(E, o.p[hurt_ally]) < 2400) sc += 2.8;
            }
            if (E.st == S_BREAK) sc += 3.5;
            else if (E.st == S_HIT || E.st == S_AIRHIT || E.st == S_PULLED) sc += 1.5;
            if (E.en >= 3 * gi.cf.en_bar && d < 5000) sc += 1.0;
            if (sc > best_f) { best_f = sc; focus = j; }
        }
        if (threat < 0) threat = focus;
    }

    Game build_base_delayed(const Obs& o) const {
        Game g(gi, o);
        const i64 td = imax(0, o.t - gi.cf.delay);
        g.t = td;
        if (td < o.t) {
            const HistRec& hr = hist[(size_t)(td & 31)];
            if (hr.valid && hr.t == td) {
                for (int j = 0; j < gi.n; ++j) if (o.ally(j)) g.p[j] = hr.p[j];
                g.no = 0;
                for (const Obj& w : o.objs) if (!o.ally((int)w.owner)) g.add_obj(w);
                for (const Obj& w : hr.ally_objs) g.add_obj(w);
            }
        }
        for (int j = 0; j < gi.n; ++j) g.lasthit[j] = lasthit[j];
        return g;
    }

    // 15=DELAY4_L1, 16=DELAY2_THROW, 17=WALK_IN_PURE, 18=DROP
    Action enemy_hyp_action(const Game& g, int e, int htag, int step_idx, int tg_for_e) const {
        const Config& cf = g.cf;
        const Player& E = g.p[e];
        if (E.st == S_KO) return Action();
        int tg = (tg_for_e >= 0 && g.alive(tg_for_e)) ? tg_for_e : g.nearest(e);
        if (tg < 0) return Action();
        const Player& T = g.p[tg];
        const i64 dir = T.x >= E.x ? 1 : -1;
        const i64 dx = iabs(T.x - E.x), dy = T.y - E.y;
        const bool gr = g.ground(E);

        if ((E.st == S_HIT || E.st == S_AIRHIT || E.st == S_PULLED) && !E.kd &&
            E.en >= cf.en_bar && E.combo >= 1) {
            if (htag == 5 || (htag == 0 && E.combo >= 2 && om[e].burst_prob() > 0.45))
                return mk_act(0, 0, A_BURST, 0);
            return Action();
        }
        if (g.can_cancel(E)) {
            if (E.hit == 1) {
                if (E.st == S_L1) return mk_act(0, 0, A_LIGHT, 0);
                if (E.st == S_L2) {
                    if (E.en >= 3 * cf.en_bar && (gr || g.skill_air_ok((int)E.skill, true)) && htag == 9) return mk_act(0, 0, A_SUPER, 0);
                    if (htag == 10 && gr) return mk_act(0, 0, A_HEAVY, 0);
                    return mk_act(0, 0, A_LIGHT, 0);
                }
                if (E.st == S_AIRL) return mk_act(0, 0, A_HEAVY, 0);
            } else if (E.hit == 2) {
                if ((E.st == S_HEAVY || E.st == S_UPPER) && E.skill == K_CHAIN && E.en >= cf.en_bar && E.scd == 0)
                    return mk_act(0, 0, A_SKILL, 0);
                if (htag == 1 && E.st == S_L1) return mk_act(0, 0, A_LIGHT, 0);
                if (htag == 8 && E.en >= cf.en_bar && E.scd == 0 && gr) return mk_act(0, 0, A_SKILL, 0);
                if (htag == 0 && om[e].blk_canc_next > om[e].blk_canc_stop && E.st == S_L1) return mk_act(0, 0, A_LIGHT, 0);
                return Action();
            }
        }
        if (E.st != S_IDLE && E.st != S_GUARD) return Action();

        if (htag == 12) {
            if (step_idx < 2) return mk_act(dir, 0, A_NONE, dir);
            return (dx <= 2400 && iabs(dy) <= 1800) ? mk_act(0, 0, A_LIGHT, dir) : mk_act(dir, 0, A_NONE, dir);
        }
        if (htag == 13) {
            if (step_idx < 2) return mk_act(dir, 0, A_NONE, dir);
            return gr ? mk_act(0, 0, A_GUARD, dir) : mk_act(-dir, 0, A_NONE, dir);
        }
        if (step_idx <= 1) {
            switch (htag) {
                case 0: return om[e].continuation(g, e, tg, 0);
                case 1: return (dx <= 2600 && iabs(dy) <= 1800) ? mk_act(0, 0, A_LIGHT, dir) : mk_act(dir, 0, A_NONE, dir);
                case 2: return gr ? mk_act(0, 0, A_GUARD, dir) : mk_act(-dir, 0, A_NONE, dir);
                case 3: return (gr && dx <= 1650) ? mk_act(dir, 0, A_THROW, dir) : mk_act(dir, 0, A_NONE, dir);
                case 4: return (gr && E.dcd == 0) ? mk_act(dir, 0, A_DASH, dir) : mk_act(dir, 0, A_NONE, dir);
                case 5: return (gr && E.dcd == 0) ? mk_act(-dir, 0, A_DASH, dir) : mk_act(-dir, 0, A_NONE, dir);
                case 6: return mk_act(dir, 1, A_NONE, dir);
                case 7: return mk_act(-dir, 1, A_NONE, dir);
                case 8: return (E.en >= cf.en_bar && E.scd == 0) ? mk_act(0, 0, A_SKILL, dir) : mk_act(dir, 0, A_NONE, dir);
                case 9: return (E.en >= 3 * cf.en_bar) ? mk_act(0, 0, A_SUPER, dir) : mk_act(dir, 0, A_NONE, dir);
                case 10: return (gr && dy > 700 && dx < 2200) ? mk_act(0, 1, A_HEAVY, dir) : mk_act(0, 0, A_HEAVY, dir);
                case 11: return mk_act(-dir, 0, A_NONE, dir);
                case 14: return (!gr) ? mk_act(0, -1, A_HEAVY, dir) : mk_act(0, 0, A_HEAVY, dir);
                default: return om[e].continuation(g, e, tg, 0);
            }
        }
        if (htag == 2 && gr) return mk_act(0, 0, A_GUARD, dir);
        if (htag == 11) return mk_act(-dir, 0, A_NONE, dir);
        return om[e].continuation(g, e, tg, (htag == 1 || htag == 4 || htag == 10 || htag == 14) ? 2 : (htag == 2 ? 3 : 0));
    }

    // ★ v5 精细状态一致性匹配：加入 f/len/vx/vy/face/tprot
    double state_mismatch(const Player& sim, const Player& real) const {
        double err = 0.0;
        err += iabs(sim.x - real.x) * 0.008;
        err += iabs(sim.y - real.y) * 0.010;
        if (sim.st != real.st) err += 75.0;
        if (sim.hp != real.hp) err += 150.0 + iabs(sim.hp - real.hp) * 1.2;
        if (sim.gd != real.gd) err += 40.0 + iabs(sim.gd - real.gd) * 0.3;
        if (sim.en != real.en) err += 35.0 + iabs(sim.en - real.en) * 0.08;
        if (sim.hit != real.hit) err += 140.0;
        if (sim.combo != real.combo) err += 60.0;
        if (sim.plat != real.plat) err += 25.0;
        return err;
    }

    void build_belief(const Obs& o, int focus, int threat, std::vector<Hyp>& out) const {
        out.clear();
        const i64 td = imax(0, o.t - gi.cf.delay);
        const Game base = build_base_delayed(o);
        const int steps = (int)(o.t - td);
        const int n = gi.n;
        const int me = gi.seat;

        const int primary = (threat >= 0 && manhattan(o.me(), o.p[threat]) <= 3600) ? threat : focus;
        if (steps <= 0 || primary < 0) {
            Hyp h; h.g = base; h.w = 1.0; out.push_back(std::move(h)); return;
        }

        // 寻找第二近的威胁敌（多人局）
        int second_e = -1;
        i64 sd_best = 3500;
        if (n >= 3) {
            for (int j = 0; j < n; ++j) {
                if (j == primary || o.ally(j) || !o.alive(j)) continue;
                i64 d = manhattan(base.p[j], base.p[me]);
                if (d < sd_best) { sd_best = d; second_e = j; }
            }
        }

        const Player& ef = base.p[primary];
        const bool primary_can_branch = (ef.st == S_IDLE || ef.st == S_GUARD || ef.st == S_HIT || ef.st == S_GSTUN ||
                                         ef.st == S_LAND || ef.st == S_GETUP || ef.st == S_AIRHIT || ef.st == S_PULLED ||
                                         (ef.len > 0 && ef.len - ef.f < steps));

        struct CandH { int tag; int tag2; double prior; };
        std::vector<CandH> hs;
        if (!primary_can_branch) {
            hs.push_back({0, 0, 1.0});
            if (second_e >= 0) {
                hs.push_back({0, 1, 0.35});
                hs.push_back({0, 8, 0.15});
            }
        } else {
            const Player& me_td = base.p[me];
            const i64 dx = iabs(ef.x - me_td.x), dy = ef.y - me_td.y;
            int ctx = CTX_MID;
            if (ef.st == S_HIT || ef.st == S_GSTUN || ef.st == S_GETUP || ef.st == S_LAND) ctx = CTX_WAKE;
            else if (ef.plat >= -1 && me_td.plat == -2 && dy < -900 && dx <= 2800) ctx = CTX_ANTIAIR;
            else if (dx <= 1850 && iabs(dy) <= 1600) ctx = CTX_CLOSE;
            else if (dx > 6500) ctx = CTX_FAR;

            const OppModel& m = om[primary];
            const bool is_duel = (n == 2);
            hs.push_back({0, 0, 0.22});
            if (dx <= 2650 && iabs(dy) <= 2200) {
                hs.push_back({1, 0, m.prob(ctx, OI_L1) + 0.08});
                hs.push_back({2, 0, m.prob(ctx, OI_GUARD) + 0.05});
                hs.push_back({3, 0, m.prob(ctx, OI_THROW) + 0.04});
                hs.push_back({10, 0, m.prob(ctx, OI_HEAVY) + m.prob(ctx, OI_UPPER) + 0.04});
                if (is_duel) {
                    hs.push_back({12, 0, m.prob(ctx, OI_L1) * 0.5 + 0.03});
                    hs.push_back({13, 0, m.prob(ctx, OI_GUARD) * 0.5 + 0.02});
                }
                if (ef.plat == -2 && dy > 200) hs.push_back({14, 0, m.prob(ctx, OI_SLAM) + 0.06});
            }
            if (ef.dcd == 0 && (is_duel || dx <= 5200)) {
                hs.push_back({4, 0, m.prob(ctx, OI_DASH_IN) + 0.03});
                hs.push_back({5, 0, m.prob(ctx, OI_DASH_OUT) + 0.03});
            }
            if (is_duel || dx <= 4500) {
                hs.push_back({6, 0, m.prob(ctx, OI_JUMP_IN) + 0.02});
                hs.push_back({11, 0, m.prob(ctx, OI_WALK_OUT) + 0.02});
            }
            if (ef.en >= gi.cf.en_bar && ef.scd == 0) hs.push_back({8, 0, m.prob(ctx, OI_SKILL) + 0.06});
            if (ef.en >= 3 * gi.cf.en_bar) hs.push_back({9, 0, m.prob(ctx, OI_SUPER) + 0.04});
            if (second_e >= 0) {
                hs.push_back({1, 1, 0.09});
                hs.push_back({0, 1, 0.08});
            }
        }

        size_t max_h = (n == 2) ? 14 : (n <= 4 ? 9 : 6);
        if (hs.size() > max_h) {
            std::sort(hs.begin() + 1, hs.end(), [](const CandH& a, const CandH& b) { return a.prior > b.prior; });
            hs.resize(max_h);
        }

        double best_err = 1e18;
        std::vector<Hyp> all;
        all.reserve(hs.size());
        for (const auto& ch : hs) {
            Game g = base;
            g.keep_hist = false;
            int free_steps_p = 0, free_steps_s2 = 0;
            for (int s = 0; s < steps; ++s) {
                const i64 tk = td + s;
                const HistRec& hr = hist[(size_t)(tk & 31)];
                Action acts[MAXP];
                const bool p_free = (g.p[primary].st == S_IDLE || g.p[primary].st == S_GUARD);
                const bool s2_free = (second_e >= 0 && (g.p[second_e].st == S_IDLE || g.p[second_e].st == S_GUARD));
                for (int j = 0; j < n; ++j) {
                    if (j == me) acts[j] = (hr.valid && hr.t == tk) ? hr.my_act : Action();
                    else if (o.ally(j)) acts[j] = (hr.valid && hr.t == tk) ? hr.inferred_ally_act[j] : Action();
                    else if (j == primary) acts[j] = enemy_hyp_action(g, j, ch.tag, free_steps_p, me);
                    else if (j == second_e) acts[j] = enemy_hyp_action(g, j, ch.tag2, free_steps_s2, me);
                    else acts[j] = om[j].continuation(g, j, g.nearest(j), 0);
                }
                if (p_free) ++free_steps_p;
                if (s2_free) ++free_steps_s2;
                g.step(acts);
            }
            double err = state_mismatch(g.p[me], o.me());
            for (int j = 0; j < n; ++j) {
                if (j != me && o.ally(j) && o.alive(j)) err += state_mismatch(g.p[j], o.p[j]) * 0.25;
            }
            g.p[me] = o.me();
            for (int j = 0; j < n; ++j) if (j != me && o.ally(j)) g.p[j] = o.p[j];
            Obj kept[MAXOBJ]; int kn = 0;
            for (int k = 0; k < g.no && kn < MAXOBJ; ++k) if (!o.ally((int)g.o[k].owner)) kept[kn++] = g.o[k];
            for (const Obj& w : o.objs) if (o.ally((int)w.owner) && kn < MAXOBJ) kept[kn++] = w;
            g.no = kn;
            for (int k = 0; k < kn; ++k) g.o[k] = kept[k];

            if (err < best_err) best_err = err;
            Hyp h; h.g = std::move(g); h.err = err; h.w = ch.prior; h.primary_tag = ch.tag;
            all.push_back(std::move(h));
        }

        double wsum = 0.0;
        for (auto& h : all) {
            double diff = h.err - best_err;
            double like = std::exp(-diff * 0.20);
            if (diff > 30.0) like *= 0.01;
            h.w *= like;
            wsum += h.w;
        }
        if (wsum < 1e-12) { out.push_back(std::move(all[0])); out[0].w = 1.0; return; }
        for (auto& h : all) { h.w /= wsum; if (h.w >= 0.025) out.push_back(std::move(h)); }
        if (out.empty()) { out.push_back(std::move(all[0])); out[0].w = 1.0; return; }
        std::sort(out.begin(), out.end(), [](const Hyp& a, const Hyp& b) { return a.w > b.w; });
        size_t keep_k = (n == 2) ? 7 : (n <= 4 ? 5 : 4);
        if (out.size() > keep_k) out.resize(keep_k);
        double ws2 = 0.0;
        for (const auto& h : out) ws2 += h.w;
        for (auto& h : out) h.w /= ws2;
    }

    bool ally_in_danger_of_move(const Obs& o, const Game& rep_g, int act) const {
        if (!o.grouped) return false;
        const Player& me = o.me();
        const int sk = (int)me.skill;
        for (int j = 0; j < gi.n; ++j) {
            if (j == gi.seat || !o.ally(j) || !o.alive(j)) continue;
            const Player& A = rep_g.p[j];
            const i64 dx_s = (A.x - me.x) * me.face;
            const i64 dy = A.y - me.y;
            if (act == A_SKILL) {
                if (sk == K_WAVE && dx_s > 0 && dx_s < 8500 && iabs(dy) < 1200) return true;
                if (sk == K_CHAIN && dx_s > 0 && dx_s < 10500 && dy > -1400 && dy < 1800) return true;
                if (sk == K_MINE && iabs(A.x - (me.x + me.face * 400)) < 1100 && iabs(dy) < 900) return true;
                if (sk == K_RUSH && dx_s > -200 && dx_s < 7500 && iabs(dy) < 1400) return true;
            } else if (act == A_SUPER) {
                if (sk == K_WAVE && dx_s > -200 && dy > -1600 && dy < 1800) return true;
                if (sk == K_CHAIN && dx_s > 0 && dx_s < 13500 && dy > -1400 && dy < 1800) return true;
                if (sk == K_MINE) {
                    if (dx_s > -1500 && dx_s < 11000 && iabs(dy) < 2300) return true;
                    for (const Obj& w : o.objs) {
                        if (w.kind == O_MINE && w.owner == gi.seat &&
                            iabs(A.x - w.x) <= gi.cf.mv[M_MINE].rng + 800 &&
                            A.y >= w.y - 350 && A.y <= w.y + 1550) return true;
                    }
                }
            } else if (act == A_LIGHT || act == A_HEAVY) {
                if (dx_s > -100 && dx_s < 1650 && iabs(dy) < 1600) return true;
            }
        }
        return false;
    }

    bool sim_combo_dmg(const Game& start_g, int victim, const std::vector<Action>& seq, int max_steps,
                       i64& out_dmg, bool& out_ko, bool& out_ff, bool& out_hit_last) const {
        Game g = start_g; g.keep_hist = false;
        const int me_i = gi.seat;
        i64 hp0 = g.p[victim].hp;
        i64 ally_hp0[MAXP] = {};
        for (int j = 0; j < gi.n; ++j) if (j != me_i && gi.team_of(j) == gi.team_of(me_i)) ally_hp0[j] = g.p[j].hp;
        i64 prev_my_hit = g.p[me_i].hit;
        bool last_hit = false;
        for (int s = 0; s < max_steps && !g.over; ++s) {
            Action acts[MAXP];
            for (int j = 0; j < gi.n; ++j) {
                if (j == me_i) acts[j] = (s < (int)seq.size()) ? seq[s] : Action();
                else if (j == victim) acts[j] = Action();
            }
            if ((g.p[victim].st == S_IDLE || g.p[victim].st == S_GUARD) && g.ground(g.p[victim]))
                acts[victim] = mk_act(0, 0, A_GUARD, g.p[me_i].x >= g.p[victim].x ? 1 : -1);
            g.step(acts);
            if (g.p[me_i].hit == 1 && prev_my_hit == 0) last_hit = true;
            prev_my_hit = g.p[me_i].hit;
        }
        out_dmg = hp0 - g.p[victim].hp;
        out_ko = (g.p[victim].hp <= 0 || g.p[victim].st == S_KO);
        out_ff = false;
        for (int j = 0; j < gi.n; ++j) {
            if (j != me_i && gi.team_of(j) == gi.team_of(me_i) && g.p[j].hp < ally_hp0[j]) { out_ff = true; break; }
        }
        out_hit_last = last_hit;
        return out_dmg > 0;
    }

    bool try_confirm_combo(const Obs& o, const Game& rep_g, int focus, int threat, Action& out_a) const {
        const Player& me = o.me();
        const Config& cf = gi.cf;
        const bool gr = me.plat >= -1;
        const int ref_e = (threat >= 0 && manhattan(rep_g.p[threat], me) < manhattan(rep_g.p[focus], me)) ? threat : focus;
        const i64 dir = rep_g.p[ref_e].x >= me.x ? 1 : -1;

        if (me.st == S_UPPER && me.hit == 1 && me.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a) {
            out_a = mk_act(dir, 1, A_NONE, dir);
            return true;
        }
        if (!rep_g.can_cancel(me)) return false;

        // 被挡确认：HEAVY/UPPER -> 不可逃脱 K_CHAIN/XCHAIN/XWAVE；L1/L2 -> K_RUSH 破防必杀！
        if (me.hit == 2) {
            int best_v = -1;
            for (int j = 0; j < gi.n; ++j) {
                if (!o.ally(j) && rep_g.alive(j) && rep_g.p[j].st == S_GSTUN && manhattan(rep_g.p[j], me) <= 2500) {
                    if (best_v < 0 || manhattan(rep_g.p[j], me) < manhattan(rep_g.p[best_v], me)) best_v = j;
                }
            }
            if (best_v >= 0) {
                const Player& V = rep_g.p[best_v];
                const i64 gfl = frames_left(V);
                if (me.st == S_HEAVY || me.st == S_UPPER) {
                    if (me.en >= 3 * cf.en_bar && (gr || rep_g.skill_air_ok((int)me.skill, true))) {
                        if ((me.skill == K_CHAIN && gfl >= cf.mv[M_XCHAIN].s + 1) ||
                            (me.skill == K_WAVE && gfl >= cf.mv[M_XWAVE].s + 1)) {
                            if (!(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
                                i64 dsup = 0; bool ko = false, ff = false, hl = false;
                                sim_combo_dmg(rep_g, best_v, {mk_act(0, 0, A_SUPER, 0)}, 42, dsup, ko, ff, hl);
                                if (!ff && dsup >= 180) { out_a = mk_act(0, 0, A_SUPER, 0); return true; }
                            }
                        }
                    }
                    if (me.skill == K_CHAIN && me.en >= cf.en_bar && me.scd == 0 && gfl >= cf.mv[M_CHAIN].s + 1) {
                        if (!(o.grouped && ally_in_danger_of_move(o, rep_g, A_SKILL))) {
                            out_a = mk_act(0, 0, A_SKILL, 0); return true;
                        }
                    }
                }
                // ★ v5：对手防值 <= 300 时，L1/L2 被挡秒接 K_RUSH（防了必破防 50 帧，不防吃 140 伤！）
                if (gr && (me.st == S_L1 || me.st == S_L2) && me.skill == K_RUSH &&
                    me.en >= cf.en_bar && me.scd == 0 && V.gd <= cf.mv[M_RUSH].gd + 20) {
                    if (!(o.grouped && ally_in_danger_of_move(o, rep_g, A_SKILL))) {
                        out_a = mk_act(0, 0, A_SKILL, 0); return true;
                    }
                }
            }
            return false;
        }

        if (me.hit != 1) return false;

        int best_v = -1; i64 bd = 2400;
        for (int j = 0; j < gi.n; ++j) {
            if (!o.ally(j) && rep_g.alive(j) && (hurt_state(rep_g.p[j].st) || rep_g.p[j].st == S_DOWN)) {
                i64 d = manhattan(rep_g.p[j], me);
                if (d < bd) { bd = d; best_v = j; }
            }
        }
        if (best_v < 0) return false;

        if (me.st == S_L1) {
            i64 dmg_l2 = 0; bool ko = false, ff = false, hl = false;
            sim_combo_dmg(rep_g, best_v, {mk_act(0, 0, A_LIGHT, 0)}, 8, dmg_l2, ko, ff, hl);
            if (dmg_l2 > 0 && !ff) { out_a = mk_act(0, 0, A_LIGHT, 0); return true; }
            if (me.en >= 3 * cf.en_bar && (gr || rep_g.skill_air_ok((int)me.skill, true)) &&
                !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
                i64 dsup = 0; bool k2 = false, f2 = false, h2 = false;
                sim_combo_dmg(rep_g, best_v, {mk_act(0, 0, A_SUPER, 0)}, 40, dsup, k2, f2, h2);
                if (dsup >= 140 && !f2) { out_a = mk_act(0, 0, A_SUPER, 0); return true; }
            }
            out_a = mk_act(0, 0, A_LIGHT, 0);
            return true;
        }

        if (me.st == S_L2) {
            struct Opt { Action a; double sc; };
            std::vector<Opt> opts;
            auto try_opt = [&](const Action& a, int steps, double bonus) {
                i64 dmg = 0; bool ko = false, ff = false, hl = false;
                if (!sim_combo_dmg(rep_g, best_v, {a}, steps, dmg, ko, ff, hl)) return;
                if (ff && o.grouped) return;
                opts.push_back({a, (double)dmg + (ko ? 420.0 : 0.0) + bonus});
            };

            if (me.en >= 3 * cf.en_bar && (gr || rep_g.skill_air_ok((int)me.skill, true)) &&
                !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
                i64 dmg = 0; bool ko = false, ff = false, hl = false;
                sim_combo_dmg(rep_g, best_v, {mk_act(0, 0, A_SUPER, 0)}, 42, dmg, ko, ff, hl);
                if (!ff && (ko || dmg >= 155)) {
                    double bonus = ko ? 520.0 : (dmg >= 200 ? 15.0 : -30.0);
                    opts.push_back({mk_act(0, 0, A_SUPER, 0), (double)dmg + (ko ? 420.0 : 0.0) + bonus});
                }
            }
            if (gr && me.skill == K_RUSH && me.en >= cf.en_bar && me.scd == 0) {
                i64 dr = 0; bool kr = false, fr = false, hlr = false;
                sim_combo_dmg(rep_g, best_v, {mk_act(0, 0, A_SKILL, 0)}, 22, dr, kr, fr, hlr);
                if (!fr && (kr || me.en < 1800)) try_opt(mk_act(0, 0, A_SKILL, 0), 22, kr ? 300.0 : -45.0);
            }
            if (gr) {
                try_opt(mk_act(0, 0, A_HEAVY, 0), 16, 12.0);
                int other_near = 0;
                for (int j = 0; j < gi.n; ++j) if (j != best_v && !o.ally(j) && rep_g.alive(j) && manhattan(rep_g.p[j], me) < 3000) ++other_near;
                if (other_near == 0) {
                    Game g = rep_g; g.keep_hist = false;
                    i64 hp0 = g.p[best_v].hp;
                    const int me_i = gi.seat;
                    for (int s = 0; s < 38 && !g.over; ++s) {
                        Action acts[MAXP];
                        const Player& mp = g.p[me_i];
                        const Player& vp = g.p[best_v];
                        if (s == 0) acts[me_i] = mk_act(0, 1, A_HEAVY, 0);
                        else if (mp.st == S_UPPER && mp.hit == 1 && mp.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a)
                            acts[me_i] = mk_act(vp.x >= mp.x ? 1 : -1, 1, A_NONE, vp.x >= mp.x ? 1 : -1);
                        else if (g.can_cancel(mp) && mp.st == S_AIRL && mp.hit == 1)
                            acts[me_i] = mk_act(0, 0, A_HEAVY, 0);
                        else if (mp.plat == -2 && mp.st == S_IDLE && iabs(vp.x - mp.x) < 1100 && iabs(vp.y - mp.y) < 1300 && vp.st == S_AIRHIT)
                            acts[me_i] = mk_act(0, 0, A_LIGHT, vp.x >= mp.x ? 1 : -1);
                        else if (mp.plat == -2 && mp.st == S_IDLE)
                            acts[me_i] = mk_act(vp.x >= mp.x ? 1 : -1, 0, A_NONE, vp.x >= mp.x ? 1 : -1);
                        if ((vp.st == S_IDLE || vp.st == S_GUARD) && g.ground(vp))
                            acts[best_v] = mk_act(0, 0, A_GUARD, mp.x >= vp.x ? 1 : -1);
                        g.step(acts);
                    }
                    i64 dmg = hp0 - g.p[best_v].hp;
                    bool ko = (g.p[best_v].hp <= 0);
                    if (dmg >= 100 || ko) opts.push_back({mk_act(0, 1, A_HEAVY, 0), (double)dmg + (ko ? 420.0 : 0.0) - 4.0});
                }
            }
            try_opt(mk_act(0, 0, A_LIGHT, 0), 14, 0.0);
            if (!opts.empty()) {
                std::sort(opts.begin(), opts.end(), [](const Opt& a, const Opt& b) { return a.sc > b.sc; });
                out_a = opts[0].a; return true;
            }
            out_a = mk_act(0, 0, A_LIGHT, 0);
            return true;
        }

        if (me.st == S_AIRL) {
            i64 dh = 0, ds = 0; bool kh = false, fh = false, hlh = false, ks = false, fs = false, hls = false;
            sim_combo_dmg(rep_g, best_v, {mk_act(0, 0, A_HEAVY, 0)}, 14, dh, kh, fh, hlh);
            sim_combo_dmg(rep_g, best_v, {mk_act(0, -1, A_HEAVY, 0)}, 20, ds, ks, fs, hls);
            if (me.en >= 3 * cf.en_bar && rep_g.skill_air_ok((int)me.skill, true) &&
                !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
                i64 dsup = 0; bool k2 = false, f2 = false, h2 = false;
                sim_combo_dmg(rep_g, best_v, {mk_act(0, 0, A_SUPER, 0)}, 40, dsup, k2, f2, h2);
                if (!f2 && (k2 || dsup >= 165)) { out_a = mk_act(0, 0, A_SUPER, 0); return true; }
            }
            if (ds > dh + 10 && !fs) { out_a = mk_act(0, -1, A_HEAVY, 0); return true; }
            if (dh > 0 && !fh) { out_a = mk_act(0, 0, A_HEAVY, 0); return true; }
            return false;
        }
        return false;
    }

    // 精确惩戒：新增 XMINE 遥控多杀引爆 + 3 格大招远距确反（XRUSH/XCHAIN/XWAVE）
    bool try_punish(const Obs& o, const std::vector<Hyp>& belief, Action& out_a) const {
        const Player& me = o.me();
        const Config& cf = gi.cf;
        if ((me.st != S_IDLE && me.st != S_GUARD) || belief.empty()) return false;
        const Game& rep_g = belief[0].g;
        const bool gr = me.plat >= -1;

        // 优先：若带地雷且有 3 格能量，检查场上是否有 2 个以上敌人同时踩在自己地雷爆轰圈内（无友伤）！
        if (gr && me.skill == K_MINE && me.en >= 3 * cf.en_bar &&
            !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
            int hits_n = 0;
            int lined_n = 0;
            i64 my_sy = rep_g.surface_y(me.x, me.y);
            i64 dir_cnt_pos = 0, dir_cnt_neg = 0;
            for (int e = 0; e < gi.n; ++e) {
                if (o.ally(e) || !o.alive(e) || rep_g.invul(rep_g.p[e])) continue;
                const Player& E = rep_g.p[e];
                for (const Obj& w : o.objs) {
                    if (w.kind == O_MINE && w.owner == gi.seat &&
                        iabs(E.x - w.x) <= cf.mv[M_MINE].rng + 650 &&
                        E.y >= w.y - 250 && E.y <= w.y + 1450) {
                        ++hits_n; break;
                    }
                }
                if (iabs(E.y - my_sy) <= 1800) {
                    i64 ddx = E.x - me.x;
                    if (ddx >= 900 && ddx <= 8500) ++dir_cnt_pos;
                    else if (ddx <= -900 && ddx >= -8500) ++dir_cnt_neg;
                }
            }
            lined_n = (int)imax(dir_cnt_pos, dir_cnt_neg);
            if (hits_n >= 2) { out_a = mk_act(0, 0, A_SUPER, me.face); return true; }
            if (gi.boss() == gi.seat && lined_n >= 2 && (hits_n >= 1 || me.hp < gi.max_hp(gi.seat) * 3 / 4)) {
                out_a = mk_act(0, 0, A_SUPER, dir_cnt_pos >= dir_cnt_neg ? 1 : -1); return true;
            }
            if (gi.boss() == gi.seat && hits_n >= 1 && me.en >= 3 * cf.en_bar && me.scd > 0) {
                out_a = mk_act(0, 0, A_SUPER, me.face); return true;
            }
        }

        int best_e = -1; i64 best_rem = 0, best_d = 1e18;
        for (int e = 0; e < gi.n; ++e) {
            if (o.ally(e) || !o.alive(e)) continue;
            const Player& F = rep_g.p[e];
            if (rep_g.invul(F) || rep_g.stance(F) != 0) continue;
            i64 rem = 0;
            if (F.st == S_PULLED && F.sub == 1 && F.lk == gi.seat) rem = frames_left(F);
            else if (F.st == S_BREAK) rem = frames_left(F);
            else if (o.p[e].st == S_SUPER && o.p[e].sub == 2) rem = frames_left(o.p[e]) - cf.delay;
            else if (o.p[e].st == S_THROW || o.p[e].st == S_HEAVY || o.p[e].st == S_UPPER ||
                     o.p[e].st == S_L3 || o.p[e].st == S_SKILL) {
                if (o.p[e].hit == 0 && frames_left(o.p[e]) - cf.delay >= 8) rem = frames_left(o.p[e]) - cf.delay;
            }
            if (rem < 6) continue;
            i64 d = manhattan(me, F);
            if (d < best_d) { best_d = d; best_e = e; best_rem = rem; }
        }
        if (best_e < 0) return false;
        const Player& F = rep_g.p[best_e];
        const i64 dx = iabs(F.x - me.x), dy = F.y - me.y;
        const i64 dir = F.x >= me.x ? 1 : -1;

        if (gr && me.skill == K_MINE && me.en >= 3 * cf.en_bar &&
            !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
            for (const Obj& w : o.objs) {
                if (w.kind == O_MINE && w.owner == gi.seat &&
                    iabs(F.x - w.x) <= cf.mv[M_MINE].rng + 650 && F.y >= w.y - 250 && F.y <= w.y + 1400) {
                    out_a = mk_act(0, 0, A_SUPER, dir); return true;
                }
            }
        }
        if (!gr && dx <= 1050 && dy <= -300 && dy >= -3600) { out_a = mk_act(0, -1, A_HEAVY, dir); return true; }
        if (gr && dx <= 1300 && iabs(dy) <= 450 && !(o.grouped && ally_in_danger_of_move(o, rep_g, A_LIGHT))) {
            out_a = mk_act(0, 0, A_LIGHT, dir); return true;
        }
        // ★ v5：3 格大招远距确反（只在自动目标就是 best_e 时触发！）
        if (me.en >= 3 * cf.en_bar && best_rem >= 13 && F.plat >= -1 && rep_g.nearest(gi.seat) == best_e &&
            (gr || rep_g.skill_air_ok((int)me.skill, true)) &&
            !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
            if (me.skill == K_RUSH && gr && dx > 1300 && dx <= 8800 && iabs(dy) <= 900) {
                out_a = mk_act(0, 0, A_SUPER, dir); return true;
            }
            if (me.skill == K_CHAIN && dx > 1300 && dx <= 12000 && dy <= 1600 && dy >= -1200) {
                out_a = mk_act(0, 0, A_SUPER, dir); return true;
            }
            if (me.skill == K_WAVE && gr && dx > 1300 && iabs(dy) <= 1200 && best_rem >= 14) {
                out_a = mk_act(0, 0, A_SUPER, dir); return true;
            }
        }
        if (gr && best_rem >= 13 && dx > 1300 && dx <= 3800 && iabs(dy) <= 450 && me.dcd == 0) {
            out_a = mk_act(dir, 0, A_DASH, dir); return true;
        }
        if (gr && best_rem >= 12 && me.skill == K_RUSH && me.en >= cf.en_bar && me.scd == 0 &&
            dx > 1300 && dx <= 6800 && iabs(dy) <= 1200 && !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SKILL))) {
            out_a = mk_act(0, 0, A_SKILL, dir); return true;
        }
        if (best_rem >= 14 && me.skill == K_BLINK && me.en >= cf.en_bar && me.scd == 0 &&
            dx > 1500 && manhattan(me, F) <= cf.mv[M_BLINK].x1 - 300) {
            out_a = mk_act(0, 0, A_SKILL, dir); return true;
        }
        return false;
    }

    // ★ v5 修复：补齐 XBLINK/XWAVE/XMINE rem==4 空窗漏洞 + 全技能迎面气功波反应！
    bool check_fast_defense(const Obs& o, const Game& rep_g, Action& out_a) const {
        const Player& me = o.me();
        const Config& cf = gi.cf;
        if (me.st != S_IDLE && me.st != S_GUARD) return false;
        const bool gr = me.plat >= -1;
        const i64 d = gi.cf.delay;

        // 0. 迎面气功波反应（全技能适用！）
        for (const Obj& w : rep_g.o) {
            if (w.kind != O_WAVE || w.owner == gi.seat || (o.grouped && o.ally((int)w.owner) && !cf.ff)) continue;
            i64 wdx = (me.x - w.x) * isign(w.vx);
            if (wdx <= 0 || iabs(w.y - (me.y + 1000)) > 1050) continue;
            if (gr && me.skill == K_COUNTER && me.en >= cf.en_bar && me.scd == 0 && wdx <= 2100) {
                out_a = mk_act(0, 0, A_SKILL, isign(-w.vx)); return true;
            }
            if (wdx <= 1500 && gr && me.gd > 360) {
                out_a = mk_act(0, 0, A_GUARD, isign(-w.vx)); return true;
            }
            if (wdx <= 1900 && gr && me.gd <= 360) {
                out_a = mk_act(0, 1, A_NONE, isign(-w.vx)); return true;
            }
        }

        // 1. 防大招（含 rem==4 锁控防误出招！）
        for (int e = 0; e < gi.n; ++e) {
            if (o.ally(e) || !o.alive(e)) continue;
            const Player& E = o.p[e];
            if (E.st != S_SUPER) continue;
            const int mk = M_XBLINK + (int)E.skill;
            const MoveData& m = cf.mv[mk];
            const i64 actual_f = E.f + d;
            const i64 dx = iabs(E.x - me.x), dy = me.y - E.y;
            const i64 dir_to_e = E.x >= me.x ? 1 : -1;

            if (E.skill == K_BLINK) {
                const i64 rem = (m.s + 1) - actual_f;
                if (rem < 0 || rem > 4 || dx > m.rng + 800) continue;
                if (rem == 4 || rem == 3) {
                    // 绝不在这 1~2 帧乱出招锁死硬直！远边缘直接向外走脱离 7m，否则稳守待第 rem<=2 帧冲刺
                    if (dx >= 5900) out_a = mk_act(-dir_to_e, 0, A_NONE, dir_to_e);
                    else if (gr) out_a = mk_act(0, 0, A_GUARD, dir_to_e);
                    else out_a = mk_act(-dir_to_e, 0, A_NONE, dir_to_e);
                    return true;
                }
                if (me.skill == K_COUNTER && me.en >= 3 * cf.en_bar && gr) {
                    out_a = mk_act(0, 0, A_SUPER, dir_to_e); return true;
                }
                if (gr && me.dcd == 0) {
                    out_a = mk_act(-dir_to_e, 0, A_DASH, dir_to_e); return true;
                }
                if (me.skill == K_BLINK && me.en >= cf.en_bar && me.scd == 0) {
                    out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                }
                if (me.skill == K_COUNTER && me.en >= cf.en_bar && me.scd == 0 && gr) {
                    out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                }
                if (me.en >= 3 * cf.en_bar && (gr || rep_g.skill_air_ok((int)me.skill, true))) {
                    out_a = mk_act(0, 0, A_SUPER, dir_to_e); return true;
                }
                if (!gr && dx >= 4600) {
                    out_a = mk_act(-dir_to_e, (!me.jumps && me.jt >= cf.jump2_gap) ? 1 : 0, A_NONE, dir_to_e);
                    return true;
                }
            } else if (E.skill == K_WAVE) {
                const i64 rem = (m.s + 1) - actual_f;
                const bool in_front = (me.x - E.x) * E.face >= -200;
                const bool in_y = (me.y <= E.y + m.y1 + 250) && (me.y + cf.body_h >= E.y + m.y0 - 200);
                if (!in_front || !in_y || rem < -16 || rem > 5) continue;
                if (gr && me.dcd == 0 && dx < 2400 && rem <= 3) { out_a = mk_act(dir_to_e, 0, A_DASH, dir_to_e); return true; }
                if (me.skill == K_BLINK && me.en >= cf.en_bar && me.scd == 0 && dx <= cf.mv[M_BLINK].x1) {
                    out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                }
                if (me.plat >= 0 && me.y >= E.y + m.y0) { out_a = mk_act(-dir_to_e, -1, A_NONE, dir_to_e); return true; }
                if (gr) { out_a = mk_act(0, 1, A_NONE, dir_to_e); return true; }
                if (!me.jumps && me.jt >= cf.jump2_gap) { out_a = mk_act(0, 1, A_NONE, dir_to_e); return true; }
            } else if (E.skill == K_RUSH) {
                const i64 rem = (m.s + 1) - actual_f;
                const bool in_front = (me.x - E.x) * E.face >= -300 && dx <= 9800;
                const bool in_y = (me.y <= E.y + m.y1 + 150) && (me.y + cf.body_h >= E.y + m.y0 - 150);
                if (!in_front || !in_y || rem < -10 || rem > 4) continue;
                if (me.skill == K_COUNTER && me.en >= 3 * cf.en_bar && gr) {
                    out_a = mk_act(0, 0, A_SUPER, dir_to_e); return true;
                }
                if (me.skill == K_COUNTER && me.en >= cf.en_bar && me.scd == 0 && gr) {
                    out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                }
                if (gr && me.dcd == 0 && rem <= 2) { out_a = mk_act(dir_to_e, 0, A_DASH, dir_to_e); return true; }
                if (gr) { out_a = mk_act(-dir_to_e, 1, A_NONE, dir_to_e); return true; }
                if (!me.jumps && me.jt >= cf.jump2_gap) { out_a = mk_act(0, 1, A_NONE, dir_to_e); return true; }
            } else if (E.skill == K_CHAIN) {
                const i64 rem = (m.s + 1) - actual_f;
                const bool in_front = (me.x - E.x) * E.face >= -300 && dx <= m.rng + 1200;
                const bool in_y = (me.y <= E.y + m.y0 + 700) && (me.y + cf.body_h >= E.y + m.y0 - 700);
                if (!in_front || !in_y || rem < -10 || rem > 5) continue;
                if (me.skill == K_COUNTER && me.en >= 3 * cf.en_bar && gr) {
                    out_a = mk_act(0, 0, A_SUPER, dir_to_e); return true;
                }
                if (gr && me.dcd == 0 && rem <= 2) { out_a = mk_act(-dir_to_e, 0, A_DASH, dir_to_e); return true; }
                if (me.skill == K_BLINK && me.en >= cf.en_bar && me.scd == 0 && dx <= cf.mv[M_BLINK].x1) {
                    out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                }
                if (gr) { out_a = mk_act(-dir_to_e, 1, A_NONE, dir_to_e); return true; }
            } else if (E.skill == K_MINE) {
                const i64 rem = (m.s + 1) - actual_f;
                if (rem < -12 || rem > 5) continue;
                const bool in_front = (me.x - E.x) * E.face >= -500 && dx <= m.x0 + m.n * m.rng + 900;
                if (in_front && iabs(dy) <= 2200) {
                    if (gr) { out_a = mk_act(-dir_to_e, 1, A_NONE, dir_to_e); return true; }
                    if (!me.jumps && me.jt >= cf.jump2_gap) { out_a = mk_act(-dir_to_e, 1, A_NONE, dir_to_e); return true; }
                }
            }
        }

        // 2. 慢普通招（含反制 K_CHAIN / XWAVE 破防连！）
        if (gr) {
            for (int e = 0; e < gi.n; ++e) {
                if (o.ally(e) || !o.alive(e)) continue;
                const Player& E = o.p[e];
                const i64 actual_f = E.f + d;
                const i64 dx = iabs(E.x - me.x), dy = iabs(E.y - me.y);
                const i64 dir_to_e = E.x >= me.x ? 1 : -1;
                const bool trap_danger = (E.skill == K_CHAIN && E.en >= cf.en_bar && E.scd == 0) ||
                                         ((E.skill == K_CHAIN || E.skill == K_WAVE) && E.en >= 3 * cf.en_bar);

                if (E.st == S_HEAVY && actual_f >= 6 && actual_f <= cf.mv[M_HEAVY].s + cf.mv[M_HEAVY].a) {
                    const bool facing_me = (me.x - E.x) * E.face >= -200;
                    if (facing_me && dx <= cf.mv[M_HEAVY].x1 + cf.half_w + 180 && dy <= 1850) {
                        if (me.skill == K_COUNTER && me.en >= 3 * cf.en_bar && trap_danger) {
                            out_a = mk_act(0, 0, A_SUPER, dir_to_e); return true;
                        }
                        if (me.skill == K_COUNTER && me.en >= cf.en_bar && me.scd == 0) {
                            out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                        }
                        if (trap_danger || me.gd <= 360) {
                            if (me.dcd == 0) { out_a = mk_act(-dir_to_e, 0, A_DASH, dir_to_e); return true; }
                            if (me.skill == K_BLINK && me.en >= cf.en_bar && me.scd == 0) {
                                out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                            }
                            out_a = mk_act(-dir_to_e, 1, A_NONE, dir_to_e); return true;
                        }
                        out_a = mk_act(0, 0, A_GUARD, dir_to_e); return true;
                    }
                }
                if (E.st == S_SKILL && E.skill == K_RUSH && actual_f >= 6 && actual_f <= cf.mv[M_RUSH].s + cf.mv[M_RUSH].a) {
                    const bool facing_me = (me.x - E.x) * E.face >= -200;
                    if (facing_me && dx <= 7600 && dy <= 1800) {
                        if (me.skill == K_COUNTER && me.en >= cf.en_bar && me.scd == 0) {
                            out_a = mk_act(0, 0, A_SKILL, dir_to_e); return true;
                        }
                        if (me.gd <= 320 && me.dcd == 0) {
                            out_a = mk_act(dir_to_e, 0, A_DASH, dir_to_e); return true;
                        }
                        if (me.gd > 320) { out_a = mk_act(0, 0, A_GUARD, dir_to_e); return true; }
                    }
                }
            }
        }
        return false;
    }

    // 替身经济优化：避免过度交替身影响 3 格大招成型，同时防爆破/多敌围殴/锁链拉人
    bool should_burst(const Obs& o, const std::vector<Hyp>& belief) const {
        const Player& me = o.me();
        const Config& cf = gi.cf;
        if (!((me.st == S_HIT || me.st == S_AIRHIT || me.st == S_PULLED) && !me.kd &&
              me.en >= cf.en_bar && me.combo >= 1 && me.hp > 0))
            return false;
        if (me.st == S_PULLED) return true;
        const bool is_boss = (gi.boss() == gi.seat);
        const bool near_super = (me.en >= 2000 && me.en < 3 * cf.en_bar);
        const i64 low_hp = is_boss ? imax(220LL, gi.max_hp(gi.seat) / 5) : 165;
        if (me.hp <= low_hp && frames_left(me) >= 5) return true;

        bool enemy_super_threat = false, enemy_comboing = false, heavy_comboer = false;
        int near_e = 0;
        for (const auto& h : belief) {
            int ne = 0;
            for (int e = 0; e < gi.n; ++e) {
                if (o.ally(e) || !o.alive(e)) continue;
                const Player& E = h.g.p[e];
                if (manhattan(E, me) <= 2600) {
                    ++ne;
                    if (E.en >= 3 * cf.en_bar && (E.hit == 1 || E.st == S_L1 || E.st == S_L2)) enemy_super_threat = true;
                    if (is_attack(E.st) && E.hit == 1) enemy_comboing = true;
                    if (E.skill == K_RUSH || E.skill == K_CHAIN) heavy_comboer = true;
                }
            }
            if (ne > near_e) near_e = ne;
        }
        if (me.combo == 1) {
            if (enemy_super_threat && !near_super) return true;
            if (near_e >= 2 && me.st == S_HIT && frames_left(me) >= 8 && !near_super) return true;
            return false;
        }
        if (frames_left(me) <= 3 && !enemy_comboing) return false;
        if (near_super) return me.hp <= (is_boss ? 520 : 300) || enemy_super_threat || me.combo >= 3;
        if (enemy_super_threat || me.hp <= (is_boss ? 650 : 420) || near_e >= 2 || me.combo >= 3) return true;
        return enemy_comboing && heavy_comboer && me.en < 2000 && frames_left(me) >= 7;
    }

    Action my_rollout_policy(const Game& g, int focus, bool agg) const {
        const Config& cf = g.cf;
        const int me_i = gi.seat;
        const Player& P = g.p[me_i];
        if (P.st == S_KO) return Action();
        int nr = g.nearest(me_i);
        int tg = (nr >= 0 && manhattan(P, g.p[nr]) <= 2400) ? nr : ((focus >= 0 && g.alive(focus)) ? focus : nr);
        if (tg < 0) return Action();
        const Player& T = g.p[tg];
        const i64 dx = iabs(T.x - P.x), dy = T.y - P.y;
        const i64 dir = T.x >= P.x ? 1 : -1;
        const bool gr = g.ground(P);

        if (g.can_cancel(P)) {
            if (P.hit == 1) {
                if (P.st == S_L1) return mk_act(0, 0, A_LIGHT, 0);
                if (P.st == S_L2) {
                    if (P.en >= 3 * cf.en_bar && (gr || g.skill_air_ok((int)P.skill, true)) && dx < 1800)
                        return mk_act(0, 0, A_SUPER, 0);
                    if (P.skill == K_RUSH && P.en >= cf.en_bar && P.scd == 0 && gr && dx < 1700 && P.en < 1800)
                        return mk_act(0, 0, A_SKILL, 0);
                    if (gr && dx < 1600) return mk_act(0, 0, A_HEAVY, 0);
                    return mk_act(0, 0, A_LIGHT, 0);
                }
                if (P.st == S_AIRL) return mk_act(0, 0, A_HEAVY, 0);
            } else if (P.hit == 2) {
                if ((P.st == S_HEAVY || P.st == S_UPPER) && P.skill == K_CHAIN && P.en >= cf.en_bar && P.scd == 0)
                    return mk_act(0, 0, A_SKILL, 0);
                if (gr && (P.st == S_L1 || P.st == S_L2) && P.skill == K_RUSH && P.en >= cf.en_bar && P.scd == 0 && T.gd <= 330)
                    return mk_act(0, 0, A_SKILL, 0);
                if (P.st == S_L1 && agg) return mk_act(0, 0, A_LIGHT, 0);
                return Action();
            }
        }
        if (P.st == S_UPPER && P.hit == 1 && P.f > cf.mv[M_UPPER].s + cf.mv[M_UPPER].a)
            return mk_act(dir, 1, A_NONE, dir);
        if (P.st != S_IDLE && P.st != S_GUARD) return Action();

        if (g.stance(T) == 1 && gr && dx <= 1250 && iabs(dy) <= 400 && T.tprot == 0)
            return mk_act(dir, 0, A_THROW, dir);
        if (g.stance(T) != 0) return mk_act(0, 0, A_NONE, dir);

        if (gr && is_attack(T.st) && T.hit == 0 && dx <= 1700 && iabs(dy) <= 1850) {
            const int tm = attack_move(T.st);
            if (tm >= 0 && T.f <= cf.mv[tm].s + cf.mv[tm].a) {
                const bool trap = (T.st == S_HEAVY || T.st == S_UPPER) &&
                                  ((T.skill == K_CHAIN && T.en >= cf.en_bar && T.scd == 0) ||
                                   ((T.skill == K_CHAIN || T.skill == K_WAVE) && T.en >= 3 * cf.en_bar));
                if (!trap && P.gd >= 340) return mk_act(0, 0, A_GUARD, dir);
                if (P.dcd == 0) return mk_act(-dir, 0, A_DASH, dir);
            }
        }
        if (gr && dx <= 1350 && iabs(dy) <= 600 && (T.st == S_BREAK || (T.st == S_HIT && frames_left(T) >= 6) || (T.st == S_PULLED && T.sub == 1)))
            return mk_act(0, 0, A_LIGHT, dir);
        if (gr && dx <= 1200 && iabs(dy) <= 500 && agg && T.st != S_DOWN && T.st != S_GETUP) {
            if (T.st == S_GUARD && T.tprot == 0) return mk_act(dir, 0, A_THROW, dir);
            return mk_act(0, 0, A_LIGHT, dir);
        }
        if (!gr && dx <= 1100 && iabs(dy) <= 1300 && T.st == S_AIRHIT) return mk_act(0, 0, A_LIGHT, dir);
        if (gr && dx <= 1750 && iabs(dy) <= 1350 && !agg && P.gd >= 340) return mk_act(0, 0, A_GUARD, dir);
        return mk_act(dir, 0, A_NONE, dir);
    }

    double eval_game(const Game& g, const Obs& o_orig, int focus, int threat, const Player& me_start, const i64 hp_start[MAXP]) const {
        const Config& cf = g.cf;
        const int me_i = gi.seat;
        const Player& me = g.p[me_i];
        const int n = gi.n;
        const int boss = gi.boss();

        if (g.over) {
            if (cf.mode == 2) {
                if (g.winner_team == gi.team_of(me_i)) return 50000.0;
                if (g.winner_team < 0) return 0.0;
                return -50000.0;
            } else {
                if (g.winner == me_i) return 50000.0;
                if (me.st == S_KO) return -50000.0;
            }
        }

        double sc = 0.0;
        const double my_dhp = (double)(me.hp - hp_start[me_i]);
        const double self_hurt_w = (cf.mode == 1) ? 2.55 : (boss == me_i ? 1.55 : 2.15);
        sc += my_dhp * (my_dhp < 0 ? self_hurt_w : 1.5);
        if (me.st == S_KO || me.hp <= 0) sc -= 9000.0;

        int near_enemies = 0, alive_enemies = 0;
        for (int j = 0; j < n; ++j) {
            if (j == me_i) continue;
            const Player& P = g.p[j];
            const double dhp = (double)(P.hp - hp_start[j]);
            if (o_orig.ally(j)) {
                sc += dhp * 4.2;
                if (P.st == S_KO && o_orig.alive(j)) sc -= 7000.0;
            } else {
                if (P.hp > 0 && P.st != S_KO) ++alive_enemies;
                double w = (j == focus) ? 1.95 : (j == threat ? 1.65 : 1.40);
                if (boss == me_i && P.hp <= 0 && o_orig.alive(j)) sc += 3800.0;
                else if (cf.mode == 1 && P.hp <= 0 && o_orig.alive(j)) sc += 2900.0;
                else if (cf.mode == 2 && P.hp <= 0 && o_orig.alive(j)) sc += 2800.0;
                sc -= dhp * w;
                if (P.hp > 0 && manhattan(me, P) < 2800) ++near_enemies;
            }
        }

        sc += (me.en - me_start.en) * 0.13;
        if (me.en >= cf.en_bar && me_start.en < cf.en_bar) sc += 35.0;
        if (me.en >= 3 * cf.en_bar && me_start.en < 3 * cf.en_bar) sc += 95.0;
        if (me_start.en >= 1800 && me_start.en < 3 * cf.en_bar && me.en < me_start.en - 500) {
            double enemy_loss = 0;
            for (int j = 0; j < n; ++j) if (!o_orig.ally(j)) enemy_loss += (hp_start[j] - g.p[j].hp);
            if (enemy_loss < 70 && me.st != S_BURST) sc -= 45.0;
        }
        if (me_start.en >= 3 * cf.en_bar && me.en < cf.en_bar) {
            double enemy_loss = 0;
            for (int j = 0; j < n; ++j) if (!o_orig.ally(j)) enemy_loss += (hp_start[j] - g.p[j].hp);
            if (enemy_loss < 90 && !(me.st == S_SUPER && (me.sub == 3 || (me.skill == K_MINE && me.sub == 1 && me.f <= 24)))) sc -= 320.0;
        }
        for (int j = 0; j < n; ++j) if (!o_orig.ally(j) && g.alive(j)) sc -= (g.p[j].en - o_orig.p[j].en) * 0.04;

        // 防御值与破防危险感知
        sc += (me.gd - me_start.gd) * 0.14;
        if (me.gd < 340 && me.st == S_GUARD) sc -= 110.0;
        if (me.st == S_BREAK) sc -= 400.0;
        if (focus >= 0 && g.p[focus].st == S_BREAK) sc += 420.0;
        if (threat >= 0 && threat != focus && g.p[threat].st == S_BREAK) sc += 360.0;
        if (focus >= 0 && g.alive(focus) && g.p[focus].gd < 340) sc += 45.0;

        auto hurt_bonus = [&](const Player& P) -> double {
            switch (P.st) {
                case S_HIT: return -frames_left(P) * 9.0 - 45.0;
                case S_AIRHIT: return -145.0 - (P.kd ? 65.0 : 0.0);
                case S_PULLED: return -270.0;
                case S_LOCKED: return -420.0;
                case S_THROWN: return -210.0;
                case S_DOWN: return -60.0;
                case S_GETUP: return -20.0;
                case S_BREAK: return -380.0;
                case S_GSTUN: return -frames_left(P) * 3.0;
                case S_LAND: return -frames_left(P) * 7.0;
                case S_COUNTER: return 170.0;
                default: return 0.0;
            }
        };
        sc += hurt_bonus(me);

        auto recovery_penalty = [&](const Player& P, const Player& E) -> double {
            if (!busy_attacking(P) || P.hit == 1 || P.st == S_COUNTER || (P.st == S_SUPER && P.sub == 3)) return 0.0;
            i64 fl = frames_left(P);
            if (fl <= 0) return 0.0;
            i64 efl = (E.st == S_IDLE || E.st == S_GUARD) ? 0 : frames_left(E);
            if (E.st == S_DOWN) efl += cf.getup_t;
            i64 minus = fl - efl;
            if (minus <= 0) return 0.0;
            i64 d = manhattan(P, E);
            i64 threat_r = (E.skill == K_CHAIN && E.en >= cf.en_bar && E.scd == 0) ? 10500 :
                           ((E.skill == K_RUSH || E.skill == K_BLINK) && E.en >= cf.en_bar && E.scd == 0) ? 7200 : 3200;
            if (d > threat_r) return minus * 2.5;
            double pen = minus * (d <= 2000 ? 19.0 : 9.0);
            if (P.st == S_HEAVY || P.st == S_UPPER || P.st == S_THROW) pen += 55.0;
            if (P.st == S_SUPER && P.sub == 2) pen += 130.0;
            return pen;
        };

        double max_my_rec_pen = 0.0;
        for (int j = 0; j < n; ++j) {
            if (o_orig.ally(j) || !g.alive(j)) continue;
            double rp = recovery_penalty(me, g.p[j]);
            if (rp > max_my_rec_pen) max_my_rec_pen = rp;
        }
        sc -= max_my_rec_pen;

        if (focus >= 0 && g.alive(focus)) {
            const Player& F = g.p[focus];
            sc -= hurt_bonus(F) * 0.85;
            sc += recovery_penalty(F, me) * 0.72;
            const i64 dx = iabs(F.x - me.x), dy = F.y - me.y;
            const i64 ideal_x = (me.skill == K_WAVE && me.en >= cf.en_bar && me.scd == 0) ? 4200 :
                                (me.skill == K_CHAIN && me.en >= cf.en_bar && me.scd == 0) ? 2000 :
                                (me.skill == K_MINE && me.en >= cf.en_bar && me.scd == 0) ? 2400 : 1050;
            const bool need_chase = (cf.mode == 0 && g.t > 800) || (me.hp < F.hp) ||
                                    (cf.mode == 2 && boss != me_i && g.t > 1200);
            sc -= iabs(dx - ideal_x) * (need_chase ? 0.025 : 0.015);
            sc -= iabs(dy) * 0.020;
            if (F.st == S_DOWN || F.st == S_GETUP) sc -= iabs(dx - 880) * 0.045;
        }

        if (threat >= 0 && g.alive(threat)) {
            const Player& T = g.p[threat];
            if (threat != focus) sc -= hurt_bonus(T) * 0.55;
            const i64 want_face = T.x >= me.x ? 1 : -1;
            sc += (me.face == want_face) ? 16.0 : -34.0;
            if (me.skill == K_BLINK && iabs(T.x - me.x) <= 1600 && iabs(T.y - me.y) <= 1200 &&
                (me.x - T.x) * T.face < 0) sc += 75.0;
        }

        if (me.hit == 1) sc += 120.0;
        if (me.st == S_THROWING) sc += 240.0;
        if (me.st == S_SUPER && me.sub == 3) sc += 400.0;

        if (cf.mode == 1 || boss == me_i) {
            int left_e = 0, right_e = 0, total_near = 0;
            for (int j = 0; j < n; ++j) {
                if (o_orig.ally(j) || !g.alive(j)) continue;
                if (manhattan(g.p[j], me) < 4200) {
                    ++total_near;
                    if (g.p[j].x < me.x) ++left_e; else ++right_e;
                }
            }
            if (left_e > 0 && right_e > 0) sc -= (boss == me_i ? 190.0 : (me.hp < 650 ? 165.0 : 120.0));
            else if (boss == me_i && total_near >= 2) sc += 45.0;
            if (near_enemies >= 2 && me.hp < me_start.hp - 10) sc -= 75.0;
            if (cf.mode == 1 && alive_enemies >= 2 && me.hp < 450 && near_enemies >= 2) sc -= 120.0;
        }

        if (cf.mode == 2 && boss != me_i) {
            for (int j = 0; j < n; ++j) {
                if (j == me_i || !o_orig.ally(j) || !g.alive(j)) continue;
                i64 ad = manhattan(me, g.p[j]);
                if (ad < 1200) sc -= (1200 - ad) * 0.04;
            }
        }

        const i64 wlo = g.wall_lo(), whi = g.wall_hi();
        const i64 dwall = imin(me.x - (wlo + cf.half_w), (whi - cf.half_w) - me.x);
        if (dwall < 1800) sc -= (1800 - dwall) * (g.t >= cf.shrink_t ? 0.055 : 0.022);

        const i64 mid_x = (wlo + whi) / 2;
        for (int k = 0; k < g.no; ++k) {
            const Obj& w = g.o[k];
            const bool danger_owner = (w.owner != me_i) && (cf.ff || !o_orig.ally((int)w.owner));
            if (w.kind == O_MINE) {
                if (danger_owner) {
                    const i64 mdx = iabs(me.x - w.x), mdy = me.y - w.y;
                    // 若地雷主人已有近满大招（>=2700），未生效地雷也视作高危遥控雷！
                    const bool owner_xmine = (w.owner >= 0 && w.owner < g.n && g.p[w.owner].en >= 2700);
                    if (mdx < 1350 && mdy > -300 && mdy < (owner_xmine ? 1500 : 900))
                        sc -= ((w.arg || owner_xmine) ? 250.0 : 105.0) * (1350 - mdx) / 1350.0;
                } else if (w.owner == me_i) {
                    bool near_any = false;
                    for (int j = 0; j < n; ++j) {
                        if (!o_orig.ally(j) && g.alive(j) && iabs(g.p[j].x - w.x) < 2200 && iabs(g.p[j].y - w.y) < 900) {
                            near_any = true; break;
                        }
                    }
                    if (near_any) sc += 80.0;
                    else if (g.t >= cf.shrink_t - 120 && iabs(w.x - mid_x) < 3000) sc += 45.0;
                }
            } else if (w.kind == O_WAVE && danger_owner) {
                const i64 wdx = (me.x - w.x) * isign(w.vx);
                if (wdx > -200 && wdx < 2800 && iabs(me.y + 900 - w.y) < 1200) sc -= 135.0;
            } else if (w.kind == O_BEAM && danger_owner) {
                if (me.y <= w.y + 1000 && me.y + cf.body_h >= w.y - 1000) sc -= 380.0;
            } else if (w.kind == O_ERUPT && danger_owner) {
                if (iabs(me.x - w.x) < 1000 && me.y < w.y + 2300) sc -= 280.0;
            }
        }

        if (cf.mode == 2 && g.t >= 1350) {
            i64 my_t_hp = 0, best_other_hp = 0;
            for (int j = 0; j < n; ++j) if (g.alive(j) && o_orig.ally(j)) my_t_hp += g.p[j].hp;
            for (int tm = 0; tm < n; ++tm) {
                if (tm == gi.team_of(me_i)) continue;
                i64 thp = 0;
                for (int j = 0; j < n; ++j) if (g.alive(j) && gi.team_of(j) == tm) thp += g.p[j].hp;
                best_other_hp = imax(best_other_hp, thp);
            }
            if (my_t_hp > best_other_hp && focus >= 0 && manhattan(me, g.p[focus]) > 3500) sc += 30.0;
        }
        return sc;
    }

    void gen_candidates(const Obs& o, const Game& rep_g, int focus, int threat, std::vector<Action>& cands) const {
        cands.clear();
        const Player& me = o.me();
        const Config& cf = gi.cf;
        const bool gr = me.plat >= -1;
        const i64 wlo = shrink_lo(cf, gi.M().w, o.t), whi = gi.M().w - wlo;
        const Player& F = (focus >= 0) ? rep_g.p[focus] : me;
        const Player& T = (threat >= 0) ? rep_g.p[threat] : F;
        const i64 f_dir = (focus >= 0 && F.x != me.x) ? (F.x > me.x ? 1 : -1) : me.face;
        const i64 t_dir = (threat >= 0 && T.x != me.x) ? (T.x > me.x ? 1 : -1) : f_dir;
        const i64 f_dx = (focus >= 0) ? iabs(F.x - me.x) : 99999;
        const i64 f_dy = (focus >= 0) ? (F.y - me.y) : 0;
        const i64 t_dx = (threat >= 0) ? iabs(T.x - me.x) : 99999;
        const i64 t_dy = (threat >= 0) ? (T.y - me.y) : 0;
        const i64 nr_dx = imin(f_dx, t_dx);
        const i64 nr_dy = (t_dx <= f_dx) ? t_dy : f_dy;
        const Player& NR = (t_dx <= f_dx) ? T : F;
        const i64 nr_dir = (t_dx <= f_dx) ? t_dir : f_dir;

        auto push_uniq = [&](const Action& a) {
            for (const auto& x : cands) if (same_basic_action(x, a)) return;
            cands.push_back(a);
        };

        if (rep_g.can_cancel(me) && me.hit == 2) {
            push_uniq(mk_act(0, 0, A_NONE, 0));
            if (me.st == S_L1) push_uniq(mk_act(0, 0, A_LIGHT, 0));
            if (gr && (me.st == S_L1 || me.st == S_L2) &&
                ((me.skill == K_CHAIN && me.en >= cf.en_bar && me.scd == 0) ||
                 ((me.skill == K_CHAIN || me.skill == K_WAVE) && me.en >= 3 * cf.en_bar))) {
                push_uniq(mk_act(0, 1, A_HEAVY, 0));
            }
            if (me.en >= cf.en_bar && me.scd == 0 && (gr || rep_g.skill_air_ok((int)me.skill, false))) {
                if (!(o.grouped && ally_in_danger_of_move(o, rep_g, A_SKILL)))
                    push_uniq(mk_act(0, 0, A_SKILL, 0));
            }
            if (me.en >= 3 * cf.en_bar && (gr || rep_g.skill_air_ok((int)me.skill, true))) {
                if (!(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER)))
                    push_uniq(mk_act(0, 0, A_SUPER, 0));
            }
            return;
        }

        if (me.st != S_IDLE && me.st != S_GUARD) { push_uniq(Action()); return; }

        i64 nav_mx = f_dir, nav_my = 0; bool need_dbl = false;
        if (focus >= 0) nav.steer(gi.M(), cf, wlo, whi, me, F, nav_mx, nav_my, need_dbl);

        push_uniq(mk_act(0, 0, A_NONE, nr_dir));
        push_uniq(mk_act(f_dir, 0, A_NONE, f_dir));
        push_uniq(mk_act(-t_dir, 0, A_NONE, t_dir));
        if (t_dir != f_dir) push_uniq(mk_act(t_dir, 0, A_NONE, t_dir));
        if (gr) {
            push_uniq(mk_act(0, 0, A_GUARD, t_dir));
            if (t_dir != f_dir && f_dx <= 3500) push_uniq(mk_act(0, 0, A_GUARD, f_dir));
        }
        if (nav_my != 0 || nav_mx != f_dir) push_uniq(mk_act(nav_mx, nav_my, A_NONE, f_dir));
        if (gr) {
            push_uniq(mk_act(f_dir, 1, A_NONE, f_dir));
            if (nr_dx <= 3500) push_uniq(mk_act(-t_dir, 1, A_NONE, t_dir));
            if (me.plat >= 0) push_uniq(mk_act(0, -1, A_NONE, nr_dir));
        } else if (!me.jumps && me.jt >= cf.jump2_gap) {
            push_uniq(mk_act(f_dir, 1, A_NONE, f_dir));
            push_uniq(mk_act(-t_dir, 1, A_NONE, t_dir));
        }
        if (gr && me.dcd == 0) {
            push_uniq(mk_act(nr_dir, 0, A_DASH, nr_dir));
            push_uniq(mk_act(-t_dir, 0, A_DASH, t_dir));
            if (t_dir != f_dir) push_uniq(mk_act(f_dir, 0, A_DASH, f_dir));
        }

        auto add_melee_for = [&](const Player& E, i64 edx, i64 edy, i64 edir) {
            if (gr) {
                if (edx <= 2500 && iabs(edy) <= 2200) push_uniq(mk_act(0, 0, A_LIGHT, edir));
                if (edx <= 1800 && iabs(edy) <= 2000 && (E.st == S_BREAK || E.st == S_HIT || E.st == S_LAND || E.st == S_SUPER || E.st == S_THROW || E.st == S_SKILL))
                    push_uniq(mk_act(0, 0, A_HEAVY, edir));
                const bool have_trap = (me.skill == K_CHAIN && me.en >= cf.en_bar && me.scd == 0) ||
                                       ((me.skill == K_CHAIN || me.skill == K_WAVE) && me.en >= 3 * cf.en_bar);
                if (edx <= 2400 && edy >= -300 && edy <= 3200 && (edy >= 400 || E.plat == -2 || have_trap))
                    push_uniq(mk_act(0, 1, A_HEAVY, edir));
                if (edx <= 1650 && iabs(edy) <= 600 && E.tprot == 0 && (o.t - last_throw_whiff_t >= 36))
                    push_uniq(mk_act(edir, 0, A_THROW, edir));
            } else {
                if (edx <= 2300 && iabs(edy) <= 2100) push_uniq(mk_act(0, 0, A_LIGHT, edir));
                if (edx <= 2400 && iabs(edy) <= 2100) push_uniq(mk_act(0, 0, A_HEAVY, edir));
                if (edx <= 2300 && edy <= 300 && edy >= -4500) push_uniq(mk_act(0, -1, A_HEAVY, edir));
            }
        };
        add_melee_for(NR, nr_dx, nr_dy, nr_dir);
        if (threat != focus && f_dx <= 2600 && t_dir != f_dir) add_melee_for(F, f_dx, f_dy, f_dir);

        const int sk = (int)me.skill;
        if (me.en >= cf.en_bar && me.scd == 0 && (gr || rep_g.skill_air_ok(sk, false))) {
            bool useful = true;
            if (sk == K_BLINK) useful = (manhattan(me, NR) <= cf.mv[M_BLINK].x1 + 900);
            else if (sk == K_CHAIN) useful = (nr_dx <= 10600 && nr_dy <= 1900 && nr_dy >= -1500);
            else if (sk == K_RUSH) {
                useful = (nr_dx <= 7800 && iabs(nr_dy) <= 1900);
                // 已有 2.2 格且非破防收割时，少浪放普通突进斩，优先攒满 3 格打 326 伤大招！
                if (me.en >= 2200 && me.en < 3 * cf.en_bar && NR.gd > 330 && NR.hp > 160 && nr_dx > 1800) useful = false;
            } else if (sk == K_COUNTER) useful = (nr_dx <= 3800);
            else if (sk == K_WAVE) {
                useful = (iabs(nr_dy) <= 1400);
                if (me.en >= 2100 && me.en < 3 * cf.en_bar && nr_dx > 2500) useful = false;
            } else if (sk == K_MINE) {
                int my_mines = 0, good_mines = 0;
                for (const Obj& w : o.objs) {
                    if (w.kind == O_MINE && w.owner == gi.seat) {
                        ++my_mines;
                        if (w.x >= wlo && w.x <= whi && iabs(NR.x - w.x) < 2200) ++good_mines;
                    }
                }
                if (my_mines >= cf.mv[M_MINE].n && good_mines >= 2) useful = false;
                if (me.en >= 2100 && me.en < 3 * cf.en_bar && nr_dx > 3000) useful = false;
            }
            if (useful && !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SKILL))) {
                push_uniq(mk_act(0, 0, A_SKILL, nr_dir));
            }
        }
        if (me.en >= 3 * cf.en_bar && (gr || rep_g.skill_air_ok(sk, true))) {
            bool useful = true;
            if (sk == K_BLINK) useful = (nr_dx <= cf.mv[M_XBLINK].rng + 800);
            else if (sk == K_RUSH) useful = (nr_dx <= 11200 && iabs(nr_dy) <= 2000);
            else if (sk == K_CHAIN) useful = (nr_dx <= 13400 && nr_dy <= 1900 && nr_dy >= -1500);
            else if (sk == K_WAVE) useful = (nr_dy <= 1500 && nr_dy >= -1900);
            else if (sk == K_COUNTER) useful = (nr_dx <= 3000);
            else if (sk == K_MINE) {
                bool mine_hit = false;
                for (const Obj& w : o.objs) {
                    if (w.kind == O_MINE && w.owner == gi.seat) {
                        for (int j = 0; j < gi.n; ++j) {
                            if (!o.ally(j) && rep_g.alive(j) &&
                                iabs(rep_g.p[j].x - w.x) <= cf.mv[M_MINE].rng + 700 &&
                                rep_g.p[j].y >= w.y - 300 && rep_g.p[j].y <= w.y + 1500) {
                                mine_hit = true; break;
                            }
                        }
                    }
                    if (mine_hit) break;
                }
                useful = mine_hit || (nr_dx <= 9600 && iabs(nr_dy) <= 2200);
            }
            if (useful && !(o.grouped && ally_in_danger_of_move(o, rep_g, A_SUPER))) {
                push_uniq(mk_act(0, 0, A_SUPER, nr_dir));
            }
        }
    }

    Message build_msg(const Obs& o, int focus) const {
        Message m{};
        if (!o.grouped || focus < 0) return m;
        const Player& me = o.me();
        const Player& F = o.p[focus];
        int ally_left = 0, ally_right = 0;
        for (int j = 0; j < gi.n; ++j) {
            if (j != gi.seat && o.ally(j) && o.alive(j)) {
                if (o.p[j].x < F.x) ++ally_left; else ++ally_right;
            }
        }
        int intent = 1, side = 0;
        if (me.hp < gi.max_hp(gi.seat) / 4 && gi.boss() != gi.seat) intent = 2;
        else if (ally_left > ally_right) { intent = 3; side = 1; }
        else if (ally_right > ally_left) { intent = 3; side = -1; }
        m.intent = intent; m.side = side; m.target = focus;
        return m.valid(gi.cf, gi.seat) ? m : Message{};
    }

    void attach_dialogue(const Obs& o, Action& a, int focus) {
        const Player& me = o.me();
        if (o.t == 0) {
            a.say = "请赐教，你出招前我已看穿。";
            a.last_words = "这一步……是无相算漏了。";
            if (gi.cf.mode == 0) a.victory = gi.name[1 - gi.seat] + "，你慢了零点二秒！";
            else if (gi.boss() == gi.seat) a.victory = "诸位齐上？不过踩我雷阵！";
            else if (gi.cf.mode == 2) a.victory = "同门协力，一击定乾坤！";
            else a.victory = "群雄逐鹿，无相独尊！";
            return;
        }
        if (me.st == S_COUNTER && prev_counter_inv < o.t - 20) {
            a.say = "早料到你要出这招！";
            prev_counter_inv = o.t;
        } else if (a.act == A_SUPER) {
            if (focus >= 0 && gi.n == 2) a.say = gi.name[focus] + "，接我一记绝学！";
            else if (me.skill == K_MINE) a.say = "雷阵已成，诸位请听响！";
            else a.say = "蓄势三格，一招定胜负！";
        } else if (o.t == last_enemy_ko_say_t) {
            a.say = "承让了，下一位！";
        }
    }

    void update_tracking(const Obs& o) {
        const int n = gi.n;
        const Player& me = o.me();
        if (me.st == S_THROW && me.f >= gi.cf.mv[M_THROW].s + 2 && last_throw_check_t != o.t - 1) {
            last_throw_whiff_t = o.t;
        }
        if (me.st == S_THROW) last_throw_check_t = o.t;

        int alive_cnt = 0;
        for (int j = 0; j < n; ++j) if (o.alive(j)) ++alive_cnt;
        if (alive_cnt < prev_alive_cnt) {
            for (int j = 0; j < n; ++j) if (!o.ally(j) && !o.alive(j) && prev_hp[j] > 0) last_enemy_ko_say_t = o.t;
        }
        prev_alive_cnt = alive_cnt;

        for (int j = 0; j < n; ++j) {
            if (has_last_obs && o.p[j].hp < prev_hp[j]) {
                int best_a = -1; i64 best_d = 1e18;
                for (int a = 0; a < n; ++a) {
                    if (a == j) continue;
                    i64 d = manhattan(o.p[a], o.p[j]);
                    if ((is_attack(o.p[a].st) || o.p[a].st == S_SKILL || o.p[a].st == S_SUPER || o.p[a].st == S_THROWING) && d < best_d) {
                        best_d = d; best_a = a;
                    }
                }
                for (const Obj& w : o.objs) {
                    if (w.owner == j || w.kind == O_NONE) continue;
                    i64 d = iabs(w.x - o.p[j].x) + iabs(w.y - (o.p[j].y + 900));
                    if (d < 1600 && d < best_d) { best_d = d; best_a = (int)w.owner; }
                }
                if (best_a >= 0) lasthit[j] = best_a;
            }
            prev_hp[j] = o.p[j].hp;
        }
        if (has_last_obs && o.t > gi.cf.delay) {
            for (int e = 0; e < n; ++e) {
                if (o.ally(e)) continue;
                int ref = gi.seat; i64 bd = 1e18;
                for (int j = 0; j < n; ++j) {
                    if (j == e || last_obs_p[j].st == S_KO) continue;
                    i64 d = manhattan(last_obs_p[j], last_obs_p[e]);
                    if (d < bd) { bd = d; ref = j; }
                }
                om[e].observe_transition(gi.cf, o.p[e], o.t - gi.cf.delay, last_obs_p[ref]);
            }
        }
        for (int j = 0; j < n; ++j) last_obs_p[j] = o.p[j];
        last_obs_t = o.t;
        has_last_obs = true;
    }

    void record_hist(const Obs& o, const Action& my_a) {
        HistRec& hr = hist[(size_t)(o.t & 31)];
        hr.valid = true; hr.t = o.t;
        for (int j = 0; j < gi.n; ++j) {
            hr.p[j] = o.p[j];
            if (j != gi.seat && o.ally(j)) {
                const HistRec& prev = hist[(size_t)((o.t - 1) & 31)];
                hr.inferred_ally_act[j] = (prev.valid && prev.t == o.t - 1) ? infer_ally_act(prev.p[j], o.p[j]) : Action();
            }
        }
        hr.ally_objs.clear();
        for (const Obj& w : o.objs) if (o.ally((int)w.owner)) hr.ally_objs.push_back(w);
        hr.my_act = my_a;
    }

    Action decide(const Obs& o) {
        const auto t_start = std::chrono::steady_clock::now();
        const double budget_ms = (gi.n <= 2) ? 4.4 : 4.8;
        auto elapsed_ms = [&]() {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_start).count();
        };

        update_tracking(o);
        const Player& me = o.me();
        if (me.st == S_KO) { Action a; record_hist(o, a); return a; }

        int focus = -1, threat = -1;
        pick_targets(o, focus, threat);
        if (focus < 0) { Action a; record_hist(o, a); return a; }

        std::vector<Hyp> belief;
        build_belief(o, focus, threat, belief);
        const Game& rep_g = belief[0].g;

        Action best_a;
        bool decided = false;

        if (should_burst(o, belief)) { best_a = mk_act(0, 0, A_BURST, 0); decided = true; }
        if (!decided && try_confirm_combo(o, rep_g, focus, threat, best_a)) decided = true;
        if (!decided && check_fast_defense(o, rep_g, best_a)) decided = true;
        if (!decided && try_punish(o, belief, best_a)) decided = true;

        if (!decided) {
            std::vector<Action> cands;
            gen_candidates(o, rep_g, focus, threat, cands);
            if (cands.size() == 1) {
                best_a = cands[0];
            } else {
                const int horizon = (gi.n <= 2) ? 22 : (gi.n <= 4 ? 20 : 16);
                const bool use_two_modes = (gi.n <= 2 && cands.size() <= 24);
                struct Scored { Action a; double sc; };
                std::vector<Scored> s1;
                s1.reserve(cands.size());

                for (size_t ci = 0; ci < cands.size(); ++ci) {
                    if (ci > 3 && elapsed_ms() >= budget_ms * 0.65) break;
                    const Action& cand = cands[ci];
                    double exp_sc = 0.0, min_sc = 1e18;
                    for (const auto& h : belief) {
                        i64 hps[MAXP] = {};
                        for (int j = 0; j < gi.n; ++j) hps[j] = h.g.p[j].hp;
                        double sc_h = -1e18;
                        int max_m = use_two_modes ? 2 : 1;
                        for (int mode_i = 0; mode_i < max_m; ++mode_i) {
                            const bool agg = (mode_i == 0);
                            Game g = h.g; g.keep_hist = false;
                            for (int stp = 0; stp < horizon && !g.over; ++stp) {
                                Action acts[MAXP];
                                for (int j = 0; j < gi.n; ++j) {
                                    if (j == gi.seat) acts[j] = (stp == 0) ? cand : my_rollout_policy(g, focus, agg);
                                    else if (o.ally(j)) acts[j] = om[j].continuation(g, j, g.nearest(j), 0);
                                    else acts[j] = om[j].continuation(g, j, g.nearest(j),
                                                                      (h.primary_tag == 2 && stp < 3) ? 3 :
                                                                      ((h.primary_tag == 1 || h.primary_tag == 12 || h.primary_tag == 15) && stp < 2) ? 2 : 0);
                                }
                                g.step(acts);
                            }
                            double ev = eval_game(g, o, focus, threat, me, hps);
                            if (ev > sc_h) sc_h = ev;
                        }
                        exp_sc += h.w * sc_h;
                        if (sc_h < min_sc) min_sc = sc_h;
                    }
                    s1.push_back({cand, exp_sc * 0.76 + min_sc * 0.24});
                }

                std::sort(s1.begin(), s1.end(), [](const Scored& a, const Scored& b) { return a.sc > b.sc; });
                best_a = s1[0].a;

                // ★ v5 Stage 2：1v1 强制纳入近身 RPS 三角；多人局在 threat 近身时也运行精炼矩阵！
                const int adv_e = (gi.n == 2) ? focus : threat;
                const bool run_s2 = (s1.size() >= 2 && adv_e >= 0 && elapsed_ms() < budget_ms * 0.76) &&
                                    (gi.n == 2 || manhattan(me, rep_g.p[adv_e]) <= 2600);
                if (run_s2) {
                    const size_t base_k = (gi.n == 2) ? 6 : 5;
                    std::vector<Scored> pool_s2;
                    for (size_t i = 0; i < s1.size() && pool_s2.size() < base_k; ++i) pool_s2.push_back(s1[i]);
                    // 保留 Stage 1 自然高分候选，避免强制塞入轻/冲刺挤掉投技

                    const size_t k_bel = (size_t)imin((i64)(gi.n == 2 ? 3 : 2), (i64)belief.size());
                    static const int opp_biases[4] = {0, 2, 3, 4};
                    const OppModel& em = om[adv_e];
                    double w_agg = em.prob(CTX_CLOSE, OI_L1) + em.prob(CTX_CLOSE, OI_HEAVY) + em.prob(CTX_CLOSE, OI_UPPER) + 0.08;
                    double w_def = em.prob(CTX_CLOSE, OI_GUARD) + em.prob(CTX_CLOSE, OI_WALK_OUT) + 0.08;
                    double w_thr = em.prob(CTX_CLOSE, OI_THROW) + 0.06;
                    double ws = w_agg + w_def + w_thr;
                    const double opp_w[4] = {0.38, 0.62 * w_agg / ws, 0.62 * w_def / ws, 0.62 * w_thr / ws};
                    const int s2_h = (gi.n == 2) ? 20 : 16;

                    std::vector<Scored> s2;
                    s2.reserve(pool_s2.size());
                    for (size_t ci = 0; ci < pool_s2.size(); ++ci) {
                        if (ci > 1 && elapsed_ms() >= budget_ms) break;
                        const Action& cand = pool_s2[ci].a;
                        double e_val = 0.0, adv_val = 1e18, bsum = 0.0;
                        for (size_t bi = 0; bi < k_bel; ++bi) bsum += belief[bi].w;
                        for (int oi = 0; oi < 4; ++oi) {
                            double val_o = 0.0;
                            for (size_t bi = 0; bi < k_bel; ++bi) {
                                const auto& h = belief[bi];
                                i64 hps[MAXP] = {};
                                for (int j = 0; j < gi.n; ++j) hps[j] = h.g.p[j].hp;
                                Game g = h.g; g.keep_hist = false;
                                for (int stp = 0; stp < s2_h && !g.over; ++stp) {
                                    Action acts[MAXP];
                                    for (int j = 0; j < gi.n; ++j) {
                                        if (j == gi.seat) acts[j] = (stp == 0) ? cand : my_rollout_policy(g, focus, true);
                                        else if (o.ally(j)) acts[j] = om[j].continuation(g, j, g.nearest(j), 0);
                                        else if (j == adv_e) acts[j] = om[j].continuation(g, j, gi.seat, opp_biases[oi]);
                                        else acts[j] = om[j].continuation(g, j, g.nearest(j), 0);
                                    }
                                    g.step(acts);
                                }
                                val_o += (h.w / bsum) * eval_game(g, o, focus, threat, me, hps);
                            }
                            e_val += opp_w[oi] * val_o;
                            if (val_o < adv_val) adv_val = val_o;
                        }
                        s2.push_back({cand, 0.35 * pool_s2[ci].sc + 0.45 * e_val + 0.20 * adv_val});
                    }
                    std::sort(s2.begin(), s2.end(), [](const Scored& a, const Scored& b) { return a.sc > b.sc; });
                    size_t pool = 1;
                    while (pool < s2.size() && s2[0].sc - s2[pool].sc <= 14.0) ++pool;
                    u64 rh = hash64((u64)o.t * 1315423911ULL ^ (u64)me.x * 2654435761ULL ^ (u64)me.hp);
                    best_a = (pool > 1) ? s2[(size_t)(rh % pool)].a : s2[0].a;
                }
            }
        }

        best_a.mx = iclamp(best_a.mx, -1, 1);
        best_a.my = iclamp(best_a.my, -1, 1);
        best_a.face = iclamp(best_a.face, -1, 1);
        if (best_a.act < 0 || best_a.act >= NACT) best_a.act = A_NONE;

        if (o.grouped) best_a.msg = build_msg(o, focus);
        attach_dialogue(o, best_a, focus);
        record_hist(o, best_a);
        return best_a;
    }
};

} // namespace hx

FIGHT_MAIN(hx::Bot)
