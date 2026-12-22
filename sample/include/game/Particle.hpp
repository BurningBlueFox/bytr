#pragma once
namespace game {
struct Particle {
#if WITH_EDITOR
    const char* debugLabel;
#endif
    unsigned long long id;
    float speed;
    unsigned short life;
    bool active;
    unsigned char kind;
};
}
