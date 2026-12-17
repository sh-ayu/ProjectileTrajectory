// Mod entry point: LL_REGISTER_MOD wiring (load/enable/disable).

#include <ll/api/mod/RegisterHelper.h>

#include "PearlMod.h"

namespace pearlmod {

struct ModEntry {
    ll::mod::NativeMod* self_ = nullptr;
    bool load() {
        auto self = ll::mod::NativeMod::current();
        self_     = self.get();
        PearlMod::getInstance().setSelf(self_);
        PearlMod::getInstance().setSelfWeak(self);
        return PearlMod::getInstance().load();
    }
    bool enable() { return PearlMod::getInstance().enable(); }
    bool disable() { return PearlMod::getInstance().disable(); }
};

ModEntry entry;

} // namespace pearlmod

LL_REGISTER_MOD(pearlmod::ModEntry, pearlmod::entry)
