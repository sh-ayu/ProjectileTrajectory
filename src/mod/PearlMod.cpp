// ProjectileTrajectory mod implementation.
//
// API verification notes (checked against the LeviLamina 26.60.7 source tree
// used for this build):
//  * ll::event::render::AfterUIRenderEvent is emitted from ScreenView::render
//    (lazily hooked when a listener exists). screenView()/uiRenderContext()
//    are LL-implemented accessors (UIRenderEvent.cpp) -> link via
//    LeviLamina.lib.
//  * Shape-fit (fetchCollisionShapesAndBlocks) is compiled in with
//    PEARL_ENABLE_SHAPE_FIT=1 (xmake option shape_fit, default on; disable
//    with --shape_fit=n). Failures fall back to the full-cell hit face.
//  * ItemStackBase::getTypeName() returns Item::getSerializedName(), i.e. the
//    namespaced id ("minecraft:ender_pearl") — confirmed in the SDK sources
//    (mc/world/item/ItemStackBase.cpp). The core matcher also tolerates bare
//    or differently-namespaced spellings.
//  * In-world gating uses IMinecraftGame::isInGame() (pure virtual, reached
//    through the inline ClientInstance::getMinecraftGame()): no screen-name
//    dependence for the world check.
//  * Both overlays use one projection. A fresh world-render snapshot
//    (same renderer, <=250ms) is selected BEFORE simulation and drives both
//    the launch and the projection; otherwise the previous LRP or eye/view
//    estimate is used. ClientInstance::getCamera() is deliberately not used.
//    The preview launch interpolates the player's own view to the snapshot's
//    setupCamera alpha (getViewVector(alpha), getInterpolatedPosition(alpha)
//    plus the tick-state eye offset — getEyePos has no alpha overload) only
//    when the interpolated values match tick-state aim; otherwise the
//    tick-state eye/view is kept. Post-sim, a first-tick-behind render frame
//    falls back to the legacy frame for projection only (frame never blanks).
//  * Vertical FOV is the live effective render FOV when usable, else the
//    user's FieldOfView option. Live scalar only:
//    LevelRendererPlayer::getFov(1.0, true) (MCAPI prelink thunk, same family
//    as the other actor reads — no new hook type; alpha 1.0 = current-tick
//    end state, variable-FOV enabled so hold-zoom is included; no hotkey or
//    multiplier is inferred). It is accepted only when finite and within
//    [3, 170] degrees (zoom-aware; 3-10 deg hold-zoom magnifications are
//    legitimate), otherwise the option FOV (generic virtual read, [10, 170]
//    slider validation preserved, fallback 60°). This scalar is only used
//    when a world-render snapshot is unavailable or invalid. The
//    Lamium hold-zoom internals were not inspected — only this effective
//    scalar is read, never a field assumed to include zoom.
//  * "hud_screen" (vanilla HUD view name) comes from game UI data, not the
//    SDK, so it stays a documented assumption — but a mismatch now logs the
//    real screen name (capped) instead of failing silently, and the filter
//    fails safe (hidden, never misdrawn).
//  * UIRenderContext offers no flush API for rectangles (only flushText /
//    flushImages exist); fillRectangle/drawRectangle need no flush call.
//  * ClientInstance::getLocalPlayer() is virtual const -> vtable call, no
//    import needed. Player::getCarriedItem() is a virtual override -> vtable.
//  * ItemStackBase::isNull() is MCAPI ($isNull thunk via prelink);
//    getTypeName() is LLNDAPI (implemented by LeviLamina).
//  * Actor::getEyePos()/getViewVector() are MCAPI (prelink thunks).
//    Actor::getDimensionBlockSourceConst() is MCFOLD (= MCAPI import).
//  * BlockSource::clip 10-arg overload is virtual const -> vtable call.
//    Only HitResultType::Tile stops the simulation (blocks only, per spec);
//    Entity hits are ignored (documented simplification).
//  * UIRenderContext::fillRectangle/getFullClippingRectangle: virtuals ->
//    vtable calls. All overlay shapes (tapered line, block highlight) are
//    composed from fillRectangle only; drawRectangle is not used. RectangleArea
//    fields are TypedStorage<float> with assignment support (Alias.h), so
//    rect._x0 = ... works.
// Everything here is read-only w.r.t. game state; the only writes are pixels
// into the UI render context of the current frame.

#include "PearlMod.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ll/api/event/EventBus.h>
#include <ll/api/event/render/UIRenderEvent.h>
#include <ll/api/event/world/ClientLevelTickEvent.h>
#include <ll/api/memory/Hook.h>
#include <ll/api/service/TargetedBedrock.h>

#include <mc/client/game/ClientInstance.h>
#include <mc/client/game/IMinecraftGame.h>
#include <mc/client/gui/screens/ScreenView.h>
#include <mc/client/options/IOptionRegistry.h>
#include <mc/client/player/LocalPlayer.h>
#include <mc/client/renderer/BaseActorRenderContext.h>
#include <mc/client/renderer/game/LevelRenderer.h>
#include <mc/client/renderer/game/LevelRendererPlayer.h>
#include <mc/deps/core/math/Color.h>
#include <mc/deps/input/RectangleArea.h>
#include <mc/deps/renderer/Camera.h>
#include <mc/deps/vanilla_components/block_source_visitor/CollisionShape.h>
#include <mc/options/option_types/Option.h>
#include <mc/options/option_types/OptionID.h>
#include <mc/legacy/ActorRuntimeID.h>
#include <mc/world/actor/ActorType.h>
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

#include "core/pearl_sim.h"
#include "core/pearl_tracker.h"
#include "mod/BplOverlay.h"
#include "mod/ConfigPanel.h"
#include "mod/OverlayRaster.h"

#ifndef PEARL_ENABLE_SHAPE_FIT
#define PEARL_ENABLE_SHAPE_FIT 0
#endif

namespace {

using RenderClock = std::chrono::steady_clock;
struct RenderProjection {
    LevelRendererPlayer const* renderer;
    pearl::CameraBasis frame;
    RenderClock::time_point captured;
};
std::mutex projectionMutex;
std::optional<RenderProjection> pendingProjection, completedProjection;
bool setupHookInstalled = false, entityHookInstalled = false;

std::atomic<unsigned> inFlight{0};
struct CallbackScope {
    CallbackScope() { inFlight.fetch_add(1); }
    ~CallbackScope() {
        if (inFlight.fetch_sub(1) == 1) inFlight.notify_all();
    }
};
void drainCallbacks() {
    for (unsigned count; (count = inFlight.load()) != 0;) inFlight.wait(count);
}
LL_TYPE_INSTANCE_HOOK(
    PearlCaptureProjection, ll::memory::HookPriority::Highest, LevelRendererPlayer,
    &LevelRendererPlayer::setupCamera, void, mce::Camera& camera, float alpha
) {
    CallbackScope scope;
    origin(camera, alpha);
    if (pearlmod::PearlMod::getInstance().isShuttingDown()) return;
    try {
        std::lock_guard lock(projectionMutex);
        pendingProjection.reset();
        if (camera.viewMatrixStack->stack->empty() || camera.projectionMatrixStack->stack->empty()) return;
        auto const& v = *camera.viewMatrixStack->top()._m;
        auto const& p = *camera.projectionMatrixStack->top()._m;
        double const x = p[0][0], y = p[1][1];
        if (!(x > 0 && y > 0) || !std::isfinite(x) || !std::isfinite(y)) return;
        // Only accept a symmetric perspective projection, not a UI/orthographic pass.
        if (!(std::abs(p[2][3] + 1.0) < 1e-4 && std::abs(p[3][3]) < 1e-4
              && std::abs(p[2][0]) < 1e-4 && std::abs(p[2][1]) < 1e-4)) return;
        pearl::CameraBasis f;
        f.right = {v[0][0], v[1][0], v[2][0]};
        f.up = {v[0][1], v[1][1], v[2][1]};
        f.forward = {-v[0][2], -v[1][2], -v[2][2]};
        f.fovYDeg = pearl::sanitizeZoomFovDegrees(2.0 * std::atan(1.0 / y) * 180.0 / std::numbers::pi, 0.0);
        f.aspect = pearl::sanitizeAspect(y / x);
        if (!f.fovYDeg || !f.aspect || !pearl::isValidCameraBasis(f.right, f.up, f.forward)) return;
        f.right      = f.right.normalized();
        f.up         = f.up.normalized();
        f.forward    = f.forward.normalized();
        f.setupAlpha = alpha; // raw setupCamera alpha; validated at use, never trusted blindly
        pendingProjection = RenderProjection{this, f, RenderClock::now()};
    } catch (...) {
        // Never let projection capture disturb the game render pipeline.
    }
}

LL_TYPE_INSTANCE_HOOK(
    PearlCaptureWorldPosition, ll::memory::HookPriority::Normal, LevelRendererPlayer,
    &LevelRendererPlayer::$renderEntityEffects, void, BaseActorRenderContext& ctx
) {
    CallbackScope scope;
    origin(ctx);
    if (pearlmod::PearlMod::getInstance().isShuttingDown()) return;
    try {
        std::lock_guard lock(projectionMutex);
        if (!pendingProjection) return;
        if (pendingProjection->renderer != this) return;
        if (RenderClock::now() - pendingProjection->captured > std::chrono::milliseconds(250)) {
            pendingProjection.reset();
            return;
        }
        if (!ctx.mImpl) return;
        auto const& pos = ctx.mImpl->mCameraPosition.get();
        if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return;
        completedProjection = pendingProjection;
        completedProjection->frame.pos = {pos.x, pos.y, pos.z};
        pendingProjection.reset();
    } catch (...) {
        // Never let projection capture disturb the game render pipeline.
    }
}

std::optional<pearl::CameraBasis> takeRenderProjection(LevelRendererPlayer const* renderer) {
    std::lock_guard lock(projectionMutex);
    auto snapshot = std::exchange(completedProjection, std::nullopt);
    if (!snapshot || snapshot->renderer != renderer
        || RenderClock::now() - snapshot->captured > std::chrono::milliseconds(250)) return std::nullopt;
    return snapshot->frame;
}

} // namespace

