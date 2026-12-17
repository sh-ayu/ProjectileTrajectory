#pragma once
// Client-side tracking of thrown ender pearls (LeviLamina-free, unit-tested).
//
// Tracks in-flight ender pearl entities belonging to the local player so the
// HUD can keep counting down each pearl's remaining flight time until impact
// (entity removal), even after switching away from ender pearls in the hotbar.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/pearl_sim.h"

namespace pearl {

inline constexpr size_t    kMaxDisplayedPearls        = 4;
inline constexpr size_t    kMaxTrackedPearls          = 16;
inline constexpr long long kRecentHeldPearlWindowMs   = 1500;
inline constexpr double    kSpawnMatchMaxDistBlocks   = 4.5;
inline constexpr double    kSpawnMatchMinDirDot       = 0.6;
inline constexpr long long kMinResimIntervalMs        = 40;
inline constexpr double    kMinUsableVelBlocksPerTick = 0.05;
inline constexpr double    kMaxUsableVelBlocksPerTick = 5.0;
inline constexpr int       kOwnerSyncGraceObservations = 5;

struct ObservedPearl {
    uint64_t id       = 0;     // non-zero entity identifier (e.g. ActorRuntimeID)
    Vec3     pos{};
    Vec3     vel{};            // reported velocity (blocks/tick); may be 0 in multiplayer
    bool     hasOwner = false; // true when ownerId is valid (not INVALID_ID)
    int64_t  ownerId  = -1;
};

struct TrackerPlayerContext {
    int64_t   playerUniqueId = -1;
    Vec3      eyePos{};
    Vec3      viewDir{};
    bool      holdingPearl   = false;
    long long nowMs          = 0;
};

struct FlightCountdown {
    uint64_t id         = 0;
    double   remainingS = 0.0; // >= 0.0
};

using PearlResimFn = std::function<SimResult(Vec3 const& pos, Vec3 const& vel)>;

class ActivePearlTracker {
public:
    void clear() {
        mTracked.clear();
        mIgnored.clear();
        mPendingIgnore.clear();
        mHasHeldPearl = false;
        mLastHeldMs   = 0;
    }

    void noteHeldPearl(long long nowMs) noexcept {
        mHasHeldPearl = true;
        mLastHeldMs   = nowMs;
    }

    size_t trackedCount() const noexcept { return mTracked.size(); }

