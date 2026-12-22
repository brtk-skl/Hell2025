#pragma once

namespace MemoryGuard {
    void Start();
    void HookOpenGL(); // after gladLoadGL
    bool LowMemory();  // HELL_LOW_MEMORY=1: load fewer files at once
}