namespace pearlmod {
namespace {

using pearloverlay::Rect;
using pearloverlay::Seg;

// Visual style (the clean single-line look of the Fabric "Projectile
// Preview" mod's gallery; its default line is opaque white, so only the
// one-line style is borrowed, not the colour or translucency):
//  * Path: one thin, semi-transparent black line that tapers with
//    distance (wider near the player, thinner far away), so it reads as a
//    line IN the world rather than a HUD decoration. Black is darker than
//    both blue sky and white clouds, where the old white line disappeared
//    (and an orange trial was still hard to see); the trade-off is weaker
//    contrast over dark terrain, caves and night sky. No shadow or border:
//    the line is a single pass, so its translucency is never stacked on a
//    dark underlay.
//    Runs abut along the line (OverlayRaster.h), so alpha doubles only in
//    the small corner squares where the run direction flips or the path
//    crosses itself on screen.
//  * Impact: ONLY the face the projectile actually hits is highlighted
//    (translucent blue tint + thin blue edge), drawn on the plane of the
//    real hit point. A full cube is deliberately NOT drawn: the overlay sits
//    on top of the world (no depth test), so a cube's side faces, which are
//    hidden by neighbouring blocks in reality, project onto those
//    neighbours' visible surfaces and make the target ambiguous. For the
//    same reason there is no outline halo or minimum-size frame (both spill
//    onto adjacent blocks at distance) and the edge is inset to stay inside
//    the face. The highlight never extends past the hit face.
// Everything is built from axis-aligned fillRectangle calls (the only
// verified primitive) by mod/OverlayRaster.h: segments are clipped to the
// screen first, then covered by adaptive runs along their major axis (one
// rect for an axis-aligned edge, one per UI unit only at 45 degrees), and
// the face by at most kMaxScanStrips strips. Every pass has a hard rect
// budget, so the fillRectangle count per frame is bounded:
//   path kPathBudget + kEdgeBudget + kMaxScanStrips.
// Sizes are in UI units (GUI-scaled), not physical pixels.
// Thinner pass: world width and max clamp both scaled 0.6x from the
// 0.035 / 0.7-2.0 look, so the taper keeps its shape. The far floor stays
// at 0.5 (1 UI unit wide, the rasteriser's run tolerance floor) so the far
// end never breaks up or flickers.
constexpr double kLineWorldHalf   = 0.021; // blocks; projected to set width by depth
constexpr double kLineMinHalf     = 0.5;   // UI units (far end never vanishes or flickers)
constexpr double kLineMaxHalf     = 1.2;   // UI units (near end never gets chunky)
// fillRectangle's alpha argument; the colour itself stays fully opaque. Whether
// this pass blends it is unconfirmed in-game; if it is ignored the line is
// simply solid black (still visible, never hidden).
constexpr float  kLineAlpha       = 0.40f; // 0.9 too dark, 0.55 still too heavy in-game
constexpr double kEdgeHalf        = 0.5;   // face edge: 1 UI unit wide
constexpr float  kFaceFillAlpha   = 0.3f;  // hit-face tint (terrain stays visible)
constexpr float  kFaceEdgeAlpha   = 0.95f;
constexpr int    kPathBudget      = 500;   // path rects (one pass, no shadow)
constexpr int    kEdgeBudget      = 400;   // hit-face edge rects (4 edges)
constexpr int    kMaxScanStrips   = 120;   // hit-face fill strips
// Worst case per frame: 500 + 400 + 120 = 1020 fillRectangle calls
// (1520 while the path also had a shadow pass; originally up to
// 2*2400 + 2400 + 240 = 7440, plus wasted offscreen steps).
// Sim caps live in pearl::SimConfig (300 ticks / 1024 blocks); the overlay
// draws whatever the sim returns, so near-vertical arcs and tall drops are
// never truncated by the renderer.

// A projected path vertex plus its camera depth (for width tapering).
struct LinePt {
    double x, y, depth;
};

void fillRect(
    ::MinecraftUIRenderContext& ctx,
    float                       x0,
    float                       y0,
    float                       x1,
    float                       y1,
    ::mce::Color const&          color,
    float                       alpha
) {
    ::RectangleArea r;
    r._x0 = x0;
    r._x1 = x1;
    r._y0 = y0;
    r._y1 = y1;
    ctx.fillRectangle(r, color, alpha);
}

} // namespace

PearlMod& PearlMod::getInstance() {
    static PearlMod instance;
    return instance;
}

// BedrockPackLab / simpRec handoff: lazily resolve and pin the target DLL with
// GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | PIN) before ever
// calling into it. Never calls if !pinned. Caches the pinned function pointer
// and throttles lookups when absent so normal play pays a single atomic load.
// Returns 1 only when simpRec/BPL accepted the whole batch (Clean recording);
// anything else (absent DLL/export, not recording, decline) falls back to local draw.
extern "C" {
struct BplHInstance__;
using BplHModule = BplHInstance__*;
__declspec(dllimport) int __stdcall GetModuleHandleExW(
    unsigned long flags, wchar_t const* name, BplHModule* outMod
);
__declspec(dllimport) void* __stdcall GetProcAddress(BplHModule mod, char const* name);
} // extern "C"

namespace {
constexpr unsigned long kBplFlagPin         = 0x00000001ul; // GET_MODULE_HANDLE_EX_FLAG_PIN
constexpr unsigned long kBplFlagFromAddress = 0x00000004ul; // GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
constexpr long long     kBplMissThrottleMs  = 2000;

std::atomic<pearlbpl::BplSubmitFn> g_bplFn{nullptr};
std::atomic<long long>             g_bplNextProbeMs{0};
std::mutex                         g_bplResolveMutex;

pearlbpl::BplSubmitFn resolveBplSubmitFn() noexcept {
    if (auto fn = g_bplFn.load(std::memory_order_acquire)) return fn;
    long long const nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                RenderClock::now().time_since_epoch()
    )
                                .count();
    if (nowMs < g_bplNextProbeMs.load(std::memory_order_relaxed)) return nullptr;

    std::lock_guard lock(g_bplResolveMutex);
    if (auto fn = g_bplFn.load(std::memory_order_acquire)) return fn;
    if (nowMs < g_bplNextProbeMs.load(std::memory_order_relaxed)) return nullptr;
    g_bplNextProbeMs.store(nowMs + kBplMissThrottleMs, std::memory_order_relaxed);

