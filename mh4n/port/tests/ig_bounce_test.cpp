// The Insect Glaive bounce (src/ig_bounce.h) on the host, against a pretend game whose vault flies as the play logs'
// did: `ig_bounce_test` prints PASS or FAIL for each test and exits with the number that failed (run_ig_bounce_test.sh).
// A pretend game is not the game: it checks the rules, not that the game's memory is what the rules expect.
#include "../src/ig_bounce.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace Ig = Port::Ig;

namespace {

using u32 = std::uint32_t;

constexpr u32 kHunter = 0x1000, kRecord = 0x10000, kUnitPos = kHunter + 0xd00, kPoint = kRecord + 0x10;
constexpr u32 kSpeedAt = kHunter + 0x2a0;  // where the pretend game keeps its speed (a unit a 1/60 s)
constexpr u32 kCopyAt = kHunter + 0x400;   // the last step, kept too: nothing reads it back
constexpr float kFrame = 2.0f;             // the pretend game's frame time (30 frames a second)

struct Game {
    std::vector<unsigned char> mem = std::vector<unsigned char>(0x20000);
    bool speed_in_memory = true;  // false: the speed is out of reach
    bool keeps_copy = true;       // the last step copied to kCopyAt
    float hidden[3] = {};
    std::vector<std::string> lines;
    int ends = 0;
    u32 started = 0, motion = 0;

