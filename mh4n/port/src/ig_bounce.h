#pragma once

// IG mod, step 4 (added for a fan's Insect Glaive experiment): the bounce. The logic only: the game is reached through
// G (hooks.cpp gives the real one, port/tests/ig_bounce_test.cpp a pretend one).
//
// What the play logs showed. The vault (group 4, number 0x12) plants its pole, lifts off, and is then in the air (phase
// 3). Starting it again mid-air makes the hunter fall, as it plants on the ground first; jumped straight to phase 3 the
// hunter flies, but the game then reads no attack button. The flight is ballistic: a speed the game keeps, losing 1.467
// of height a frame each frame, 12 a frame forward in a vault, and the vault's air attack (0x11) flies on with it.
//
// So the bounce jumps to phase 3, gives the hunter a new speed, and starts the air attack on X or A itself. The speed's
// place in memory is found by watching a vault: the three floats that equal the hunter's own step, frame after frame.
// Until it is found, the hunter is moved along the arc from here instead.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace Port::Ig {

constexpr std::uint32_t kPhase = 0x5, kStance = 0x370, kGroup = 0x371, kNumber = 0x372;  // of the player record
constexpr std::uint32_t kFrameTime = 0x14;  // of the hunter (f32): its time a frame, 1 for 1/60 s
constexpr std::uint32_t kGroundStance = 0, kAirStance = 2, kWeaponGroup = 4;
constexpr std::uint32_t kVault = 0x12, kVaultAttack = 0x11, kLeap = 0x05, kAirPhase = 3, kVaultAirMotion = 0x51c;
constexpr std::uint32_t kPadR = 0x200, kPadX = 0x1000, kPadA = 0x2000, kPadB = 0x4000;
constexpr int kMaxBounces = 5;
constexpr float kSpeed = 24.0f, kGravity = 1.467f, kFastestFall = -30.0f;  // height a frame (gravity: the game's)
constexpr float kDrift = 2.0f;    // forward a frame at most, so that the bounce stays by the monster
constexpr float kSink = 10.0f;    // an arc moved from here goes no further below the height last stood at
constexpr int kDrivenLimit = 90;  // frames: an arc moved from here not landed by then is ended
constexpr int kLanded = 3;        // frames on the ground after which the bounces count again
constexpr std::uint32_t kHunterSpan = 0xa340, kRecordSpan = 0x700;  // where the speed is looked for
constexpr std::uint32_t kModsSpeed = 0xcb8;  // where the mod has a character's speed (then its fall): logged to see
constexpr std::size_t kSpots = 16;

struct Vec {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct Input {
    std::uint32_t hunter = 0, record = 0;   // the hunter's object and its player record
    std::uint32_t unit_pos = 0, point = 0;  // the two places its position is kept (x, y, z floats)
    std::uint32_t pressed = 0, held = 0;    // the pad's buttons: newly pressed, held
    bool hit = false;                       // its weapon hit a monster since the last step
};

/// The air attacks a hit of which bounces (the logs': 0x11 and 0x1a, and 0x2a, 0x2b). Not the mount's stabs (0x67-0x69).
inline bool AirAttack(std::uint32_t number) {
    return number == 0x11 || number == 0x1a || number == 0x2a || number == 0x2b;
}

class Bounce {
public:
    /// Forgets the flight under way (another hunter, another weapon). What was learnt of the speed's place is kept.
    void Reset() {
        hunter_ = 0, mode_ = Mode::None, bounces_ = 0, ground_ = 0, confirms_ = 0, watched_ = 0;
        bounced_ = false, have_last_ = false, floor_ = -1.0e9f;
    }
    bool found() const { return locked_; }
    bool driving() const { return mode_ == Mode::Driven; }
    int count() const { return bounces_; }

