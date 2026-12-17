#include "GameImage.hpp"
#include "Trajectory.hpp"

#include <android/log.h>
#include <link.h>
#include <nlohmann/json.hpp>
#include <pl/Mod.hpp>
#include <pl/memory/Hook.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace pearl::android {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto kFresh = 250ms;
constexpr char kTag[] = "ProjectileTrajectory";

// Only used after the ELF identity/entry checks. Actor/render offsets from
// BedrockTools 4e44324d and Neat, checked against the target image.
namespace offset {
constexpr auto actorDimension = 0x1e0, actorState = 0x230, actorRotation = 0x240;
constexpr auto dimensionSource = 0xd0, rendererPlayer = 0x440, cameraPosition = 0x61c;
constexpr auto playerInventory = 0x5a8, stackCounter = 0x8, stackCount = 0x22, stackValid = 0x23;
}

std::array<std::uintptr_t, abi::Count> targets{};
decltype(targets) hookedAddresses{};

bool readableSegment(ElfW(Phdr) const& h, ElfW(Addr) addr, std::size_t size, unsigned flags) {
    return h.p_type == PT_LOAD && (h.p_flags & flags) == flags && addr >= h.p_vaddr
        && addr - h.p_vaddr <= h.p_filesz && size <= h.p_filesz - (addr - h.p_vaddr);
}

struct GameImage {
    bool supported{}, entriesValid{};
    decltype(targets) addresses{};
};

int inspectImage(dl_phdr_info* info, std::size_t, void* opaque) {
    auto const path = std::string_view(info->dlpi_name ? info->dlpi_name : "");
    if (path.substr(path.find_last_of('/') + 1) != "libminecraftpe.so") return 0;
    auto& image = *static_cast<GameImage*>(opaque);
    auto contains = [&](ElfW(Addr) addr, std::size_t size, unsigned flags) {
        for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
            if (readableSegment(info->dlpi_phdr[i], addr, size, flags)) return true;
        }
        return false;
    };
    auto align4 = [](std::size_t n) { return (n + 3) & ~std::size_t{3}; };
    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        auto const& h = info->dlpi_phdr[i];
        if (h.p_type != PT_NOTE || h.p_filesz > 65536 || !contains(h.p_vaddr, h.p_filesz, PF_R)) continue;
        auto const* data = reinterpret_cast<std::byte const*>(info->dlpi_addr + h.p_vaddr);
        for (std::size_t at = 0; h.p_filesz - at >= sizeof(ElfW(Nhdr));) {
            ElfW(Nhdr) note;
            std::memcpy(&note, data + at, sizeof(note));
            at += sizeof(note);
            auto const nameSize = align4(note.n_namesz), descSize = align4(note.n_descsz);
            if (nameSize > h.p_filesz - at || descSize > h.p_filesz - at - nameSize) break;
            if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == 4 && note.n_descsz == abi::buildId.size()
                && std::memcmp(data + at, "GNU", 4) == 0
                && std::memcmp(data + at + nameSize, abi::buildId.data(), descSize) == 0) image.supported = true;
            at += nameSize + descSize;
        }
    }
    if (!image.supported) return 1;
    std::ifstream onDisk(std::string(path), std::ios::binary);
    for (auto const& e : abi::entries) {
        if ((e.rva & 3) || !contains(e.rva, sizeof(e.first), PF_R | PF_X)) return 1;
        auto const addr = info->dlpi_addr + e.rva;
        std::uint64_t code{};
        std::memcpy(&code, reinterpret_cast<void const*>(addr), sizeof(code));
        bool matches = code == e.first || hookedAddresses[e.id] == addr;
        if (!matches && onDisk.is_open()) {
            // Another mod may already have installed a detour over the prologue.
            // The pinned build identity and on-disk first instruction still prove
            // this address is the expected function; preloader chains the hooks.
            for (ElfW(Half) j = 0; j < info->dlpi_phnum && !matches; ++j) {
                auto const& seg = info->dlpi_phdr[j];
                if (seg.p_type != PT_LOAD || e.rva < seg.p_vaddr
                    || e.rva - seg.p_vaddr + sizeof(e.first) > seg.p_filesz) continue;
                onDisk.clear();
                onDisk.seekg(static_cast<std::streamoff>(seg.p_offset + (e.rva - seg.p_vaddr)));
                std::uint64_t fileCode{};
                if (onDisk.read(reinterpret_cast<char*>(&fileCode), sizeof(fileCode)) && fileCode == e.first)
                    matches = true;
                break;
            }
        }
        if (!matches) return 1;
        image.addresses[e.id] = addr;
    }
    image.entriesValid = true;
    return 1;
}