    void update(
        TrackerPlayerContext const&       ctx,
        std::vector<ObservedPearl> const& observed,
        PearlResimFn const&               resimFn
    ) {
        if (ctx.holdingPearl) {
            mHasHeldPearl = true;
            mLastHeldMs   = ctx.nowMs;
        }

        std::unordered_set<uint64_t> present;
        present.reserve(observed.size());
        for (auto const& obs : observed) {
            if (obs.id != 0) present.insert(obs.id);
        }

        // Remove pearls that disappeared from the world (landed / despawned).
        for (auto it = mTracked.begin(); it != mTracked.end();) {
            if (!present.contains(it->first)) {
                it = mTracked.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = mIgnored.begin(); it != mIgnored.end();) {
            if (!present.contains(*it)) {
                it = mIgnored.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = mPendingIgnore.begin(); it != mPendingIgnore.end();) {
            if (!present.contains(it->first)) {
                it = mPendingIgnore.erase(it);
            } else {
                ++it;
            }
        }

        Vec3 const viewNorm = ctx.viewDir.normalized();
        bool const hasView  = viewNorm.length() > 1e-6;

        for (auto const& obs : observed) {
            if (obs.id == 0) continue;
            if (!std::isfinite(obs.pos.x) || !std::isfinite(obs.pos.y) || !std::isfinite(obs.pos.z)) continue;

            auto it = mTracked.find(obs.id);
            if (it == mTracked.end()) {
                if (obs.hasOwner) {
                    if (ctx.playerUniqueId == -1 || obs.ownerId != ctx.playerUniqueId) {
                        mPendingIgnore.erase(obs.id);
                        mIgnored.insert(obs.id);
                        continue;
                    }
                    // Owner synced and matches local player: clear any prior grace/ignore mark.
                    mIgnored.erase(obs.id);
                    mPendingIgnore.erase(obs.id);
                } else {
                    if (mIgnored.contains(obs.id)) continue;
                    if (!matchesLocalPlayer(ctx, obs, viewNorm, hasView)) {
                        int& attempts = mPendingIgnore[obs.id];
                        ++attempts;
                        if (attempts >= kOwnerSyncGraceObservations) {
                            mIgnored.insert(obs.id);
                            mPendingIgnore.erase(obs.id);
                        }
                        continue;
                    }
                    mPendingIgnore.erase(obs.id);
                }
                if (mTracked.size() >= kMaxTrackedPearls) {
                    continue;
                }
                Entry e;
                e.id        = obs.id;
                e.lastPos   = obs.pos;
                e.lastPosMs = ctx.nowMs;
                if (isUsableVel(obs.vel)) {
                    e.vel    = obs.vel;
                    e.hasVel = true;
                } else if (hasView) {
                    // Fallback initial velocity when multiplayer delays velocity sync.
                    e.vel    = viewNorm * SimConfig{}.initialSpeed;
                    e.hasVel = true;
                }
                if (e.hasVel && resimFn) {
                    applySimulation(e, obs.pos, e.vel, ctx.nowMs, resimFn);
                }
                mTracked.emplace(obs.id, e);
                continue;
            }

            Entry&     e        = it->second;
            Vec3 const deltaPos = obs.pos - e.lastPos;
            bool const moved    = deltaPos.length() > 1e-4;
            bool       gotVel   = false;

            if (isUsableVel(obs.vel)) {
                e.vel    = obs.vel;
                e.hasVel = true;
                gotVel   = true;
            } else if (moved) {
                long long const dtMs = ctx.nowMs - e.lastPosMs;
                if (dtMs >= 10 && dtMs <= 500) {
                    Vec3 const est = deltaPos * (50.0 / static_cast<double>(dtMs));
                    if (isUsableVel(est)) {
                        e.vel    = est;
                        e.hasVel = true;
                        gotVel   = true;
                    }
                }
            }

            if (moved) {
                e.lastPos   = obs.pos;
                e.lastPosMs = ctx.nowMs;
            }

            bool const intervalDue = !e.hasSimTime || (ctx.nowMs - e.lastSimMs >= kMinResimIntervalMs);
            if (resimFn && e.hasVel && ((moved && intervalDue) || (!e.hasRemaining && gotVel && intervalDue))) {
                applySimulation(e, obs.pos, e.vel, ctx.nowMs, resimFn);
            }
        }
    }

    std::vector<FlightCountdown> getCountdowns(long long nowMs, size_t maxCount = kMaxDisplayedPearls) const {
        std::vector<FlightCountdown> out;
        if (maxCount == 0) return out;
        out.reserve(mTracked.size());
        for (auto const& kv : mTracked) {
            Entry const& e = kv.second;
            if (!e.hasRemaining) continue;
            double const elapsedS = static_cast<double>(nowMs - e.anchorTimeMs) / 1000.0;
            double       rem      = e.anchorRemainingS - (elapsedS > 0.0 ? elapsedS : 0.0);
            if (!(rem > 0.0) || !std::isfinite(rem)) rem = 0.0;
            out.push_back({e.id, rem});
        }
        std::sort(out.begin(), out.end(), [](FlightCountdown const& a, FlightCountdown const& b) {
            if (std::fabs(a.remainingS - b.remainingS) > 1e-9) return a.remainingS < b.remainingS;
            return a.id < b.id;
        });
        if (out.size() > maxCount) out.resize(maxCount);
        return out;
    }

private:
    struct Entry {
        uint64_t  id               = 0;
        Vec3      lastPos{};
        long long lastPosMs        = 0;
        Vec3      vel{};
        bool      hasVel           = false;
        double    anchorRemainingS = 0.0;
        long long anchorTimeMs     = 0;
        bool      hasRemaining     = false;
        long long lastSimMs        = 0;
        bool      hasSimTime       = false;
    };

    static bool isUsableVel(Vec3 const& v) noexcept {
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
        double const len = v.length();
        return len >= kMinUsableVelBlocksPerTick && len <= kMaxUsableVelBlocksPerTick;
    }

    bool matchesLocalPlayer(
        TrackerPlayerContext const& ctx,
        ObservedPearl const&        obs,
        Vec3 const&                 viewNorm,
        bool                        hasView
    ) const noexcept {
        if (obs.hasOwner) {
            return ctx.playerUniqueId != -1 && obs.ownerId == ctx.playerUniqueId;
        }
        // Fallback for multiplayer servers that do not sync projectile ownerId:
        // must have recently held a pearl, spawned near the player's eye, and
        // (if velocity is reported) roughly aligned with the player's look dir.
        if (!mHasHeldPearl) return false;
        long long const sinceHeld = ctx.nowMs - mLastHeldMs;
        if (sinceHeld < 0 || sinceHeld > kRecentHeldPearlWindowMs) return false;
        if (!std::isfinite(ctx.eyePos.x) || !std::isfinite(ctx.eyePos.y) || !std::isfinite(ctx.eyePos.z)) return false;
        if ((obs.pos - ctx.eyePos).length() > kSpawnMatchMaxDistBlocks) return false;
        if (isUsableVel(obs.vel) && hasView) {
            if (dot(obs.vel.normalized(), viewNorm) < kSpawnMatchMinDirDot) return false;
        }
        return true;
    }

    static void applySimulation(
        Entry&              e,
        Vec3 const&         pos,
        Vec3 const&         vel,
        long long           nowMs,
        PearlResimFn const& resimFn
    ) {
        e.lastSimMs  = nowMs;
        e.hasSimTime = true;
        SimResult res;
        try {
            res = resimFn(pos, vel);
        } catch (...) {
            return;
        }
        if (res.hit) {
            double const sec = hitSeconds(res);
            if (std::isfinite(sec) && sec >= 0.0) {
                e.anchorRemainingS = sec;
                e.anchorTimeMs     = nowMs;
                e.hasRemaining     = true;
                return;
            }
        }
        // Unloaded chunk / void / no hit: drop stale estimate so "0.00s" does not stick.
        e.hasRemaining     = false;
        e.anchorRemainingS = 0.0;
    }

    std::unordered_map<uint64_t, Entry> mTracked;
    std::unordered_set<uint64_t>        mIgnored;
    std::unordered_map<uint64_t, int>   mPendingIgnore;
    bool                                mHasHeldPearl = false;
    long long                           mLastHeldMs   = 0;
};

} // namespace pearl