    /// Once a game frame, before the game moves the hunter.
    template <class G>
    void Step(G& g, const Input& in) {
        if (in.hunter != hunter_) {
            Reset();
            hunter_ = in.hunter;
        }
        const Vec at{g.F32(in.unit_pos), g.F32(in.unit_pos + 4), g.F32(in.unit_pos + 8)};
        const Vec step = have_last_ ? Vec{at.x - last_.x, at.y - last_.y, at.z - last_.z} : Vec{};
        const bool had_step = have_last_;
        last_ = at, have_last_ = true;
        const std::uint32_t stance = g.U8(in.record + kStance), group = g.U8(in.record + kGroup);
        const std::uint32_t number = g.U16(in.record + kNumber), phase = g.U8(in.record + kPhase);
        if (stance == kGroundStance) {
            floor_ = at.y, bounced_ = false, mode_ = Mode::None;
            if (++ground_ >= kLanded) {
                if (watched_ > 0 && !locked_) {
                    Say(g, "speed not found yet: %d frames watched", watched_);
                }
                bounces_ = 0, watched_ = 0, confirms_ = 0;
            }
        } else {
            ground_ = 0;
        }
        const bool in_air = stance == kAirStance && group == kWeaponGroup;  // (in one of the weapon's actions)
        const bool vaulting = in_air && number == kVault;

        if (!bounced_ && !locked_ && !gave_up_ && had_step && in_air && phase == kAirPhase &&
            (number == kVault || number == kLeap)) {
            Look(g, in, step);  // (an untouched flight: the game's own speed only)
        }

        if (mode_ != Mode::None && !(vaulting || (in_air && number == kVaultAttack))) {
            Say(g, "flight over: st=%u grp=%u num=%02x y=%.1f", stance, group, number, at.y);
            mode_ = Mode::None;
        }
        if (mode_ == Mode::Native) {
            Watch(g, in, at, step, vaulting);
        } else if (mode_ == Mode::Driven) {
            Drive(g, in, at);
        }

        // After a bounce the game reads no attack button: the vault's air attack is started here (not with R held,
        // which makes X and A the kinsect's commands)
        if (bounced_ && vaulting && (in.pressed & (kPadX | kPadA)) != 0 && (in.held & kPadR) == 0) {
            g.StartAction(in.hunter, kWeaponGroup, kVaultAttack);
            Say(g, "attack after bounce %d, y=%.1f", bounces_, at.y);
            return;
        }

        const bool by_b = (in.pressed & kPadB) != 0 && (AirAttack(number) || number == kVault || number == kLeap);
        const bool by_hit = in.hit && AirAttack(number);
        if (!(by_b || by_hit) || !in_air) {
            return;
        }
        if (bounces_ >= kMaxBounces || !g.IsLocal(in.hunter)) {
            Say(g, "no bounce: num=%02x bounces=%d", number, bounces_);
            return;
        }
        Jump(g, in, at, step);
        Say(g, "bounce %d by %s from num=%02x y=%.1f, %s", bounces_, by_hit ? "hit" : "B", number, at.y,
            mode_ == Mode::Native ? "speed written" : "moved from here");
    }

private:
    enum class Mode { None, Native, Driven };

    // Three floats in a row that may be the hunter's speed: Per gives the height a frame one unit of them makes.
    struct Spot {
        bool in_record = false, timed = false;  // timed: a unit a frame time (the hunter's), else a unit a `scale`
        std::uint32_t offset = 0;
        float scale = 1.0f, bias = 0.0f;
        std::uint32_t Address(const Input& in) const { return (in_record ? in.record : in.hunter) + offset; }
        float Per(float time) const { return timed ? time : scale; }
    };

    template <class G, class... Args>
    static void Say(G& g, const char* format, Args... args) {
        char line[200];
        std::snprintf(line, sizeof(line), format, args...);
        g.Log(std::string(line));
    }

