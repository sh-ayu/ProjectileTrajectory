#pragma once
// ProjectileTrajectory: client-side ender-pearl & drawing-bow trajectory + hit-face highlight.
//
// Tick produces immutable world snapshots. HUD callbacks project and draw only.
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "core/pearl_tracker.h"
#include "mod/Settings.h"

#include <ll/api/event/ListenerBase.h>
#include <ll/api/mod/Mod.h>
#include <ll/api/mod/NativeMod.h>

namespace ll::event::inline render {
class AfterUIRenderEvent;
}

namespace ll::event::inline world {
class ClientLevelTickEvent;
}

class LocalPlayer;
namespace pearlmod {

class PearlMod {
public:
    static PearlMod& getInstance();

    bool load();
    bool enable();
    bool disable();

    void setSelf(ll::mod::NativeMod* mod) { mSelf = mod; }
    void setSelfWeak(std::weak_ptr<ll::mod::Mod> mod) { mSelfWeak = std::move(mod); }
    bool isShuttingDown() const noexcept { return mShutdown.load(std::memory_order_acquire); }

    // AfterUIRenderEvent handler (render thread, never throws).
    void onAfterUiRender(ll::event::render::AfterUIRenderEvent& ev) noexcept;
    // ClientLevelTickEvent handler (game thread, 20Hz, never throws).
    // Collects in-flight ender-pearl snapshots and HUD-active state safely on
    // the game thread so the UI thread never iterates Level::getEntities().
    void onClientLevelTick(ll::event::world::ClientLevelTickEvent& ev) noexcept;
    // Clear a previously accepted BPL batch (render thread or disable path).
    // count=0/null clears regardless of dims; no-op unless a batch is live.
    void bplClearIfActive() noexcept;
    // Stale-batch probe for pre-HUD early returns: resolves the screen only
    // while a BPL batch is live, and clears only on the HUD layer — later
    // per-view events of the same frame must leave BPL alone.
    void bplClearIfStaleHud(ll::event::render::AfterUIRenderEvent& ev) noexcept;

private:
    PearlMod() = default;

    // The original overlay body (trajectory + marker); returns predicted pearl
    // flight seconds when an aimed pearl hits a block and PEARL TIME is ON.
    std::optional<double> renderTrajectory(ll::event::render::AfterUIRenderEvent& ev) noexcept;
    // Tracks thrown local-player ender pearls and draws the stacked ETA badges
    // (aimed preview + active in-flight countdowns) on hud_screen.
    void renderPearlEtaOverlay(
        ll::event::render::AfterUIRenderEvent& ev,
        std::optional<double>                  previewEtaSec
    ) noexcept;
    void refreshSettings();
    SettingsFile mSettings;
    std::filesystem::path mConfigPath;

    ll::mod::NativeMod*         mSelf     = nullptr;
    std::weak_ptr<ll::mod::Mod> mSelfWeak;
    bool                        mLoaded = false;
    std::atomic<bool>           mShutdown{true};
    // Stored so disable() can explicitly removeListener() (same lifetime
    // reasoning as PackPriorityOverride: publish() does not skip expired
    // listeners, so only removal before unload is safe).
    ll::event::ListenerPtr mUiListener;
    // Game-thread tick listener for pearl entity snapshotting + HUD gate.
    ll::event::ListenerPtr mTickListener;
    // True only while in-game on hud_screen with no menu and HUD visible (not F1).
    std::atomic<bool> mHudActive{false};
    std::atomic<bool> mMasterEnabled{true};
    std::atomic<bool> mPearlEnabled{true};
    std::atomic<bool> mPearlTimeEnabled{true};
    std::atomic<bool> mBowEnabled{true};
    std::atomic<bool> mTridentEnabled{true};
    // Game-thread snapshot of active pearl ETA countdowns passed to UI thread
    // (all Level::getEntities() and BlockSource::clip() work for tracked pearls
    // runs on the game thread so the UI thread never calls clip() or blocks on
    // mTrackerMutex).
    struct PearlEtaSnapshot {
        bool                              valid      = false;
        int                               playerDim  = 0;
        long long                         capturedMs = 0;
        std::vector<pearl::FlightCountdown> countdowns;
    };
    std::mutex        mSnapshotMutex;
    PearlEtaSnapshot  mEtaSnapshot;
    std::atomic<bool> mHasActiveCountdowns{false};
    // Lock-free recent-hold timestamp from the game tick (for MP sub-tick fallback).
    std::atomic<long long> mLastHeldPearlMs{0};
    // Thrown ender-pearl flight countdown tracker (game thread + disable).
    std::mutex                mTrackerMutex;
    pearl::ActivePearlTracker mPearlTracker;
    long long                 mLastAppliedHeldPearlMs = 0;
    int                       mLastTrackerDim         = 0;
    bool                      mHasTrackerDim          = false;
    double    mCachedOptionFov = pearl::kDefaultFovYDeg;
    long long mLastOptionFovMs = 0;
    std::mutex mCameraMutex;
    pearl::CameraBasis mLastCamera{};
    long long mCameraTime = 0;
    struct Preview {
        pearl::Vec3 eye, forward; // tick-state player eye / view direction
        pearl::Vec3 anchor{};     // tick-state player feet position (pearl origin anchor)
        pearl::Vec3 simStart{}, simDir{}; // actual tick-sim origin / direction
        std::vector<pearl::ShapeBox> boxes;
        pearl::ProjectileKind kind = pearl::ProjectileKind::Pearl;
        int              dimId      = 0;
        int              usedTicks  = 0; // bow draw ticks for render-side re-aim
        long long        simTimeMs  = 0;
        pearl::SimResult sim;
        bool             lastHitValid  = false;
        int              lastHitBlockX = 0;
        int              lastHitBlockY = 0;
        int              lastHitBlockZ = 0;
        pearl::Vec3      lastHitPos{};
        int              lastHitFacing = -1;
    };
    std::shared_ptr<Preview const> predict(::LocalPlayer* player) noexcept;
    std::atomic<std::shared_ptr<Preview const>> mPreview;
    std::atomic<int> mDimension{0};
    // True while BedrockPackLab holds our last accepted batch (skip local
    // draws only on accept; a live batch must be cleared once when the
    // overlay goes nonvisible, never on unrelated per-view events).
    std::atomic<bool> mBplActive{false};
    // One info line when each overlay first draws (validation aid, no spam).
    // Pearl and bow have separate flags so adding bow support never silences
    // or renames the pearl line.
    std::atomic<bool> mLoggedFirstDraw{false};
    std::atomic<bool> mLoggedFirstBowDraw{false};
    std::atomic<bool> mLoggedFirstTridentDraw{false};
    // Qualified HUD that emitted no rects (capped one-line diagnostic, no
    // coords or personal data; counts/flags only).
    std::atomic<bool> mLoggedEmptyDraw{false};
    // First session a hold-zoom effective FOV is adopted (FOV degrees only,
    // no coords or personal data; distinguishes zoom vs normal sessions).
    std::atomic<bool> mLoggedZoomFov{false};
    std::atomic<bool> mLoggedRenderProjection{false};
};

} // namespace pearlmod


