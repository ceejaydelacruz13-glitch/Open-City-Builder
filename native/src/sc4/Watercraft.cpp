#include "sc4/Watercraft.h"

#include <dlfcn.h>
#include <execinfo.h>
#include "platform/Unwired.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "gz/cIGZMessage2.h"
#include "rz/cRZString.h"
#include "s3d/S3DMath.h"
#include "sc4/AutomataStates.h"

namespace sc4 {

const char* const kWatercraftAnimationNames[kWatercraftAnimationCount] = {
    "SMLmushroomcloud",   // +0xf58: the sinking explosion
    "boat_grounding",     // +0xf60: run aground
    "boat_splash",        // +0xf68: sinking splash
    "tugropethrow",       // +0xf70: tow rope thrown
    "tugropeconnection",  // +0xf78: tow rope connected
    "waterski",           // +0xf80: player-drive wake
};

namespace {

constexpr float kRadiansToDegrees = 57.2957795f;   // 0x100a23530 family: the original's *57.29578
constexpr float kHalfPi = 1.5707964f;
constexpr float kTwoPi = 6.2831855f;

// The original's min/max idiom: NaN falls through to the upper bound (its compares are false).
float Clamp(float value, float low, float high) {
    if (value < low) return low;
    if (high < value) return high;
    return value;
}

float Length(const cS3DVector3& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

cS3DVector3 Normalize(const cS3DVector3& v) {
    const float length = Length(v);
    if (length == 0.0f) return cS3DVector3{0.0f, 0.0f, 0.0f};
    const float inverse = 1.0f / length;
    return cS3DVector3{v.x * inverse, v.y * inverse, v.z * inverse};
}

// ---- the S3D primitives the watercraft calls, as the i386 build has them (no zero guards, the original sum orders) ----
// cross (0x0065fb68).
cS3DVector3 Cross(const cS3DVector3& a, const cS3DVector3& b) {
    return cS3DVector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// cS3DVector3::Normalize (0x0062c712): 1 / sqrt((x x + y y) + z z) times each component.
void NormalizeInPlace(cS3DVector3& v) {
    const float inverse = 1.0f / std::sqrt((v.x * v.x + v.y * v.y) + v.z * v.z);
    v.x = inverse * v.x;
    v.y = inverse * v.y;
    v.z = inverse * v.z;
}

// cS3DMatrix3 * cS3DVector3 (0x0062d038): row r gives (v.x m[r][0] + v.y m[r][1]) + v.z m[r][2].
cS3DVector3 MatrixTimesVector(const float m[3][3], const cS3DVector3& v) {
    return cS3DVector3{(v.x * m[0][0] + v.y * m[0][1]) + v.z * m[0][2],
                       (v.x * m[1][0] + v.y * m[1][1]) + v.z * m[1][2],
                       (v.x * m[2][0] + v.y * m[2][1]) + v.z * m[2][2]};
}

// cS3DTransform::TransformDirection (0x0063eb4a): the rotation only.
void TransformDirectionInPlace(const cS3DTransform& t, cS3DVector3& v) { v = MatrixTimesVector(t.rotation, v); }

// cS3DTransform::TransformVector (0x0062d0c2): the rotation, then the scale.
void TransformVectorInPlace(const cS3DTransform& t, cS3DVector3& v) {
    v = MatrixTimesVector(t.rotation, v);
    v.x = t.scale * v.x;
    v.y = t.scale * v.y;
    v.z = t.scale * v.z;
}

// cS3DMatrix3::RotateY (0x0062d1f6): column 0 becomes cos col0 - sin col2, column 2 cos col2 + sin col0.
void RotateYMatrix(float m[3][3], float radians) {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    for (int r = 0; r < 3; ++r) {
        const float c0 = m[r][0], c2 = m[r][2];
        m[r][0] = c * c0 - s * c2;
        m[r][2] = c2 * c + c0 * s;
    }
}

// A cS3DTransform built, made identity and RotateY'd, flags | 4 and the change counter bumped (the i386 inline pattern).
cS3DTransform YawTransform(float radians) {
    cS3DTransform t;
    RotateYMatrix(t.rotation, radians);
    t.flags = static_cast<std::uint8_t>(t.flags | nS3D::kTransformRotation);
    ++t.changeCounter;
    return t;
}

// cS3DMatrix3::From(axis, angle) (0x00668930): the quaternion of half angle -0.5 angle about axis / |axis|.
void MatrixFromAxisAngle(float m[3][3], const cS3DVector3& axis, float angle) {
    const float half = -0.5f * angle;
    const float length = std::sqrt((axis.x * axis.x + axis.y * axis.y) + axis.z * axis.z);
    const float inverse = 1.0f / length;   // cS3DVector3::operator/= (0x006338a2)
    const float s = std::sin(half);
    const float qx = s * (inverse * axis.x), qy = s * (inverse * axis.y), qz = s * (inverse * axis.z);
    const float w = std::cos(half);
    float yy = qy * qy; yy = yy + yy;
    float xx = qx * qx; xx = xx + xx;
    float zz = qz * qz; zz = zz + zz;
    m[2][2] = (1.0f - xx) - yy;
    m[1][1] = (1.0f - xx) - zz;
    m[0][0] = (1.0f - yy) - zz;
    float xz = qx * qz; xz = xz + xz;
    float xy = qy * qx; xy = xy + xy;
    float wx = qx * w; wx = wx + wx;
    float yz = qy * qz; yz = yz + yz;
    float wy = qy * w; wy = wy + wy;
    float wz = qz * w; wz = wz + wz;
    m[0][1] = xy + wz;
    m[0][2] = xz - wy;
    m[1][0] = xy - wz;
    m[1][2] = wx + yz;
    m[2][0] = xz + wy;
    m[2][1] = yz - wx;
}

// A fresh identity transform with From(axis, angle), flags | 4 and the counter bumped.
cS3DTransform AxisAngleTransform(const cS3DVector3& axis, float angle) {
    cS3DTransform t;
    MatrixFromAxisAngle(t.rotation, axis, angle);
    t.flags = static_cast<std::uint8_t>(t.flags | nS3D::kTransformRotation);
    ++t.changeCounter;
    return t;
}

// cS3DTransform::SetRotation(forward, up) (0x00660144): f = normalized forward, r = normalized cross(up, f),
// u = cross(f, r); the columns are (r, u, f); flags | 4 and the counter bumped. The translation is untouched.
void SetRotationForwardUp(cS3DTransform& t, const cS3DVector3& forward, const cS3DVector3& up) {
    cS3DVector3 f = forward;
    NormalizeInPlace(f);
    cS3DVector3 r = Cross(up, f);
    NormalizeInPlace(r);
    const cS3DVector3 u = Cross(f, r);
    t.rotation[0][0] = r.x; t.rotation[1][0] = r.y; t.rotation[2][0] = r.z;
    t.rotation[0][1] = u.x; t.rotation[1][1] = u.y; t.rotation[2][1] = u.z;
    t.rotation[0][2] = f.x; t.rotation[1][2] = f.y; t.rotation[2][2] = f.z;
    t.flags = static_cast<std::uint8_t>(t.flags | nS3D::kTransformRotation);
    ++t.changeCounter;
}

// The sign idiom (0 > v ? -1 : 1, NaN gives 1).
float SignOf(float v) { return 0.0f > v ? -1.0f : 1.0f; }

// MINSS a, b: a < b ? a : b (NaN gives b).
float MinSS(float a, float b) { return a < b ? a : b; }
// MAXSS a, b: a > b ? a : b (NaN gives b).
float MaxSS(float a, float b) { return a > b ? a : b; }

// The i386 "x >= 0 or unordered ? MINSS(limit, x) : 0" step clamp.
float StepClamp(float limit, float x) { return (x >= 0.0f || std::isnan(x)) ? MinSS(limit, x) : 0.0f; }

constexpr float kDegreesPerRadian = 57.29578f;      // 0x00a709f8
constexpr float kRadiansPerDegree = 0.017453292f;   // 0x00a70840

}  // namespace

// ---- construction / destruction -------------------------------------------------------------------------------------
// @ 0x1004ef26a (the C2/C1 alias) and @ 0x1004f4b2a (the body). The original ctor takes no host; the port passes the
// seam through to the automaton base.
cSC4Watercraft::cSC4Watercraft(IWatercraftHost* host, const cGZPersistResourceKey& modelKey)
    : cSC4Automaton(host, modelKey), watercraftHost_(host), random_(0xffffffffu) {
    type_ = kWatercraftOccupantType;                                     // +0x50
    flags_ = static_cast<std::uint8_t>(flags_ | 0x10);                   // +0x5b
    // The original constructs the two compressed route readers in the ctor; the port asks the host for them.
    if (watercraftHost_) {
        currentRoute_.reset(watercraftHost_->CreateRouteReader());
        neighbourRouteReader_.reset(watercraftHost_->CreateRouteReader());
    }
    // i386 0x003859f6: the previous / simulated position and orientation are default-constructed (0, 0, 0); Init copies
    // the automaton's own into them.
    previousPosition_ = cS3DVector3{0.0f, 0.0f, 0.0f};
    simulatedPosition_ = cS3DVector3{0.0f, 0.0f, 0.0f};
    previousOrientation_ = cS3DVector3{0.0f, 0.0f, 0.0f};
    simulatedOrientation_ = cS3DVector3{0.0f, 0.0f, 0.0f};
}

// @ 0x1004fdf0a / 0x1004fdf14 (thunks), body @ 0x1004fe50e. The members are RAII in the port (auto-refcounts and
// unique_ptr), so the body only releases the named animations that the original frees explicitly.
cSC4Watercraft::~cSC4Watercraft() = default;

// ---- COM -------------------------------------------------------------------------------------------------------------
// @ 0x1004f604e. The four base ids (1, 0xa9b40f05, 0x26bb767e, 0xe4fda3d4, 0x452294aa) fall through to the automaton.
bool cSC4Watercraft::QueryInterface(std::uint32_t iid, void** out) {
    if (!out) return false;
    if (iid == kWatercraftIid) {
        *out = this;
        AddRef();
        return true;
    }
    return cSC4Automaton::QueryInterface(iid, out);
}

bool cSC4Watercraft::Write(cIGZOStream& stream) const {
    stream.SetUint16(2);   // the watercraft record version
    return cSC4Automaton::Write(stream);
}

bool cSC4Watercraft::Read(cIGZIStream& stream) {
    std::uint16_t version = 0;
    stream.GetUint16(version);
    if (version != 2) return false;
    return cSC4Automaton::Read(stream);
}

// ---- drive parameters ------------------------------------------------------------------------------------------------
IWatercraftGroupTemplate* cSC4Watercraft::WatercraftGroup() const {
    // The original walks the group's parent chain; only nodes whose +0xe0 property is non-null are used.
    for (IAutomatonGroupTemplate* group = GetAutomataGroup(); group; group = group->Parent()) {
        if (auto* watercraftGroup = dynamic_cast<IWatercraftGroupTemplate*>(group)) {
            if (watercraftGroup->DriveParameters()) return watercraftGroup;
        }
    }
    return nullptr;
}

// @ 0x1004f54c6. The property array is 40 floats; a zero entry means "default" (quirky but verified in the
// original: each store is `value != 0 ? value : default`). f8/f17/f19 are derived from their neighbours when zero.
void cSC4Watercraft::LoadDriveParameters() {
    const float* property = nullptr;
    for (IAutomatonGroupTemplate* group = GetAutomataGroup(); group; group = group->Parent()) {
        if (auto* watercraftGroup = dynamic_cast<IWatercraftGroupTemplate*>(group)) {
            property = watercraftGroup->DriveParameters();
            if (property) break;
        }
    }
    WatercraftDriveParameters& p = driveParameters_;
    if (!property) {
        p = WatercraftDriveParameters{};
        return;
    }
    auto pick = [property](int index, float fallback) {
        const float value = property[index];
        return value != 0.0f ? value : fallback;
    };
    p.reverseAcceleration = pick(0, 0.1f);
    p.acceleration = pick(1, 0.001f);
    p.reverseRate = pick(2, 1.0f);
    p.brakeRate = pick(3, 0.05f);
    p.movementScale = pick(4, 0.2f);
    p.reverseBoost = pick(5, 5.0f);
    p.minSpeed = pick(6, -0.1f);
    p.maxSpeed = pick(7, 0.3f);
    const float maxTurn = pick(9, 2.0f);
    p.minTurn = property[8] != 0.0f ? property[8] : -maxTurn;
    p.maxTurn = maxTurn;
    p.timeScale = pick(10, 0.001f);
    p.turnStride = pick(11, 50.0f);
    p.reverseTurnStride = pick(12, 5.0f);
    p.aiTimeScale = pick(13, 0.001f);
    p.turnRampScale = pick(14, 0.001f);
    p.boatCollisionThreshold = pick(15, 0.1f);
    p.staticCollisionThreshold = pick(16, 0.5f);
    const float maxRoll = pick(18, 0.31415927f);
    const float maxSpeed = p.maxSpeed;
    p.rollRate = property[17] != 0.0f ? property[17] : maxRoll / maxSpeed;
    p.maxRoll = maxRoll;
    const float maxPitch = pick(20, 0.26179940f);
    p.pitchRate = property[19] != 0.0f ? property[19] : maxPitch / maxTurn;
    p.maxPitch = maxPitch;
    p.crashStateTimer = pick(21, 8000.0f);
    p.sinkMaxProgress = pick(22, 0.78539753f);
    p.agroundSpeedScale = pick(23, 0.95f);
    p.agroundProgressRate = pick(24, 2.1816616f);
    p.crashAngleDegrees = pick(25, 1.0471976f);
    p.groundHeightTolerance = pick(26, 10.0f);
    p.playerBoatCollisionThreshold = pick(27, 0.5f);
    p.playerStaticCollisionThreshold = pick(28, 0.25f);
    p.collisionSpeedScale = pick(29, 0.75f);
    p.speedMin = pick(30, -2000.0f);
    p.speedMax = pick(31, 3000.0f);
    p.leftTriggerThreshold = pick(32, 150.0f);
    p.rightTriggerThreshold = property[33];   // zero stays zero (the original's asymmetric idiom)
    p.value568 = pick(34, 2.0f);
    p.maxStep = pick(35, 100.0f);
    p.dockRequestRadius = pick(36, 300.0f);
    p.dockDistance = pick(37, 90.0f);
    p.dockSpeedScale = pick(38, 1.0f);
    p.dockTurnScale = pick(39, 1.0f);
}

// ---- Init / Shutdown -------------------------------------------------------------------------------------------------
// @ 0x1004f4e06. Only runs the first time: the occupant's IsInitialized (vslot 0x28) gates it.
bool cSC4Watercraft::Init() {
    if (IsInitialized()) return true;
    cSC4Automaton::Init();
    LoadDriveParameters();
    towTarget_ = nullptr;
    tower_ = nullptr;
    for (auto& animation : animations_) animation = nullptr;
    animationLoadCount_ = 0;
    if (watercraftHost_) {
        for (int i = 0; i < kWatercraftAnimationCount; ++i) {
            IWatercraftAnimation* animation = watercraftHost_->CreateNamedAnimation(kWatercraftAnimationNames[i]);
            animations_[i] = animation;
            if (animation) {
                ++animationLoadCount_;
                animation->Release();   // the creation reference; the auto-refcount keeps the animation alive
            }
        }
    }
    SetAutomataFlag(kAutomataFlagWatercraft0x8000, true);
    SetAutomataFlag(kAutomataFlagIgnorePaths, true);
    SetAutomataFlag(kAutomataFlagIgnoreRoads, true);
    SetAutomataFlag(kAutomataFlagReachedDestination, true);
    if (watercraftHost_) {
        watercraftHost_->AddNotification(static_cast<cIGZMessageTarget2*>(this), kWatercraftMessageTow);
    }
    towSearchActive_ = false;
    stationA_.SetQueued(false);
    stationA_.lot = nullptr;
    stationB_.SetQueued(false);
    stationB_.lot = nullptr;
    currentStation_.SetQueued(false);   // +0x3d9 / current station's route flag
    currentStation_.lot = nullptr;
    lookahead_.clear();
    driveMode_ = 0;
    dockingFlag_ = false;
    queueingFlag_ = false;
    dockingActive_ = false;
    turningFlag_ = false;
    crashMarked_ = false;
    following_ = false;
    animationHold_ = false;
    neighbourRouteSet_ = false;
    neighbour_ = nullptr;
    towWaitThreshold_ = 0.0f;
    towWaitElapsed_ = 0.0f;
    stillTimer_ = 0.0f;
    reverseTimer_ = 0.0f;
    speed_ = 0.0f;
    turn_ = 0.0f;
    field464_ = 0;
    crashTimer_ = 0.0f;
    crashProgress_ = 0.0f;
    previousPosition_ = position_;
    simulatedPosition_ = position_;
    previousOrientation_ = orientation_;
    simulatedOrientation_ = orientation_;
    crashRollEnabled_ = true;
    idleTimer_ = 0.0f;
    EnableActiveSound(true);
    return true;
}

// @ 0x1004f5b7a.
bool cSC4Watercraft::Shutdown() {
    if (IsInitialized()) {
        if (towTarget_) {
            cSC4Watercraft* target = towTarget_.get();
            target->PushState(kWatercraftStateRemoveFade, nullptr, -1.0f, false, 0, 0, nullptr);
            towTarget_ = nullptr;
        }
        tower_ = nullptr;
        if (watercraftHost_) {
            if (stationA_.Queued()) {
                watercraftHost_->DoneQueueing(stationA_.lot.get(), this);
                watercraftHost_->DoneDocking(stationA_.lot.get(), this);
            }
            if (stationB_.Queued()) {
                watercraftHost_->DoneQueueing(stationB_.lot.get(), this);
                watercraftHost_->DoneDocking(stationB_.lot.get(), this);
            }
            watercraftHost_->RemoveNotification(static_cast<cIGZMessageTarget2*>(this), kWatercraftMessageTow);
        }
        stationA_.SetQueued(false);
        stationA_.lot = nullptr;
        stationB_.SetQueued(false);
        stationB_.lot = nullptr;
        currentStation_.SetQueued(false);
        currentStation_.lot = nullptr;
        neighbour_ = nullptr;
        for (auto& animation : animations_) {
            if (animation) animation->SetPaused(true);
            animation = nullptr;
        }
        animationLoadCount_ = 0;
    }
    return cSC4Automaton::Shutdown();
}

// ---- messages --------------------------------------------------------------------------------------------------------
// @ 0x1004f6116 (i386 0x00386f86). 0x26d31ec1 reloads the drive parameters. 0xac400a31 is the tow request: an effect that
// started with that message names its position; a tow boat looking for work (towSearchActive_) takes the boat there when it is
// a towable boat (group 0x4417) not already sinking, aground or towed (behaviors 0x46..0x49): it leaves its run-aground
// behaviors (0x4a..0x4c) and starts being towed (behavior 0x4d).
bool cSC4Watercraft::DoMessage(cIGZMessage2* message) {
    bool handled = false;
    if (message) {
        const std::uint32_t type = message->GetType();
        if (type == kWatercraftMessageTow) {
            if (towSearchActive_) {
                towSearchActive_ = false;
                cIGZUnknown* effect = static_cast<cIGZMessage2Standard*>(message)->GetIGZUnknown();   // vslot 0x80
                float position[3] = {0.0f, 0.0f, 0.0f};
                if (effect && watercraftHost_ && watercraftHost_->EffectSourcePosition(effect, position)) {
                    cSC4Watercraft* boat = watercraftHost_->LookForBoatsAtPosition(position, this);
                    if (boat && boat != this && boat->AsOccupant()->IsOccupantGroup(0x4417)) {
                        const std::uint32_t behavior = boat->GetBehavior();   // vslot 0xec
                        if (behavior != 0x46 && behavior != 0x47 && behavior != 0x49 && behavior != 0x48) {
                            towTarget_ = boat;
                            boat->tower_ = this;
                            const std::uint32_t current = boat->GetBehavior();
                            if (current == 0x4a || current == 0x4b || current == 0x4c) boat->PopState();
                            boat->PushState(0x4d, nullptr, -1.0f, false, 0, 0, nullptr);
                            tower_ = nullptr;
                        }
                    }
                }
            }
        } else if (type == kWatercraftMessageReloadDriveParams) {
            LoadDriveParameters();
            handled = true;
        }
    }
    const bool base = cSC4Automaton::DoMessage(message);
    return base || handled;
}

// ---- state helpers ---------------------------------------------------------------------------------------------------
// @ 0x1004f1050. The original's eW_ChangeState: 0 idle, 1 remove, 2 sink, 3 run aground, 4 run aground with roll.
void cSC4Watercraft::SetStateInternal(eW_ChangeState change) {
    switch (change) {
        case kChangeIdle:
            PushState(kWatercraftStateRemoveNow, nullptr, -1.0f, false, 0, 0, nullptr);
            break;
        case kChangeRemove:
            PushState(kWatercraftStateRemoveFade, nullptr, -1.0f, false, 0, 0, nullptr);
            break;
        case kChangeRunAground:
            SendCallbackMessage(0xb, 0);
            PushState(kWatercraftStateRunAground, nullptr, driveParameters_.crashStateTimer, true, 0, 0, nullptr);
            break;
        case kChangeSinkRoll:
            crashMarked_ = true;   // quirk: the original sets the crash-marked byte before falling through
            [[fallthrough]];
        case kChangeSink:
            SendCallbackMessage(0xb, 0);
            PushState(kWatercraftStateSink, nullptr, driveParameters_.crashStateTimer, true, 0, 0, nullptr);
            break;
        default:
            break;
    }
}

// @ 0x1004f6414: only a player-driven boat can enter an actual crash state; everyone else is removed.
void cSC4Watercraft::Crash_SetStateInternal(eW_ChangeState change, bool force) {
    if (!force && GetBehavior() != kStatePlayerDrive) {
        PushState(kWatercraftStateRemoveFade, nullptr, -1.0f, false, 0, 0, nullptr);
        return;
    }
    SetStateInternal(change);
}

// @ 0x1004f63b0: remembers the requested step in the simulation fields, then moves through the base automaton.
void cSC4Watercraft::MoveTo(const float* position, const float* direction) {
    if (position) {
        simulatedPosition_ = cS3DVector3{position[0], position[1], position[2]};
    }
    if (direction) {
        simulatedOrientation_ = cS3DVector3{direction[0], direction[1], direction[2]};
    }
    cSC4Automaton::MoveTo(position, direction);
    UpdateEffects();
    UpdateLighting();
}

// ---- ticks -----------------------------------------------------------------------------------------------------------
// @ 0x1004f6484. Dispatch on the behaviour; the idle-timeout path deliberately falls through into the crash handler
// and adds the frame to the crash timer a second time (quirk kept).
bool cSC4Watercraft::DoStateTick(float milliseconds) {
    switch (GetBehavior()) {
        case kWatercraftStateRunAground:
        case kWatercraftStateSink:
            crashTimer_ += milliseconds;
            DoCrashSequenceTick(milliseconds);
            break;
        case kWatercraftStateRemoveNow:
            Remove(true);
            return true;
        case kWatercraftStateRemoveFade:
            Remove(false);
            return true;
        case kWatercraftStateDocking:
            if (!DoDockingTick(milliseconds)) PopState();
            break;
        case kWatercraftStateQueueing:
            Ferry_DockRequests();
            break;
        case kWatercraftStateWaiting:
            break;
        case kWatercraftStateFollowing:
            DoFollowingTick(milliseconds);
            break;
        case kWatercraftStateUndocking:
            if (!DoUndockingTick(milliseconds)) PopState();
            break;
        default:
            if (GetBehavior() == kStateIdleTick) {
                const float previous = idleTimer_;
                idleTimer_ += milliseconds;
                if (previous + milliseconds <= 60000.0f) return cSC4Automaton::DoStateTick(milliseconds);
                PushState(kWatercraftStateRemoveFade, nullptr, -1.0f, false, 0, 0, nullptr);
                crashTimer_ += milliseconds;
                DoCrashSequenceTick(milliseconds);
                break;
            }
            break;
    }
    return cSC4Automaton::DoStateTick(milliseconds);
}

// @ 0x1004f65e0.
void cSC4Watercraft::DoCrashSequenceTick(float milliseconds) {
    if (OutOfBounds()) {
        PushState(kWatercraftStateRemoveNow, nullptr, -1.0f, false, 0, 0, nullptr);
        return;
    }
    cS3DTransform transform;
    GetTransform(transform);
    const std::uint32_t behavior = GetBehavior();
    if (behavior == kWatercraftStateSink) {
        crashTimer_ += milliseconds;
        StopRegularEffects();
        SpeedTween().SetDesired(0.0f, 0.0f);
        if (crashMarked_ && animations_[0]) {
            const bool playing = animations_[0]->IsPlaying();
            animations_[0]->SetTransform(transform);
            if (!playing) animations_[0]->Play(false);
        }
        if (animations_[2]) {
            if (!animations_[2]->IsPlaying()) {
                animations_[2]->SetTransform(transform);
                animations_[2]->Play(false);
            }
        }
        Crash_SequenceSink();
    } else if (behavior == kWatercraftStateRunAground) {
        crashTimer_ += milliseconds;
        StopRegularEffects();
        SpeedTween().SetDesired(0.0f, 0.0f);
        GetTransform(transform);
        if (animations_[1]) {
            const bool playing = animations_[1]->IsPlaying();
            animations_[1]->SetTransform(transform);
            if (!playing) animations_[1]->Play(false);
        }
        Crash_SequenceRunAground(milliseconds);
    }
}

// @ 0x1004f9194. Return false only through the 5000 ms idle path (the original removes the boat there).
bool cSC4Watercraft::DoAnimationTick(std::uint32_t unknown, float milliseconds) {
    (void)unknown;
    if (GetSpeedModifier() < 1e-05f) return true;
    if (animationHold_) {
        idleTimer_ += milliseconds;
        if (60000.0f < idleTimer_) {
            PushState(kWatercraftStateRemoveFade, nullptr, -1.0f, false, 0, 0, nullptr);
        }
    }
    if (speed_ != 0.0f || std::isnan(speed_)) UpdateActiveSound(milliseconds);
    if (!towTarget_) {
        if (animations_[4] && animations_[4]->IsPlaying()) animations_[4]->SetPaused(false);
    } else {
        cS3DTransform transform;
        GetTransform(transform);
        if (animations_[4]) {
            animations_[4]->SetTransform(transform);
            if (!animations_[4]->IsPlaying()) animations_[4]->Play(false);
        }
    }
    const bool base = cSC4Automaton::DoAnimationTick(unknown, milliseconds);
    if (!base) return false;
    reverseTimer_ = speed_ < 0.0f && speed_ != 0.0f ? reverseTimer_ + milliseconds : 0.0f;
    static bool noticeableInitialized = false;
    static float noticeableDistance = 0.0f;
    if (!noticeableInitialized) {
        noticeableInitialized = true;
        noticeableDistance = (watercraftHost_ ? watercraftHost_->CityExtent() : 0.0f) * (1.0f / 5.0f);
    }
    const cS3DVector3 orientationDelta = simulatedOrientation_ - previousOrientation_;
    const cS3DVector3 positionDelta = simulatedPosition_ - previousPosition_;
    if (Length(orientationDelta) >= 0.01f || speed_ != 0.0f || std::isnan(speed_)) {
        StartRegularEffects();
        stillTimer_ = 0.0f;
    } else if (Length(positionDelta) >= noticeableDistance) {
        StartRegularEffects();
        stillTimer_ = 0.0f;
    } else {
        stillTimer_ += milliseconds;
        if (250.0f < stillTimer_) StopRegularEffects();
        if (5000.0f < stillTimer_) {
            if (!FindState(kStateIdleTick) && !FindState(kWatercraftStateFollowing) &&
                !FindState(kWatercraftStateWaiting) && !FindState(kWatercraftStateQueueing) &&
                !FindState(kWatercraftStateUndocking) && !FindState(kStatePlayerDrive)) {
                return false;
            }
        }
    }
    if (!FindState(kStatePlayerDrive) && !FindState(kWatercraftStateQueueing) && !FindState(kWatercraftStateDocking) &&
        !FindState(kWatercraftStateUndocking) && !FindState(kWatercraftStateFollowing) &&
        !neighbourRouteSet_ && !animationHold_) {
        if (towWaitThreshold_ == 0.0f || towWaitElapsed_ <= towWaitThreshold_) {
            if (!FindState(kWatercraftStateWaiting) && GetBehavior() != kStateIdleTick) {
                towWaitElapsed_ += milliseconds;
                if (!Engine_MovementPossible()) {
                    if (OnLand()) PushState(kWatercraftStateRemoveNow, nullptr, -1.0f, false, 0, 0, nullptr);
                } else {
                    float step = milliseconds <= driveParameters_.maxStep ? milliseconds : driveParameters_.maxStep;
                    step = milliseconds < 0.0f ? 0.0f : step;
                    Engine_AIBoatMotion(step);
                    Movement_PositionNew(step);
                    Engine_DetectCollision();
                    Ferry_DockRequests();
                    Ferry_ClearDockRequests();
                }
            }
        } else {
            if (watercraftHost_ && watercraftHost_->CanDockNow(this)) {
                if (!FindState(kWatercraftStateWaiting)) {
                    SetAutomataFlag(kAutomataFlagNoCollision, false);
                    towWaitThreshold_ = 0.0f;
                    UpdateEffects();
                    UpdateLighting();
                    return true;
                }
            }
            PushState(kWatercraftStateRemoveFade, nullptr, -1.0f, false, 0, 0, nullptr);
        }
    }
    UpdateEffects();
    UpdateLighting();
    return true;
}

// @ 0x1004f9ce0 (i386 0x00388b38). A tow target ahead of the boat (occupant positions) is let go; with both triggers
// released the speed coasts towards 0 by ms * 0.001 * +0x4ec (stopping at 0 rather than reversing); then the frame,
// capped at +0x56c, moves the boat.
bool cSC4Watercraft::DoPlayerDriveTick(float milliseconds) {
    cSC4Automaton::DoPlayerDriveTick(milliseconds);
    if (towTarget_) {
        const cSC4Watercraft* target = towTarget_.get();
        cS3DVector3 delta{target->position_.x - position_.x, target->position_.y - position_.y,
                          target->position_.z - position_.z};
        NormalizeInPlace(delta);
        if ((orientation_.x * delta.x + orientation_.y * delta.y) + orientation_.z * delta.z > 0.0f) EndTowing();
    }
    tAutomataState* current = GetState();   // vslot 0xe0; the original reads the player-drive history of any state
    if (current && current->stateType == kStatePlayerDrive) {
        auto* drive = static_cast<tAutomataStatePlayerDrive*>(current);
        if (drive->history[0] == -1.0f && drive->history[1] == -1.0f && speed_ != 0.0f) {
            const bool positive = SignOf(speed_) > 0.0f;
            // Windows 0x0056d413: speed - ((ms * 0.001f) * rate) * sign
            speed_ = speed_ - ((milliseconds * 0.001f) * driveParameters_.brakeRate) * SignOf(speed_);
            if (positive != (SignOf(speed_) > 0.0f)) speed_ = 0.0f;
        }
    }
    if (Engine_MovementPossible()) {
        const float step = (milliseconds >= 0.0f || std::isnan(milliseconds))
                               ? MinSS(driveParameters_.maxStep, milliseconds)
                               : 0.0f;
        Movement_PositionNew(step);
        Engine_DetectCollision();
    }
    return true;
}

// @ 0x1004f9e90. The four corners of the occupant's bounding cell rect; inside only when all four are city cells.
bool cSC4Watercraft::OutOfBounds() {
    SC4CellRect rect;
    GetBoundingCityCells(rect);
    if (!watercraftHost_) return false;
    if (!watercraftHost_->CellInCity(rect.x0, rect.z0)) return true;
    if (!watercraftHost_->CellInCity(rect.x0, rect.z1)) return true;
    if (!watercraftHost_->CellInCity(rect.x1, rect.z0)) return true;
    if (!watercraftHost_->CellInCity(rect.x1, rect.z1)) return true;
    return false;
}

// @ 0x1004f7e06: aground when the terrain at the boat's cell is above the boat.
bool cSC4Watercraft::OnLand() {
    if (!watercraftHost_) return false;
    int cellX = 0, cellZ = 0;
    watercraftHost_->WorldToCell(simulatedPosition_.x, simulatedPosition_.z, cellX, cellZ);
    if (!watercraftHost_->CellInCity(cellX, cellZ)) return false;
    const float cellHeight = watercraftHost_->TerrainHeightAtCell(cellX, cellZ);
    const float height = watercraftHost_->TerrainHeight(simulatedPosition_.x, simulatedPosition_.z);
    return height < cellHeight;
}

// @ 0x1004f910e.
bool cSC4Watercraft::Engine_MovementPossible() {
    if (CheckAutomataFlag(kAutomataFlagMarkedForRemove)) return false;
    if (OutOfBounds()) {
        PushState(kWatercraftStateRemoveNow, nullptr, -1.0f, false, 0, 0, nullptr);
        return false;
    }
    const std::uint32_t behavior = GetBehavior();
    return behavior != kWatercraftStateRunAground && behavior != kWatercraftStateSink;
}

// ---- effects ---------------------------------------------------------------------------------------------------------
// @ 0x1004f976a: stop the six regular wake/wash effects.
void cSC4Watercraft::StopRegularEffects() {
    static const char* const names[] = {"SMLWake", "SMLWash", "SMLMedWake", "SMLMedWash", "LargeWake", "LargeWash"};
    for (const char* name : names) StopNamedEffects(cRZString(name), 0);
}

// @ 0x1004f99aa.
void cSC4Watercraft::StartRegularEffects() {
    static const char* const names[] = {"SMLWake", "SMLWash", "SMLMedWake", "SMLMedWash", "LargeWake", "LargeWash"};
    for (const char* name : names) StartNamedEffects(cRZString(name), 0, false);
}

// ---- ferry / stations ------------------------------------------------------------------------------------------------
// @ 0x1004f1cc8. Copies both station records; with `initializeRoute` the current station becomes station A and its
// route is loaded. The original AddRefs station A's lot around the copy (a temporary cRZAutoRefCount) - RAII here.
void cSC4Watercraft::Ferry_SetStationInformation(const FerryStationInformation& stationA,
                                                 const FerryStationInformation& stationB, bool initializeRoute) {
    stationA_ = stationA;
    stationB_ = stationB;
    if (!initializeRoute) return;
    cRZAutoRefCount<cSC4Lot> keepAlive = stationA_.lot;
    Ferry_InitializeCurrentRoute(stationA_);
    dockingActive_ = true;
}

// @ 0x1004f27aa: groups 0x440f / 0x440a / 0x4411.
bool cSC4Watercraft::IsNeighborTravelBoat() {
    cISC4Occupant* occupant = AsOccupant();
    if (occupant->IsOccupantGroup(kWatercraftGroupTravelBoat2)) return true;
    if (occupant->IsOccupantGroup(kWatercraftGroupTravelBoat1)) return true;
    return occupant->IsOccupantGroup(kWatercraftGroupTravelBoat3) != 0;
}

// @ 0x1004f2818. Only stores the route when the neighbour's points stay within 3 radii of the neighbour (the route
// describes the neighbour's path; a distant point invalidates it).
void cSC4Watercraft::SetNbrRouteData(const std::vector<std::uint8_t>& route, cISC4Occupant* occupant) {
    neighbour_ = occupant;
    neighbourRouteSet_ = true;
    neighbourRoute_ = route;
    if (!neighbourRouteReader_ && watercraftHost_) {
        neighbourRouteReader_.reset(watercraftHost_->CreateRouteReader());
    }
    if (neighbourRouteReader_) neighbourRouteReader_->SetData(neighbourRoute_);
    if (!neighbour_) return;
    const float limit = GetRadius() * 3.0f;
    std::int16_t cellX = 0, cellZ = 0;
    while (neighbourRouteReader_ && neighbourRouteReader_->GetNext(cellX, cellZ)) {
        float neighbourPosition[3] = {0.0f, 0.0f, 0.0f};
        neighbour_->GetPosition(neighbourPosition);
        float worldX = 0.0f, worldZ = 0.0f;
        if (watercraftHost_) watercraftHost_->CellToWorld(cellX, cellZ, worldX, worldZ);
        const float height = watercraftHost_ ? watercraftHost_->TerrainHeight(worldX, worldZ) : 0.0f;
        const cS3DVector3 point{worldX, height, worldZ};
        const cS3DVector3 neighbourPoint{neighbourPosition[0], neighbourPosition[1], neighbourPosition[2]};
        if (limit < Length(point - neighbourPoint)) return;
        if (!neighbour_) return;
    }
}

// @ 0x1004f3894: mark direction `index` used and drop the points after index+1.
bool cSC4Watercraft::InvalidateLookaheadCell(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= lookahead_.size()) return false;
    WatercraftTravelPoint& point = lookahead_[static_cast<std::size_t>(index)];
    point.flags |= 1u << (static_cast<std::uint32_t>(Assist_DirLookup(index)) & 0x1f);
    if (static_cast<std::size_t>(index) + 1 < lookahead_.size()) lookahead_.resize(static_cast<std::size_t>(index) + 1);
    return true;
}

// @ 0x1004f7c50 (i386 0x00385be8): the "other" ferry station: B while the current station (i386 +0x25c) stands at station
// A's position (+0x1f4; cS3DVector3::operator==, 0.0001 per component), A otherwise.
FerryStationInformation cSC4Watercraft::Ferry_OtherStationInformation() const {
    const cS3DVector3 delta = currentStation_.position - stationA_.position;
    const bool atA = std::fabs(delta.x) < 0.0001f && std::fabs(delta.y) < 0.0001f && std::fabs(delta.z) < 0.0001f;
    return atA ? stationB_ : stationA_;
}

// @ 0x1004f7720: switch to the other station; without two stations the boat removes itself.
void cSC4Watercraft::Ferry_SwitchActiveStation() {
    if (stationA_.Queued() && stationB_.Queued()) {
        FerryStationInformation other = Ferry_OtherStationInformation();
        Ferry_InitializeCurrentRoute(other);
        return;
    }
    Remove(true);
}

// @ 0x1004f7a24: release the current dock once the boat is far enough away.
void cSC4Watercraft::EndDocking() {
    if (!currentStation_.lot || !currentStation_.dockRequested) return;
    dockingActive_ = false;
    if (watercraftHost_) {
        watercraftHost_->DoneDocking(currentStation_.lot.get(), this);
        currentStation_.dockRequested = 0;
        SetAutomataFlag(kAutomataFlagRemoved, false);
    }
}

// @ 0x1004f7a9c: approach the dock, ask the manager for permission and push docking/queueing states.
void cSC4Watercraft::Ferry_DockRequests() {
    FerryStationInformation other = Ferry_OtherStationInformation();
    if (!other.lot) return;
    float center[3] = {0.0f, 0.0f, 0.0f};
    other.lot->GetCenter(center);
    const cS3DVector3 delta = simulatedPosition_ - cS3DVector3{center[0], center[1], center[2]};
    if (Length(delta) >= driveParameters_.dockRequestRadius) return;
    if (!watercraftHost_) return;
    const std::uint32_t behavior = GetBehavior();
    const bool dock = watercraftHost_->RequestPermissionToDock(other.lot.get(), this);
    if (behavior == kWatercraftStateQueueing) {
        if (!dock) return;
        PopState();
    } else if (!dock) {
        const bool wait = watercraftHost_->RequestPermissionToWait(other.lot.get(), this);
        PushState(wait ? kWatercraftStateQueueing : kWatercraftStateRemoveFade, nullptr, 0.0f, false, 0, 0, nullptr);
        return;
    }
    PushState(kWatercraftStateDocking, nullptr, 0.0f, false, 0, 0, nullptr);
}

// @ 0x1004f9bf6: give the dock back when the boat has moved past the request radius.
void cSC4Watercraft::Ferry_ClearDockRequests() {
    if (!currentStation_.lot || !currentStation_.dockRequested) return;
    float center[3] = {0.0f, 0.0f, 0.0f};
    currentStation_.lot->GetCenter(center);
    const float distance = Length(simulatedPosition_ - cS3DVector3{center[0], center[1], center[2]});
    if (distance < driveParameters_.dockRequestRadius) return;
    dockingActive_ = false;
    if (watercraftHost_) {
        watercraftHost_->DoneDocking(currentStation_.lot.get(), this);
        currentStation_.dockRequested = 0;
        SetAutomataFlag(kAutomataFlagRemoved, false);
    }
}

// @ 0x1004fdbf0. Copies the station into the current-station record, primes the route reader and resets the
// lookahead. The original sets routeIndex to 2 when it is zero and clears the "primed" byte.
void cSC4Watercraft::Ferry_InitializeCurrentRoute(const FerryStationInformation& station) {
    currentStation_ = station;
    currentStation_.dockRequested = 1;
    if (currentStation_.routeIndex == 0) currentStation_.routeIndex = 2;
    currentStation_.flags = static_cast<std::uint16_t>(currentStation_.flags & ~1u);   // +0x3d8 primed byte
    if (currentRoute_) currentRoute_->SetData(currentStation_.route);
    lookahead_.clear();
}

// @ 0x1004f76ba: drop the tow target (pop its state) and the tower.
void cSC4Watercraft::EndTowing() {
    if (towTarget_) {
        towTarget_->PopState();
        towTarget_ = nullptr;
    }
    tower_ = nullptr;
}

// ---- state entry / exit ----------------------------------------------------------------------------------------------
// @ 0x1004f77d2.
// SC4_BOATREMOVEDEBUG=1: a boat entering a remove state prints the call chain (offsets in the executable, for addr2line).
static void TraceBoatRemoval(const void* boat, std::uint32_t state) {
    static const bool on = std::getenv("SC4_BOATREMOVEDEBUG") != nullptr;
    if (!on) return;
    void* frames[12];
    const int count = backtrace(frames, 12);
    std::fprintf(stderr, "watercraft %p enters remove state %u:", boat, state);
    for (int i = 1; i < count; ++i) {
        Dl_info info{};
        if (dladdr(frames[i], &info) && info.dli_fbase)
            std::fprintf(stderr, " +0x%lx", static_cast<unsigned long>(static_cast<char*>(frames[i]) - static_cast<char*>(info.dli_fbase)));
    }
    std::fprintf(stderr, "\n");
}

bool cSC4Watercraft::HandleEnterState(tAutomataState* state) {
    const bool result = cSC4Automaton::HandleEnterState(state);
    if (!state) return result;
    if (state->stateType == kWatercraftStateRemoveNow || state->stateType == kWatercraftStateRemoveFade)
        TraceBoatRemoval(this, state->stateType);
    switch (state->stateType) {
        case kWatercraftStateRunAground:
        case kWatercraftStateSink:
            SetAutomataFlag(kAutomataFlagRemoved, true);
            SetAutomataFlag(kAutomataFlagDisabled, true);
            SendCallbackMessage(0xb, 0);
            crashTimer_ = 0.0f;
            break;
        case kWatercraftStateRemoveNow:
            SetAutomataFlag(kAutomataFlagRemoved, true);
            SetAutomataFlag(kAutomataFlagDisabled, true);
            Remove(true);
            break;
        case kWatercraftStateRemoveFade:
            SetAutomataFlag(kAutomataFlagRemoved, true);
            SetAutomataFlag(kAutomataFlagDisabled, true);
            Remove(false);
            break;
        case kWatercraftStateDocking:
            SetAutomataFlag(kAutomataFlagRemoved, true);
            dockingFlag_ = true;
            dockingActive_ = true;
            EndTowing();
            return result;
        case kWatercraftStateQueueing:
            SetAutomataFlag(kAutomataFlagRemoved, true);
            queueingFlag_ = true;
            speed_ = 0.0f;
            turn_ = 0.0f;
            field464_ = 0;
            EndTowing();
            return result;
        case kWatercraftStateWaiting:
            speed_ = 0.0f;
            turn_ = 0.0f;
            field464_ = 0;
            break;
        case kWatercraftStateFollowing:
            following_ = true;
            SetAutomataFlag(kAutomataFlagRemoved, true);
            EndDocking();
            return result;
        default: {
            if (state->stateType != kStatePlayerDrive) return result;
            EnableActiveSound(false);
            auto* drive = static_cast<tAutomataStatePlayerDrive*>(state);
            drive->value40 = 0;
            drive->value3c = driveParameters_.maxPitch;
            // i386 0x00385404: the player-drive parameters' +8 (group +0x74, else the parent's GetPlayerDriveParams), else 1.
            drive->groupSpeed = 1.0f;
            float speed = 0.0f;
            if (IAutomatonGroupTemplate* group = GetAutomataGroup(); group && group->PlayerDriveSpeed(speed)) {
                drive->groupSpeed = speed;
            }
            drive->limit[tAutomataStatePlayerDrive::kFireCommand] = 15;
            drive->used[tAutomataStatePlayerDrive::kFireCommand] = 0;
            drive->reload[tAutomataStatePlayerDrive::kFireCommand] = 2000.0f;
            break;
        }
    }
    EndTowing();
    EndDocking();
    return result;
}

// @ 0x1004f75c0.
bool cSC4Watercraft::HandleExitState(const tAutomataState* state) {
    if (state) {
        switch (state->stateType) {
            case kStatePlayerDrive:
                EnableActiveSound(true);
                EndTowing();
                break;
            case kWatercraftStateDocking:
                dockingFlag_ = false;
                Ferry_SwitchActiveStation();
                break;
            case kWatercraftStateQueueing:
                SetAutomataFlag(kAutomataFlagRemoved, false);
                queueingFlag_ = false;
                break;
            case kWatercraftStateFollowing:   // i386 0x00385ca6: the boat towing this one lets go of it
                SetAutomataFlag(kAutomataFlagRemoved, false);
                if (tower_) {
                    tower_->towTarget_ = nullptr;
                    tower_ = nullptr;
                }
                break;
            default:
                break;
        }
    }
    return cSC4Automaton::HandleExitState(state);
}

// ---- movement helpers ------------------------------------------------------------------------------------------------
// @ 0x1004fcea0 (i386 0x00383920). The boat turns on a circle: the radius is the stride from the speed and turn ratios,
// the centre sits that far to the right (turning right) or left of the heading at sea level, and the new position is
// the centre plus the radius along the old centre-to-boat direction rotated by distance / radius about Y. `extra`
// carries that rotation back to Movement_PositionNew; the heading itself is not touched here. The original also
// builds a fixed -0.0412 rad yaw of the offset and a tangent from a second sea-level query; neither result is used.
void cSC4Watercraft::Movement_PositionTurning(float milliseconds, cS3DTransform& transform, cS3DVector3& position,
                                              cS3DTransform& extra) {
    const cS3DVector3 up{0.0f, 1.0f, 0.0f};
    cS3DVector3 right = Cross(up, simulatedOrientation_);
    cS3DVector3 left = Cross(simulatedOrientation_, up);
    NormalizeInPlace(right);
    NormalizeInPlace(left);
    float distance = milliseconds * speed_;
    distance = distance * driveParameters_.movementScale;
    float radius;
    if (speed_ > 0.0f) {
        float ratio = speed_ / driveParameters_.maxSpeed + 0.5f;
        ratio = (1.0f - std::fabs(turn_) / driveParameters_.maxTurn) + ratio;
        radius = ratio * driveParameters_.turnStride;
    } else {
        float ratio = std::fabs(speed_) / std::fabs(driveParameters_.minSpeed) + 0.5f;
        ratio = (1.0f - std::fabs(turn_) / std::fabs(driveParameters_.minTurn)) + ratio;
        radius = ratio * driveParameters_.reverseTurnStride;
    }
    const cS3DVector3& side = turn_ > 0.0f ? right : left;
    cS3DVector3 centre;
    centre.z = radius * side.z + simulatedPosition_.z;
    centre.y = watercraftHost_ ? watercraftHost_->TerrainHeight(simulatedPosition_.x, simulatedPosition_.z)
                               : 0.0f;   // i386 0x74 GetSeaLevel (no arguments)
    centre.x = radius * side.x + simulatedPosition_.x;
    cS3DVector3 offset{simulatedPosition_.x - centre.x, simulatedPosition_.y - centre.y,
                       simulatedPosition_.z - centre.z};
    NormalizeInPlace(offset);
    float angle = distance / radius;
    if (!(turn_ > 0.0f)) angle = -angle;
    // cS3DTransform::MakeIdentity (0x0061a566) resets only a transform with flags set.
    if (extra.flags != 0) {
        const std::uint8_t counter = extra.changeCounter;
        extra = cS3DTransform{};
        extra.changeCounter = static_cast<std::uint8_t>(counter + 1);
    }
    RotateYMatrix(extra.rotation, angle);
    extra.flags = static_cast<std::uint8_t>(extra.flags | nS3D::kTransformRotation);
    ++extra.changeCounter;
    TransformVectorInPlace(extra, offset);
    NormalizeInPlace(offset);
    position.x = radius * offset.x + centre.x;
    position.y = radius * offset.y + centre.y;
    position.z = radius * offset.z + centre.z;
    transform.translation[0] = (position.x - simulatedPosition_.x) + simulatedPosition_.x;
    transform.translation[1] = (position.y - simulatedPosition_.y) + simulatedPosition_.y;
    transform.translation[2] = (position.z - simulatedPosition_.z) + simulatedPosition_.z;
    transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformTranslation);
    ++transform.changeCounter;
}

// @ 0x1004fd4c4.
// i386 0x0038186c: the heading flattened (y = 0) and normalised without a zero guard, times ms * speed * movement scale.
void cSC4Watercraft::Movement_PositionStraight(float milliseconds, cS3DTransform& transform, cS3DVector3& position) {
    cS3DVector3 heading{simulatedOrientation_.x, 0.0f, simulatedOrientation_.z};
    NormalizeInPlace(heading);
    const float step = milliseconds * speed_ * driveParameters_.movementScale;
    position.x = step * heading.x + simulatedPosition_.x;
    position.y = step * heading.y + simulatedPosition_.y;
    position.z = step * heading.z + simulatedPosition_.z;
    transform.translation[0] = position.x;
    transform.translation[1] = position.y;
    transform.translation[2] = position.z;
    transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformTranslation);
    ++transform.changeCounter;
}

