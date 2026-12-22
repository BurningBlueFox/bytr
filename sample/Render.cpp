#include "render/Particle.hpp"

namespace render {
struct Vec3 {
    float x, y, z;
};

struct Emitter {
    struct Bounds {
        Vec3 min;
        Vec3 max;
    };

    Bounds bounds;
    Particle samples[4];
    float weights[4];
};

static_assert(sizeof(Particle) == 16);
static_assert(alignof(Particle) == 4);
static_assert(sizeof(Emitter::Bounds) == 24);
static_assert(sizeof(Emitter) == 104);
} // namespace render