    BplHModule mod = nullptr;
    if (!GetModuleHandleExW(kBplFlagPin, L"simpRec.dll", &mod) || !mod) {
        mod = nullptr;
        if (!GetModuleHandleExW(kBplFlagPin, L"BedrockPackLab.dll", &mod) || !mod) {
            return nullptr;
        }
    }
    void* addr = GetProcAddress(mod, "BplSubmitOverlayV1");
    if (!addr) return nullptr;
    BplHModule pinnedMod = nullptr;
    bool const pinned    = GetModuleHandleExW(
                            kBplFlagFromAddress | kBplFlagPin,
                            reinterpret_cast<wchar_t const*>(addr),
                            &pinnedMod
                        ) != 0
                        && pinnedMod != nullptr;
    if (!pinned) return nullptr;

    auto fn = reinterpret_cast<pearlbpl::BplSubmitFn>(addr);
    g_bplFn.store(fn, std::memory_order_release);
    return fn;
}
} // namespace

int bplSubmitBatch(
    float guiW, float guiH, float clipX0, float clipY0, float clipX1, float clipY1,
    pearlbpl::BplOverlayItemV1 const* items, uint32_t count
) noexcept {
    try {
        auto fn = resolveBplSubmitFn();
        if (!fn) return 0;
        return fn(
            pearlbpl::kBplSourcePearl, guiW, guiH, clipX0, clipY0, clipX1, clipY1, items, count
        );
    } catch (...) {
        return 0;
    }
}

void PearlMod::bplClearIfActive() noexcept {
    try {
        if (!mBplActive.exchange(false, std::memory_order_relaxed)) return;
        bplSubmitBatch(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, nullptr, 0);
    } catch (...) {
    }
}

void PearlMod::bplClearIfStaleHud(ll::event::render::AfterUIRenderEvent& ev) noexcept {
    try {
        if (!mBplActive.load(std::memory_order_relaxed)) return;
        // Only the HUD layer may retire the batch; later per-view events of
        // the same frame (crosshair/toast/debug layers) leave BPL alone.
        if (ev.screenView().getScreenName() != "hud_screen") return;
        bplClearIfActive();
    } catch (...) {
    }
}

bool PearlMod::load() {
    if (!mSelf) return false;
    try {
        mLoaded = true;
        mSelf->getLogger().info("ProjectileTrajectory loaded (client overlay, read-only)");
        mConfigPath = mSelf->getConfigDir() / "config.json";
        if (!SettingsFile::migrate(mConfigPath))
            mSelf->getLogger().warn("ProjectileTrajectory: config migration skipped, check config.json");
        refreshSettings();
        return true;
    } catch (...) {
        return false;
    }
}

bool PearlMod::enable() {
    auto self = mSelfWeak.lock();
    if (!mLoaded || !self) return false;
    try {
        mShutdown.store(false, std::memory_order_release);
        if (!mTickListener) {
            auto& bus     = ll::event::EventBus::getInstance();
            mTickListener = bus.emplaceListener<ll::event::world::ClientLevelTickEvent>(
                [](ll::event::world::ClientLevelTickEvent& ev) {
                    CallbackScope scope;
                    try {
                        getInstance().onClientLevelTick(ev);
                    } catch (...) {
                    }
                },
                ll::event::EventPriority::Normal,
                mSelfWeak
            );
            self->getLogger().info("ProjectileTrajectory tick listener installed (ClientLevelTickEvent)");
        }
        if (!mUiListener) {
            auto& bus   = ll::event::EventBus::getInstance();
            mUiListener = bus.emplaceListener<ll::event::render::AfterUIRenderEvent>(
                [](ll::event::render::AfterUIRenderEvent& ev) {
                    CallbackScope scope;
                    try {
                        getInstance().onAfterUiRender(ev);
                    } catch (...) {
                    }
                },
                ll::event::EventPriority::Normal,
                mSelfWeak
            );
            self->getLogger().info("ProjectileTrajectory overlay listener installed (AfterUIRenderEvent)");
        }
        if (!setupHookInstalled) setupHookInstalled = PearlCaptureProjection::hook() == 0;
        if (setupHookInstalled && !entityHookInstalled) entityHookInstalled = PearlCaptureWorldPosition::hook() == 0;
        if (!entityHookInstalled && setupHookInstalled) {
            PearlCaptureProjection::unhook();
            setupHookInstalled = false;
        }
        return true;
    } catch (...) {
        disable();
        return false;
    }
}

bool PearlMod::disable() {
    // Signal shutdown with release semantics first so concurrent callbacks bail out.
    mShutdown.store(true, std::memory_order_release);
    ll::event::ListenerPtr tickListener;
    if (mTickListener) {
        tickListener = std::move(mTickListener);
        mTickListener.reset();
    }
    if (tickListener) {
        try {
            ll::event::EventBus::getInstance().removeListener(tickListener);
        } catch (...) {
        }
    }
    ll::event::ListenerPtr listener;
    if (mUiListener) {
        listener = std::move(mUiListener);
        mUiListener.reset();
    }
    if (listener) {
        try {
            ll::event::EventBus::getInstance().removeListener(listener);
        } catch (...) {
        }
    }
    drainCallbacks();
    mHudActive.store(false, std::memory_order_release);
    // Retire any live BPL batch first: no further frames will refresh it.
    bplClearIfActive();
    if (entityHookInstalled) {
        PearlCaptureWorldPosition::unhook();
        entityHookInstalled = false;
    }
    if (setupHookInstalled) {
        PearlCaptureProjection::unhook();
        setupHookInstalled = false;
    }
    {
        std::lock_guard lock(projectionMutex);
        pendingProjection.reset();
        completedProjection.reset();
    }
    drainCallbacks();
    mPreview.store(nullptr);
    mCameraTime = 0;
    {
        std::lock_guard lock(mSnapshotMutex);
        mEtaSnapshot = PearlEtaSnapshot{};
        mHasActiveCountdowns.store(false, std::memory_order_release);
    }
    mLastHeldPearlMs.store(0, std::memory_order_relaxed);
    {
        std::lock_guard lock(mTrackerMutex);
        mPearlTracker.clear();
        mLastAppliedHeldPearlMs = 0;
        mHasTrackerDim          = false;
    }
    mLastOptionFovMs = 0;
    mCachedOptionFov = pearl::kDefaultFovYDeg;
    return true;
}

void PearlMod::refreshSettings() {
    if (auto prefs = mSettings.poll(mConfigPath)) {
        mMasterEnabled.store(prefs->enabled);
        mPearlEnabled.store(prefs->pearl);
        mPearlTimeEnabled.store(prefs->pearlTime);
        mBowEnabled.store(prefs->bow);
        mTridentEnabled.store(prefs->trident);
    }
}