// @ 0x1004fda16 (i386 0x00383e1a): moving forward, the pitch (speed / max speed) * turn * +0x52c becomes
// cS3DMatrix3::From(heading, a) with a = -pitch clamped to +-maxPitch (a pitch below -maxPitch gives +maxPitch, one
// above maxPitch gives -maxPitch).
void cSC4Watercraft::Movement_Pitch(cS3DTransform& transform) {
    if (!(speed_ > 0.0f)) return;
    const float amount = ((speed_ / driveParameters_.maxSpeed) * turn_) * driveParameters_.pitchRate;
    const float limit = driveParameters_.maxPitch;
    float angle;
    if (-limit > amount) angle = limit;
    else if (amount > limit) angle = -limit;
    else angle = -amount;
    MatrixFromAxisAngle(transform.rotation, simulatedOrientation_, angle);
    transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformRotation);
    ++transform.changeCounter;
}

// @ 0x1004fd56c (i386 0x00383ea2). Moving: the pitch, then up = the pitched (0, 1, 0), forward = the heading rolled
// about heading x up by speed * +0x524 (0 when negative, at most +0x528), the rotation set from forward / up and the
// translation lifted by maxRoll / 2.
void cSC4Watercraft::Movement_Rotation(cS3DTransform& transform) {
    const cS3DVector3 side = Cross(simulatedOrientation_, cS3DVector3{0.0f, 1.0f, 0.0f});
    if (speed_ == 0.0f) return;
    Movement_Pitch(transform);
    cS3DVector3 up{0.0f, 1.0f, 0.0f};
    TransformVectorInPlace(transform, up);
    NormalizeInPlace(up);
    float roll = speed_ * driveParameters_.rollRate;
    roll = 0.0f > roll ? 0.0f : MinSS(driveParameters_.maxRoll, roll);
    const cS3DTransform rolled = AxisAngleTransform(side, roll);
    cS3DVector3 forward = simulatedOrientation_;
    TransformVectorInPlace(rolled, forward);
    NormalizeInPlace(forward);
    float translation[3] = {transform.translation[0], transform.translation[1], transform.translation[2]};
    if (speed_ != 0.0f) translation[1] = 0.5f * driveParameters_.maxRoll + translation[1];
    SetRotationForwardUp(transform, forward, up);
    transform.translation[0] = translation[0];
    transform.translation[1] = translation[1];
    transform.translation[2] = translation[2];
    transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformTranslation);
    ++transform.changeCounter;
}