template<class T> T field(void const* base, std::size_t off) {
    T value;
    std::memcpy(&value, static_cast<std::byte const*>(base) + off, sizeof(T));
    return value;
}
template<class T> T function(abi::Id id) { return reinterpret_cast<T>(targets[id]); }
bool aligned(void const* p, unsigned bytes = 8) {
    auto const address = reinterpret_cast<std::uintptr_t>(p);
    return address >= 0x10000 && address % bytes == 0;
}
struct Float3 { float x, y, z; operator Vec3() const { return {x, y, z}; } };
struct ChunkPos { std::int32_t x, z; };
struct BlockPos { std::int32_t x, y, z; };
struct Area { float left, right, top, bottom; };
struct Color { float r, g, b, a; };
using TickFn = void (*)(void*);
using RenderFn = void (*)(void*, void*, void*);
using FovFn = float (*)(void*, float, bool);
using PerspectiveFn = int (*)(void*);
using FinishFn = void (*)(void*);
using ClipFn = Area (*)(void*);
using FillFn = void (*)(void*, Area const&, Color const&, float);
using ItemFn = void const* (*)(void const*);
using ChunkFn = void const* (*)(void*, ChunkPos const&);
using SolidFn = bool (*)(void*, BlockPos const&);

TickFn originalTick{};
RenderFn originalRender{};
FovFn originalFov{};
PerspectiveFn originalPerspective{};
FinishFn originalFinish{};

struct Aim {
    Vec3 direction{};
    std::uintptr_t player{}, dimension{};
    Clock::time_point time{};
};
struct Camera {
    CameraBasis basis{};
    std::uintptr_t player{}, dimension{};
    Clock::time_point time{};
    std::uint64_t frame{};
};
struct Snapshot {
    SimResult path{};
    std::uintptr_t player{}, dimension{};
    Clock::time_point time{};
};
struct FovReading { void* renderer{}; Clock::time_point time{}; float value{}; };
struct ViewState {
    Camera camera{};
    Aim aim{};
    FovReading fov{};
    Clock::time_point perspectiveTime{};
    int perspective = -1;
    std::uint64_t frame{}, drawn{};
    std::shared_ptr<Snapshot const> snapshot{};
    Settings settings{};
};

ViewState state;
std::filesystem::path configPath;
std::string lastConfigText;
Clock::time_point nextConfigPoll{};
std::mutex stateLock, lifecycleLock;
std::atomic_bool active{};
std::atomic_uint inFlight{};
thread_local unsigned hookDepth{};

struct Guard {
    Guard() { ++hookDepth; ++inFlight; }
    ~Guard() { --inFlight; --hookDepth; }
};

struct Hook { abi::Id id; void* callback; void** original; bool installed{}; };
template<class T>
Hook binding(abi::Id id, T callback, T& original) {
    return {id, reinterpret_cast<void*>(callback), reinterpret_cast<void**>(&original)};
}

bool fresh(Clock::time_point reading, Clock::time_point now) {
    return reading != Clock::time_point{} && now >= reading && now - reading <= kFresh;
}

