// Search for demo:: in Bytr. The field order deliberately leaves padding.
namespace demo {

// A compact reference and a nested type to inspect inside RigidBody.
struct Vec3 {
    float x;
    float y;
    float z;
};

// Four bullets fit in a 256-bit vector after reordering, up from two.
struct Bullet {
    float speed;
    unsigned short lifetime;
    bool active;
    unsigned char damage;
};

struct Pickup {
    unsigned long long id;
    float respawnTime;
    unsigned short amount;
    bool collected;
    unsigned char kind;
};

// Reordering brings this body down to one 64-byte cache line.
struct RigidBody {
    unsigned long long id;
    double mass;
    Vec3 position;
    Vec3 velocity;
    float orientation[4];
    unsigned short flags;
    bool sleeping;
    unsigned char layer;
    bool dynamic;
};

// The payload leaves room for two complete snapshots per 4 KiB page.
struct Snapshot {
    unsigned long long tick;
    unsigned short payloadBytes;
    bool compressed;
    unsigned char payload[2036];
    unsigned char version;
};

} // namespace demo