// @ 0x1004f89f0 (i386 0x00384074). Clamp the turn and speed, then: no turn and some speed moves straight; a turn and
// some speed moves on the turning circle, and only then the pre-move heading is kept and the heading turned by the
// circle's rotation; no speed only looks the player-drive state up (vslot 0xe4, the answer is dropped).
void cSC4Watercraft::Movement_PositionNew(const float& milliseconds) {
    cS3DTransform transform;
    cS3DVector3 position = simulatedPosition_;
    GetTransform(transform);
    turn_ = Clamp(turn_, driveParameters_.minTurn, driveParameters_.maxTurn);
    speed_ = Clamp(speed_, driveParameters_.minSpeed, driveParameters_.maxSpeed);
    if (speed_ == 0.0f || turn_ == 0.0f) {
        if (speed_ != 0.0f) {
            Movement_PositionStraight(milliseconds, transform, position);
        } else {
            FindState(kStatePlayerDrive);   // the original looks the state up and ignores the answer
        }
    } else {
        cS3DTransform extra;
        Movement_PositionTurning(milliseconds, transform, position, extra);
        previousOrientation_ = simulatedOrientation_;
        TransformDirectionInPlace(extra, simulatedOrientation_);
        NormalizeInPlace(simulatedOrientation_);
    }
    previousPosition_ = simulatedPosition_;
    simulatedPosition_ = position;
    if (speed_ != 0.0f || turn_ != 0.0f) Movement_Rotation(transform);
    SetTransform(transform);
    position_ = simulatedPosition_;
    orientation_ = simulatedOrientation_;
    FinishMove(true, true);
    UpdateEffects();
    UpdateLighting();
}

