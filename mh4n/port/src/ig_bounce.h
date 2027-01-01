#pragma once

// IG mod, step 5 (added for a fan's Insect Glaive experiment): the air moves, after Monster Hunter World's. The logic
// only: the game is reached through G (hooks.cpp gives the real one, port/tests/ig_bounce_test.cpp a pretend one).
//
// What the play logs showed. The vault (group 4, number 0x12) plants its pole, lifts off, and is then in the air (phase
// 3). Starting it again mid-air makes the hunter fall, as it plants on the ground first; jumped straight to phase 3 the
// hunter flies, but the game then reads no attack button. The flight is the hunter's speed (three floats, at hunter+a2b8
// in the build played: a unit a 1/60 s, found by watching a vault), which the game moves it by and pulls down: -0.5, a
// unit a 1/60 s, each 1/60 s.
//
// So the bounce jumps to phase 3 and writes a new speed, X or A after it start the air attack from here, and A makes
// that attack lunge forward. Each frame the game pulls, the speed is corrected by what the move's own pull differs from
// the game's. The numbers are World's vault dance and advancing slash, as the MHWI Insect Glaive mod for MHGU has them.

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
constexpr std::uint32_t kGroundStance = 0, kAirStance = 2, kWeaponGroup = 4, kFallGroup = 2;
constexpr std::uint32_t kVault = 0x12, kVaultAttack = 0x11, kLeap = 0x05, kFall = 0x19, kMountStab = 0x67;  // (0x67-69)
constexpr std::uint32_t kAirPhase = 3, kVaultAirMotion = 0x51c;
constexpr std::uint32_t kPadR = 0x200, kPadX = 0x1000, kPadA = 0x2000, kPadB = 0x4000;

// A move in the air: the speed up it starts with, the pull going up and coming down, the speed forward (units, seconds)
struct Arc {
    float up, rise, fall, ahead;
};
constexpr Arc kDance{1680.0f, 2940.0f, 1400.0f, 140.0f};    // the vault dance off a monster
constexpr Arc kAdvance{286.0f, 1437.0f, 1437.0f, 780.0f};  // the advancing slash (A)
constexpr float kFloat = 1400.0f;          // the pull coming down from a vault
constexpr float kGamePull = 1800.0f;       // the game's own
constexpr float kFastestFall = -1800.0f;   // of an arc moved from here
constexpr float kSink = 10.0f;             // it goes no further below the height last stood at
constexpr int kMaxBounces = 5;
constexpr int kDrivenLimit = 150;          // frames: an arc moved from here not landed by then is ended
constexpr int kLanded = 3;                 // frames on the ground after which the bounces count again
constexpr int kAdvanceFrames = 3;          // frames the lunge's speed is written (the attack's start holds one)
constexpr std::uint32_t kHunterSpan = 0xa340, kRecordSpan = 0x700;  // where the speed is looked for
constexpr std::size_t kSpots = 16;
constexpr float kNotWritten = -1.0e9f;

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
        hunter_ = 0, mode_ = Mode::None, bounces_ = 0, ground_ = 0, confirms_ = 0, watched_ = 0, advance_ = -1;
        bounced_ = false, attacked_ = false, have_last_ = false, floor_ = -1.0e9f;
        Unwrite();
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
            floor_ = at.y, bounced_ = false, mode_ = Mode::None, advance_ = -1;
            Unwrite();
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
        bool vaulting = in_air && number == kVault, attacking = in_air && number == kVaultAttack;
        const bool falling = bounced_ && stance == kAirStance && group == kFallGroup && number == kFall;
        const bool mounted = in_air && number >= kMountStab && number <= kMountStab + 2;
        if ((stance == kAirStance && !in_air && !falling) || mounted) {
            bounced_ = false;  // (knocked off, mounted and the like: not the bounce's flight any more)
        }

        if (!bounced_ && !locked_ && !gave_up_ && had_step && in_air && phase == kAirPhase &&
            (number == kVault || number == kLeap)) {
            Look(g, in, step);  // (an untouched flight: the game's own speed only)
        }
        if (!bounced_ && vaulting && phase == kAirPhase) {
            Aim(step.x, step.z, 4.0f);  // (a vault goes forward: that way is the hunter's)
        }

        if (!(vaulting || attacking)) {
            if (mode_ != Mode::None) {
                Say(g, "flight over: st=%u grp=%u num=%02x y=%.1f", stance, group, number, at.y);
                mode_ = Mode::None;
            }
            Unwrite();
        }
        if (!attacking) {
            advance_ = -1;
        }
        if (mode_ == Mode::Dance) {
            Watch(g, in, at, step);
        }

        // A in a vault makes the air attack the advancing slash. After a bounce the game reads no attack button, so X is
        // started here too. (Not with R held, which makes X and A the kinsect's.)
        const bool x = (in.pressed & kPadX) != 0, a = !x && (in.pressed & kPadA) != 0;
        const bool may = (vaulting && phase == kAirPhase) || (falling && !attacked_);
        if (may && (a || (x && bounced_)) && (in.held & kPadR) == 0) {
            g.StartAction(in.hunter, kWeaponGroup, kVaultAttack);
            attacked_ = true, vaulting = false, attacking = true;
            if (a) {
                Advance(g, in, at, step);
            }  // (X flies on as it was: along the dance's arc, after a bounce)
            Say(g, "%s y=%.1f after %d bounces", a ? "advancing slash" : "attack", at.y, bounces_);
        } else {
            const bool by_b = (in.pressed & kPadB) != 0 &&
                              (falling || (in_air && (AirAttack(number) || number == kVault || number == kLeap)));
            const bool by_hit = in.hit && in_air && AirAttack(number);
            if (by_b || by_hit) {
                if (bounces_ >= kMaxBounces || !g.IsLocal(in.hunter)) {
                    Say(g, "no bounce: num=%02x bounces=%d", number, bounces_);
                } else {
                    Jump(g, in, at, step);
                    vaulting = true, attacking = false;
                    Say(g, "bounce %d by %s from num=%02x y=%.1f, %s", bounces_, by_hit ? "hit" : "B", number, at.y,
                        mode_ == Mode::Dance ? "speed written" : "moved from here");
                }
            }
        }

        if (mode_ == Mode::Driven) {
            Drive(g, in, at);
        } else if (locked_ && (vaulting || attacking)) {
            Fly(g, in, vaulting);
        }
        if (advance_ >= 0) {
            if (advance_ % 4 == 1) {
                Say(g, "slash %d y=%.1f step=%.1f,%.1f,%.1f", advance_, at.y, step.x, step.y, step.z);
            }
            ++advance_;
        }
    }

