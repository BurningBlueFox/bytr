#include "game/Particle.hpp"
#include <stddef.h>

namespace game::checks {
static_assert(sizeof(const char*) == 8 && alignof(const char*) == 8);
static_assert(sizeof(unsigned long long) == 8);
static_assert(alignof(unsigned long long) == 8);
static_assert(alignof(Particle) == 8);

// The sample may have been rewritten in place. Check every offset for either order.
constexpr bool reordered = offsetof(Particle, id) < offsetof(Particle, active);

#if WITH_EDITOR
static_assert(sizeof(Particle) == (reordered ? 24 : 40));
static_assert(offsetof(Particle, debugLabel) == 0);
static_assert(offsetof(Particle, active) == (reordered ? 22 : 8));
static_assert(offsetof(Particle, id) == (reordered ? 8 : 16));
static_assert(offsetof(Particle, life) == (reordered ? 20 : 24));
static_assert(offsetof(Particle, speed) == (reordered ? 16 : 28));
static_assert(offsetof(Particle, kind) == (reordered ? 23 : 32));
#else
static_assert(sizeof(Particle) == (reordered ? 16 : 32));
static_assert(offsetof(Particle, active) == (reordered ? 14 : 0));
static_assert(offsetof(Particle, id) == (reordered ? 0 : 8));
static_assert(offsetof(Particle, life) == (reordered ? 12 : 16));
static_assert(offsetof(Particle, speed) == (reordered ? 8 : 20));
static_assert(offsetof(Particle, kind) == (reordered ? 15 : 24));

static_assert(reordered || offsetof(Particle, id) - (offsetof(Particle, active) + sizeof(Particle::active)) == 7);
static_assert(reordered || offsetof(Particle, speed) - (offsetof(Particle, life) + sizeof(Particle::life)) == 2);
static_assert(sizeof(Particle) - (offsetof(Particle, kind) + sizeof(Particle::kind)) == (reordered ? 0 : 7));

struct Reordered {
    unsigned long long id;
    float speed;
    unsigned short life;
    bool active;
    unsigned char kind;
};

static_assert(sizeof(Reordered) == 16);
static_assert(alignof(Reordered) == 8);
static_assert(offsetof(Reordered, id) == 0);
static_assert(offsetof(Reordered, speed) == 8);
static_assert(offsetof(Reordered, life) == 12);
static_assert(offsetof(Reordered, active) == 14);
static_assert(offsetof(Reordered, kind) == 15);

static_assert(64 / sizeof(Particle) == (reordered ? 4 : 2));
static_assert(64 / sizeof(Reordered) == 4);
static_assert(4096 / sizeof(Particle) == (reordered ? 256 : 128));
static_assert(4096 / sizeof(Reordered) == 256);
static_assert(32 / sizeof(Particle) == (reordered ? 2 : 1));
static_assert(32 / sizeof(Reordered) == 2);
static_assert(32 / sizeof(Particle::speed) == 8);
#endif
} // namespace game::checks
