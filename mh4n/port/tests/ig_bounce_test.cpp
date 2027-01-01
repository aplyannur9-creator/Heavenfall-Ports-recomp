// The Insect Glaive air moves (src/ig_bounce.h) on the host, against a pretend game whose vault flies as the play logs'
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

struct Game {
    std::vector<unsigned char> mem = std::vector<unsigned char>(0x20000);
    float time = 2.0f;            // the frame time: 2 is 30 frames a second, 1 is 60
    bool speed_in_memory = true;  // false: the speed is out of reach
    bool keeps_copy = true;       // the last step copied to kCopyAt
    int hold = 0;                 // frames the hunter is held still (a hit's stop)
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

    void Speed(float x, float y, float z) {  // units a second
        hidden[0] = x / 60.0f, hidden[1] = y / 60.0f, hidden[2] = z / 60.0f;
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
    // The game's own step: a ballistic flight pulled at 1800, landing on the ground at height 0
    void Frame() {
        if (hold > 0) {
            --hold;
            return;
        }
        const float x = F32(kUnitPos), y = F32(kUnitPos + 4), z = F32(kUnitPos + 8);
        float nx = x, ny = y, nz = z;
        if (U8(kRecord + Ig::kStance) == Ig::kAirStance) {
            float v[3];
            for (int i = 0; i < 3; ++i) {
                v[i] = speed_in_memory ? F32(kSpeedAt + 4 * i) : hidden[i];
            }
            nx += v[0] * time, ny += v[1] * time, nz += v[2] * time;
            v[1] -= 0.5f * time;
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

    explicit World(float time = 2.0f) {
        game.time = time;
        game.SetF32(kHunter + Ig::kFrameTime, time);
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
        game.Speed(-250.0f, 960.0f, 260.0f);
    }
    void TheGamesAttack() { game.StartAction(kHunter, Ig::kWeaponGroup, Ig::kVaultAttack); }
    float X() const { return game.F32(kUnitPos); }
    float Y() const { return game.F32(kUnitPos + 4); }
    float Z() const { return game.F32(kUnitPos + 8); }
    u32 Stance() const { return game.U8(kRecord + Ig::kStance); }
    u32 Number() const { return game.U16(kRecord + Ig::kNumber); }
    // The height one more frame adds
    float Climb() {
        const float y = Y();
        Frame();
        return Y() - y;
    }
    // The way along the ground one more frame goes
    float Ahead() {
        const float x = X(), z = Z();
        Frame();
        return std::hypot(X() - x, Z() - z);
    }
    // The highest point of the flight from here
    float Top() {
        float top = Y();
        for (int i = 0; i < 200 && Stance() == Ig::kAirStance; ++i) {
            Frame();
            top = std::max(top, Y());
        }
        return top;
    }
    void Land() {
        for (int i = 0; i < 300 && Stance() == Ig::kAirStance; ++i) {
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
    std::printf("      %.2f is not within %.2f of %.2f\n", a, within, b);
    return false;
}

void finds_the_speed_watching_a_vault() {
    World w;
    w.Vault();
    w.Run(10);
    report("the speed's place is found watching one vault",
           w.bounce.found() && w.game.Said("speed found at hunter+02a0 per 2.000"));
}

void a_bounce_goes_as_high_as_worlds_dance() {
    bool ok = true;
    for (const float time : {2.0f, 1.0f}) {  // (30 and 60 frames a second)
        World w(time);
        const int second = static_cast<int>(60.0f / time);
        w.Vault();
        w.Run(second * 5 / 6);  // (past the top, coming down)
        const float x = w.X(), y = w.Y(), z = w.Z();
        w.Frame(Ig::kPadB);
        const float top = w.Top();
        // 1680 up, pulled at 2940: 480 high (and half a frame's way more, as the pretend game moves before it pulls)
        ok = ok && Near(top - y, 480.0f + 840.0f / second, 15.0f) && w.bounce.count() == 1 && !w.game.Said("did not move");
        ok = ok && w.game.motion == Ig::kVaultAirMotion;
        // forward 140 a second, for the 1.4 s or so of the flight: far less than the vault's 360
        const float way = std::hypot(w.X() - x, w.Z() - z);
        ok = ok && way < 260.0f && way > 80.0f;
    }
    report("B bounces as high as World's vault dance, at 30 and at 60 frames a second", ok);
}

void vaults_and_bounces_come_down_floating() {
    World w;
    w.Vault();
    w.Run(22);  // (past the top)
    const float first = w.Climb();
    w.Run(4);
    const float later = w.Climb();
    // pulled at 1400: 30 frames a second, the step grows 1400/900 a frame
    const bool vault = Near((first - later) / 5.0f, 1.556f, 0.1f);
    w.Frame(Ig::kPadB);
    w.Run(8);
    const float rising = w.Climb(), rising_later = (w.Run(3), w.Climb());
    const bool up = Near((rising - rising_later) / 4.0f, 3.267f, 0.15f);  // (2940 going up)
    w.Run(20);
    const float down = w.Climb(), down_later = (w.Run(3), w.Climb());
    const bool soft = Near((down - down_later) / 4.0f, 1.556f, 0.1f);
    report("a vault and a bounce come down floating, and a bounce rises sharply", vault && up && soft);
}

void a_hits_stop_does_not_change_the_height() {
    World w;
    w.Vault();
    w.Run(25);
    const float y = w.Y();
    w.Frame(Ig::kPadB);
    w.Run(5);
    w.game.hold = 6;
    const float top = w.Top();
    report("frames held still do not change the dance's height", Near(top - y, 508.0f, 15.0f));
}

void x_after_a_bounce_attacks_and_the_flight_goes_on() {
    World w;
    w.Vault();
    w.Run(25);
    const float from = w.Y();
    w.Frame(Ig::kPadB);
    w.Run(4);
    const float y = w.Y();
    w.Frame(Ig::kPadX);
    const bool attacked = w.Number() == Ig::kVaultAttack;
    w.Run(4);
    const bool slow = w.Ahead() < 8.0f;  // (no lunge)
    const bool flies = w.Y() > y + 100.0f && Near(w.Top() - from, 508.0f, 15.0f);  // (no higher than the dance alone)
    report("X after a bounce starts the air attack, which flies on along the dance", attacked && slow && flies);
}

void a_makes_the_attack_lunge() {
    World w;
    w.Vault();
    w.Run(25);
    w.Frame(Ig::kPadB);
    w.Run(8);
    w.Frame(Ig::kPadA);
    const bool attacked = w.Number() == Ig::kVaultAttack && w.game.Said("advancing slash");
    w.Run(3);
    const float ahead = w.Ahead();  // 780 a second: 26 a frame
    const float climb = w.Climb(), later = (w.Run(3), w.Climb());
    const bool lunge = Near(ahead, 26.0f, 0.5f) && climb > 0.0f && Near((climb - later) / 4.0f, 1.597f, 0.1f);
    report("A after a bounce is the advancing slash: forward fast, a low hop", attacked && lunge);
}

void a_lunges_from_a_vault_and_x_is_the_games() {
    World w;
    w.Vault();
    w.Run(10);
    w.Frame(Ig::kPadX);
    const bool left = w.Number() == Ig::kVault && !w.game.Said("attack y=");  // (the game takes X there itself)
    w.Frame(Ig::kPadA);
    w.Run(3);
    const bool lunge = w.Number() == Ig::kVaultAttack && Near(w.Ahead(), 26.0f, 0.5f);
    report("from a vault A is the advancing slash, and X is left to the game", left && lunge);
}

void a_bounce_off_the_lunge_goes_on_the_lunges_way() {
    World w;
    w.Vault();
    w.Run(10);
    w.Frame(Ig::kPadA);
    w.Run(5);
    w.Frame(0, true);
    const bool bounced = w.bounce.count() == 1 && w.Number() == Ig::kVault;
    w.Run(3);
    const float x = w.X(), z = w.Z();
    w.Run(3);
    // the vault flies -250, 260: the same way, at 140 a second
    const float dx = w.X() - x, dz = w.Z() - z;
    report("a hit in the lunge bounces, on the lunge's way", bounced && dx < -8.0f && dz > 8.0f &&
           Near(std::hypot(dx, dz), 14.0f, 0.5f));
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
        w.Frame(i % 2 != 0 ? Ig::kPadA : Ig::kPadX);
        ok = ok && w.Number() == Ig::kVaultAttack;
        w.Run(2);
    }
    w.Frame(0, true);
    report("a hit bounces, five times at most before landing",
           ok && w.bounce.count() == 5 && w.Number() == Ig::kVaultAttack && w.game.Said("no bounce"));
    w.Land();
    report("on the ground the bounces count again", w.bounce.count() == 0 && w.game.ends == 0);
}

void a_bounce_fallen_out_of_still_attacks_once() {
    World w;
    w.Vault();
    w.Run(25);
    w.Frame(Ig::kPadB);
    w.Run(20);
    w.game.StartAction(kHunter, Ig::kFallGroup, Ig::kFall);  // (the vault's motion over: the game's fall)
    w.Run(2);
    w.Frame(Ig::kPadX);
    const bool once = w.Number() == Ig::kVaultAttack;
    w.Run(2);
    w.game.StartAction(kHunter, Ig::kFallGroup, Ig::kFall);
    w.Run(2);
    w.Frame(Ig::kPadX);
    report("fallen out of a bounce one attack is left, not two", once && w.Number() == Ig::kFall);
}

void moves_the_hunter_while_the_speed_is_unknown() {
    World w;
    w.game.speed_in_memory = false, w.game.keeps_copy = false;
    w.Vault();
    w.Run(25);
    const float y = w.Y();
    w.Frame(Ig::kPadB);
    w.Run(9);
    // 56 up a frame, 3.267 less each: ten frames make 560 - 45 * 3.267
    const bool up = !w.bounce.found() && w.bounce.driving() && Near(w.Y() - y, 413.0f, 12.0f);
    const bool near = Near(w.Ahead(), 4.667f, 0.5f);
    w.Frame(Ig::kPadA);
    w.Run(3);
    const bool lunge = w.Number() == Ig::kVaultAttack && w.bounce.driving() && Near(w.Ahead(), 26.0f, 0.5f);
    w.Land();
    report("with no speed found the hunter is moved along the arcs, and lands",
           up && near && lunge && w.game.ends == 0 && w.Stance() == 0);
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
    const bool fell_back = w.bounce.driving() && w.Y() > y + 200.0f;
    w.Run(10);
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
    w.Frame(Ig::kPadA);
    const bool ground = w.Number() == 0;
    w.game.StartAction(kHunter, Ig::kWeaponGroup, 0x67);  // (the mount's stab)
    w.game.Set8(kRecord + Ig::kStance, Ig::kAirStance);
    w.game.Place(w.X(), 200.0f, w.Z());
    w.Frame(Ig::kPadB, true);
    w.Frame(Ig::kPadA);
    report("nothing on the ground, nor from the mount's stabs", ground && w.bounce.count() == 0 && w.Number() == 0x67);
}

void r_leaves_x_and_a_to_the_kinsect() {
    World w;
    w.Vault();
    w.Run(25);
    w.Frame(Ig::kPadB);
    w.Run(3);
    w.Frame(Ig::kPadX, false, Ig::kPadR);
    w.Frame(Ig::kPadA, false, Ig::kPadR);
    report("with R held, X and A are left to the kinsect", w.Number() == Ig::kVault);
}

}  // namespace

int main() {
    finds_the_speed_watching_a_vault();
    a_bounce_goes_as_high_as_worlds_dance();
    vaults_and_bounces_come_down_floating();
    a_hits_stop_does_not_change_the_height();
    x_after_a_bounce_attacks_and_the_flight_goes_on();
    a_makes_the_attack_lunge();
    a_lunges_from_a_vault_and_x_is_the_games();
    a_bounce_off_the_lunge_goes_on_the_lunges_way();
    a_hit_bounces_at_most_five_times();
    a_bounce_fallen_out_of_still_attacks_once();
    moves_the_hunter_while_the_speed_is_unknown();
    gives_up_on_a_speed_that_moves_nothing();
    no_bounce_on_the_ground_or_from_the_mount();
    r_leaves_x_and_a_to_the_kinsect();
    return failed;
}