    float F32(u32 a) const {
        float f;
        std::memcpy(&f, &mem[a], 4);
        return f;
    }
    void SetF32(u32 a, float f) { std::memcpy(&mem[a], &f, 4); }
    u32 U8(u32 a) const { return mem[a]; }
    u32 U16(u32 a) const { return mem[a] | mem[a + 1] << 8; }
    void Set8(u32 a, u32 v) { mem[a] = static_cast<unsigned char>(v); }
    void Set16(u32 a, u32 v) { Set8(a, v & 0xff), Set8(a + 1, v >> 8); }
    void StartAction(u32, u32 group, u32 number) {
        started = number;
        Set8(kRecord + Ig::kGroup, group), Set16(kRecord + Ig::kNumber, number), Set8(kRecord + Ig::kPhase, 1);
    }
    void PlayMotion(u32, u32 m) { motion = m; }
    void EndAction(u32, u32) {
        ++ends;
        Land();
    }
    bool IsLocal(u32) const { return true; }
    void Log(const std::string& line) { lines.push_back(line); }
    bool Said(const std::string& part) const {
        for (const std::string& line : lines) {
            if (line.find(part) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    void Speed(float x, float y, float z) {  // height and way a frame
        hidden[0] = x / kFrame, hidden[1] = y / kFrame, hidden[2] = z / kFrame;
        if (speed_in_memory) {
            SetF32(kSpeedAt, hidden[0]), SetF32(kSpeedAt + 4, hidden[1]), SetF32(kSpeedAt + 8, hidden[2]);
        }
    }
    void Place(float x, float y, float z) {
        for (const u32 a : {kUnitPos, kPoint}) {
            SetF32(a, x), SetF32(a + 4, y), SetF32(a + 8, z);
        }
    }
    void Land() {
        Set8(kRecord + Ig::kStance, 0), Set8(kRecord + Ig::kGroup, 0), Set16(kRecord + Ig::kNumber, 0);
        Set8(kRecord + Ig::kPhase, 0);
        Speed(0, 0, 0);
    }
    // The game's own step: a ballistic flight, falling 1.467 more each frame, landing on the ground at height 0
    void Frame() {
        const float x = F32(kUnitPos), y = F32(kUnitPos + 4), z = F32(kUnitPos + 8);
        float nx = x, ny = y, nz = z;
        if (U8(kRecord + Ig::kStance) == Ig::kAirStance) {
            float v[3];
            for (int i = 0; i < 3; ++i) {
                v[i] = speed_in_memory ? F32(kSpeedAt + 4 * i) : hidden[i];
            }
            nx += v[0] * kFrame, ny += v[1] * kFrame, nz += v[2] * kFrame;
            v[1] -= Ig::kGravity / kFrame;
            std::memcpy(hidden, v, sizeof(v));
            if (speed_in_memory) {
                SetF32(kSpeedAt + 4, v[1]);
            }
            if (ny <= 0.0f) {
                ny = 0.0f;
                Land();
            }
        }
        if (keeps_copy) {
            SetF32(kCopyAt, nx - x), SetF32(kCopyAt + 4, ny - y), SetF32(kCopyAt + 8, nz - z);
        }
        Place(nx, ny, nz);
    }
};

struct World {
    Game game;
    Ig::Bounce bounce;

    World() {
        game.SetF32(kHunter + Ig::kFrameTime, kFrame);
        game.Place(3300.0f, 0.0f, -3300.0f);
        Run(5);  // (on the ground)
    }
    void Frame(u32 pressed = 0, bool hit = false, u32 held = 0) {
        bounce.Step(game, {kHunter, kRecord, kUnitPos, kPoint, pressed, held, hit});
        game.Frame();
    }
    void Run(int frames) {
        for (int i = 0; i < frames; ++i) {
            Frame();
        }
    }
    // The vault from the ground, at its step in the air
    void Vault() {
        game.Place(X(), 100.0f, Z());
        game.StartAction(kHunter, Ig::kWeaponGroup, Ig::kVault);
        game.Set8(kRecord + Ig::kStance, Ig::kAirStance), game.Set8(kRecord + Ig::kPhase, Ig::kAirPhase);
        game.Speed(-8.33f, 27.5f, 8.63f);
    }
    void TheGamesAttack() { game.StartAction(kHunter, Ig::kWeaponGroup, Ig::kVaultAttack); }
    float X() const { return game.F32(kUnitPos); }
    float Y() const { return game.F32(kUnitPos + 4); }
    float Z() const { return game.F32(kUnitPos + 8); }
    u32 Stance() const { return game.U8(kRecord + Ig::kStance); }
    u32 Number() const { return game.U16(kRecord + Ig::kNumber); }
    void Land() {
        for (int i = 0; i < 200 && Stance() == Ig::kAirStance; ++i) {
            Frame();
        }
        Run(5);
    }
};

int failed = 0;

void report(const char* name, bool ok) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    failed += ok ? 0 : 1;
}

bool Near(float a, float b, float within) {
    if (std::fabs(a - b) <= within) {
        return true;
    }
    std::printf("      %.1f is not within %.1f of %.1f\n", a, within, b);
    return false;
}

void finds_the_speed_watching_a_vault() {
    World w;
    w.Vault();
    w.Run(10);
    report("the speed's place is found watching one vault",
           w.bounce.found() && w.game.Said("speed found at hunter+02a0 per 2.000"));
}

void b_bounces_on_the_found_speed() {
    World w;
    w.Vault();
    w.Run(25);  // (past the top, coming down)
    const float x = w.X(), y = w.Y(), z = w.Z();
    w.Frame(Ig::kPadB);
    w.Run(9);
    // ten frames from 24 a frame, falling 1.467 faster each: 240 - 45 * 1.467
    const bool up = Near(w.Y() - y, 174.0f, 6.0f);
    const bool near = Near(std::hypot(w.X() - x, w.Z() - z), 20.0f, 3.0f);  // (2 a frame, not the vault's 12)
    report("B bounces: up as a vault goes, forward no more than 2 a frame",
           up && near && w.bounce.count() == 1 && !w.bounce.driving() && w.game.motion == Ig::kVaultAirMotion &&
               !w.game.Said("did not move"));
}

void x_after_a_bounce_attacks_and_the_flight_goes_on() {
    World w;
    w.Vault();
    w.Run(25);
    w.Frame(Ig::kPadB);
    w.Run(4);
    const float y = w.Y();
    w.Frame(Ig::kPadX);
    const bool attacked = w.Number() == Ig::kVaultAttack;
    w.Run(4);
    report("X after a bounce starts the air attack, which flies on", attacked && w.Y() > y + 40.0f);
}

void a_hit_bounces_at_most_five_times() {
    World w;
    w.Vault();
    w.Run(25);
    w.TheGamesAttack();  // (the game takes X itself after its own vault)
    w.Run(3);
    bool ok = true;
    for (int i = 1; i <= 5; ++i) {
        w.Frame(0, true);
        ok = ok && w.bounce.count() == i && w.Number() == Ig::kVault;
        w.Run(6);
        w.Frame(Ig::kPadA);
        ok = ok && w.Number() == Ig::kVaultAttack;
        w.Run(2);
    }
    w.Frame(0, true);
    report("a hit bounces, five times at most before landing",
           ok && w.bounce.count() == 5 && w.Number() == Ig::kVaultAttack && w.game.Said("no bounce"));
    w.Land();
    report("on the ground the bounces count again", w.bounce.count() == 0 && w.game.ends == 0);
}

void moves_the_hunter_while_the_speed_is_unknown() {
    World w;
    w.game.speed_in_memory = false, w.game.keeps_copy = false;
    w.Vault();
    w.Run(25);
    const float x = w.X(), y = w.Y(), z = w.Z();
    w.Frame(Ig::kPadB);
    w.Run(9);
    const bool up = !w.bounce.found() && w.bounce.driving() && Near(w.Y() - y, 160.0f, 12.0f);
    const bool near = Near(std::hypot(w.X() - x, w.Z() - z), 20.0f, 5.0f);
    w.Frame(Ig::kPadX);
    w.Run(3);
    const bool on = w.Number() == Ig::kVaultAttack && w.bounce.driving();
    w.Land();
    report("with no speed found the hunter is moved along the arc, and lands", up && near && on && w.game.ends == 0 &&
           w.Stance() == 0);
}

void gives_up_on_a_speed_that_moves_nothing() {
    World w;
    w.game.speed_in_memory = false;  // (only the copy of the step is there to be found)
    w.Vault();
    w.Run(25);
    const bool found = w.bounce.found();
    const float y = w.Y();
    w.Frame(Ig::kPadB);
    w.Run(14);
    const bool fell_back = w.bounce.driving() && w.Y() > y + 100.0f;
    w.Run(20);
    w.Frame(Ig::kPadB);
    w.Run(14);
    const bool dropped = !w.bounce.found() && w.bounce.driving();
    w.Frame(Ig::kPadB);
    const bool direct = w.bounce.driving() && w.bounce.count() == 3;
    report("a speed that moves nothing is dropped, and the arc moved instead", found && fell_back && dropped && direct);
}

void no_bounce_on_the_ground_or_from_the_mount() {
    World w;
    w.Frame(Ig::kPadB);
    w.game.StartAction(kHunter, Ig::kWeaponGroup, 0x67);  // (the mount's stab)
    w.game.Set8(kRecord + Ig::kStance, Ig::kAirStance);
    w.game.Place(w.X(), 200.0f, w.Z());
    w.Frame(Ig::kPadB, true);
    report("no bounce on the ground, nor from the mount's stabs", w.bounce.count() == 0 && w.Number() == 0x67);
}

void r_leaves_x_and_a_to_the_kinsect() {
    World w;
    w.Vault();
    w.Run(25);
    w.Frame(Ig::kPadB);
    w.Run(3);
    w.Frame(Ig::kPadX, false, Ig::kPadR);
    report("with R held, X is left to the kinsect", w.Number() == Ig::kVault);
}

}  // namespace

int main() {
    finds_the_speed_watching_a_vault();
    b_bounces_on_the_found_speed();
    x_after_a_bounce_attacks_and_the_flight_goes_on();
    a_hit_bounces_at_most_five_times();
    moves_the_hunter_while_the_speed_is_unknown();
    gives_up_on_a_speed_that_moves_nothing();
    no_bounce_on_the_ground_or_from_the_mount();
    r_leaves_x_and_a_to_the_kinsect();
    return failed;
}