// @ 0x1004fbf50: put the boat back on its previous position and rebuild the transform.
void cSC4Watercraft::Crash_RegressToPreviousLocation() {
    simulatedPosition_ = previousPosition_;
    cS3DTransform transform;
    GetTransform(transform);
    transform.translation[0] = simulatedPosition_.x;
    transform.translation[1] = simulatedPosition_.y;
    transform.translation[2] = simulatedPosition_.z;
    transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformTranslation);
    ++transform.changeCounter;
    SetTransform(transform);
    position_ = simulatedPosition_;
    FinishMove(true, true);
    UpdateEffects();
    UpdateLighting();
}

// @ 0x1004fc3e2 (i386 0x00381ae6): true when the occupant's heading (+0x58) is within 2 degrees of `direction`. Both are
// normalized in place first (the heading for good); the dot is clamped to [-1, 1] (NaN passes).
bool cSC4Watercraft::Helper_OrientationCloseEnough(cS3DVector3 direction) {
    NormalizeInPlace(direction);
    NormalizeInPlace(orientation_);
    float dot = (direction.x * orientation_.x + direction.y * orientation_.y) + direction.z * orientation_.z;
    dot = (dot >= -1.0f || std::isnan(dot)) ? MinSS(1.0f, dot) : -1.0f;
    return 2.0f > std::acos(dot) * kDegreesPerRadian;   // sfCloseDegree
}

