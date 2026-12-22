#include "game/Particle.hpp"
void tick(game::Particle* particles, unsigned i, float drag) {
    auto& p = particles[i];
    p.speed *= drag;
}