void PearlMod::onClientLevelTick(ll::event::world::ClientLevelTickEvent& ev) noexcept {
    if (mShutdown.load(std::memory_order_acquire)) return;
    try {
        refreshSettings();
        ::ClientInstance* client = nullptr;
        try {
            auto ref = ll::service::getClientInstance();
            if (ref.has_value()) client = &ref.value();
        } catch (...) {
            client = nullptr;
        }

        ::LocalPlayer* player = nullptr;
        bool           inGame = false;
        bool           hudActive = false;
        if (client) {
            try {
                player = client->getLocalPlayer();
                inGame = client->getMinecraftGame().isInGame();
                if (inGame && player) {
                    bool const showingMenu = client->isShowingMenu();
                    bool const hideHud     = client->getOptions().getHideHud();
                    hudActive = !showingMenu && !hideHud && client->getTopScreenName() == "hud_screen";
                }
            } catch (...) {
                player    = nullptr;
                inGame    = false;
                hudActive = false;
            }
        }
        mHudActive.store(hudActive, std::memory_order_release);
        if (player && inGame) mDimension.store(static_cast<int>(player->getDimensionId()));
        mPreview.store(hudActive && mMasterEnabled.load() ? predict(player) : nullptr);
        pearl::OverlayPrefs const prefs{
            mMasterEnabled.load(std::memory_order_relaxed),
            mPearlEnabled.load(std::memory_order_relaxed),
            mPearlTimeEnabled.load(std::memory_order_relaxed),
            mBowEnabled.load(std::memory_order_relaxed),
            mTridentEnabled.load(std::memory_order_relaxed),
        };
        if (!inGame || !player || !pearl::activePearlTimeOn(prefs)) {
            {
                std::lock_guard lock(mTrackerMutex);
                if (mPearlTracker.trackedCount() != 0 || mHasTrackerDim) {
                    mPearlTracker.clear();
                    mHasTrackerDim = false;
                }
            }
            {
                std::lock_guard lock(mSnapshotMutex);
                if (mEtaSnapshot.valid || !mEtaSnapshot.countdowns.empty()) {
                    mEtaSnapshot = PearlEtaSnapshot{};
                }
                mHasActiveCountdowns.store(false, std::memory_order_release);
            }
            return;
        }

        long long const nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    RenderClock::now().time_since_epoch()
        )
                                    .count();
        int const playerDim = static_cast<int>(player->getDimensionId());

        bool holdingPearl = false;
        try {
            ::ItemStack const& held = player->getCarriedItem();
            if (!held.isNull()) holdingPearl = pearl::isEnderPearlItem(held.getTypeName());
        } catch (...) {
            holdingPearl = false;
        }
        if (holdingPearl) {
            // Read by the tracker as a recent-hold hint for multiplayer servers
            // that omit projectile owner IDs; tick-side so it also works when
            // aiming at open sky (no landing preview ETA).
            mLastHeldPearlMs.store(nowMs, std::memory_order_relaxed);
        }

        ::Vec3 const eye = player->getEyePos();
        ::Vec3 const dir = player->getViewVector();
        pearl::TrackerPlayerContext tctx;
        tctx.playerUniqueId = player->getOrCreateUniqueID().rawID;
        tctx.eyePos         = {eye.x, eye.y, eye.z};
        tctx.viewDir        = {dir.x, dir.y, dir.z};
        tctx.holdingPearl   = holdingPearl;
        tctx.nowMs          = nowMs;

        std::vector<pearl::ObservedPearl> observed;
        ::Level const&                    level = ev.level();
        for (auto const& ent : level.getEntities()) {
            try {
                auto opt = ent.tryUnwrap();
                if (!opt.has_value()) continue;
                ::Actor* a = &opt.value();
                if (!a || a->mRemoved) continue;
                if (!a->hasType(::ActorType::Enderpearl)) continue;
                if (static_cast<int>(a->getDimensionId()) != playerDim) continue;
                uint64_t const rid = a->getRuntimeID().rawID;
                int64_t const  uid = a->getOrCreateUniqueID().rawID;
                uint64_t const key = (rid != 0) ? rid : static_cast<uint64_t>(uid);
                if (key == 0) continue;
                ::Vec3 const          p     = a->getPosition();
                ::Vec3 const          v     = a->getPosDelta();
                ::ActorUniqueID const owner = a->getOwnerId();
                pearl::ObservedPearl  obs;
                obs.id       = key;
                obs.pos      = {p.x, p.y, p.z};
                obs.vel      = {v.x, v.y, v.z};
                obs.hasOwner = (owner.rawID != -1 && owner.rawID != 0);
                obs.ownerId  = owner.rawID;
                observed.push_back(obs);
            } catch (...) {
                continue;
            }
        }

        // Run tracked-pearl resimulation (BlockSource::clip) on the game thread
        // so the UI render thread never calls BlockSource::clip for tracked pearls
        // and never contends on mTrackerMutex.
        pearl::PearlResimFn resimFn;
        if (!observed.empty()) {
            ::BlockSource const* blockSrc = nullptr;
            try {
                blockSrc = &player->getDimensionBlockSourceConst();
            } catch (...) {
                blockSrc = nullptr;
            }
            if (blockSrc) {
                ::Actor* actorForClip = player;
                resimFn = [blockSrc, actorForClip](pearl::Vec3 const& p, pearl::Vec3 const& v) -> pearl::SimResult {
                    pearl::SimConfig cfg;
                    auto             clipFn = [blockSrc, actorForClip](
                                      pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hitOut
                                  ) -> bool {
                        double const segLen = (b - a).length();
                        int          maxD   = static_cast<int>(std::ceil(segLen)) + 2;
                        if (maxD < 4) maxD = 4;
                        ::Vec3 ga(static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z));
                        ::Vec3 gb(static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z));
                        ::HitResult hr = blockSrc->clip(
                            ga, gb, false, ::ShapeType::Collision, maxD, false, false, actorForClip,
                            [](::BlockSource const&, ::Block const&, bool) { return true; }, false
                        );
                        if (!hr || hr.mType != ::HitResultType::Tile) return false;
                        hitOut = pearl::Vec3{hr.mPos.x, hr.mPos.y, hr.mPos.z};
                        return true;
                    };
                    return pearl::simulateTrajectory(p, v, cfg, clipFn);
                };
            }
        }

        std::vector<pearl::FlightCountdown> countdowns;
        {
            std::lock_guard lock(mTrackerMutex);
            long long const heldMs = mLastHeldPearlMs.load(std::memory_order_relaxed);
            if (heldMs > mLastAppliedHeldPearlMs) {
                mPearlTracker.noteHeldPearl(heldMs);
                mLastAppliedHeldPearlMs = heldMs;
            }
            if (mHasTrackerDim && mLastTrackerDim != playerDim) {
                mPearlTracker.clear();
            }
            mLastTrackerDim = playerDim;
            mHasTrackerDim  = true;
            mPearlTracker.update(tctx, observed, resimFn);
            countdowns = mPearlTracker.getCountdowns(nowMs, pearl::kMaxDisplayedPearls);
        }

        {
            std::lock_guard lock(mSnapshotMutex);
            mEtaSnapshot.valid      = true;
            mEtaSnapshot.playerDim  = playerDim;
            mEtaSnapshot.capturedMs = nowMs;
            mEtaSnapshot.countdowns = std::move(countdowns);
            mHasActiveCountdowns.store(!mEtaSnapshot.countdowns.empty(), std::memory_order_release);
        }
    } catch (...) {
        mPreview.store(nullptr);
        mHasActiveCountdowns.store(false);
        // Never let tick snapshotting disturb the game.
    }
}

void PearlMod::onAfterUiRender(ll::event::render::AfterUIRenderEvent& ev) noexcept {
    if (mShutdown.load(std::memory_order_acquire)) return;
    if (!mHudActive.load(std::memory_order_acquire)) {
        bplClearIfStaleHud(ev);
        return;
    }
    try {
        auto ref = ll::service::getClientInstance();
        if (ref.has_value() && ref.value().getOptions().getHideHud()) {
            bplClearIfStaleHud(ev);
            return;
        }
    } catch (...) {
    }
    std::optional<double> const previewEta = renderTrajectory(ev);
    renderPearlEtaOverlay(ev, previewEta);
}