// ---- AI location picking ---------------------------------------------------------------------------------------------
// @ 0x1004fca96 (i386 0x00381916): turn the heading into one of the eight directions (0 = north-west). The simulated
// orientation is normalised without a zero guard; the dot products with +x / +z / -x keep the original's sum order, and
// the angles are acosf of the unclamped dots (a dot past +-1 gives NaN, which falls to the far branch of each test).
int cSC4Watercraft::Assist_PickInitialDir() {
    cS3DVector3 d = simulatedOrientation_;
    NormalizeInPlace(d);
    const float dotX = (d.x + d.y * 0.0f) + d.z * 0.0f;
    const float dotZ = (d.x * 0.0f + d.y * 0.0f) + d.z;
    const float anglePlusX = std::acos(dotX) * kRadiansToDegrees;
    const float dotMinusX = (d.y * -0.0f - d.x) + d.z * -0.0f;
    const float angleMinusX = std::acos(dotMinusX) * kRadiansToDegrees;
    // ucomiss: "a < b" and "a >= b" are both false for NaN; jbe / jb take the unordered case.
    const auto below = [](float a, float b) { return a < b; };
    const auto notBelow = [](float a, float b) { return !(a < b); };   // jae or jp
    if (dotX == 0.0f) return dotZ > 0.0f ? 5 : 1;
    if (dotX > 0.0f) {
        if (dotZ == 0.0f) return 3;
        if (dotZ > 0.0f) {
            if (below(anglePlusX, 22.5f)) return 3;
            return notBelow(anglePlusX, 67.5f) ? 5 : 4;
        }
        if (below(anglePlusX, 22.5f)) return 3;
        return notBelow(anglePlusX, 67.5f) ? 1 : 2;
    }
    if (dotZ == 0.0f) return 7;
    if (dotZ > 0.0f) {
        if (below(angleMinusX, 22.5f)) return 7;
        return notBelow(angleMinusX, 67.5f) ? 5 : 6;
    }
    if (below(angleMinusX, 22.5f)) return 7;
    return notBelow(angleMinusX, 67.5f) ? 1 : 0;
}

// @ 0x1004fcc3c: rotate `direction` by the offset of `option` and wrap modulo 8. Option >= 8 leaves the output
// pointer's value untouched (the original overwrites it with its own current value first).
void cSC4Watercraft::Assist_PickNewDir(int option, int direction, int* out) {
    int result = direction;
    switch (option) {
        case 0: break;
        case 1: result = direction + 1; break;
        case 2: result = direction - 1; break;
        case 3: result = direction + 2; break;
        case 4: result = direction - 2; break;
        case 5: result = direction + 3; break;
        case 6: result = direction - 3; break;
        case 7: result = direction + 4; break;
        default: result = *out; break;
    }
    *out = result % 8;
}

// @ 0x1004fccb4: move the cell one step in `direction` (the eight compass directions of Assist_DirLookup).
void cSC4Watercraft::Assist_DirIntoCell(int direction, int& cellX, int& cellZ) {
    int deltaZ = -1;
    switch (direction) {
        case 0: --cellX; break;
        case 1: break;
        case 2: ++cellX; break;
        case 3: ++cellX; deltaZ = 0; break;
        case 4: ++cellX; deltaZ = 1; break;
        case 5: deltaZ = 1; break;
        case 6: --cellX; deltaZ = 1; break;
        case 7: --cellX; deltaZ = 0; break;
        default: return;
    }
    cellZ += deltaZ;
}

// @ 0x1004fdcc8: the direction from lookahead[index] to lookahead[index+1]. Quirk: the last two points are refused.
int cSC4Watercraft::Assist_DirLookup(int index) const {
    if (index < 0 || lookahead_.size() < 2 ||
        static_cast<std::size_t>(index) >= lookahead_.size() - 2) {
        return 0;
    }
    const WatercraftTravelPoint& from = lookahead_[static_cast<std::size_t>(index)];
    const WatercraftTravelPoint& to = lookahead_[static_cast<std::size_t>(index) + 1];
    const std::uint32_t dx = static_cast<std::uint32_t>(to.x - from.x);
    const std::uint32_t dz = static_cast<std::uint32_t>(to.z - from.z);
    if (dx == 0 && dz == 0xffffffffu) return 1;
    if (dx == 1 && dz == 0xffffffffu) return 2;
    if (dx == 1 && dz == 0) return 3;
    if (dx == 1 && dz == 1) return 4;
    if (dx == 0 && dz == 1) return 5;
    if (dx == 0xffffffffu && dz == 1) return 6;
    if (dx == 0xffffffffu && dz == 0) return 7;
    return 0;
}

// @ 0x1004fbefe: 3 for the large boat, 2 for the medium one, 1 otherwise.
int cSC4Watercraft::BoatSize() {
    cISC4Occupant* occupant = AsOccupant();
    if (occupant->IsOccupantGroup(kWatercraftGroupLargeBoat)) return 3;
    return (occupant->IsOccupantGroup(kWatercraftGroupMediumBoat) ? 1 : 0) + 1;
}

// ---- acceleration curve ----------------------------------------------------------------------------------------------
// @ 0x1004fbbfa. The original caps are -0.455 / 7.0263715 for the negative/positive half and uses tan (drive mode 2)
// or atan for the inverse mapping. The decompiler dropped the argument of the atan branch; the port uses the same
// (value * cap / range) argument as the tan branch, which is the only shape consistent with the inverse function.
float cSC4Watercraft::AccelerationFunction(const float& value) {
    constexpr float xMinRangeCap = -0.455f;
    constexpr float yMaxRangeCap = 7.0263715f;
    const float yMinRangeCap = std::atan(xMinRangeCap * kHalfPi);
    float speed = Clamp(value, driveParameters_.speedMin, driveParameters_.speedMax);
    const float cap = 0.0f < speed ? 0.91f : xMinRangeCap;
    const float range = 0.0f < speed ? driveParameters_.speedMax : driveParameters_.speedMin;
    const float ratio = (speed * cap) / range * kHalfPi;
    const float curve = driveMode_ == 2 ? std::tan(ratio) : std::atan(ratio);
    const float scale = 0.0f < curve ? driveParameters_.maxSpeed : driveParameters_.minSpeed;
    const float reference = 0.0f < curve ? yMaxRangeCap : yMinRangeCap;
    return Clamp((curve * scale) / reference, driveParameters_.minSpeed, driveParameters_.maxSpeed);
}

// @ 0x1004fbd80.
float cSC4Watercraft::AccelerationFunctionInverse(const float& value) {
    constexpr float xMinRangeCap = -0.455f;
    constexpr float yMaxRangeCap = 7.0263715f;
    const float yMinRangeCap = std::tan(xMinRangeCap * kHalfPi);
    float speed = Clamp(value, driveParameters_.minSpeed, driveParameters_.maxSpeed);
    const float reference = 0.0f < speed ? yMaxRangeCap : yMinRangeCap;
    const float range = 0.0f < speed ? driveParameters_.maxSpeed : driveParameters_.minSpeed;
    float angle = std::atan((reference * speed) / range) * 0.63661975f;   // 2/pi
    const float cap = 0.0f < angle ? 0.91f : xMinRangeCap;
    const float result = (angle * range) / cap;
    return Clamp(result, driveParameters_.speedMin, driveParameters_.speedMax);
}

// ---- collision -------------------------------------------------------------------------------------------------------
// @ 0x1004f8d06.
bool cSC4Watercraft::Engine_DetectCollision() {
    if (OutOfBounds()) {
        PushState(kWatercraftStateRemoveNow, nullptr, -1.0f, false, 0, 0, nullptr);
        return true;
    }
    const bool playerDrive = GetBehavior() == kStatePlayerDrive;
    {   // the original's AITestEnabled debug byte is off, so the manager query always runs
        cSC4Watercraft* other = watercraftHost_ ? watercraftHost_->CollisionDetection(1.0f, this, nullptr) : nullptr;
        if (other) {
            const float ratio = std::fabs(speed_ - other->speed_) / driveParameters_.maxSpeed;
            const float threshold = playerDrive ? driveParameters_.playerBoatCollisionThreshold
                                                : driveParameters_.boatCollisionThreshold;
            if (threshold <= ratio && ratio != threshold) {
                if (playerDrive && watercraftHost_) watercraftHost_->PostAudioEvent(7);
                if (playerDrive || other->GetBehavior() == kStatePlayerDrive) {
                    const bool selfPlayer = GetBehavior() == kStatePlayerDrive;
                    const int selfSize = BoatSize();
                    const int otherSize = other->BoatSize();
                    if (selfPlayer) {
                        if (selfSize <= otherSize) {
                            crashMarked_ = true;
                            SendCallbackMessage(0xb, 0);
                            PushState(kWatercraftStateSink, nullptr, driveParameters_.crashStateTimer, true, 0, 0,
                                      nullptr);
                        }
                        if (BoatSize() < other->BoatSize()) return true;
                    } else {
                        if (selfSize <= otherSize) {
                            SendCallbackMessage(0xb, 0);
                            PushState(kWatercraftStateSink, nullptr, driveParameters_.crashStateTimer, true, 0, 0,
                                      nullptr);
                        }
                        if (BoatSize() < other->BoatSize()) return true;
                        other->crashMarked_ = true;
                    }
                    other->SendCallbackMessage(0xb, 0);
                    other->PushState(kWatercraftStateSink, nullptr, other->driveParameters_.crashStateTimer, true, 0,
                                     0, nullptr);
                } else {
                    if (BoatSize() <= other->BoatSize()) Crash_SetStateInternal(kChangeRunAground, false);
                    if (other->BoatSize() <= BoatSize()) other->Crash_SetStateInternal(kChangeRunAground, false);
                }
                return true;
            }
            Crash_RegressToPreviousLocation();
            const float savedSpeed = speed_;
            if (other->Engine_MovementPossible()) other->speed_ = savedSpeed;
            speed_ = driveParameters_.collisionSpeedScale * speed_;   // quirk: the boat keeps 75% of its speed
        }
    }
    if (Crash_InanimateCollisionDetection()) {
        const float threshold = playerDrive ? driveParameters_.playerStaticCollisionThreshold
                                            : driveParameters_.staticCollisionThreshold;
        const float ratio = std::fabs(speed_) / driveParameters_.maxSpeed;
        if (threshold <= ratio && ratio != threshold) {
            if (std::getenv("SC4_BOATREMOVEDEBUG"))
                std::fprintf(stderr, "watercraft %p: static collision at (%.0f, %.0f): speed %.4f max %.4f ratio %.3f threshold %.3f docking %d\n",
                             static_cast<void*>(this), simulatedPosition_.x, simulatedPosition_.z, speed_, driveParameters_.maxSpeed, ratio,
                             threshold, dockingActive_ ? 1 : 0);
            if (playerDrive && watercraftHost_) watercraftHost_->PostAudioEvent(7);
            Crash_DetermineCase();
            return true;
        }
        Crash_RegressToPreviousLocation();
    }
    return false;
}

// @ 0x1004fc036. Tests the four bounding-box corners against the lot manager (a static object under the boat) and
// against the surface water; returns true (and sets the crash pitch flags) when the bow or stern is over land.
bool cSC4Watercraft::Crash_InanimateCollisionDetection() {
    SC4CellRect rect;
    GetBoundingCityCells(rect);
    if (!watercraftHost_) return false;
    const int cornersX[4] = {rect.x0, rect.x0, rect.x1, rect.x1};
    const int cornersZ[4] = {rect.z0, rect.z1, rect.z0, rect.z1};
    int index = -1;
    if (!watercraftHost_->LotAtCell(cornersX[0], cornersZ[0])) {
        for (int i = 1; i < 4; ++i) {
            if (watercraftHost_->LotAtCell(cornersX[i], cornersZ[i])) {
                index = i;
                break;
            }
        }
    } else {
        index = 0;
    }
    if (index == -1 && !dockingActive_) {
        if (watercraftHost_->IsWaterCell(cornersX[0], cornersZ[0])) {
            for (int i = 1; i < 4; ++i) {
                if (!watercraftHost_->IsWaterCell(cornersX[i], cornersZ[i])) {
                    index = i;
                    break;
                }
            }
        } else {
            index = 0;
        }
    }
    if (index != -1 && std::getenv("SC4_BOATREMOVEDEBUG")) {
        cSC4Lot* lot = watercraftHost_->LotAtCell(cornersX[index], cornersZ[index]);
        int lx = -1, lz = -1;
        if (lot) lot->GetLocation(lx, lz);
        std::int32_t lotRect[4] = {-1, -1, -1, -1};
        if (lot) lot->GetBoundingRect(lotRect);
        float lo[3] = {0.0f, 0.0f, 0.0f}, hi[3] = {0.0f, 0.0f, 0.0f};
        GetBoundingBox(lo, hi);
        std::fprintf(stderr, "watercraft %p: cells %d,%d..%d,%d corner %d %s (lot at %d,%d rect %d,%d..%d,%d) radius %.1f behavior %u box "
                     "(%.1f %.1f %.1f)..(%.1f %.1f %.1f) pos (%.1f %.1f %.1f) sim (%.1f %.1f %.1f) dir (%.3f %.3f %.3f)\n",
                     static_cast<void*>(this), rect.x0, rect.z0, rect.x1, rect.z1, index, lot ? "lot" : "land", lx, lz, lotRect[0],
                     lotRect[1], lotRect[2], lotRect[3], GetRadius(), GetBehavior(), lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], position_.x,
                     position_.y, position_.z, simulatedPosition_.x, simulatedPosition_.y, simulatedPosition_.z, simulatedOrientation_.x,
                     simulatedOrientation_.y, simulatedOrientation_.z);
    }
    bool first = false;
    bool second = false;
    switch (index) {
        case 0: first = true; second = true; break;
        case 1: first = false; second = true; break;
        case 2: first = true; second = false; break;
        case 3: first = false; second = false; break;
        case -1: return false;
        default: return false;
    }
    Crash_PitchDetermination(first, second);
    return true;
}