bool holdsPearl(void const* player) {
    if (!aligned(field<void const*>(player, offset::playerInventory))) return false;
    auto const* stack = function<ItemFn>(abi::CarriedItem)(player);
    if (!aligned(stack) || field<std::uint8_t>(stack, offset::stackValid) != 1
        || !field<std::uint8_t>(stack, offset::stackCount)) return false;
    auto const* counter = field<void const*>(stack, offset::stackCounter);
    if (!aligned(counter)) return false;
    auto const* item = field<void const*>(counter, 0);
    if (!aligned(item)) return false;
    // ItemGetDescriptionId is an add/ret thunk returning a borrowed
    // std::string reference at Item+0x90, never transferring ownership.
    using DescFn = std::string const& (*)(void const*);
    auto const& id = function<DescFn>(abi::DescriptionId)(item);
    return id.size() <= 128 && (id == "item.ender_pearl" || id == "item.ender_pearl.name" || isEnderPearlItem(id));
}

int chunkCoord(int v) { return v >= 0 ? v / 16 : (v - 15) / 16; }

void collect(void* player) {
    auto const now = Clock::now();
    Camera camera;
    Aim aim{};
    Vec3 pos{};
    void* dimension{};
    if (aligned(player)) {
        auto const* rotation = field<void const*>(player, offset::actorRotation);
        auto const* vector = field<void const*>(player, offset::actorState);
        dimension = field<void*>(player, offset::actorDimension);
        if (aligned(rotation, 4) && aligned(vector, 4) && aligned(dimension)) {
            auto const pitch = field<float>(rotation, 0), yaw = field<float>(rotation, 4);
            pos = field<Float3>(vector, 0);
            if (std::abs(pitch) <= 90.1f && std::isfinite(yaw) && worldPosition(pos)) {
                aim = {look(pitch, yaw), reinterpret_cast<std::uintptr_t>(player),
                       reinterpret_cast<std::uintptr_t>(dimension), now};
            }
        }
    }
    Settings prefs;
    {
        std::lock_guard lock(stateLock);
        camera = state.camera;
        prefs = state.settings;
        state.aim = aim;
    }
    std::shared_ptr<Snapshot const> next;
    if (prefs.enabled && prefs.pearl && aim.player && fresh(camera.time, now) && camera.player == aim.player
        && camera.dimension == aim.dimension && (camera.basis.pos - pos).length() < 3.0 && holdsPearl(player)) {
        auto* source = field<void*>(dimension, offset::dimensionSource);
        if (aligned(source)) {
            ChunkPos last{};
            bool sampled = false, loaded = false;
            auto sample = [&](Cell cell) {
                ChunkPos const chunk{chunkCoord(cell.x), chunkCoord(cell.z)};
                if (!sampled || chunk.x != last.x || chunk.z != last.z) {
                    sampled = true;
                    last = chunk;
                    loaded = function<ChunkFn>(abi::Chunk)(source, chunk) != nullptr;
                }
                if (!loaded) return Voxel::Unknown;
                return function<SolidFn>(abi::Solid)(source, {cell.x, cell.y, cell.z}) ? Voxel::Solid : Voxel::Open;
            };
            auto const vel = initialVelocity(aim.direction, SimConfig{}.initialSpeed);
            auto path = predict(camera.basis.pos, vel, sample);
            if (path.points.size() > 1) next = std::make_shared<Snapshot>(
                Snapshot{std::move(path), aim.player, aim.dimension, now});
        }
    }
    std::lock_guard lock(stateLock);
    state.snapshot = std::move(next);
}

void clearPresentation() {
    std::lock_guard lock(stateLock);
    state.aim = {};
    state.camera = {};
    state.snapshot.reset();
}

bool readConfigText(std::filesystem::path const& path, std::string& out) {
    constexpr std::size_t kMaxBytes = 64 * 1024;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return false;
    auto const size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxBytes) return false;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    out.resize(static_cast<std::size_t>(size));
    file.read(out.data(), static_cast<std::streamsize>(out.size()));
    if (file.gcount() != static_cast<std::streamsize>(out.size())) return false;
    return out.find('\0') == std::string::npos;
}