// Consumes game-thread pearl ETA snapshots (never scans Level::getEntities() or
// calls BlockSource::clip() on the UI thread) and draws the stacked ETA badges
// (aimed preview + active in-flight pearl countdowns) on hud_screen.
void PearlMod::renderPearlEtaOverlay(
    ll::event::render::AfterUIRenderEvent& ev,
    std::optional<double>                  previewEtaSec
) noexcept {
    try {
        pearl::OverlayPrefs const prefs{
            mMasterEnabled.load(std::memory_order_relaxed),
            mPearlEnabled.load(std::memory_order_relaxed),
            mPearlTimeEnabled.load(std::memory_order_relaxed),
            mBowEnabled.load(std::memory_order_relaxed),
            mTridentEnabled.load(std::memory_order_relaxed),
        };
        if (!pearl::activePearlTimeOn(prefs)) {
            return;
        }

        // Recent-hold timestamps are recorded on the game tick (see
        // onClientLevelTick), not on the UI thread.

        // Fast exit when no tracked pearls have active countdowns.
        if (!mHasActiveCountdowns.load(std::memory_order_acquire)) {
            if (!previewEtaSec.has_value()) return;
            try {
                if (ev.screenView().getScreenName() != "hud_screen") return;
            } catch (...) {
                return;
            }
            ::MinecraftUIRenderContext& ctx  = ev.uiRenderContext();
            ::RectangleArea             full = ctx.getFullClippingRectangle();
            float const                 ox   = static_cast<float>(full._x0);
            float const                 oy   = static_cast<float>(full._y0);
            float const                 sw   = static_cast<float>(full._x1) - ox;
            float const                 sh   = static_cast<float>(full._y1) - oy;
            std::vector<pearlpanel::PanelRect> const rects =
                pearlpanel::buildPearlEtaStack(previewEtaSec, {}, ox, oy, sw, sh);
            for (pearlpanel::PanelRect const& r : rects) {
                fillRect(ctx, r.x0, r.y0, r.x1, r.y1, ::mce::Color{r.color.r, r.color.g, r.color.b, 1.0f}, 1.0f);
            }
            return;
        }

        // Only draw on the HUD layer (skip extra non-HUD UI views).
        try {
            if (ev.screenView().getScreenName() != "hud_screen") return;
        } catch (...) {
            return;
        }

        int const curDim = mDimension.load();
        long long const nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    RenderClock::now().time_since_epoch()
        )
                                    .count();

        std::vector<double> flightSecs;
        try {
            PearlEtaSnapshot snap;
            {
                std::lock_guard lock(mSnapshotMutex);
                snap = mEtaSnapshot;
            }
            if (snap.valid && snap.playerDim == curDim && nowMs >= snap.capturedMs
                && nowMs - snap.capturedMs <= 250 && !snap.countdowns.empty()) {
                double const elapsedS = static_cast<double>(nowMs - snap.capturedMs) / 1000.0;
                double const deltaS   = (elapsedS > 0.0 && std::isfinite(elapsedS)) ? elapsedS : 0.0;
                flightSecs.reserve(snap.countdowns.size());
                for (auto const& cd : snap.countdowns) {
                    double rem = cd.remainingS - deltaS;
                    if (!(rem > 0.0) || !std::isfinite(rem)) rem = 0.0;
                    flightSecs.push_back(rem);
                }
            }
        } catch (...) {
            // Keep preview ETA even if active snapshot consumption fails.
        }

        if (!previewEtaSec.has_value() && flightSecs.empty()) return;

        ::MinecraftUIRenderContext& ctx  = ev.uiRenderContext();
        ::RectangleArea             full = ctx.getFullClippingRectangle();
        float const                 ox   = static_cast<float>(full._x0);
        float const                 oy   = static_cast<float>(full._y0);
        float const                 sw   = static_cast<float>(full._x1) - ox;
        float const                 sh   = static_cast<float>(full._y1) - oy;
        std::vector<pearlpanel::PanelRect> const rects =
            pearlpanel::buildPearlEtaStack(previewEtaSec, flightSecs, ox, oy, sw, sh);
        for (pearlpanel::PanelRect const& r : rects) {
            fillRect(ctx, r.x0, r.y0, r.x1, r.y1, ::mce::Color{r.color.r, r.color.g, r.color.b, 1.0f}, 1.0f);
        }
    } catch (...) {
        // Never let the ETA overlay disturb the game or the UI pipeline.
    }
}

