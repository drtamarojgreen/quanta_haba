#include "Platform.h"
#include <stdexcept>

namespace haba {
namespace ui {

namespace {
std::unique_ptr<Platform>& slot() {
    static std::unique_ptr<Platform> p;
    return p;
}
}  // namespace

Platform& Platform::instance() {
    auto& p = slot();
    if (!p) p = createDefault();
    if (!p) throw std::runtime_error("no UI platform backend available");
    return *p;
}

void Platform::install(std::unique_ptr<Platform> p) { slot() = std::move(p); }

}  // namespace ui
}  // namespace haba