std::optional<Settings> parseConfigText(std::string const& text) {
    auto parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded()) return std::nullopt;
    return readSettings(parsed);
}

void pollConfig() {
    if (configPath.empty()) return;
    auto const now = Clock::now();
    if (now < nextConfigPoll) return;
    nextConfigPoll = now + 500ms;
    std::string text;
    if (!readConfigText(configPath, text) || text == lastConfigText) return;
    lastConfigText = text;
    if (auto parsed = parseConfigText(text)) {
        std::lock_guard lock(stateLock);
        state.settings = *parsed;
    } else {
        __android_log_print(ANDROID_LOG_WARN, kTag, "Invalid config.json; keeping previous settings");
    }
}

void tick(void* player) {
    Guard guard;
    originalTick(player);
    if (!active) return;
    try {
        pollConfig();
        collect(player);
    } catch (...) { clearPresentation(); }
}

void renderLevel(void* self, void* context, void* view) {
    Guard guard;
    originalRender(self, context, view);
    if (!active || !aligned(self)) return;
    auto* renderer = field<void*>(self, offset::rendererPlayer);
    if (!aligned(renderer)) return;
    Vec3 const pos = field<Float3>(renderer, offset::cameraPosition);
    std::lock_guard lock(stateLock);
    auto const now = Clock::now();
    auto const fov = state.fov;
    auto const aim = state.aim;
    if (!worldPosition(pos) || !fresh(fov.time, now) || fov.renderer != renderer || !fresh(aim.time, now)
        || !fresh(state.perspectiveTime, now) || state.perspective != 0) {
        state.camera = {};
        return;
    }
    state.camera = {makeFallbackFrame(pos, aim.direction, fov.value), aim.player, aim.dimension, now, ++state.frame};
}

float getFov(void* self, float alpha, bool variable) {
    Guard guard;
    auto const fov = originalFov(self, alpha, variable);
    if (active && variable && std::isfinite(fov) && fov >= 3 && fov <= 170) {
        std::lock_guard lock(stateLock);
        state.fov = {self, Clock::now(), fov};
    }
    return fov;
}

int perspective(void* self) {
    Guard guard;
    auto const value = originalPerspective(self);
    if (active) {
        std::lock_guard lock(stateLock);
        state.perspective = value;
        state.perspectiveTime = Clock::now();
    }
    return value;
}

void paint(void* ctx) {
    Camera camera;
    Settings prefs;
    std::shared_ptr<Snapshot const> snapshot;
    {
        std::lock_guard lock(stateLock);
        auto const now = Clock::now();
        camera = state.camera;
        prefs = state.settings;
        snapshot = state.snapshot;
        if (!prefs.enabled || !prefs.pearl || !snapshot || !fresh(camera.time, now) || !fresh(snapshot->time, now)
            || camera.frame == state.drawn || snapshot->player != camera.player
            || snapshot->dimension != camera.dimension) return;
    }
    // FullClip expects an initialized UI target (+0x10, then +0x90 / +0xa0).
    // It has an intentional engine assert when that target is not ready.
    if (!aligned(ctx)) return;
    auto const* target = field<void const*>(ctx, 0x10);
    if (!aligned(target) || !aligned(field<void const*>(target, 0xa0))) return;
    auto const* ready = field<std::uint8_t const*>(target, 0x90);
    if (!ready || !(field<std::uint8_t>(ready, 0) & 1)) return;
    auto const clip = function<ClipFn>(abi::FullClip)(ctx);
    if (!(clip.left == 0 && clip.top == 0 && clip.right >= 100 && clip.right <= 16384
        && clip.bottom >= 60 && clip.bottom <= 16384)) return;
    {
        std::lock_guard lock(stateLock);
        if (!active || state.drawn == camera.frame || state.camera.frame != camera.frame
            || state.snapshot != snapshot) return;
        state.drawn = camera.frame;
    }
    auto const fill = function<FillFn>(abi::Fill);
    for (auto const& r : overlay(snapshot->path, camera.basis, clip.right, clip.bottom, prefs.pearl, prefs.pearlTime)) {
        fill(ctx, {r.x0, r.x1, r.y0, r.y1}, {r.rgb.r, r.rgb.g, r.rgb.b, 1}, .92f);
    }
}

