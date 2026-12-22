module;
#include <filesystem>
#include <stdexcept>
#ifndef BYTR_STATIC_BACKEND
#include <dlfcn.h>
#endif

module bytr.core;
import bytr.files;

namespace bytr {
// Cached lookups on Unix can run without loading Clang into the process.
#ifdef BYTR_STATIC_BACKEND
extern "C" const Backend* bytr_backend();
const Backend& backend() { return *bytr_backend(); }
#else
const Backend& backend() {
    static const Backend* api = [] {
        auto* module = dlopen(files::backendPath().c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!module) throw std::runtime_error(dlerror());
        auto fn = reinterpret_cast<const Backend* (*)()>(dlsym(module, "bytr_backend"));
        if (!fn) throw std::runtime_error(dlerror());
        return fn();
    }();
    return *api;
}
#endif
} // namespace bytr
