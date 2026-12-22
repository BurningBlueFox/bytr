#pragma once
namespace game {
struct Particle {
#if WITH_EDITOR
    const char* debugLabel;
#endif
    bool active;
    unsigned long long id;
    unsigned short life;
    float speed;
    unsigned char kind;
};
}