void finish(void* ctx) {
    Guard guard;
    if (active) {
        try { paint(ctx); }
        catch (...) { /* Never block the game's Finish. */ }
    }
    originalFinish(ctx);
}

Hook hooks[]{
    binding(abi::Tick, tick, originalTick),
    binding(abi::RenderLevel, renderLevel, originalRender),
    binding(abi::Fov, getFov, originalFov),
    binding(abi::Perspective, perspective, originalPerspective),
    binding(abi::Finish, finish, originalFinish)
};

Settings loadSettings(std::filesystem::path const& dir, std::string* rawText = nullptr) {
    auto const config = dir / "config.json";
    std::error_code ec;
    if (!std::filesystem::exists(config, ec) && !ec) {
        std::filesystem::create_directories(dir, ec);
        if (!ec) std::ofstream(config) << kDefaultConfig;
    }
    std::string text;
    if (rawText) rawText->clear();
    if (readConfigText(config, text)) {
        if (rawText) *rawText = text;
        if (auto parsed = parseConfigText(text)) return *parsed;
    }
    __android_log_print(ANDROID_LOG_WARN, kTag, "Invalid or unreadable config.json; using defaults");
    return {};
}

bool stop() {
    active = false;
    if (hookDepth) return false;
    std::lock_guard lifecycle(lifecycleLock);
    active = false;
    auto const deadline = Clock::now() + 500ms;
    while (inFlight && Clock::now() < deadline) std::this_thread::sleep_for(1ms);
    if (inFlight) return false;
    std::lock_guard lock(stateLock);
    state = {};
    return true;
}
} // namespace

class Mod {
public:
    bool load(pl::mod::ModContext&) { return true; }
    bool enable(pl::mod::ModContext& context) {
        std::lock_guard lifecycle(lifecycleLock);
        if (active) return true;
        if (inFlight) return false;
        configPath = context.configDir() / "config.json";
        auto const config = loadSettings(context.configDir(), &lastConfigText);
        nextConfigPoll = {};
        GameImage image;
        dl_iterate_phdr(inspectImage, &image);
        if (!image.entriesValid) {
            __android_log_print(ANDROID_LOG_WARN, kTag,
                                "Unsupported Minecraft ELF build ID or changed ABI entry; hooks remain inactive");
            return true;
        }
        targets = image.addresses;
        for (auto& hook : hooks) {
            if (hook.installed) continue;
            if (pl::memory::hook(reinterpret_cast<void*>(targets[hook.id]), hook.callback, hook.original,
                                 pl::memory::HookPriority::Normal) != 0) {
                __android_log_print(ANDROID_LOG_ERROR, kTag, "Hook %zu failed; overlay inactive", std::size_t(hook.id));
                return false;
            }
            hook.installed = true;
            hookedAddresses[hook.id] = targets[hook.id];
        }
        {
            std::lock_guard lock(stateLock);
            state = {};
            state.settings = config;
        }
        active = true;
        __android_log_print(ANDROID_LOG_INFO, kTag,
                            "ProjectileTrajectory preview enabled for 1.26.71.1 ARM64 "
                            "(pearl preview + ETA only; no bow or thrown-pearl ABI yet)");
        return true;
    }
    bool disable(pl::mod::ModContext&) { return stop(); }
    bool unload(pl::mod::ModContext&) { return stop(); }
};
} // namespace pearl::android

PL_REGISTER_MOD(pearl::android::Mod, []() -> pearl::android::Mod& {
    static pearl::android::Mod mod;
    return mod;
}())