// @ 0x1004fc1ec: choose sink (2) or run aground (3) from the terrain slope relative to the heading.
void cSC4Watercraft::Crash_DetermineCase() {
    SC4CellRect rect;
    GetBoundingCityCells(rect);
    bool anyLand = false;
    if (watercraftHost_) {
        anyLand = !watercraftHost_->IsWaterCell(rect.x0, rect.z0);
        if (!watercraftHost_->IsWaterCell(rect.x0, rect.z1)) anyLand = true;
        if (!watercraftHost_->IsWaterCell(rect.x1, rect.z0)) anyLand = true;
        if (!watercraftHost_->IsWaterCell(rect.x1, rect.z1)) anyLand = true;
    }
    std::uint32_t change = kChangeSink;
    if (anyLand && watercraftHost_) {
        cS3DVector3 normal{0.0f, 1.0f, 0.0f};
        watercraftHost_->TerrainNormal(simulatedPosition_.x, simulatedPosition_.z, normal);
        normal = Normalize(normal);
        const cS3DVector3 orientation = Normalize(simulatedOrientation_);
        const float dot = Clamp(-(normal.x * orientation.x + normal.y * orientation.y + normal.z * orientation.z),
                                -1.0f, 1.0f);
        if (driveParameters_.crashAngleDegrees <= std::acos(dot)) change = kChangeRunAground;
    }
    Crash_SetStateInternal(static_cast<eW_ChangeState>(change), false);
}

// @ 0x1004fdd82. The original's compass-direction switch that decides the sink pitch/roll signs; ported literally.
void cSC4Watercraft::Crash_PitchDetermination(bool first, bool second) {
    const float x = simulatedOrientation_.x;
    const float z = simulatedOrientation_.z;
    std::uint32_t direction = 0;
    if (std::fabs(x) <= std::fabs(z)) {
        if (0.0f < x) {
            direction = static_cast<std::uint32_t>(5 - (z < 0.0f ? 1 : 0));
        } else {
            direction = static_cast<std::uint32_t>((z < 0.0f) ^ 7);
        }
    } else if (x <= 0.0f) {
        direction = static_cast<std::uint32_t>(3 - (z < 0.0f ? 1 : 0));
    } else {
        direction = 0.0f <= z ? 1u : 0u;
    }
    switch (direction & 7) {
        default:
            first = !first;
            break;
        case 2:
        case 3:
            second = !second;
            break;
        case 4:
        case 6:
            crashRollSign_ = first ? 0 : 1;
            second = !second;
            crashPitchSign_ = second ? 1 : 0;
            return;
        case 5:
        case 7:
            crashRollSign_ = first ? 1 : 0;
            crashPitchSign_ = second ? 1 : 0;
            return;
    }
    crashRollSign_ = second ? 1 : 0;
    crashPitchSign_ = first ? 1 : 0;
}

// ---- AI boat motion --------------------------------------------------------------------------------------------------
// @ 0x1004fc4f0. Walk the lookahead: every cell is one step in a compass direction; a candidate is accepted when the
// water test passes and the manager reports no collision; a failed pass trims the tail of the lookahead and retries
// from the new last point. The route reader of the neighbour boat feeds the points when a neighbour route exists.
bool cSC4Watercraft::Engine_AIPickLocation() {
    if (!watercraftHost_) return false;
    int direction = -1;
    int attempt = 0;
    int cellX = 0, cellZ = 0;
    while (true) {
        if (lookahead_.empty()) {
            direction = Assist_PickInitialDir();
            watercraftHost_->WorldToCell(simulatedPosition_.x, simulatedPosition_.z, cellX, cellZ);
        } else {
            const WatercraftTravelPoint& last = lookahead_.back();
            cellX = last.x;
            cellZ = last.z;
            direction = last.direction;
        }
        int sizeX = 0, sizeZ = 0;
        watercraftHost_->CityCellCount(sizeX, sizeZ);
        if (cellX < 0 || sizeX <= cellX || cellZ < 0 || sizeZ <= cellZ) break;
        const int remaining = 10 - static_cast<int>(lookahead_.size());
        if (remaining < 1) break;
        bool first = true;
        bool stop = false;
        bool producedAny = false;
        for (int i = 0; i < remaining; ++i) {
            if (neighbourRouteSet_) {
                std::int16_t px = 0, pz = 0;
                if (!neighbourRouteReader_ || !neighbourRouteReader_->GetNext(px, pz)) {
                    PushState(kWatercraftStateRemoveFade, nullptr, -1.0f, false, 0, 0, nullptr);
                    stop = true;
                    break;
                }
                lookahead_.push_back(WatercraftTravelPoint{px, pz, 0, -1});
                producedAny = true;
                continue;
            }
            if (!currentStation_.HasRoute()) {
                const int boatSize = BoatSize();
                bool found = false;
                for (int option = 0; option < 8; ++option) {
                    int candidate = direction;
                    Assist_PickNewDir(option, direction, &candidate);
                    if (direction == (candidate + 4) % 8) continue;
                    if (!lookahead_.empty() &&
                        (lookahead_.back().flags & (1u << (static_cast<std::uint32_t>(candidate) & 0x1f))) != 0) {
                        continue;
                    }
                    int nextX = cellX, nextZ = cellZ;
                    Assist_DirIntoCell(candidate, nextX, nextZ);
                    float out[3] = {0.0f, 0.0f, 0.0f};
                    if (!watercraftHost_->IsWaterAtCell(nextX, nextZ, boatSize)) continue;
                    if (watercraftHost_->CollisionDetection(static_cast<float>(boatSize), this, out)) continue;
                    lookahead_.push_back(WatercraftTravelPoint{nextX, nextZ, 0, candidate});
                    producedAny = true;
                    cellX = nextX;
                    cellZ = nextZ;
                    direction = candidate;
                    found = true;
                    break;
                }
                if (!found) {
                    if (first) {
                        first = false;
                        if (lookahead_.size() >= 6) {
                            lookahead_.resize(lookahead_.size() - 5);
                        } else if (lookahead_.size() >= 4) {
                            lookahead_.resize(lookahead_.size() - 3);
                        } else {
                            lookahead_.clear();
                        }
                        if (!lookahead_.empty()) {
                            WatercraftTravelPoint& last = lookahead_.back();
                            last.flags |= 1u << (static_cast<std::uint32_t>(last.direction) & 0x1f);
                            cellX = last.x;
                            cellZ = last.z;
                            direction = last.direction;
                        }
                    }
                    stop = true;
                    break;
                }
            } else {
                if ((currentStation_.flags & 1) != 0) {   // +0x3d8: the route priming byte
                    // already primed
                } else {
                    currentStation_.flags |= 1;
                    for (std::int32_t skip = 0; skip < currentStation_.routeIndex; ++skip) {
                        std::int16_t px = 0, pz = 0;
                        if (currentRoute_) currentRoute_->GetNext(px, pz);
                    }
                }
                std::int16_t px = 0, pz = 0;
                if (!currentRoute_ || !currentRoute_->GetNext(px, pz)) {
                    stop = !lookahead_.empty();
                    break;
                }
                lookahead_.push_back(WatercraftTravelPoint{px, pz, 0, -1});
                producedAny = true;
                ++currentStation_.routeIndex;
            }
        }
        if (stop) break;
        if (!producedAny) break;
        if (13 < attempt) break;
        ++attempt;
    }
    return !lookahead_.empty();
}

// @ 0x1004f7ea0 (i386 0x00389bbc). Steer the occupant's own position / heading (+0x40 / +0x58) along the lookahead:
// the first target is the midpoint of points 0 and 1, the second the midpoint of points 1 and 2. Within 7 m of the
// first midpoint the boat pivots towards the second (and drops point 0 once it faces it); farther out it pivots
// towards the first while not turning, else slides straight at it on the sea level. The pivot is at most 0.1 degree
// per millisecond, the slide at most 0.0025 m; the speed and turn targets that come out of it are reached at the
// AI rates (+0x514 / +0x518 per millisecond). The original also converts the last point and walks every midpoint of
// the lookahead, and crosses the heading with the up vector twice, and drops all of it (i386 0x00389c25..0x00389f2b).
void cSC4Watercraft::Engine_AIBoatMotion(float milliseconds) {
    if (!watercraftHost_) return;
    if (lookahead_.size() < 10) {
        const bool picked = Engine_AIPickLocation();
        speed_ = 0.0f;
        turn_ = 0.0f;
        if (!picked) return;
    }
    if (lookahead_.empty()) return;
    if (lookahead_.size() <= 2) return;
    float x0 = 0.0f, z0 = 0.0f, x1 = 0.0f, z1 = 0.0f, x2 = 0.0f, z2 = 0.0f;
    watercraftHost_->CellToWorld(lookahead_[0].x, lookahead_[0].z, x0, z0);
    watercraftHost_->CellToWorld(lookahead_[1].x, lookahead_[1].z, x1, z1);
    watercraftHost_->CellToWorld(lookahead_[2].x, lookahead_[2].z, x2, z2);
    const float firstX = x0 + (x1 - x0) * 0.5f;
    const float firstZ = z0 + (z1 - z0) * 0.5f;
    const float secondX = x1 + (x2 - x1) * 0.5f;
    const float secondZ = z1 + (z2 - z1) * 0.5f;
    cS3DVector3 toFirst{firstX - position_.x, 0.0f, firstZ - position_.z};
    cS3DVector3 toSecond{secondX - position_.x, 0.0f, secondZ - position_.z};
    const float firstDistance = std::sqrt((toFirst.x * toFirst.x + 0.0f) + toFirst.z * toFirst.z);
    const float secondDistance = std::sqrt((toSecond.x * toSecond.x + 0.0f) + toSecond.z * toSecond.z);
    if (firstDistance < 0.1f || 0.1f > secondDistance) {
        lookahead_.clear();
        SetStateInternal(kChangeIdle);
        return;
    }
    NormalizeInPlace(toSecond);
    float targetSpeed = 0.0f;
    float targetTurn = 0.0f;
    if (7.0f > firstDistance && Helper_OrientationCloseEnough(toSecond)) {
        turningFlag_ = false;
        if (!lookahead_.empty()) lookahead_.erase(lookahead_.begin());
    } else {
        if (std::isnan(orientation_.y)) orientation_.y = 0.0f;
        NormalizeInPlace(toFirst);
        NormalizeInPlace(orientation_);
        // One pivot step towards `direction`: the angle (degrees, the dot is not clamped) capped at `maxChange`, signed
        // by the Y of heading x direction, applied as RotateY of the degrees.
        const auto pivot = [this](const cS3DVector3& direction, float maxChange) {
            const float dot = (orientation_.x * direction.x + orientation_.y * direction.y) + orientation_.z * direction.z;
            const float angle = std::acos(dot) * kDegreesPerRadian;
            const float applied = StepClamp(maxChange, angle);
            const float rotation = SignOf(Cross(orientation_, direction).y) * applied;
            const cS3DTransform yaw = YawTransform(rotation * kRadiansPerDegree);
            TransformDirectionInPlace(yaw, orientation_);
            return rotation;
        };
        if (!turningFlag_ && !Helper_OrientationCloseEnough(toFirst)) {
            const float maxChange = milliseconds * 0.1f;   // sfMaxOrientationChangePerMillisecond
            const float rotation = pivot(toFirst, maxChange);
            const float scaled = (rotation * driveParameters_.maxTurn) / maxChange;
            targetTurn = ((rotation >= 0.0f || std::isnan(rotation)) ? 1.0f : -1.0f) * scaled;
        } else if (7.0f > firstDistance) {
            if (!Helper_OrientationCloseEnough(toSecond)) {
                turningFlag_ = true;
                const float maxChange = milliseconds * 0.1f;
                const float rotation = pivot(toSecond, maxChange);
                targetTurn = (rotation * driveParameters_.maxTurn) / maxChange;
            }
        } else {
            const float maxStep = milliseconds * 0.0025f;   // sfMaxPositionChangePerMillisecond
            const float sea = watercraftHost_->TerrainHeight(position_.x, position_.z);   // i386 0x74 GetSeaLevel
            cS3DVector3 delta{firstX - position_.x, sea - position_.y, firstZ - position_.z};
            const float length = std::sqrt((delta.x * delta.x + delta.y * delta.y) + delta.z * delta.z);
            const float step = StepClamp(maxStep, length);
            NormalizeInPlace(delta);
            delta.x = step * delta.x;
            delta.y = step * delta.y;
            delta.z = step * delta.z;
            position_.x = position_.x + delta.x;
            position_.y = position_.y + delta.y;
            position_.z = position_.z + delta.z;
            targetSpeed = (step * driveParameters_.maxSpeed) / maxStep;
        }
        NormalizeInPlace(orientation_);
        const cS3DVector3 movedPosition = position_;
        const cS3DVector3 movedOrientation = orientation_;
        MoveTo(&movedPosition.x, &movedOrientation.x);   // vslot 0x40: sets the simulated position / heading first
        previousPosition_ = simulatedPosition_;
        simulatedPosition_ = position_;
        previousOrientation_ = simulatedOrientation_;
        simulatedOrientation_ = orientation_;
    }
    // Reach the targets at the AI rates, then clamp to the drive ranges.
    const auto approach = [milliseconds](float current, float target, float rate) {
        const float step = milliseconds * rate;
        if (std::fabs(target - current) > step) return current > target ? current - step : step + current;
        return target;
    };
    speed_ = approach(speed_, targetSpeed, driveParameters_.aiTimeScale);
    speed_ = driveParameters_.minSpeed > speed_ ? driveParameters_.minSpeed : MinSS(driveParameters_.maxSpeed, speed_);
    turn_ = approach(turn_, targetTurn, driveParameters_.turnRampScale);
    turn_ = driveParameters_.minTurn > turn_ ? driveParameters_.minTurn : MinSS(driveParameters_.maxTurn, turn_);
}

