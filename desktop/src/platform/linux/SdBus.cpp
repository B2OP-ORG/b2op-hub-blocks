#include "SdBus.h"

#include "base/Log.h"

#include <dlfcn.h>

#include <optional>

namespace b2op::device::dbus
{

const Library* Library::get()
{
    static const std::optional<Library> library = []() -> std::optional<Library> {
        // Never closed: its functions are in use until the end.
        void* const handle = ::dlopen("libsystemd.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!handle)
        {
            base::log::info("No Bluetooth: {}", ::dlerror());
            return std::nullopt;
        }
        Library functions;
#define B2OP_LOAD(name)                                                                                                \
    functions.name = reinterpret_cast<decltype(functions.name)>(::dlsym(handle, #name));                               \
    if (!functions.name)                                                                                               \
        return std::nullopt;
        B2OP_SD_BUS_FUNCTIONS(B2OP_LOAD)
#undef B2OP_LOAD
        return functions;
    }();
    return library ? &*library : nullptr;
}

} // namespace b2op::device::dbus
