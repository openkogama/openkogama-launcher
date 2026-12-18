#include "singleinstance.h"

namespace SingleInstance {

int release(const std::string &) {
    // Windows-only NT mutex release; no-op on Linux.
    return 0;
}

int running(const std::string &) {
    return 0;
}

} // namespace SingleInstance