    template <class G>
    void Jump(G& g, const Input& in, const Vec& at, const Vec& step) {
        ++bounces_;
        bounced_ = true;
        g.StartAction(in.hunter, kWeaponGroup, kVault);
        g.Set8(in.record + kStance, kAirStance);
        g.Set8(in.record + kPhase, kAirPhase);
        g.PlayMotion(in.hunter, kVaultAirMotion);
        const float along = std::hypot(step.x, step.z);
        const float keep = along > kDrift ? kDrift / along : 1.0f;
        drift_ = Vec{step.x * keep, 0.0f, step.z * keep};  // (the way it was going, slowed)
        if (locked_) {
            WriteSpeed(g, in, true);
            mode_ = Mode::Native, age_ = 0, moves_ = 0, was_y_ = step.y, rose_ = false;
        } else {
            TakeOver(g, in, at, step);
        }
    }

    // From here on the hunter is moved along the arc; `step` is what the game moved it by last frame.
    template <class G>
    void TakeOver(G& g, const Input& in, const Vec& at, const Vec& step) {
        mode_ = Mode::Driven, arc_ = 0;
        written_ = Vec{at.x - step.x, at.y - step.y, at.z - step.z};
        Drive(g, in, at);
    }

    template <class G>
    void WriteSpeed(G& g, const Input& in, bool height) {
        const float time = g.F32(in.hunter + kFrameTime);
        for (const Spot& spot : spots_) {
            const float per = spot.Per(time);
            const std::uint32_t a = spot.Address(in);
            g.SetF32(a, drift_.x / per);
            if (height) {
                g.SetF32(a + 4, kSpeed / per);
            }
            g.SetF32(a + 8, drift_.z / per);
        }
    }

    // The game's own flight with the speed written: that the hunter went up is watched for, and the drift kept.
    template <class G>
    void Watch(G& g, const Input& in, const Vec& at, const Vec& step, bool vaulting) {
        ++age_;
        if (!rose_) {
            const bool moving = std::fabs(step.x) + std::fabs(step.y) + std::fabs(step.z) > 0.5f;
            if (was_y_ > kSpeed / 2.0f) {
                rose_ = true;  // (it was going up as fast already: nothing to tell by)
            } else if (step.y > kSpeed / 2.0f) {
                rose_ = true, misses_ = 0;
            } else if ((moving && ++moves_ >= 3) || age_ >= 20) {
                Say(g, "the speed written did not move the hunter (step %.1f): moved from here instead", step.y);
                if (++misses_ >= 2) {
                    locked_ = false, gave_up_ = true;
                }
                TakeOver(g, in, at, step);
                return;
            }
        }
        if (vaulting) {
            WriteSpeed(g, in, false);  // (the drift kept; the height is the game's from here)
        }
        if (age_ % 4 == 1) {
            Say(g, "flight %d y=%.1f step=%.1f,%.1f,%.1f", age_, at.y, step.x, step.y, step.z);
        }
    }

    // No speed found: the hunter is moved along the arc here, the game's own next step undone ahead of it.
    template <class G>
    void Drive(G& g, const Input& in, const Vec& at) {
        if (++arc_ > kDrivenLimit) {
            Say(g, "arc too long, ended at y=%.1f", at.y);
            mode_ = Mode::None;
            g.EndAction(in.hunter, in.record);
            return;
        }
        const Vec moved{at.x - written_.x, at.y - written_.y, at.z - written_.z};  // (the game's step last frame)
        const float speed = std::max(kSpeed - kGravity * static_cast<float>(arc_), kFastestFall);
        const Vec to{at.x + drift_.x, std::max(at.y + speed, floor_ - kSink), at.z + drift_.z};
        written_ = Vec{to.x - moved.x, to.y - (moved.y - kGravity), to.z - moved.z};  // (it falls faster each frame)
        for (const std::uint32_t a : {in.unit_pos, in.point}) {
            g.SetF32(a, written_.x);
            g.SetF32(a + 4, written_.y);
            g.SetF32(a + 8, written_.z);
        }
        if (arc_ % 4 == 1) {
            Say(g, "arc %d y=%.1f moved=%.1f speed=%.1f", arc_, at.y, moved.y, speed);
        }
    }