private:
    enum class Mode { None, Dance, Driven };

    // Three floats in a row that may be the hunter's speed: Per gives the height a frame one unit of them makes.
    struct Spot {
        bool in_record = false, timed = false;  // timed: a unit a frame time (the hunter's), else a unit a `scale`
        std::uint32_t offset = 0;
        float scale = 1.0f, bias = 0.0f;
        float wrote = kNotWritten;  // its height as it was last left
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
    static float FrameTime(G& g, const Input& in) {
        const float time = g.F32(in.hunter + kFrameTime);
        return time > 0.25f && time < 8.0f ? time : 2.0f;
    }

    void Unwrite() {
        for (Spot& spot : spots_) {
            spot.wrote = kNotWritten;
        }
    }

    void Aim(float x, float z, float least) {
        const float along = std::hypot(x, z);
        if (along > least) {
            way_ = Vec{x / along, 0.0f, z / along};
        }
    }

    template <class G>
    void Jump(G& g, const Input& in, const Vec& at, const Vec& step) {
        ++bounces_;
        bounced_ = true, attacked_ = false, advance_ = -1;
        if (locked_) {  // (the speed holds the way it flies, even in a hit's stop)
            const std::uint32_t a = spots_.front().Address(in);
            Aim(g.F32(a), g.F32(a + 8), 0.5f);
        } else {
            Aim(step.x, step.z, 1.0f);
        }
        g.StartAction(in.hunter, kWeaponGroup, kVault);
        g.Set8(in.record + kStance, kAirStance);
        g.Set8(in.record + kPhase, kAirPhase);
        g.PlayMotion(in.hunter, kVaultAirMotion);
        if (locked_) {
            Speed(g, in, kDance.ahead, true, kDance.up);
            mode_ = Mode::Dance, age_ = 0, moves_ = 0, was_y_ = step.y, rose_ = false;
        } else {
            TakeOver(g, in, at, step, kDance);
        }
    }

    // A lunge as the air attack starts: World's advancing slash
    template <class G>
    void Advance(G& g, const Input& in, const Vec& at, const Vec& step) {
        advance_ = 0;
        if (locked_ && mode_ != Mode::Driven) {
            mode_ = Mode::None;
        } else {
            TakeOver(g, in, at, step, kAdvance);
        }
    }

    // The speed written: `ahead` forward the way it flies, and `up` if `and_up` (units a second)
    template <class G>
    void Speed(G& g, const Input& in, float ahead, bool and_up, float up) {
        const float time = FrameTime(g, in);
        for (Spot& spot : spots_) {
            const float unit = time / 60.0f / spot.Per(time);  // (a unit a second, in the spot's units)
            const std::uint32_t a = spot.Address(in);
            g.SetF32(a, way_.x * ahead * unit);
            if (and_up) {
                spot.wrote = up * unit;
                g.SetF32(a + 4, spot.wrote);
            }
            g.SetF32(a + 8, way_.z * ahead * unit);
        }
    }

    // A flight by the speed: the lunge's or the dance's way forward written, and the move's own pull given.
    template <class G>
    void Fly(G& g, const Input& in, bool vaulting) {
        if (advance_ >= 0 && advance_ < kAdvanceFrames) {
            Speed(g, in, kAdvance.ahead, advance_ < 2, kAdvance.up);
        } else if (mode_ == Mode::Dance && vaulting) {
            Speed(g, in, kDance.ahead, false, 0.0f);
        }
        const float time = FrameTime(g, in);
        for (Spot& spot : spots_) {
            const std::uint32_t a = spot.Address(in) + 4;
            float y = g.F32(a);
            if (y < spot.wrote - 0.05f) {  // (the game has pulled since: not held by a hit's stop, say)
                float pull = y <= 0.0f ? kFloat : mode_ == Mode::Dance ? kDance.rise : kGamePull;
                if (advance_ >= 0) {
                    pull = kAdvance.rise;
                }
                y += (kGamePull - pull) * (time / 60.0f) * (time / 60.0f / spot.Per(time));
                g.SetF32(a, y);
            }
            spot.wrote = y;
        }
    }

    // The dance's flight with the speed written: that the hunter went up is watched for.
    template <class G>
    void Watch(G& g, const Input& in, const Vec& at, const Vec& step) {
        ++age_;
        if (!rose_) {
            const float half = kDance.up * FrameTime(g, in) / 120.0f;  // (half the dance's first step)
            const bool moving = std::fabs(step.x) + std::fabs(step.y) + std::fabs(step.z) > 0.5f;
            if (was_y_ > half) {
                rose_ = true;  // (it was going up as fast already: nothing to tell by)
            } else if (step.y > half) {
                rose_ = true, misses_ = 0;
            } else if ((moving && ++moves_ >= 3) || age_ >= 20) {
                Say(g, "the speed written did not move the hunter (step %.1f): moved from here instead", step.y);
                if (++misses_ >= 2) {
                    locked_ = false, gave_up_ = true;
                }
                TakeOver(g, in, at, step, kDance);
                return;
            }
        }
        if (age_ % 4 == 1) {
            Say(g, "flight %d y=%.1f step=%.1f,%.1f,%.1f", age_, at.y, step.x, step.y, step.z);
        }
    }

    // From here on the hunter is moved along `arc`; `step` is what it moved by last frame.
    template <class G>
    void TakeOver(G& g, const Input& in, const Vec& at, const Vec& step, const Arc& arc) {
        const float s = FrameTime(g, in) / 60.0f;  // (seconds a frame)
        if (mode_ != Mode::Driven) {
            written_ = Vec{at.x - step.x, at.y - step.y, at.z - step.z};
        }
        mode_ = Mode::Driven, frames_ = 0;
        up_ = arc.up * s, rise_ = arc.rise * s * s, fall_ = arc.fall * s * s, ahead_ = arc.ahead * s;
    }

    // No speed found: the hunter is moved along the arc here, the game's own next step undone ahead of it.
    template <class G>
    void Drive(G& g, const Input& in, const Vec& at) {
        if (++frames_ > kDrivenLimit) {
            Say(g, "arc too long, ended at y=%.1f", at.y);
            mode_ = Mode::None;
            g.EndAction(in.hunter, in.record);
            return;
        }
        const float s = FrameTime(g, in) / 60.0f;
        const Vec moved{at.x - written_.x, at.y - written_.y, at.z - written_.z};  // (the game's step last frame)
        const float up = std::max(up_, kFastestFall * s);
        const Vec to{at.x + way_.x * ahead_, std::max(at.y + up, floor_ - kSink), at.z + way_.z * ahead_};
        written_ = Vec{to.x - moved.x, to.y - (moved.y - kGamePull * s * s), to.z - moved.z};  // (it falls faster)
        up_ -= up_ > 0.0f ? rise_ : fall_;
        for (const std::uint32_t a : {in.unit_pos, in.point}) {
            g.SetF32(a, written_.x);
            g.SetF32(a + 4, written_.y);
            g.SetF32(a + 8, written_.z);
        }
        if (frames_ % 4 == 1) {
            Say(g, "arc %d y=%.1f moved=%.1f up=%.1f", frames_, at.y, moved.y, up);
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
        ++watched_;
        const float time = g.F32(in.hunter + kFrameTime);
        if (confirms_ == 0) {
            spots_.clear();
            for (const bool in_record : {false, true}) {
                const std::uint32_t span = in_record ? kRecordSpan : kHunterSpan;
                for (std::uint32_t offset = 0; offset + 12 <= span && spots_.size() < kSpots; offset += 4) {
                    for (const float scale : {0.0f, 1.0f, 2.0f, 0.5f, 1.0f / 30.0f}) {  // (0: the frame time)
                        Spot spot{in_record, scale == 0.0f, offset, scale};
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
    int bounces_ = 0, ground_ = 0, frames_ = 0, age_ = 0, moves_ = 0, confirms_ = 0, watched_ = 0, misses_ = 0;
    int advance_ = -1;  // frames of the lunge under way, or -1
    bool bounced_ = false, attacked_ = false, have_last_ = false, locked_ = false, gave_up_ = false, rose_ = false;
    float floor_ = -1.0e9f, was_y_ = 0.0f, up_ = 0.0f, rise_ = 0.0f, fall_ = 0.0f, ahead_ = 0.0f;
    Vec last_, written_, way_{0.0f, 0.0f, 1.0f};
    std::vector<Spot> spots_;
};

}  // namespace Port::Ig
