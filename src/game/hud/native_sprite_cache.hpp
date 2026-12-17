#pragma once

namespace NativeSpriteCache {
    using Log=void(*)(const char*);
    bool Install(Log log);
}