    template <class G>
    static bool Fits(G& g, const Input& in, const Spot& spot, float time, const Vec& step, float& bias) {
        const float per = spot.Per(time);
        if (!(per > 0.01f && per < 8.0f)) {
            return false;
        }
        const std::uint32_t a = spot.Address(in);
        const float x = g.F32(a) * per;
        if (!(std::fabs(x - step.x) <= 0.05f + 0.005f * std::fabs(step.x))) {
            return false;
        }
        const float z = g.F32(a + 8) * per;
        if (!(std::fabs(z - step.z) <= 0.05f + 0.005f * std::fabs(step.z))) {
            return false;
        }
        bias = g.F32(a + 4) * per - step.y;
        return std::fabs(bias) <= 2.0f;  // (the speed read may be the next frame's: gravity's worth apart)
    }

    // Watches a flight for the hunter's speed: the three floats that match its step, frame after frame.
    template <class G>
    void Look(G& g, const Input& in, const Vec& step) {
        if (std::fabs(step.x) + std::fabs(step.z) < 4.0f || std::fabs(step.y) < 0.5f) {
            return;  // (too little to tell by: a hit's stop, say)
        }
        const float time = g.F32(in.hunter + kFrameTime);
        if (++watched_ <= 3) {  // (for the log: if the search fails, these tell where to look next)
            const std::uint32_t a = in.hunter + kModsSpeed;
            Say(g, "watching: step %.3f %.3f %.3f time %.2f, +cb8 %.3f %.3f %.3f %.3f, +cc8 %.3f %.3f %.3f %.3f",
                step.x, step.y, step.z, time, g.F32(a), g.F32(a + 4), g.F32(a + 8), g.F32(a + 12), g.F32(a + 16),
                g.F32(a + 20), g.F32(a + 24), g.F32(a + 28));
        }
        if (confirms_ == 0) {
            spots_.clear();
            for (const bool in_record : {false, true}) {
                const std::uint32_t span = in_record ? kRecordSpan : kHunterSpan;
                for (std::uint32_t offset = 0; offset + 12 <= span && spots_.size() < kSpots; offset += 4) {
                    for (const float scale : {0.0f, 1.0f, 2.0f, 0.5f, 1.0f / 30.0f}) {  // (0: the frame time)
                        Spot spot{in_record, scale == 0.0f, offset, scale, 0.0f};
                        if (Fits(g, in, spot, time, step, spot.bias)) {
                            spots_.push_back(spot);
                            break;
                        }
                    }
                }
            }
            confirms_ = spots_.empty() ? 0 : 1;
            return;
        }
        std::erase_if(spots_, [&](const Spot& spot) {
            float bias = 0.0f;
            return !Fits(g, in, spot, time, step, bias) || std::fabs(bias - spot.bias) > 0.3f;
        });
        confirms_ = spots_.empty() ? 0 : confirms_ + 1;
        if (confirms_ < 4) {
            return;
        }
        locked_ = true;
        for (const Spot& spot : spots_) {
            const std::uint32_t a = spot.Address(in);
            Say(g, "speed found at %s+%04x per %.3f%s bias %.2f, then %.3f %.3f %.3f %.3f",
                spot.in_record ? "record" : "hunter", spot.offset, spot.Per(time), spot.timed ? " (frame time)" : "",
                spot.bias, g.F32(a + 12), g.F32(a + 16), g.F32(a + 20), g.F32(a + 24));
        }
    }

    std::uint32_t hunter_ = 0;
    Mode mode_ = Mode::None;
    int bounces_ = 0, ground_ = 0, arc_ = 0, age_ = 0, moves_ = 0, confirms_ = 0, watched_ = 0, misses_ = 0;
    bool bounced_ = false, have_last_ = false, locked_ = false, gave_up_ = false, rose_ = false;
    float floor_ = -1.0e9f, was_y_ = 0.0f;
    Vec last_, written_, drift_;
    std::vector<Spot> spots_;
};

}  // namespace Port::Ig
