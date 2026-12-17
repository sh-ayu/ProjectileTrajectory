#include "PearlMod.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mc/client/player/LocalPlayer.h>
#include <mc/deps/vanilla_components/block_source_visitor/CollisionShape.h>
#include <mc/world/actor/player/Player.h>
#include <mc/world/item/ItemStack.h>
#include <mc/world/level/BlockPos.h>
#include <mc/world/level/BlockSource.h>
#include <mc/world/level/Level.h>
#include <mc/world/phys/AABB.h>
#include <mc/world/level/ClipParameters.h> // (documents the clip API family)
#include <mc/world/level/block/Block.h>
#include <mc/world/level/ShapeType.h>
#include <mc/world/phys/HitResult.h>
#include <mc/world/phys/HitResultType.h>

#ifndef PEARL_ENABLE_SHAPE_FIT
#define PEARL_ENABLE_SHAPE_FIT 0
#endif

namespace pearlmod {
using RenderClock = std::chrono::steady_clock;

// Only the level tick may read item state or query collision shapes.
std::shared_ptr<PearlMod::Preview const> PearlMod::predict(::LocalPlayer *player) noexcept {
    try {
        constexpr bool inGame = true;
        bool holdingPearl = false;
        bool holdingBow = false;
        bool holdingTrident = false;
        try {
            ::ItemStack const &held = player->getCarriedItem();
            if (!held.isNull()) {
                std::string const name = held.getTypeName();
                holdingPearl = pearl::isEnderPearlItem(name);
                holdingBow = pearl::isBowItem(name);
                holdingTrident = pearl::isTridentItem(name);
            }
        } catch (...) {
            return {};
        }

        // 2b) Bow draw detection (read-only): the bow path shows only while
        // the player is actively drawing, i.e. Player::mItemInUse (plain
        // member, no call) holds a bow. Charge comes from
        // PlayerItemInUse::getUsedDuration(entityContext) (MCAPI prelink
        // thunk, same family as the already-used isNull). getEntityContext()
        // is header-inline (no import). Both the carried item AND the in-use
        // item must be bows (a stale in-use entry alone never draws), and any
        // failure hides the bow path while leaving the pearl path untouched.
        bool drawingBow = false;
        int usedTicks = 0;
        if (holdingBow) {
            try {
                ::PlayerItemInUse const &inUse = player->mItemInUse.get();
                ::ItemStack const &useStack = inUse.mItem.get();
                if (!useStack.isNull() && pearl::isBowItem(useStack.getTypeName())) {
                    drawingBow = true;
                    int used = 0;
                    try {
                        used = inUse.getUsedDuration(player->getEntityContext());
                    } catch (...) {
                        used = 0;
                    }
                    if (used < 0)
                        used = 0;
                    usedTicks = used;
                }
            } catch (...) {
                drawingBow = false;
            }
        }
        bool const showPearl = pearl::shouldShow({true, inGame, holdingPearl});
        bool const showBow = pearl::shouldShowBow({true, inGame, holdingBow, drawingBow});
        bool const showTrident = holdingTrident && inGame;
        if (!showPearl && !showBow && !showTrident) {
            return {};
        }
        pearl::ProjectileKind const kind = showPearl  ? pearl::ProjectileKind::Pearl
                                          : showBow   ? pearl::ProjectileKind::Arrow
                                                      : pearl::ProjectileKind::Trident;
        pearl::OverlayPrefs const prefs{
            mMasterEnabled.load(std::memory_order_relaxed),
            mPearlEnabled.load(std::memory_order_relaxed),
            mPearlTimeEnabled.load(std::memory_order_relaxed),
            mBowEnabled.load(std::memory_order_relaxed),
            mTridentEnabled.load(std::memory_order_relaxed),
        };
        if (!pearl::pearlBranchOn(prefs, showPearl) && !pearl::bowBranchOn(prefs, showBow)
            && !pearl::tridentBranchOn(prefs, showTrident)) {
            return {};
        }
        ::Vec3 eye{}, dir{}, pos{};
        try {
            eye = player->getEyePos();
            dir = player->getViewVector();
            pos = player->getPosition(); // header-inline, tick-state mPos: no call
        } catch (...) {
            return {};
        }
        pearl::Vec3 start{eye.x, eye.y, eye.z};
        pearl::Vec3 fwd{dir.x, dir.y, dir.z};
        pearl::Vec3 tickPos{pos.x, pos.y, pos.z};
        if (fwd.length() < 1e-6)
            return {};
        long long const renderNowMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(RenderClock::now().time_since_epoch()).count();
        pearl::CameraBasis frame{};
        bool renderAccepted = false;
        {
            std::lock_guard lock(mCameraMutex);
            if (renderNowMs - mCameraTime >= 0 && renderNowMs - mCameraTime < 100) {
                frame = mLastCamera;
                renderAccepted = true;
            }
        }
        float const snapshotAlpha = frame.setupAlpha;
        // Ender pearls have no anchor/offset in ender_pearl.json, so the
        // schema default anchor=origin (player feet) applies. Arrow/trident
        // use anchor=eye_height plus their (0, -0.1, 0) offset.
        pearl::Vec3 const tickLaunchAnchor =
            kind == pearl::ProjectileKind::Pearl ? tickPos : start;
        pearl::Vec3 launchStart = tickLaunchAnchor;
        pearl::Vec3 launchDir = fwd;
        bool previewActive = false;
        if (renderAccepted) {
            try {
                ::Vec3 iv = player->getViewVector(snapshotAlpha);
                ::Vec3 ip = player->getInterpolatedPosition(snapshotAlpha);
                pearl::Vec3 vIv{iv.x, iv.y, iv.z};
                pearl::Vec3 vIp{ip.x, ip.y, ip.z};
                pearl::Vec3 vAnchor, vDir;
                // Passing tickPos as both tickEye and tickPos yields a zero
                // eye offset for the pearl anchor, so the interpolated start
                // is the interpolated feet position itself.
                if (pearl::selectPreviewLaunch(snapshotAlpha, tickLaunchAnchor, fwd, tickPos, vIp, vIv,
                                               vAnchor, vDir)) {
                    launchStart = vAnchor;
                    launchDir = vDir;
                    previewActive = true;
                }
            } catch (...) {
                previewActive = false;
            }
        }

        ::BlockSource const *blockSrc = nullptr;
        try {
            blockSrc = &player->getDimensionBlockSourceConst();
        } catch (...) {
            return {};
        }
        if (!blockSrc)
            return {};
        pearl::SimResult sim;
        pearl::SimConfig pearlCfg; // defaults: 300 ticks / 1024 blocks / -128 minY (pearl branch only)
        ::Actor *actorForClip = player;
        // Display-only side channel: the block of the most recent Tile hit,
        // used to draw the impact box. It never feeds back into the sim and
        // is only trusted when its hit point matches sim.hitPos (below).
        bool lastHitValid = false;
        ::BlockPos lastHitBlock{};
        pearl::Vec3 lastHitPos{};
        int lastHitFacing = -1;
        auto clipSegment = [blockSrc, actorForClip, &lastHitValid, &lastHitBlock, &lastHitPos,
                            &lastHitFacing](pearl::Vec3 const &a, pearl::Vec3 const &b, pearl::Vec3 &hitOut) {
            pearl::Vec3 seg = b - a;
            double segLen = seg.length();
            // Dynamic clip range: the segment itself plus margin.
            // maxDistance semantics (blocks of ray travel) are
            // unverified, so this only guarantees the range always
            // covers the segment; it is NOT claimed to be optimal.
            int maxD = static_cast<int>(std::ceil(segLen)) + 2;
            if (maxD < 4)
                maxD = 4;
            ::Vec3 ga(static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z));
            ::Vec3 gb(static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z));
            ::HitResult hr = blockSrc->clip(
                ga, gb,
                false, // checkAgainstLiquid: neither pearls nor arrows are stopped by water here;
                       // liquid only slows arrows via drag (simplification, see README)
                ::ShapeType::Collision, maxD,
                false, // ignoreBorderBlocks
                false, // fullOnly
                actorForClip, [](::BlockSource const &, ::Block const &, bool) { return true; },
                false // stopOnFirstLiquidHit
            );
            if (!hr)
                return false;
            if (hr.mType != ::HitResultType::Tile)
                return false; // entities ignored (see header note)
            hitOut = pearl::Vec3{hr.mPos.x, hr.mPos.y, hr.mPos.z};
            lastHitValid = true;
            lastHitBlock = hr.mBlock;
            lastHitPos = hitOut;
            lastHitFacing = static_cast<int>(hr.mFacing);
            return true;
        };
        pearl::ArrowConfig arrowCfg;     // research defaults (unverified, see README)
        pearl::TridentConfig tridentCfg; // thrown_trident research values (unverified)
        pearl::LiquidCheckFn liquidCheck = [blockSrc](pearl::Vec3 const &p) {
            try {
                ::BlockPos bp(static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y)),
                              static_cast<int>(std::floor(p.z)));
                ::Block const &b = blockSrc->getBlock(bp);
                return b.getMaterial().mLiquid;
            } catch (...) {
                return false;
            }
        };
        auto withLaunchOffset = [kind, &arrowCfg, &tridentCfg](pearl::Vec3 const &base) {
            double const dy = kind == pearl::ProjectileKind::Arrow     ? arrowCfg.eyeOffsetY
                            : kind == pearl::ProjectileKind::Trident   ? tridentCfg.eyeOffsetY
                                                                       : 0.0;
            return pearl::Vec3{base.x, base.y + dy, base.z};
        };
        pearl::Vec3 simDir = launchDir; // actual simulated direction (tier 2 may adopt rendered aim)
        pearl::Vec3 launchOrigin = withLaunchOffset(launchStart);
        // First-person render-camera origin correction applies to eye-anchored
        // projectiles (arrow/trident). A pearl starts at the feet, which are
        // deliberately not projected onto the camera ray: doing so would put
        // the ~1.62-block eye offset back into the trajectory.
        if (renderAccepted && kind != pearl::ProjectileKind::Pearl) {
            pearl::Vec3 tierOrigin{}, tierDir{};
            bool aligned = false;
            if (previewActive && pearl::selectFirstPersonPreviewOrigin(launchStart, launchDir, frame.pos,
                                                                       frame.forward, tierOrigin)) {
                tierDir = launchDir;
                aligned = true;
            } else if (!previewActive && pearl::selectFastTurnRenderAim(launchStart, launchDir, frame.pos,
                                                                        frame.forward, tierOrigin, tierDir)) {
                aligned = true;
            }
            if (aligned) {
                pearl::Vec3 const newOrigin = withLaunchOffset(tierOrigin);
                bool const guardWasValid = lastHitValid;
                ::BlockPos const guardWasBlock = lastHitBlock;
                pearl::Vec3 const guardWasPos = lastHitPos;
                int const guardWasFacing = lastHitFacing;
                pearl::Vec3 guardHit{};
                // Default blocked: a guard exception keeps the old origin and
                // direction — never greenlights unknown.
                bool blocked = true;
                try {
                    blocked = clipSegment(launchOrigin, newOrigin, guardHit);
                } catch (...) {
                    blocked = true;
                }
                if (blocked) {
                    lastHitValid = guardWasValid;
                    lastHitBlock = guardWasBlock;
                    lastHitPos = guardWasPos;
                    lastHitFacing = guardWasFacing;
                } else {
                    launchOrigin = newOrigin;
                    simDir = tierDir;
                }
            }
        }
        int const playerDimId = static_cast<int>(player->getDimensionId());
        try {
            if (kind == pearl::ProjectileKind::Pearl) {
                pearl::Vec3 pearlVel = pearl::initialVelocity(simDir, pearlCfg.initialSpeed);
                sim = pearl::simulateTrajectory(launchOrigin, pearlVel, pearlCfg, clipSegment);
            } else if (kind == pearl::ProjectileKind::Trident) {
                pearl::Vec3 tridentVel =
                    pearl::tridentInitialVelocity(simDir, tridentCfg.basePower);
                sim = pearl::simulateTridentTrajectory(
                    launchOrigin, tridentVel, tridentCfg, clipSegment, liquidCheck
                );
            } else {
                // Arrow branch: charge-scaled launch, with air/liquid drag.
                // Liquid is sampled per tick from block materials
                // (Material::mLiquid, plain member — no call, no import); any
                // sampling failure means air drag (fail safe). Charge curve,
                // base power and the -0.1 spawn offset are unchanged (see
                // arrowCfg defaults above); only the eye basis/direction pass
                // through the 6c tiers.
                double charge = pearl::bowChargePower(usedTicks);
                pearl::Vec3 arrowVel = pearl::arrowInitialVelocity(simDir, charge, arrowCfg.basePower);
                sim = pearl::simulateArrowTrajectory(launchOrigin, arrowVel, arrowCfg, clipSegment, liquidCheck);
            }
        } catch (...) {
            return {};
        }
        if (sim.points.size() < 2)
            return {};
        auto result = std::make_shared<Preview>();
        result->eye = start;
        result->forward = fwd;
        result->anchor = tickPos;
        result->simStart = launchOrigin;
        result->simDir = simDir;
        result->kind = kind;
        result->dimId = playerDimId;
        result->usedTicks = usedTicks;
        result->simTimeMs = renderNowMs;
        result->sim = std::move(sim);
        result->lastHitValid = lastHitValid;
        result->lastHitBlockX = lastHitBlock.x;
        result->lastHitBlockY = lastHitBlock.y;
        result->lastHitBlockZ = lastHitBlock.z;
        result->lastHitPos = lastHitPos;
        result->lastHitFacing = lastHitFacing;
        if (PEARL_ENABLE_SHAPE_FIT && lastHitValid) {
            int const cell[] = {lastHitBlock.x, lastHitBlock.y, lastHitBlock.z};
            try {
                ::AABB queryBox{
                    ::Vec3{static_cast<float>(cell[0]), static_cast<float>(cell[1]), static_cast<float>(cell[2])},
                    ::Vec3{static_cast<float>(cell[0] + 1), static_cast<float>(cell[1] + 1),
                           static_cast<float>(cell[2] + 1)}};
                std::vector<::BlockSourceVisitor::CollisionShape> raw;
                std::vector<::AABB> scratch;
                blockSrc->fetchCollisionShapesAndBlocks(raw, queryBox, false, std::nullopt, &scratch);
                auto &boxes = result->boxes;
                boxes.reserve(raw.size());
                for (auto const &s : raw) {
                    ::AABB const &b = s.mAABB.get();
                    ::BlockPos const &bp = s.mBlockPos.get();
                    pearl::ShapeBox box;
                    box.minX = b.min.x;
                    box.minY = b.min.y;
                    box.minZ = b.min.z;
                    box.maxX = b.max.x;
                    box.maxY = b.max.y;
                    box.maxZ = b.max.z;
                    box.bx = bp.x;
                    box.by = bp.y;
                    box.bz = bp.z;
                    box.unloaded = s.mIsUnloadedChunk;
                    boxes.push_back(box);
                }
            } catch (...) {
                result->boxes.clear();
            }
        }
        return result;
    } catch (...) {
        return {};
    }
}
} // namespace pearlmod