std::optional<double> PearlMod::renderTrajectory(ll::event::render::AfterUIRenderEvent& ev) noexcept {
    try {
        if (ev.screenView().getScreenName() != "hud_screen") return std::nullopt;
        bool bplAcceptedThisFrame = false;
        struct BplHudGuard {
            PearlMod* self;
            bool*     accepted;
            ~BplHudGuard() {
                if (!*accepted) self->bplClearIfActive();
            }
        } bplGuard{this, &bplAcceptedThisFrame};

        pearl::OverlayPrefs const prefs{
            mMasterEnabled.load(std::memory_order_relaxed),
            mPearlEnabled.load(std::memory_order_relaxed),
            mPearlTimeEnabled.load(std::memory_order_relaxed),
            mBowEnabled.load(std::memory_order_relaxed),
            mTridentEnabled.load(std::memory_order_relaxed),
        };
        auto preview = mPreview.load();
        if (!preview || preview->dimId != mDimension.load()) return std::nullopt;
        pearl::ProjectileKind const kind = preview->kind;
        bool const isArrow = kind == pearl::ProjectileKind::Arrow;
        bool const isTrident = kind == pearl::ProjectileKind::Trident;
        bool const showPearl = kind == pearl::ProjectileKind::Pearl;
        bool const showBow = isArrow;
        bool const showTrident = isTrident;
        auto const& start = preview->eye;
        auto const& fwd = preview->forward;
        auto const& lastHitPos = preview->lastHitPos;
        auto const lastHitValid = preview->lastHitValid;
        auto const lastHitFacing = preview->lastHitFacing;
        ::BlockPos const lastHitBlock(preview->lastHitBlockX, preview->lastHitBlockY, preview->lastHitBlockZ);
        auto ref = ll::service::getClientInstance();
        if (!ref.has_value()) return std::nullopt;
        auto* client = &ref.value();
        if (!pearl::pearlBranchOn(prefs, showPearl) && !pearl::bowBranchOn(prefs, showBow)
            && !pearl::tridentBranchOn(prefs, showTrident)) {
            return std::nullopt;
        }
        long long const renderNowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                          RenderClock::now().time_since_epoch()
        )
                                          .count();
        if (renderNowMs - preview->simTimeMs > 250) return std::nullopt;
        double optionFov = mCachedOptionFov;
        if (mLastOptionFovMs == 0 || renderNowMs - mLastOptionFovMs >= 500) {
            try {
                ::IOptionRegistry&       opts    = client->getOptions();
                std::optional<::Option*> maybeOp = opts.getIfValid(::OptionID::FieldOfView);
                if (maybeOp.has_value() && maybeOp.value() != nullptr) {
                    std::vector<std::pair<std::string, std::string>> props;
                    maybeOp.value()->save(props);
                    optionFov = pearl::parseFovDegrees(props, pearl::kDefaultFovYDeg);
                } else {
                    optionFov = pearl::kDefaultFovYDeg;
                }
            } catch (...) {
                optionFov = pearl::kDefaultFovYDeg;
            }
            mCachedOptionFov = optionFov;
            mLastOptionFovMs = renderNowMs;
        }
        // 5) Projection frame (legacy-only position/direction): ONE frame for
        // the trajectory AND the hit-face projection (resolved below; both
        // project with it, so they can never disagree). LevelRendererPlayer
        // camera snapshots when available, else eye + view — the
        // previously-shipped, visibly-working projection. No live mce::Camera
        // read participates (see file-header notes); only the effective FOV
        // scalar below is read live (LevelRendererPlayer::getFov, MCAPI
        // prelink thunk like the other actor reads — no new hook type).
        pearl::Vec3                             legacyPos = start;
        pearl::Vec3                             legacyFwd = fwd;
        std::shared_ptr<::LevelRendererPlayer> lrp;
        try {
            if (::LevelRenderer* lr = client->getLevelRenderer()) {
                lrp = lr->mLevelRendererPlayer; // shared_ptr copy (member, not a call)
                if (lrp) {
                    ::Vec3 cp = lrp->mCameraPos.get();
                    ::Vec3 tp = lrp->mCameraTargetPos.get();
                    pearl::Vec3 d{
                        static_cast<double>(tp.x) - static_cast<double>(cp.x),
                        static_cast<double>(tp.y) - static_cast<double>(cp.y),
                        static_cast<double>(tp.z) - static_cast<double>(cp.z),
                    };
                    if (d.length() > 1e-6) {
                        legacyPos = pearl::Vec3{cp.x, cp.y, cp.z};
                        legacyFwd = d.normalized();
                    }
                }
            }
        } catch (...) {
            legacyPos = start;
            legacyFwd = fwd;
        }
        // Effective FOV scalar: live LevelRendererPlayer::getFov(1.0, true)
        // when it returns finite valid perspective degrees, else the option
        // FOV above. Position/direction/basis/aspect stay legacy; only this
        // scalar is live, and ONE frame (below) feeds both the path and the
        // hit face. Alpha 1.0 = current-tick end state; variable-FOV enabled
        // so hold-zoom magnification is included (that is the scalar we need;
        // no hotkey or multiplier is inferred anywhere). Any read failure
        // keeps the option FOV (normal rendering unchanged).
        double effectiveFov = optionFov;
        bool   haveLiveFov  = false;
        double liveFov      = 0.0;
        if (lrp) {
            try {
                float f  = lrp->getFov(1.0f, true);
                liveFov  = static_cast<double>(f);
                haveLiveFov = true;
            } catch (...) {
                haveLiveFov = false;
            }
        }
        effectiveFov = pearl::selectEffectiveFov(haveLiveFov, liveFov, optionFov);
        pearl::CameraBasis frame = pearl::makeFallbackFrame(legacyPos, legacyFwd, effectiveFov);
        if (haveLiveFov && std::isfinite(liveFov)
            && std::fabs(effectiveFov - optionFov) > 5.0 && !mLoggedZoomFov.exchange(true)) {
            // Small bounded zoom evidence (FOV degrees only — no coords, no
            // personal data): distinguishes a zoom session (live << option)
            // from a normal session in the log.
            try {
                if (auto self = mSelfWeak.lock()) {
                    self->getLogger().info(
                        "ProjectileTrajectory: zoom FOV active (option={}, effective={})",
                        static_cast<int>(std::lround(optionFov)),
                        static_cast<int>(std::lround(effectiveFov))
                    );
                }
            } catch (...) {
            }
        }

        // 6) Shared snapshot selection BEFORE simulation. The same fresh
        // world-render snapshot (same renderer, <=250ms old) drives BOTH the
        // launch interpolation below and the projection frame, so the line
        // and the face can never disagree about which pass they belong to.
        // The behind-camera part of the blank-overlay guard needs the first
        // simulated tick, so it runs post-sim as a frame-only fallback.
        bool  renderAccepted = false;
        if (auto rendered = takeRenderProjection(lrp.get())) {
            if ((rendered->pos - legacyPos).length() <= 2.0
                && pearl::dot(rendered->forward, legacyFwd.normalized()) > 0.9) {
                frame          = *rendered;
                renderAccepted = true;
                if (!mLoggedRenderProjection.exchange(true)) {
                    try {
                        if (auto self = mSelfWeak.lock())
                            self->getLogger().info("ProjectileTrajectory: using world-render projection");
                    } catch (...) {
                    }
                }
            }
        }
        if (renderAccepted) {
            std::lock_guard lock(mCameraMutex);
            mLastCamera = frame;
            mCameraTime = renderNowMs;
        }
        // Render-time aim continuity (no block queries here): the tick
        // prediction may be up to one game tick old, so during mouse movement
        // its direction can differ from the current render camera ray. When
        // the tick sim is no longer tightly aligned, rebuild the free-flight
        // path from the current camera frame so the line stays anchored to the
        // crosshair; the marker stays on the latest tick hit.
        bool const firstPerson = (frame.pos - preview->eye).length() <= 2.0;
        // In third person the camera can orbit independently of the player's
        // view vector, so only a first-person render ray may re-aim the path.
        pearl::Vec3 const renderDir = firstPerson ? frame.forward.normalized() : preview->simDir.normalized();
        pearl::Vec3 renderAnchorBase = firstPerson ? frame.pos : preview->eye;
        if (showPearl) {
            // Pearls spawn from anchor=origin (feet). In first person shift the
            // render camera by the tick-state eye-to-feet offset to recover the
            // corresponding render-space feet; third person uses the tick feet.
            if (firstPerson) {
                pearl::Vec3 const eyeOffset{
                    preview->eye.x - preview->anchor.x,
                    preview->eye.y - preview->anchor.y,
                    preview->eye.z - preview->anchor.z,
                };
                renderAnchorBase = pearl::Vec3{
                    frame.pos.x - eyeOffset.x,
                    frame.pos.y - eyeOffset.y,
                    frame.pos.z - eyeOffset.z,
                };
            } else {
                renderAnchorBase = preview->anchor;
            }
        }
        // Arrow and trident launches carry the projectile offset (0, -0.1, 0);
        // compare against that same expected launch point so an intentional
        // spawn offset does not look like a misaligned first-person camera.
        double const launchOffsetY = (isArrow || isTrident) ? -0.1 : 0.0;
        pearl::Vec3 const expectedRenderStart{
            renderAnchorBase.x, renderAnchorBase.y + launchOffsetY, renderAnchorBase.z
        };
        bool const tickPathAligned = pearl::renderAimAligned(
            preview->simStart, preview->simDir, expectedRenderStart, renderDir, firstPerson,
            pearl::kRenderAimPathMinDot, pearl::kRenderAimPathMaxLateral
        );
        pearl::SimResult liveSim;
        pearl::SimResult const* simPtr = &preview->sim;
        if (!tickPathAligned) {
            int cap = 0;
            if (preview->sim.hit && std::isfinite(preview->sim.hitTicks) && preview->sim.hitTicks > 0.0) {
                cap = std::max(1, static_cast<int>(std::ceil(preview->sim.hitTicks)));
            }
            liveSim = pearl::simulateAimPreview(kind, preview->usedTicks, renderAnchorBase, renderDir, cap);
            if (liveSim.points.size() >= 2) simPtr = &liveSim;
        }
        auto const& pathSim = *simPtr;
        auto const& markerSim = preview->sim; // tick hit block/face, kept visible while moving
        // No known-block intersection -> no landing marker, and per spec no
        // bogus marker at max range either. Still draw the free-flight path.
        // The marker is intentionally NOT gated on render-frame alignment:
        // hiding it during mouse movement caused it to flicker away between
        // 20 Hz ticks; it stays on the latest tick hit face until the next tick.
        bool showMarker = markerSim.hit && markerSim.points.size() >= 2;

        // 8) Project into the UI coordinate space of this frame. The clipping
        // rectangle's origin (x0, y0) is kept: projection runs in rect-local
        // space and dots are translated by the origin at draw time, so a
        // non-zero origin (safe area / GUI scale) cannot shift the overlay.
        ::MinecraftUIRenderContext& ctx = ev.uiRenderContext();
        double                      ox = 0.0, oy = 0.0, sw = 0.0, sh = 0.0;
        try {
            ::RectangleArea full = ctx.getFullClippingRectangle();
            ox                   = static_cast<double>(static_cast<float>(full._x0));
            oy                   = static_cast<double>(static_cast<float>(full._y0));
            sw                   = static_cast<double>(static_cast<float>(full._x1) - static_cast<float>(full._x0));
            sh                   = static_cast<double>(static_cast<float>(full._y1) - static_cast<float>(full._y0));
        } catch (...) {
            return std::nullopt;
        }
        if (!(sw > 0.0) || !(sh > 0.0)) return std::nullopt;

        // Blank-overlay guard (post-sim, frame-only fallback). The accepted
        // render frame is kept whenever ANY simulated point projects in
        // front of it (first visible run wins): the eye sits almost on the
        // render camera in first person, so a merely initial behind-camera
        // or near-plane point must never switch the whole projection when
        // the path can still enter front. Only a fully-behind path means
        // the snapshot was inconsistent for this exact throw (e.g. a stale
        // pass slipped the pre-sim checks) — then fall back to the legacy
        // frame for projection. Frame-only on purpose (no re-sim). Marker
        // logic is untouched (showMarker as simulated). renderAccepted is
        // cleared so the diagnostic below logs the frame actually used
        // (proj=fallback/rejected).
        std::vector<pearl::Vec3> displayPoints;
        bool const alignLine = showPearl && firstPerson;
        auto prepareLine = [&] {
            if (alignLine) {
                displayPoints = pathSim.points;
                pearl::alignPearlLine(displayPoints, frame.pos, frame.forward);
            }
        };
        prepareLine();
        auto const& linePoints = alignLine ? displayPoints : pathSim.points;
        std::vector<pearl::IndexRun> pathRuns = pearl::visiblePathRuns(
            linePoints.data(), linePoints.size(), 1, frame.pos, frame.right,
            frame.up, frame.forward, frame.fovYDeg, frame.aspect, sw, sh
        );
        if (renderAccepted && pathRuns.empty()) {
            frame          = pearl::makeFallbackFrame(legacyPos, legacyFwd, effectiveFov);
            renderAccepted = false;
            prepareLine();
            pathRuns       = pearl::visiblePathRuns(
                linePoints.data(), linePoints.size(), 1, frame.pos, frame.right,
                frame.up, frame.forward, frame.fovYDeg, frame.aspect, sw, sh
            );
        }

        ::mce::Color const lineColor(0, 0, 0); // black, see kLineAlpha
        ::mce::Color const boxFillColor(64, 150, 255);
        // Edge: a touch lighter than the fill on dark terrain, but saturated
        // enough to stay distinct from snow, sand and quartz.
        ::mce::Color const boxEdgeColor(95, 175, 255);
        bool               drew = false;
        try {
            // Depth along the camera forward (same basis as the projector),
            // used only to taper the line width with distance.
            pearl::Vec3 const f     = frame.forward.normalized();
            double const      tanH  = std::tan(frame.fovYDeg * 3.14159265358979323846 / 360.0);
            double const      focalY = tanH > 1e-9 ? (sh * 0.5) / tanH : sh;
            auto halfForDepth = [focalY](double depth) {
                double h = depth > 1e-6 ? kLineWorldHalf * focalY / depth : kLineMaxHalf;
                return std::clamp(h, kLineMinHalf, kLineMaxHalf);
            };

            // a) Impact box: the unit cube of the hit block. Only trusted
            // when the recorded clip hit is the hit the sim stopped on;
            // otherwise no box (fail safe: never highlight the wrong block).
            std::vector<Rect> faceFill, faceEdges;
            if (showMarker && lastHitValid && (lastHitPos - markerSim.hitPos).length() < 1e-3
                && markerSim.points.size() >= 2) {
                pearl::Vec3 const hp  = markerSim.hitPos;
                pearl::Vec3 const dir = (hp - markerSim.points[markerSim.points.size() - 2]).normalized();
                double const      h[3] = {hp.x, hp.y, hp.z};
                double const      d[3] = {dir.x, dir.y, dir.z};

                // Hit block cell. HitResult::mBlock from the same clip call
                // is the primary source; it is accepted only if the hit
                // point lies in (or on the boundary of) that cell, allowing
                // up to 0.5 above it for tall collision shapes (fences,
                // walls). Otherwise fall back to the cell the flight enters
                // just past the hit point.
                int  cell[3] = {lastHitBlock.x, lastHitBlock.y, lastHitBlock.z};
                bool cellOk  = true;
                for (int a = 0; a < 3; ++a) {
                    double lo = cell[a] - 0.01, hi = cell[a] + 1.01 + (a == 1 ? 0.5 : 0.0);
                    if (h[a] < lo || h[a] > hi) cellOk = false;
                }
                if (!cellOk) {
                    for (int a = 0; a < 3; ++a) cell[a] = static_cast<int>(std::floor(h[a] + d[a] * 1e-3));
                }

                // Entry face axis + sign. Primary: HitResult::mFacing, using
                // the SDK's FacingID order (Down 0, Up 1, North 2, South 3,
                // West 4, East 5; mc/common/FacingID.h) and the vanilla
                // convention North = -Z, West = -X. The face is accepted only
                // if its outward normal opposes the flight direction (a
                // projectile can only enter a face it moves into), which
                // also guards against the axis convention being wrong.
                // Fallback: among axes the flight moves along, the one
                // where the hit point is closest to a block boundary
                // (cell-independent, so a wrong cell cannot skew it).
                static constexpr int kAxis[6] = {1, 1, 2, 2, 0, 0};
                static constexpr int kSign[6] = {-1, 1, -1, 1, -1, 1};
                int axis = -1, sign = 0;
                if (lastHitFacing >= 0 && lastHitFacing < 6
                    && kSign[lastHitFacing] * d[kAxis[lastHitFacing]] < 0.0) {
                    axis = kAxis[lastHitFacing];
                    sign = kSign[lastHitFacing];
                } else {
                    double best = 1e300;
                    for (int a = 0; a < 3; ++a) {
                        if (std::abs(d[a]) < 1e-9) continue;
                        int    s    = d[a] > 0.0 ? -1 : 1; // face opposing motion
                        double dist = std::abs(h[a] - std::round(h[a]));
                        if (dist < best) {
                            best = dist;
                            axis = a;
                            sign = s;
                        }
                    }
                }

                // Face quad: on the plane through the actual hit point (so a
                // slab top is drawn at the slab, not the cell top), spanning
                // the hit cell on the other two axes. The cell's coordinate
                // on the entry axis is never used, so an off-by-one cell
                // along the flight direction (block vs. the air in front of
                // it) cannot shift the highlight onto a neighbour. Back-facing or partly
                // behind-camera faces are skipped (never mirrored).
                if (axis >= 0) {
                    int const   u = (axis + 1) % 3, v = (axis + 2) % 3;
                    pearl::Vec3 n{};
                    (axis == 0 ? n.x : axis == 1 ? n.y : n.z) = static_cast<double>(sign);
                    double const uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                    double       quad[4][2];
                    bool         ok = pearl::dot(n, frame.pos - hp) > 0.0;
                    // Partial-block fit: shrink the tangential span from the
                    // full cell to the collision shape actually hit (slab
                    // sides, stair steps, fence posts...). One bounded query
                    // over exactly this cell, same-cell shapes only, plane +
                    // containment matched with float-ULP-aware tolerances (see
                    // pearl::selectHitFaceSpan). The hit position and its plane
                    // never move — only c[u]/c[v] may span a sub-range — so a
                    // wrong-or-missing answer can only fall back to the
                    // full-cell quad drawn before, never to a shifted marker.
                    // Virtual const call on the existing BlockSource (same as
                    // clip: no new import); guarded so query failures keep the
                    // old behaviour. Compiled in with PEARL_ENABLE_SHAPE_FIT=1
                    // (xmake option shape_fit, default on); --shape_fit=n
                    // builds keep the full-cell span.
                    double loU = static_cast<double>(cell[u]), hiU = loU + 1.0;
                    double loV = static_cast<double>(cell[v]), hiV = loV + 1.0;
                    if (PEARL_ENABLE_SHAPE_FIT && ok) {
                        try {
                        auto const& boxes = preview->boxes;
                            pearl::FaceSpan const fit = pearl::selectHitFaceSpan(
                                hp, axis, sign, cell[0], cell[1], cell[2], boxes
                            );
                            if (fit.use) {
                                loU = fit.u0;
                                hiU = fit.u1;
                                loV = fit.v0;
                                hiV = fit.v1;
                            }
                        } catch (...) {
                            // keep the full-cell span
                        }
                    }
                    for (int i = 0; i < 4 && ok; ++i) {
                        double c[3];
                        c[axis] = h[axis];
                        c[u]    = loU + (hiU - loU) * uv[i][0];
                        c[v]    = loV + (hiV - loV) * uv[i][1];
                        pearl::ScreenPoint sp = pearl::projectPointWithBasis(
                            pearl::Vec3{c[0], c[1], c[2]},
                            frame.pos,
                            frame.right,
                            frame.up,
                            frame.forward,
                            frame.fovYDeg,
                            frame.aspect,
                            sw,
                            sh
                        );
                        if (sp.behind) ok = false;
                        quad[i][0] = sp.x;
                        quad[i][1] = sp.y;
                    }
                    if (ok) {
                        pearloverlay::scanFillConvex(faceFill, quad, 4, sw, sh, kMaxScanStrips);
                        // Inset the edge toward the face centre by its half
                        // width so the 1-unit line stays inside the face
                        // instead of straddling into the neighbour. Faces too
                        // small to inset keep their exact outline.
                        double cx = 0, cy = 0;
                        for (auto const& q : quad) {
                            cx += q[0] * 0.25;
                            cy += q[1] * 0.25;
                        }
                        double inset[4][2];
                        for (int i = 0; i < 4; ++i) {
                            double vx = cx - quad[i][0], vy = cy - quad[i][1];
                            double len = std::sqrt(vx * vx + vy * vy);
                            double k   = len > 4.0 * kEdgeHalf ? kEdgeHalf / len : 0.0;
                            inset[i][0] = quad[i][0] + vx * k;
                            inset[i][1] = quad[i][1] + vy * k;
                        }
                        // No blow-up guard for edges: all four corners are in
                        // front of the camera (checked above), and clipping
                        // makes even huge near-target edges cost only their
                        // on-screen part.
                        std::vector<Seg> edges;
                        for (int i = 0; i < 4; ++i) {
                            int j = (i + 1) % 4;
                            edges.push_back(
                                {inset[i][0], inset[i][1], kEdgeHalf, inset[j][0], inset[j][1], kEdgeHalf}
                            );
                        }
                        pearloverlay::rasterSegments(edges, sw, sh, kEdgeBudget, false, faceEdges);
                    }
                }
            }

            // b) Path line: project the visible runs (eye origin skipped by
            // the runs themselves), emitting segments ONLY between adjacent
            // sim indices inside one run. A leading behind-camera or shallow
            // near-plane prefix is skipped without switching frames; a
            // mid-path gap ends its run and the next visible run resumes
            // after it — never reordered, never bridged, later visible path
            // never erased. Rasterises with a depth-tapered width.
            std::vector<LinePt> line;
            line.reserve(linePoints.size());
            std::vector<Seg> pathSegs;
            pathSegs.reserve(linePoints.size());
            for (pearl::IndexRun const& run : pathRuns) {
                size_t const base = line.size();
                for (size_t i = run.begin; i < run.end; ++i) {
                    pearl::ScreenPoint sp = pearl::projectPointWithBasis(
                        linePoints[i],
                        frame.pos,
                        frame.right,
                        frame.up,
                        frame.forward,
                        frame.fovYDeg,
                        frame.aspect,
                        sw,
                        sh
                    );
                    if (sp.behind) continue; // cannot happen (runs are visible); never mirror
                    line.push_back({sp.x, sp.y, pearl::dot(linePoints[i] - frame.pos, f)});
                }
                for (size_t k = base + 1; k < line.size(); ++k) {
                    LinePt const& a = line[k - 1];
                    LinePt const& b = line[k];
                    pathSegs.push_back({a.x, a.y, halfForDepth(a.depth), b.x, b.y, halfForDepth(b.depth)});
                }
            }
            // Keep the projected points unchanged. Pulling just the first
            // few points toward the reticle can create a bend in screen space.
            // (pathSegs was emitted per visible run above, adjacent indices
            // only, so gaps are never bridged.)
            std::vector<Rect> lineRects;
            pearloverlay::rasterSegments(pathSegs, sw, sh, kPathBudget, true, lineRects);

            // Draw order: face tint, path, face edge last so the line never
            // breaks the outline of the target face. Rects are rect-local;
            // translate by the clipping origin.
            float const fx = static_cast<float>(ox), fy = static_cast<float>(oy);
            // Opt-in BedrockPackLab handoff: the same final rects, in the same
            // fill->path->edge order and alpha, with absolute GUI coordinates.
            // BPL draws them itself only when it accepts the WHOLE batch
            // (return 1); any other outcome keeps the local draws below
            // unchanged (fallback). Geometry, colors, order and alphas are
            // never altered by this block.
            bool bplTook = false;
            {
                size_t const total = faceFill.size() + lineRects.size() + faceEdges.size();
                if (total == 0) {
                    // Nothing visible on the HUD: drop any stale BPL batch.
                    bplClearIfActive();
                } else if (total > pearlbpl::kBplMaxItems) {
                    // Over cap (unreachable: budgets sum to 1020): stay
                    // truthful with local draws and retire the stale batch.
                    bplClearIfActive();
                } else {
                    std::vector<pearlbpl::BplOverlayItemV1> batch;
                    batch.reserve(total);
                    for (Rect const& r : faceFill)
                        pearlbpl::bplPushRect(
                            batch, r.x0 + fx, r.y0 + fy, r.x1 + fx, r.y1 + fy,
                            pearlbpl::bplPackRgba(
                                boxFillColor.r, boxFillColor.g, boxFillColor.b, kFaceFillAlpha
                            )
                        );
                    for (Rect const& r : lineRects)
                        pearlbpl::bplPushRect(
                            batch, r.x0 + fx, r.y0 + fy, r.x1 + fx, r.y1 + fy,
                            pearlbpl::bplPackRgba(
                                lineColor.r, lineColor.g, lineColor.b, kLineAlpha
                            )
                        );
                    for (Rect const& r : faceEdges)
                        pearlbpl::bplPushRect(
                            batch, r.x0 + fx, r.y0 + fy, r.x1 + fx, r.y1 + fy,
                            pearlbpl::bplPackRgba(
                                boxEdgeColor.r, boxEdgeColor.g, boxEdgeColor.b, kFaceEdgeAlpha
                            )
                        );
                    // Denominator/clip: getFullClippingRectangle is the only
                    // verified GUI-space API, so its absolute extents are the
                    // real full-GUI size (origin-zero frames: equal to sw/sh).
                    float const guiW = static_cast<float>(ox + sw), guiH = static_cast<float>(oy + sh);
                    float const cx0 = static_cast<float>(ox), cy0 = static_cast<float>(oy);
                    int const   rc = bplSubmitBatch(
                        guiW, guiH, cx0, cy0, guiW, guiH, batch.data(),
                        static_cast<uint32_t>(batch.size())
                    );
                    if (rc == 1) {
                        bplTook              = true;
                        bplAcceptedThisFrame = true;
                        mBplActive.store(true, std::memory_order_relaxed);
                    } else {
                        // Declined/unavailable: retire any live batch before
                        // falling back to local draws so nothing double-draws.
                        bplClearIfActive();
                    }
                }
            }
            auto draw = [&](Rect const& r, ::mce::Color const& c, float a) {
                fillRect(ctx, r.x0 + fx, r.y0 + fy, r.x1 + fx, r.y1 + fy, c, a);
            };
            if (!bplTook) {
                for (Rect const& r : faceFill) draw(r, boxFillColor, kFaceFillAlpha);
                for (Rect const& r : lineRects) draw(r, lineColor, kLineAlpha);
                for (Rect const& r : faceEdges) draw(r, boxEdgeColor, kFaceEdgeAlpha);
            }
            drew = !lineRects.empty() || !faceFill.empty() || !faceEdges.empty();
        } catch (...) {
            return std::nullopt;
        }
        if (drew) {
            // Pearl and bow log separately (one line each per session) so the
            // original pearl line is preserved verbatim.
            if (showPearl && !mLoggedFirstDraw.exchange(true)) {
                try {
                    if (auto self = mSelfWeak.lock())
                        self->getLogger().info("ProjectileTrajectory: overlay drawn (pearl held, hud_screen)");
                } catch (...) {
                }
            } else if (showBow && !mLoggedFirstBowDraw.exchange(true)) {
                try {
                    if (auto self = mSelfWeak.lock())
                        self->getLogger().info("ProjectileTrajectory: overlay drawn (bow drawing, hud_screen)");
                } catch (...) {
                }
            } else if (showTrident && !mLoggedFirstTridentDraw.exchange(true)) {
                try {
                    if (auto self = mSelfWeak.lock())
                        self->getLogger().info("ProjectileTrajectory: overlay drawn (trident held, hud_screen)");
                } catch (...) {
                }
            }
        } else if (!mLoggedEmptyDraw.exchange(true)) {
            // Qualified HUD (gated pearl/bow on hud_screen) that emitted no
            // rects: one line per session with counts/flags only (no coords,
            // no personal data) to distinguish a blank repro from a gating
            // miss. No extra SDK hooks; uses only already-resolved state.
            try {
                if (auto self = mSelfWeak.lock()) {
                    self->getLogger().info(
                        "ProjectileTrajectory: qualified HUD emitted no rects ({} held, points={}, hit={}, marker={})",
                        showTrident ? "trident" : (isArrow ? "bow drawing" : "pearl"),
                        linePoints.size(),
                        markerSim.hit ? 1 : 0,
                        showMarker ? 1 : 0
                    );
                }
            } catch (...) {
            }
        }
        if (showPearl && preview->sim.hit && pearl::pearlTimeOn(prefs, showPearl)) {
            return pearl::hitSeconds(preview->sim);
        }
    } catch (...) {
        // Never let an overlay failure disturb the game or the UI pipeline.
    }
    return std::nullopt;
}

} // namespace pearlmod