// ---- crash sequences -------------------------------------------------------------------------------------------------
// @ 0x1004f9f4a (i386 0x003846e6). While the roll is on and within the first half of the crash time, the boat keeps
// sliding up the shore: when the reversed heading is more than the crash angle off the terrain normal it slows by
// +0x53c and steps ahead onto the next cell's surface (the pitched normal as up), unless that leaves the city or the
// surface is +0x548 or more above the boat, which ends the roll. Then the tilt: the progress follows the crash time
// (times +0x540 while rolling in the first half, else times 2.5 * +0x540) and, below +0x540, the terrain normal is
// turned about the previous heading by the progress and the heading about Y by this step's progress change.
bool cSC4Watercraft::Crash_SequenceRunAground(float milliseconds) {
    if (crashTimer_ >= driveParameters_.crashStateTimer) return false;
    if (crashRollEnabled_ && driveParameters_.crashStateTimer * 0.5f > crashTimer_) {
        bool keepRolling = false;
        if (watercraftHost_) {
            cS3DVector3 reversed{-simulatedOrientation_.x, -simulatedOrientation_.y, -simulatedOrientation_.z};
            cS3DVector3 normal;
            watercraftHost_->TerrainNormal(simulatedPosition_.x, simulatedPosition_.z, normal);   // i386 0x6c
            NormalizeInPlace(reversed);
            NormalizeInPlace(normal);
            const float angle = std::acos((reversed.x * normal.x + reversed.y * normal.y) + reversed.z * normal.z);
            if (angle > driveParameters_.crashAngleDegrees) {
                speed_ = speed_ * driveParameters_.agroundSpeedScale;
                cS3DTransform pitch;
                Movement_Pitch(pitch);
                cS3DVector3 up;
                watercraftHost_->TerrainNormal(simulatedPosition_.x, simulatedPosition_.z, up);
                TransformDirectionInPlace(pitch, up);
                const float step = (milliseconds * speed_) * driveParameters_.movementScale;
                cS3DVector3 next{step * simulatedOrientation_.x + simulatedPosition_.x,
                                 step * simulatedOrientation_.y + simulatedPosition_.y,
                                 step * simulatedOrientation_.z + simulatedPosition_.z};
                if (watercraftHost_->PointInCity(next.x, next.z)) {   // i386 0x188
                    int cellX = -1, cellZ = -1;
                    watercraftHost_->WorldToCell(next.x, next.z, cellX, cellZ);   // i386 0x17c
                    next.y = watercraftHost_->TerrainHeightAtCell(cellX, cellZ);  // i386 0x48 GetMaxSurfaceLevel
                    if (driveParameters_.groundHeightTolerance > std::fabs(next.y - simulatedPosition_.y)) {
                        cS3DTransform transform;
                        GetTransform(transform);
                        transform.translation[0] = next.x;
                        transform.translation[1] = next.y;
                        transform.translation[2] = next.z;
                        transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformTranslation);
                        ++transform.changeCounter;
                        SetRotationForwardUp(transform, simulatedOrientation_, up);
                        SetTransform(transform);
                        previousPosition_ = simulatedPosition_;
                        simulatedPosition_ = next;
                        orientation_ = simulatedOrientation_;
                        FinishMove(true, true);
                        UpdateEffects();
                        UpdateLighting();
                        keepRolling = true;
                    }
                }
            }
        }
        if (!keepRolling) crashRollEnabled_ = false;
    }
    if (!(driveParameters_.crashStateTimer > crashTimer_)) return false;
    const float ratio = crashTimer_ / driveParameters_.crashStateTimer;
    const float rate = driveParameters_.agroundProgressRate;
    float delta;
    if (crashRollEnabled_ && driveParameters_.crashStateTimer * 0.5f > crashTimer_) delta = ratio * rate - crashProgress_;
    else delta = ratio * (rate * 2.5f) - crashProgress_;
    crashProgress_ = delta + crashProgress_;
    if (!(rate > crashProgress_)) return false;
    cS3DTransform transform;
    GetTransform(transform);
    cS3DVector3 forward = simulatedOrientation_;
    cS3DVector3 up;
    if (watercraftHost_) watercraftHost_->TerrainNormal(simulatedPosition_.x, simulatedPosition_.z, up);
    const cS3DTransform tilt = AxisAngleTransform(previousOrientation_, crashProgress_);
    TransformVectorInPlace(tilt, up);
    NormalizeInPlace(up);
    const cS3DTransform yaw = AxisAngleTransform(cS3DVector3{0.0f, 1.0f, 0.0f}, delta);
    TransformVectorInPlace(yaw, forward);
    NormalizeInPlace(forward);
    transform.translation[0] = simulatedPosition_.x;
    transform.translation[1] = simulatedPosition_.y;
    transform.translation[2] = simulatedPosition_.z;
    transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformTranslation);
    ++transform.changeCounter;
    SetRotationForwardUp(transform, forward, up);
    SetTransform(transform);
    simulatedOrientation_ = forward;
    orientation_ = simulatedOrientation_;
    FinishMove(true, true);
    UpdateEffects();
    UpdateLighting();
    return true;
}

// @ 0x1004fab22 (i386 0x003842c4). The progress follows the crash time up to +0x538: up is turned about the previous
// heading by +-progress (the pitch sign), the previous heading about its side (previous heading x up) by -+progress
// (the roll sign), and the transform's rotation set from the two; the heading is turned through it. Past 0.6 of the
// cap the boat sinks: depth = min((sea - terrain) / 2, 0), the model to sea - ((progress - 0.6 cap) / 0.6 cap) depth
// and the boat to sea - depth * (crash time / crash state time).
bool cSC4Watercraft::Crash_SequenceSink() {
    const cS3DVector3 up{0.0f, 1.0f, 0.0f};
    const cS3DVector3 side = Cross(previousOrientation_, up);
    cS3DTransform transform;
    GetTransform(transform);
    const float ratio = crashTimer_ / driveParameters_.crashStateTimer;
    const float cap = driveParameters_.sinkMaxProgress;
    crashProgress_ = (ratio * cap - crashProgress_) + crashProgress_;
    if (!(cap > crashProgress_)) return false;
    const cS3DTransform pitch = AxisAngleTransform(previousOrientation_, crashPitchSign_ ? crashProgress_ : -crashProgress_);
    cS3DVector3 tiltedUp = up;
    TransformVectorInPlace(pitch, tiltedUp);
    NormalizeInPlace(tiltedUp);
    const cS3DTransform roll = AxisAngleTransform(side, crashRollSign_ ? -crashProgress_ : crashProgress_);
    cS3DVector3 forward = previousOrientation_;
    TransformVectorInPlace(roll, forward);
    NormalizeInPlace(forward);
    SetRotationForwardUp(transform, forward, tiltedUp);
    TransformDirectionInPlace(transform, simulatedOrientation_);
    NormalizeInPlace(simulatedOrientation_);
    if (crashProgress_ > cap * 0.6f && watercraftHost_) {
        cS3DVector3 sunk = simulatedPosition_;
        const float sea = watercraftHost_->TerrainHeight(simulatedPosition_.x, simulatedPosition_.z);   // i386 0x74
        const float ground = watercraftHost_->WaterLevel(simulatedPosition_.x, simulatedPosition_.z);  // i386 0x30
        float depth = (sea - ground) * 0.5f;
        if (!(0.0f > depth) && !std::isnan(depth)) depth = 0.0f;   // CMPNLESS 0, depth: keeps depth < 0 (and NaN)
        transform.translation[1] = watercraftHost_->TerrainHeight(simulatedPosition_.x, simulatedPosition_.z) -
                                   ((cap * -0.6f + crashProgress_) / (cap * 0.6f)) * depth;
        sunk.y = watercraftHost_->TerrainHeight(simulatedPosition_.x, simulatedPosition_.z) - depth * ratio;
        transform.flags = static_cast<std::uint8_t>(transform.flags | nS3D::kTransformTranslation);
        ++transform.changeCounter;
        previousPosition_ = simulatedPosition_;
        simulatedPosition_ = sunk;
    }
    SetTransform(transform);
    orientation_ = simulatedOrientation_;
    FinishMove(true, true);
    UpdateEffects();
    UpdateLighting();
    return true;
}

// ---- docking / following / undocking ---------------------------------------------------------------------------------
// @ 0x1004f67da (i386 0x0038ad0c). The other station's dock point and dock direction. Beyond +0x574 the boat runs the
// AI motion (the frame capped at +0x56c); within it the boat's own position / heading (+0x40 / +0x58) pivot towards the
// dock direction by at most ms * +0x578 degrees and slide towards the dock point by at most ms * +0x57c, until both are
// within 1 (degree / metre): then the tick answers false. OnLand ends the docking but the tick goes on.
bool cSC4Watercraft::DoDockingTick(float milliseconds) {
    const cS3DVector3 station = Ferry_OtherStationInformation().position;
    cS3DVector3 dockDirection = Ferry_OtherStationInformation().dockDirection;
    const float dx = position_.x - station.x, dy = position_.y - station.y, dz = position_.z - station.z;
    const float distance = std::sqrt((dx * dx + dy * dy) + dz * dz);
    if (OnLand()) SetStateInternal(kChangeIdle);
    if (orientation_.y != 0.0f) {
        orientation_.y = 0.0f;
        NormalizeInPlace(orientation_);
    }
    if (distance > driveParameters_.dockDistance) {
        const float step = (milliseconds >= 0.0f || std::isnan(milliseconds))
                               ? MinSS(driveParameters_.maxStep, milliseconds)
                               : 0.0f;
        Engine_AIBoatMotion(step);
        Movement_PositionNew(step);
        Engine_DetectCollision();
        return true;
    }
    const float maxTurn = milliseconds * driveParameters_.dockSpeedScale;   // +0x578: degrees per millisecond
    const float maxSlide = milliseconds * driveParameters_.dockTurnScale;   // +0x57c: metres per millisecond
    NormalizeInPlace(orientation_);
    NormalizeInPlace(dockDirection);
    float angle = std::acos((orientation_.x * dockDirection.x + orientation_.y * dockDirection.y) +
                            orientation_.z * dockDirection.z) *
                  kDegreesPerRadian;
    if (std::isnan(angle)) angle = 0.0f;
    cS3DVector3 delta{station.x - position_.x, station.y - position_.y, station.z - position_.z};
    const float length = std::sqrt((delta.x * delta.x + delta.y * delta.y) + delta.z * delta.z);
    if (angle < 1.0f && 1.0f > length) return false;
    const float turnStep = StepClamp(maxTurn, angle);
    const float slide = 0.0f > length ? 0.0f : MinSS(maxSlide, length);
    const float rotation = SignOf(Cross(orientation_, dockDirection).y) * turnStep;
    if (length != 0.0f) {
        NormalizeInPlace(delta);
        delta.x = slide * delta.x;
        delta.y = slide * delta.y;
        delta.z = slide * delta.z;
        position_.x = position_.x + delta.x;
        position_.y = position_.y + delta.y;
        position_.z = position_.z + delta.z;
    }
    const cS3DTransform yaw = YawTransform(rotation * kRadiansPerDegree);
    TransformDirectionInPlace(yaw, orientation_);
    const cS3DVector3 movedPosition = position_;
    const cS3DVector3 movedOrientation = orientation_;
    MoveTo(&movedPosition.x, &movedOrientation.x);   // vslot 0x40
    previousPosition_ = simulatedPosition_;
    simulatedPosition_ = position_;
    previousOrientation_ = simulatedOrientation_;
    simulatedOrientation_ = orientation_;
    return true;
}

// @ 0x1004f6d9c (i386 0x00389234). Towed: the boat (its own position on the sea level) heads for the tower's stern
// (GetBoatBackPosition: position - heading * radius, also lifted to the sea level) from its own bow (GetBoatFrontPosition:
// position + heading * radius). Unless both the angle to the stern (in the ground plane) and the bow-stern gap are under
// 1, the boat moves the gap minus (radius + 10) towards the stern and pivots by at most ms * +0x578 degrees, but only
// when that move is positive.
bool cSC4Watercraft::DoFollowingTick(float milliseconds) {
    cSC4Watercraft* tower = tower_.get();
    if (!tower) return false;
    position_.y = watercraftHost_ ? watercraftHost_->TerrainHeight(position_.x, position_.z) : position_.y;
    const float keepAway = GetRadius() + 10.0f;   // sfTowDistance
    const auto back = [](const cSC4Watercraft& boat) {
        const float radius = boat.GetRadius();
        return cS3DVector3{boat.simulatedPosition_.x - radius * boat.simulatedOrientation_.x,
                           boat.simulatedPosition_.y - radius * boat.simulatedOrientation_.y,
                           boat.simulatedPosition_.z - radius * boat.simulatedOrientation_.z};
    };
    cS3DVector3 stern = back(*tower);
    stern.y = watercraftHost_ ? watercraftHost_->TerrainHeight(stern.x, stern.z) : stern.y;
    const cS3DVector3 sternAgain = back(*tower);
    cS3DVector3 heading{sternAgain.x - position_.x, 0.0f, sternAgain.z - position_.z};
    NormalizeInPlace(heading);
    const float maxTurn = milliseconds * driveParameters_.dockSpeedScale;
    NormalizeInPlace(orientation_);
    NormalizeInPlace(heading);
    float angle = std::acos((orientation_.x * heading.x + orientation_.y * heading.y) + orientation_.z * heading.z) *
                  kDegreesPerRadian;
    if (std::isnan(angle)) angle = 0.0f;
    const float radius = GetRadius();
    const cS3DVector3 bow{radius * simulatedOrientation_.x + simulatedPosition_.x,
                          radius * simulatedOrientation_.y + simulatedPosition_.y,
                          radius * simulatedOrientation_.z + simulatedPosition_.z};
    cS3DVector3 gap{stern.x - bow.x, stern.y - bow.y, stern.z - bow.z};
    const float length = std::sqrt((gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z);
    if (angle < 1.0f && 1.0f > length) return true;
    const float move = length - keepAway;
    const float turnStep = StepClamp(maxTurn, angle);
    const float rotation = SignOf(Cross(orientation_, heading).y) * turnStep;
    if (!(move > 0.0f)) return true;
    NormalizeInPlace(gap);
    gap.x = move * gap.x;
    gap.y = move * gap.y;
    gap.z = move * gap.z;
    position_.x = position_.x + gap.x;
    position_.y = position_.y + gap.y;
    position_.z = position_.z + gap.z;
    const cS3DTransform yaw = YawTransform(rotation * kRadiansPerDegree);
    TransformDirectionInPlace(yaw, orientation_);
    const cS3DVector3 movedPosition = position_;
    const cS3DVector3 movedOrientation = orientation_;
    MoveTo(&movedPosition.x, &movedOrientation.x);   // vslot 0x40
    previousPosition_ = simulatedPosition_;
    simulatedPosition_ = position_;
    previousOrientation_ = simulatedOrientation_;
    simulatedOrientation_ = orientation_;
    return true;
}

// @ 0x1004f72aa (i386 0x00389602): back away from the neighbour occupant. The water test asks the surface water at the
// automaton's position (i386 +0x40) with the lot under the neighbour when a neighbour route is set (otherwise the original
// passes an uninitialised register; the port passes null). Without a neighbour the tick ends. The goal is the point twice
// the boat's radius from the neighbour (at sea level) along the horizontal line from it; the boat stays only while it is
// nearer than that (3D distance, the neighbour's height taken as sea level), steps toward the goal by at most
// ms * dock turn scale (a horizontal gap under 1 ends the tick) and lands at sea level. Then the simulated position and
// orientation become the previous ones and MoveTo(position, orientation) (vslot 0x40) places the boat.
bool cSC4Watercraft::DoUndockingTick(float milliseconds) {
    if (!Engine_MovementPossible()) return false;
    if (!watercraftHost_) return false;
    cSC4Lot* lot = nullptr;
    if (neighbourRouteSet_ && neighbour_) {
        float neighbourPosition[3] = {0.0f, 0.0f, 0.0f};
        neighbour_->GetPosition(neighbourPosition);
        lot = watercraftHost_->LotAtPosition(neighbourPosition);
    }
    if (!watercraftHost_->IsWaterAtPosition(position_.x, position_.z, 2, lot)) return false;
    if (!neighbour_) return false;
    float neighbourPosition[3] = {0.0f, 0.0f, 0.0f};
    neighbour_->GetPosition(neighbourPosition);
    const float seaLevel = watercraftHost_->TerrainHeight(position_.x, position_.z);   // i386 0x74 GetSeaLevel
    const cS3DVector3 target{neighbourPosition[0], seaLevel, neighbourPosition[2]};
    cS3DVector3 away{position_.x - target.x, 0.0f, position_.z - target.z};
    NormalizeInPlace(away);
    const float dx = position_.x - target.x, dy = position_.y - target.y, dz = position_.z - target.z;
    const float distance = std::sqrt((dx * dx + dy * dy) + dz * dz);
    const float reach = GetRadius() * 2.0f;
    const cS3DVector3 goal{reach * away.x + target.x, seaLevel, reach * away.z + target.z};
    if (OnLand()) SetStateInternal(kChangeIdle);
    if (!(reach > distance)) return false;
    const float step = milliseconds * driveParameters_.dockTurnScale;
    cS3DVector3 move{goal.x - position_.x, 0.0f, goal.z - position_.z};
    const float gap = std::sqrt((move.x * move.x + 0.0f) + move.z * move.z);
    if (gap < 1.0f) return false;   // a NaN gap goes on
    const float travel = 0.0f > gap ? 0.0f : (step < gap ? step : gap);   // minss(step, gap)
    if (gap != 0.0f) {
        NormalizeInPlace(move);
        move.x = travel * move.x;
        move.y = travel * move.y;
        move.z = travel * move.z;
        position_.x = position_.x + move.x;
        position_.y = position_.y + move.y;
        position_.z = position_.z + move.z;
        position_.y = watercraftHost_->TerrainHeight(position_.x, position_.z);
    }
    previousPosition_ = simulatedPosition_;
    previousOrientation_ = simulatedOrientation_;
    MoveTo(&position_.x, &orientation_.x);   // vslot 0x40
    return true;
}

// ---- player drive ----------------------------------------------------------------------------------------------------
// @ 0x1004fb362 (i386 0x00382fb4). The triggers pick the mode and the throttle (forward = history 0 from +0x564,
// reverse = -history 1 from +0x560), whose AccelerationFunction (clamped to the speed range) is the target speed:
//   * against the current direction the speed brakes by ms * +0x508 * +0x4e0 (forward, the reverse trigger rearmed)
//     or, reversing, climbs by it unless that already covers |target| + |speed| (the forward trigger rearmed);
//   * along the throttle's direction it accelerates by ms * +0x508 towards a larger target, or, when it is already
//     faster, the held trigger time is set back to the speed's inverse; across zero it steps by ms * +0x508 forward,
//     ms * +0x508 * +0x4e0 in reverse.
// The fire command (7) starts the "whalefire" effects while ready; the waterski wake (animation 5) toggles on its tap
// and follows the boat while it moves; the rudder (state +0x5c) follows history 2 / 3 at +0x4e4 per held second with the
// release rate ms / 1000 * +0x4e8 (times +0x4f4 when the other side was held), and the tow rope of a towable boat
// (group 0x4410) is thrown on command 9 at a standstill. Then the dials and the speed tween.
bool cSC4Watercraft::TranslatePlayerDriveCommands(tAutomataStatePlayerDrive* state, float milliseconds) {
    if (!state) return false;
    const float seconds = milliseconds * (1.0f / 1000.0f);
    IAutomatonGroupTemplate* group = GetAutomataGroup();
    if (!group) return false;
    float playerDriveSpeed = 0.0f;   // group +0x74, else cSC4OccupantGroupTemplate::GetPlayerDriveParams of +0xc
    if (!group->PlayerDriveSpeed(playerDriveSpeed)) return false;
    const WatercraftDriveParameters& p = driveParameters_;
    if (!(state->history[0] < p.rightTriggerThreshold) && !std::isnan(state->history[0])) {
        driveMode_ = 2;
        state->value38 = state->history[0];
    } else if (!(state->history[1] < p.leftTriggerThreshold) && !std::isnan(state->history[1])) {
        driveMode_ = 1;
        state->value38 = -state->history[1];
    } else {
        driveMode_ = 0;
        state->value38 = 0.0f;
    }
    const float ramp = milliseconds * p.timeScale;
    const float brake = ramp * p.reverseAcceleration;
    if (state->value38 != 0.0f) {
        float target = AccelerationFunction(state->value38);
        target = p.minSpeed > target ? p.minSpeed : MinSS(p.maxSpeed, target);
        const float speed = speed_;
        const float throttle = state->value38;
        if (speed != 0.0f && SignOf(target) != SignOf(speed)) {
            if (speed > 0.0f) {
                speed_ = brake > std::fabs(target - speed) ? target : speed - brake;
                state->history[1] = p.leftTriggerThreshold;
            } else {
                const double both = static_cast<double>(std::fabs(target)) + static_cast<double>(std::fabs(speed));
                speed_ = static_cast<double>(brake) > both ? target : brake + speed;
                state->history[0] = p.rightTriggerThreshold;
            }
        } else if (SignOf(throttle) == SignOf(speed)) {
            if (std::fabs(target) > std::fabs(speed)) {
                speed_ = ramp > std::fabs(target - speed) ? target : SignOf(throttle) * ramp + speed;
            } else if (throttle != 0.0f) {
                if (speed > 0.0f) state->history[0] = AccelerationFunctionInverse(speed_);
                else state->history[1] = AccelerationFunctionInverse(speed_);
            }
        } else {
            const float step = !(throttle < 0.0f) ? ramp : brake;   // CMPNLTSS
            speed_ = step > std::fabs(target - speed) ? target : step * SignOf(throttle) + speed;
        }
    }

    // The fire command: the registered "whalefire" effects (cSC4ModelRegEffects at +0x190).
    constexpr int fire = tAutomataStatePlayerDrive::kFireCommand;
    if (state->history[fire] >= 0.0f) {
        if (IAutomatonEffects* effects = Effects()) {
            effects->UpdatePlacement();
            if (state->ready[fire] && effects->StartNamedEffects(cRZString("whalefire"), 0, false)) {
                state->timer[fire] = 0.0f;
                state->ready[fire] = 0;
                ++state->used[fire];
            }
        }
    }

    // The waterski wake (animation 5, "waterski") of a player-drive boat (group 0x4409).
    IWatercraftAnimation* wake = animations_[5].get();
    if (IsOccupantGroup(kWatercraftGroupPlayerDrive) && wake) {
        if (state->tapped[fire]) {
            if (wake->IsPlaying()) {
                wake->SetPaused(true);
            } else if (speed_ > 0.0f) {
                cS3DTransform transform;
                GetTransform(transform);
                wake->SetTransform(transform);
                wake->Play(false);
            }
        }
        if (!(0.0f < speed_) && !std::isnan(speed_) && wake->IsPlaying()) {
            wake->SetPaused(true);
        } else if (speed_ > 0.0f && wake->IsPlaying()) {
            cS3DTransform transform;
            GetTransform(transform);
            wake->SetTransform(transform);
        }
    }

    // The rudder: history 3 steers one way, history 2 the other; a released side returns at the release rate.
    float& rudder = state->steering6c;
    float right = state->history[2];
    const float left = state->history[3];
    bool skipRelease = false;
    if (left >= 0.0f && !(0.0f < rudder) && !std::isnan(rudder)) {
        float held = left;
        if (-held * p.acceleration > rudder) {
            held = -rudder / p.acceleration - milliseconds;
            state->history[3] = held;
        }
        rudder = -held * p.acceleration;
        skipRelease = true;
    }
    if (!skipRelease && 0.0f > rudder) {
        float rate = seconds * p.reverseRate;
        float boosted = rate;
        if (right > 0.0f) {
            boosted = rate * p.reverseBoost;
            state->history[2] = 0.0f;
            rate = seconds * p.reverseRate;
            right = 0.0f;
        }
        rudder = MinSS(0.0f, MaxSS(rate, boosted) + rudder);
    }
    if (right >= 0.0f) {
        if (rudder >= 0.0f) {
            float held = right;
            if (rudder > held * p.acceleration) {
                held = rudder / p.acceleration + milliseconds;
                state->history[2] = held;
            }
            rudder = held * p.acceleration;
        }
    } else if (rudder > 0.0f) {
        float rate = seconds * p.reverseRate;
        float boosted = rate;
        if (state->history[3] > 0.0f) {
            boosted = rate * p.reverseBoost;
            state->history[3] = 0.0f;
            rate = seconds * p.reverseRate;
        }
        rudder = MaxSS(0.0f, rudder - MaxSS(rate, boosted));
    }

    // The tow rope (animation 3) of a towable boat at a standstill, on command 9.
    cS3DTransform transform;
    GetTransform(transform);
    IWatercraftAnimation* rope = animations_[3].get();
    if (group->GroupId() == kWatercraftGroupTowable && speed_ == 0.0f && state->tapped[9]) {
        if (!towTarget_) {
            towSearchActive_ = true;
            if (rope && !rope->IsPlaying()) {
                rope->SetTransform(transform);
                rope->Play(false);
            }
        } else {
            EndTowing();
        }
    }
    if (rope && rope->IsPlaying()) rope->SetTransform(transform);

    // The rudder range, the turn, and the dials (i386 0x0038374f..0x003838e6).
    rudder = rudder < p.minTurn ? p.minTurn : MinSS(p.maxTurn, rudder);
    turn_ = rudder;
    state->pitchGauge = -0.125f * rudder;
    state->compassMin = 0.0f;
    state->compassMax = kTwoPi;
    {
        // cross((0, 0, -1), heading).y = -heading.x; when that is not above 0 the angle is 2 pi (the float's double)
        // minus the double acos, else acosf. The compass value is 2 pi minus it. No clamp of the dot.
        const cS3DVector3 north{0.0f, 0.0f, -1.0f};
        const float dot = (orientation_.x * north.x + orientation_.y * north.y) + orientation_.z * north.z;
        float angle;
        if (Cross(north, orientation_).y > 0.0f) {
            angle = std::acos(dot);
        } else {
            angle = static_cast<float>(static_cast<double>(kTwoPi) - std::acos(static_cast<double>(dot)));
        }
        state->compassValue = kTwoPi - angle;
    }
    SpeedTween().SetDesired(std::fabs(speed_), 0.0f);
    return cSC4Automaton::TranslatePlayerDriveCommands(state, milliseconds);
}

// ---- debug text ------------------------------------------------------------------------------------------------------
// @ 0x1004fcd1e. The original returns its static cRZString; the port returns its characters (base signature).
const char* cSC4Watercraft::GetDebugExtraText() const {
    static cRZString result;
    std::int32_t docks = 0, queues = 0;
    if (watercraftHost_) watercraftHost_->FleetCounts(docks, queues);
    int cellX = 0, cellZ = 0;
    if (watercraftHost_) watercraftHost_->WorldToCell(simulatedPosition_.x, simulatedPosition_.z, cellX, cellZ);
    result.Sprintf(
        "Tow: %d, (FT,MT): (%d,%d), (Q,D): (%d,%d), Turn: %3.2f, Speed: %3.2f, Cell(%3d,%3d), "
        "Pos(%3.2f,%3.2f,%3.2f), Ornt<%3.2f,%3.2f,%3.2f>",
        towTarget_ ? 1 : 0, static_cast<int>(docks), static_cast<int>(queues), queueingFlag_ ? 1 : 0,
        dockingFlag_ ? 1 : 0, static_cast<double>(turn_), static_cast<double>(speed_), cellX, cellZ,
        static_cast<double>(simulatedPosition_.x), static_cast<double>(simulatedPosition_.y),
        static_cast<double>(simulatedPosition_.z), static_cast<double>(simulatedOrientation_.x),
        static_cast<double>(simulatedOrientation_.y), static_cast<double>(simulatedOrientation_.z));
    return result.ToChar();
}

}  // namespace sc4
