// cSC4Tank (Mac i386 0x004b1898..0x004b3640). See Tank.h.
#include "sc4/Tank.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "s3d/S3DMath.h"

namespace sc4 {

namespace {
ITankHost* g_tankHost = nullptr;

constexpr float kTwoPi = 6.2831855f;    // 0x40c90fdb (0x00a707e4)
constexpr float kPi = 3.1415927f;       // cGZWinPieMenu::pi 0x00a7088c
constexpr float kDriveCommandInactive = -1.0f;

// TranslatePlayerDriveCommands' function statics (shared by every tank).
float sfTimeSinceLastTurretSoundEvent = 0.0f;   // 0x00c19604
float sfTimeSinceLastBarrelSoundEvent = 0.0f;   // 0x00c19600

// The original's clamp idiom: below the minimum (or NaN) gives the minimum, above the maximum the maximum.
float ClampTo(float value, float lo, float hi) {
    float result = lo;
    if (lo <= value) {
        result = hi;
        if (value <= hi) result = value;
    }
    return result;
}

// cross_y (i386 0x0062d010): v x (0, 1, 0).
cS3DVector3 CrossY(const cS3DVector3& v) { return cS3DVector3{-v.z, 0.0f, v.x}; }

// cS3DTransform::MakeIdentity + Rotate(up, turn) + Rotate(side, pitch), then TransformVector on `v`.
cS3DVector3 AimVector(const cS3DVector3& v, const cS3DVector3& up, float turn, const cS3DVector3& side, float pitch) {
    cS3DTransform transform;
    nS3D::Rotate(transform, up, turn);
    nS3D::Rotate(transform, side, pitch);
    cS3DVector3 out = v;
    nS3D::ModelVectorToWorldVector(transform, out);
    out.x *= transform.scale;
    out.y *= transform.scale;
    out.z *= transform.scale;
    return out;
}

// SC4_TANKDEBUG=1: the tank's record, Init and Shutdown on stderr.
bool Trace() {
    static const bool on = std::getenv("SC4_TANKDEBUG") != nullptr;
    return on;
}

void Aems(std::uint32_t event, bool start) {
    if (g_tankHost) g_tankHost->AemsEvent(event, start);
}
}  // namespace

ITankHost* TankHost() { return g_tankHost; }
void SetTankHost(ITankHost* host) { g_tankHost = host; }

// @ 0x004b3640: a vehicle with a zero model key; the saved part indices start at -1 (0xff).
cSC4Tank::cSC4Tank(ITrafficAutomatonHost* host, IAutomatonHost* automatonHost, IVehicleHost* vehicleHost)
    : cSC4Vehicle(host, automatonHost, vehicleHost, cGZPersistResourceKey{}) {}

// @ 0x0080156c: the shot effect, the barrel, the turret and both ghosts are released.
cSC4Tank::~cSC4Tank() {
    if (shot_) {
        shot_->Release();
        shot_ = nullptr;
    }
    ReleaseModel(barrel_);
    ReleaseModel(turret_);
    ReleaseModel(barrelGhost_);
    ReleaseModel(turretGhost_);
}

void cSC4Tank::ReleaseModel(IAutomatonModel*& model) {
    if (!model) return;
    IAutomatonModel* old = model;
    model = nullptr;
    old->Release();
}

// @ 0x004b20f0: once. After the vehicle's Init the turret and the barrel are the auxiliary models 1 and 2 (the exemplar's
// 0x09c80417 / 0xc9e69af6 keys) for a new tank or one saved without indices; a loaded tank takes its saved instances when
// both indices are distinct, positive and inside the model list. The barrel starts at half pitch and half velocity, the
// turret forward; the barrel carries the "tankshot" effect at its "fx_00_tankshot" point.
bool cSC4Tank::Init() {
    if (IsInitialized()) return true;
    cSC4Vehicle::Init();
    const std::int8_t turretIndex = savedTurretIndex_, barrelIndex = savedBarrelIndex_;
    if (!IsSavedFlagSet() || turretIndex == -1 || barrelIndex == -1) {
        ReleaseModel(turret_);
        LoadAuxiliaryModel(1, &turret_);
        ReleaseModel(barrel_);
        LoadAuxiliaryModel(2, &barrel_);
    } else if (turretIndex != barrelIndex && turretIndex > 0 && barrelIndex > 0) {
        if (static_cast<std::size_t>(turretIndex) < models_.size() && static_cast<std::size_t>(barrelIndex) < models_.size()) {
            IAutomatonModel* turret = models_[static_cast<std::size_t>(turretIndex)];
            if (turret) turret->AddRef();
            ReleaseModel(turret_);
            turret_ = turret;
            IAutomatonModel* barrel = models_[static_cast<std::size_t>(barrelIndex)];
            if (barrel) barrel->AddRef();
            ReleaseModel(barrel_);
            barrel_ = barrel;
        }
    }
    barrelPitch_ = (kTankBarrelMaxUpwardPitch - kTankBarrelMinUpwardPitch) * 0.5f;
    turretAngle_ = 0.0f;
    barrelVelocity_ = kTankBarrelMinVelocity + (kTankBarrelMaxVelocity - kTankBarrelMinVelocity) * 0.5f;
    driven_ = false;
    shotEffects_.SetModel(barrel_);
    IRegEffect* shot = shotEffects_.AddRegEffect(std::string("fx_00_tankshot"), std::string("tankshot"));
    if (shot) shot->AddRef();
    if (shot_) shot_->Release();
    shot_ = shot;
    shotEffects_.UpdatePlacement();
    InitTurretGhostModel();
    InitBarrelGhostModel();
    if (Trace())
        std::fprintf(stderr, "tank %p: init (saved %d, indices %d,%d): models %zu, turret %p, barrel %p, shot %p\n", static_cast<void*>(this),
                     IsSavedFlagSet() ? 1 : 0, turretIndex, barrelIndex, models_.size(), static_cast<void*>(turret_), static_cast<void*>(barrel_),
                     static_cast<void*>(shot_));
    return true;
}

// @ 0x004b1ad6: an initialized tank lets go of its turret, its barrel and its shot (stopped with transition 1), then the
// vehicle shuts down.
bool cSC4Tank::Shutdown() {
    if (Trace()) std::fprintf(stderr, "tank %p: shutdown (initialized %d)\n", static_cast<void*>(this), IsInitialized() ? 1 : 0);
    if (IsInitialized()) {
        ReleaseModel(turret_);
        ReleaseModel(barrel_);
        if (shot_) {
            shot_->Stop(1);
            shot_->Release();
            shot_ = nullptr;
        }
    }
    return cSC4Vehicle::Shutdown();
}

// @ 0x004b1fbc: version 2, the vehicle's record, then the turret's and the barrel's index in the model list (-1 when absent).
bool cSC4Tank::Write(cIGZOStream& stream) const {
    stream.SetUint16(2);
    const bool ok = cSC4Vehicle::Write(stream);
    if (ok) {
        std::uint32_t turretIndex = 0xffffffffu;
        std::uint8_t barrelIndex = 0xff;
        for (std::uint32_t i = 0; i < models_.size(); ++i) {
            if (turret_ == models_[i]) turretIndex = i;
            if (models_[i] == barrel_) barrelIndex = static_cast<std::uint8_t>(i);
        }
        stream.SetSint8(static_cast<std::int8_t>(turretIndex));
        stream.SetSint8(static_cast<std::int8_t>(barrelIndex));
        if (Trace()) std::fprintf(stderr, "tank %p: written (indices %d,%d)\n", static_cast<const void*>(this), static_cast<int>(static_cast<std::int8_t>(turretIndex)), static_cast<int>(static_cast<std::int8_t>(barrelIndex)));
    }
    return ok;
}

// @ 0x004b2076: versions 0..2; the indices are read from version 2 on. The answer is the stream's error state, even when the
// vehicle's record failed.
bool cSC4Tank::Read(cIGZIStream& stream) {
    std::uint16_t version = 0;
    stream.GetUint16(version);
    if (version >= 3) return false;
    if (cSC4Vehicle::Read(stream) && version > 1) {
        stream.GetSint8(savedTurretIndex_);
        stream.GetSint8(savedBarrelIndex_);
    }
    if (Trace()) std::fprintf(stderr, "tank %p: read version %u (indices %d,%d, error %d)\n", static_cast<void*>(this), version, savedTurretIndex_, savedBarrelIndex_, stream.GetError() ? 1 : 0);
    return !stream.GetError();
}

// @ 0x004b18e2: entering the player-drive state fills the dashboard's barrel dials (pitch, turret, velocity: min, max, value),
// twelve shells with the aircraft's 2 s reload, and the tank's drive cursor.
bool cSC4Tank::HandleEnterState(tAutomataState* state) {
    const bool result = cSC4Vehicle::HandleEnterState(state);
    if (state && state->stateType == kStatePlayerDrive) {
        if (auto* drive = dynamic_cast<tAutomataStatePlayerDrive*>(GetState())) {
            drive->barrelPitch[0] = kTankBarrelMinUpwardPitch;
            drive->barrelPitch[1] = kTankBarrelMaxUpwardPitch;
            drive->barrelPitch[2] = barrelPitch_;
            drive->barrelTurn[0] = 0.0f;
            drive->barrelTurn[1] = kTwoPi;
            drive->barrelTurn[2] = kTwoPi - turretAngle_;
            drive->barrelVelocity[0] = kTankBarrelMinVelocity;
            drive->barrelVelocity[1] = kTankBarrelMaxVelocity;
            drive->barrelVelocity[2] = barrelVelocity_;
            drive->limit[tAutomataStatePlayerDrive::kFireCommand] = kTankShells;
            drive->used[tAutomataStatePlayerDrive::kFireCommand] = 0;
            drive->cursor = kTankDriveCursor;
            drive->reload[tAutomataStatePlayerDrive::kFireCommand] = kTankFiringMillisecondDelay;
        }
    }
    return result;
}

// @ 0x004b2372: the tank's own commands, then the vehicle's.
bool cSC4Tank::TranslatePlayerDriveCommands(tAutomataStatePlayerDrive* state, float milliseconds) {
    driven_ = true;
    const std::int32_t mouseX = state->mouseX214, mouseY = state->mouseY218;
    if (!GetDisabled()) {
        float turret = turretAngle_;   // the turret angle brought into [0, 2pi]; also the "before" of the turret sound test
        while (kTwoPi < turret) turret -= kTwoPi;
        while (turret < 0.0f) turret += kTwoPi;
        turretAngle_ = turret;
        const float pitchBefore = barrelPitch_;
        // command 9 held 250 ms: the velocity steps by 5, back to the minimum past the maximum
        if (kTankVelocityStepHold <= state->history[9]) {
            state->history[9] = 0.0f;
            const float stepped = kTankVelocityStep + barrelVelocity_;
            barrelVelocity_ = stepped;
            if (kTankBarrelMaxVelocity < stepped) barrelVelocity_ = kTankBarrelMinVelocity;
            barrelVelocity_ = ClampTo(barrelVelocity_, kTankBarrelMinVelocity, kTankBarrelMaxVelocity);
        }
        // command 8: the turret turns toward the ground under the mouse, at most 0.0021 rad per millisecond, the short way
        if (0.0f <= state->history[8]) {
            cS3DVector3 hit;
            if (g_tankHost && g_tankHost->PickTerrain(static_cast<int>(static_cast<float>(mouseX)), static_cast<int>(static_cast<float>(mouseY)), hit)) {
                cS3DVector3 toHit{hit.x - position_.x, 0.0f, hit.z - position_.z};
                nS3D::Normalize(toHit);
                cS3DVector3 heading{orientation_.x, 0.0f, orientation_.z};
                nS3D::Normalize(heading);
                float target = std::acos(heading.x * toHit.x + heading.y * toHit.y + heading.z * toHit.z);
                const cS3DVector3 side = cross(toHit, heading);
                if (0.0f < side.y) target = kTwoPi - target;
                const float current = turretAngle_;
                float difference = target - current;
                float step = -kTankMaxTurretRotationPerMs * milliseconds;
                if (step <= difference) {
                    step = milliseconds * kTankMaxTurretRotationPerMs;
                    if (difference <= step) step = difference;
                }
                if (step <= 0.0f) difference = current - target;
                turretAngle_ = difference <= kPi ? current + step : current - step;
            }
        }
        // command 7 with the barrel loaded: a shell leaves the barrel's point with the tank's speed and the barrel's power
        if (0.0f <= state->history[tAutomataStatePlayerDrive::kFireCommand] && barrel_ &&
            state->ready[tAutomataStatePlayerDrive::kFireCommand] != 0) {
            state->timer[tAutomataStatePlayerDrive::kFireCommand] = 0.0f;
            state->ready[tAutomataStatePlayerDrive::kFireCommand] = 0;
            ++state->used[tAutomataStatePlayerDrive::kFireCommand];
            const float power = barrelVelocity_ * kTankBarrelVelocityScaling;
            cS3DTransform transform;
            barrel_->GetTransform(transform);
            const cS3DVector3 muzzle{transform.translation[0], transform.translation[1], transform.translation[2]};
            shotEffects_.Update(muzzle, orientation_, actualSpeed_);
            const float speed = GetCurrentSpeed();
            const cS3DVector3 velocity{speed * orientation_.x, speed * orientation_.y, speed * orientation_.z};
            if (shot_) {
                shot_->SetVectorParams(kEffectParamVelocity, &velocity, 1);
                shot_->SetFloatParams(0, &power, 1);
                shot_->Start(0);
            }
        }
        // commands 5 / 6: the barrel climbs / dives by half the held time's growth times the dive factor
        if (0.0f <= state->history[5]) {
            const float grown = state->history[5] - state->previous[5];
            if (0.0f < grown) barrelPitch_ = ClampTo(grown * kTankClimbDiveSpeedFactor * 0.5f + barrelPitch_, kTankBarrelMinUpwardPitch, kTankBarrelMaxUpwardPitch);
        }
        if (0.0f <= state->history[6]) {
            const float grown = state->history[6] - state->previous[6];
            if (0.0f < grown) barrelPitch_ = ClampTo(grown * kTankClimbDiveSpeedFactor * -0.5f + barrelPitch_, kTankBarrelMinUpwardPitch, kTankBarrelMaxUpwardPitch);
        }
        // commands 11 / 12: the power goes up / down
        if (0.0f <= state->history[11]) {
            const float grown = state->history[11] - state->previous[11];
            if (0.0f < grown) barrelVelocity_ = ClampTo(grown * kTankPowerSpeedFactor + barrelVelocity_, kTankBarrelMinVelocity, kTankBarrelMaxVelocity);
        }
        if (0.0f <= state->history[12]) {
            const float grown = state->history[12] - state->previous[12];
            if (0.0f < grown) barrelVelocity_ = ClampTo(barrelVelocity_ - grown * kTankPowerSpeedFactor, kTankBarrelMinVelocity, kTankBarrelMaxVelocity);
        }
        // the turret and barrel loops sound while they move (asked every 50 ms)
        if (sfTimeSinceLastTurretSoundEvent <= kTankTimeBetweenAEMSEvents) {
            sfTimeSinceLastTurretSoundEvent += milliseconds;
        } else {
            sfTimeSinceLastTurretSoundEvent = 0.0f;
            Aems(kTankAemsTurret, !(std::fabs(turretAngle_ - turret) <= kTankTurretSoundThreshold));
        }
        if (sfTimeSinceLastBarrelSoundEvent <= kTankTimeBetweenAEMSEvents) {
            sfTimeSinceLastBarrelSoundEvent += milliseconds;
        } else {
            sfTimeSinceLastBarrelSoundEvent = 0.0f;
            const float threshold = (kTankBarrelMaxUpwardPitch - kTankBarrelMinUpwardPitch) / kTankBarrelMaxVelocity;
            Aems(kTankAemsBarrel, !(std::fabs(barrelPitch_ - pitchBefore) <= threshold));
        }
        mouseX_ = static_cast<float>(state->mouseX214);
        mouseY_ = static_cast<float>(state->mouseY218);
        state->barrelPitch[2] = barrelPitch_;
        state->barrelTurn[2] = kTwoPi - turretAngle_;
        state->barrelVelocity[2] = barrelVelocity_;
    }
    return cSC4Vehicle::TranslatePlayerDriveCommands(state, milliseconds);
}

// @ 0x004b2f5c: after the vehicle's tick, a tank with neither forward nor reverse held (and off the network, or reported off
// the road) turns in place by the held turn time times the group's TankTurnInPlace rate; the drive record and the path
// position follow the new heading. Any other case ends the turn-in-place sound.
bool cSC4Tank::DoPlayerDriveTick(float milliseconds) {
    const bool result = cSC4Vehicle::DoPlayerDriveTick(milliseconds);
    auto* state = static_cast<tAutomataStatePlayerDrive*>(GetState());
    if (!state) return result;
    if (state->history[0] != kDriveCommandInactive || state->history[1] != kDriveCommandInactive) {
        Aems(kTankAemsTurnInPlace, false);
        return result;
    }
    if (GetNetworkOccupant() && state->onRoad254 == 0) return result;
    const tAutomataPlayerDriveParams* params = nullptr;
    if (!vehicleHost_ || !vehicleHost_->FindPlayerDriveParams(this, &params) || !params) return false;
    const float rate = params->F(0x58);   // TankTurnInPlace
    const cS3DVector3 side = CrossY(orientation_);
    const cS3DVector3 up = cross(side, orientation_);
    float turn = state->history[2];
    if (turn == kDriveCommandInactive) {
        if (state->history[3] == kDriveCommandInactive) {
            Aems(kTankAemsTurnInPlace, false);
            return result;
        }
        turn = -state->history[3];
        state->history[3] = 0.0f;
    } else {
        state->history[2] = 0.0f;
    }
    turn *= rate;
    Aems(kTankAemsTurnInPlace, true);
    cS3DTransform transform;
    nS3D::Rotate(transform, up, turn);
    nS3D::ModelVectorToWorldVector(transform, orientation_);   // cS3DTransform::TransformDirection
    const float radius = GetRadius();
    const cS3DVector3 half{radius * orientation_.x / 2.0f, radius * orientation_.y / 2.0f, radius * orientation_.z / 2.0f};
    pathPos_ = cS3DVector3{position_.x + half.x, position_.y + half.y, position_.z + half.z};
    const float radius2 = GetRadius();
    const cS3DVector3 back{radius2 * orientation_.x / 2.0f, radius2 * orientation_.y / 2.0f, radius2 * orientation_.z / 2.0f};
    state->drivePos54 = cS3DVector3{position_.x - back.x, position_.y - back.y, position_.z - back.z};
    state->steer48 = orientation_;
    state->driveDir60 = orientation_;
    const cS3DVector3 position = position_, heading = orientation_;
    MoveTo(&position.x, &heading.x);
    FinishMove(false, true);
    return result;
}

// @ 0x004b2d8a: after the vehicle's tick a driven tank aims its turret (turned by the turret angle, pitched by half the
// barrel's pitch) and its barrel (the full pitch) from the hull's heading; the shot effect and the two ghosts follow.
bool cSC4Tank::DoAnimationTick(std::uint32_t unknown, float milliseconds) {
    cSC4Vehicle::DoAnimationTick(unknown, milliseconds);
    if (driven_ && turret_ && barrel_) {
        const cS3DVector3 side = CrossY(orientation_);
        const cS3DVector3 up = cross(side, orientation_);
        turret_->SetOrientation(AimVector(orientation_, up, turretAngle_, side, 0.5f * barrelPitch_), up);
        barrel_->SetOrientation(AimVector(orientation_, up, turretAngle_, side, barrelPitch_), up);
    }
    shotEffects_.UpdatePlacement();
    UpdateTurretGhostModel();
    UpdateBarrelGhostModel();
    return true;
}

// @ 0x004b1b66 (a static cRZString in the original).
const char* cSC4Tank::GetDebugExtraText() const {
    static char buffer[256];
    std::snprintf(buffer, sizeof(buffer),
                  "Firing: %d, Mouse(%3.0f,%3.0f), Orientation<%3.2f,%3.2f,%3.2f>, TurretAngle %3.2f, BarrelAngle %3.2f, BarrelVelocity %3.2f",
                  shot_ && shot_->IsStarted() ? 1 : 0, static_cast<double>(mouseX_), static_cast<double>(mouseY_),
                  static_cast<double>(orientation_.x), static_cast<double>(orientation_.y), static_cast<double>(orientation_.z),
                  static_cast<double>(turretAngle_), static_cast<double>(barrelPitch_),
                  static_cast<double>(barrelVelocity_ * kTankBarrelVelocityScaling));
    return buffer;
}

// @ 0x004b18a8
bool cSC4Tank::ShutdownGhostModel() {
    cSC4Automaton::ShutdownGhostModel();
    ShutdownTurretGhostModel();
    ShutdownBarrelGhostModel();
    return true;
}

// @ 0x004b3480 / 0x004b32c0: unless the tank is in group 0x4001, a ghost copy of model key 1 (turret) / 2 (barrel), shaded
// like the automaton's ghost, at the part instance's transform, in the renderer, with its model processor.
void cSC4Tank::InitPartGhost(IAutomatonModel*& ghost, std::size_t keyIndex) {
    if (AsOccupant()->IsOccupantGroup(kTankNoGhostGroup)) return;
    if (modelKeys_.size() <= 1 || keyIndex >= modelKeys_.size() || !Host()) return;   // the original tests > 1 for both parts
    ReleaseModel(ghost);
    ghost = Host()->CreateAnimatedModel(modelKeys_[keyIndex]);
    if (!ghost) return;
    const float shade[4] = {0.6f, 1.0f, 0.6f, 0.5f};
    ghost->AddDrawFlagsAndShade(0x20, shade);
    if (keyIndex < models_.size() && models_[keyIndex]) {
        cS3DTransform transform;
        models_[keyIndex]->GetTransform(transform);
        ghost->SetTransform(transform);
    }
    Host()->AddModelToRenderer(ghost);
    ghost->InitModelProcessor();
}
void cSC4Tank::InitTurretGhostModel() { InitPartGhost(turretGhost_, 1); }
void cSC4Tank::InitBarrelGhostModel() { InitPartGhost(barrelGhost_, 2); }

// @ 0x004b19ce / 0x004b1a52: out of the renderer and released.
void cSC4Tank::ShutdownPartGhost(IAutomatonModel*& ghost) {
    if (!ghost) return;
    if (Host()) Host()->RemoveModelFromRenderer(ghost);
    ReleaseModel(ghost);
}
void cSC4Tank::ShutdownTurretGhostModel() { ShutdownPartGhost(turretGhost_); }
void cSC4Tank::ShutdownBarrelGhostModel() { ShutdownPartGhost(barrelGhost_); }

// @ 0x004b2aa4 / 0x004b1cd6: the automaton's ghost update for a part: made when the driven vehicle is in the tank's cell,
// then following instance 1 / 2 lifted toward the camera by 1.15 / 1.25 x its height; gone without ghost models or driving.
void cSC4Tank::UpdatePartGhost(IAutomatonModel*& ghost, std::size_t index, float lift, bool turret) {
    if (GetType() == 0x496e5783 && GetType() == 0x897f7ec2) return;   // as the original compares (never both)
    IAutomatonHost* host = Host();
    if (sGhostModelsEnabled && host && host->IsDrivingMode()) {
        if (!ghost && !models_.empty()) {
            std::int32_t driveX = 0, driveZ = 0, cellX = 0, cellZ = 0;
            if (host->PlayerDriveCell(driveX, driveZ)) {
                host->OccupantManagerCell(position_.x, position_.z, cellX, cellZ);
                if (driveX == cellX && driveZ == cellZ && !ghost) {
                    if (turret) InitTurretGhostModel();
                    else InitBarrelGhostModel();
                    return;
                }
            }
        }
        if (!ghost) return;
        if (models_.size() < 2 || index >= models_.size()) return;   // the original tests >= 2 for both parts
        cS3DTransform transform;
        models_[index]->GetTransform(transform);
        float minXyz[3] = {}, maxXyz[3] = {};
        models_[index]->GetBounds(minXyz, maxXyz);
        const float raise = (maxXyz[1] - minXyz[1]) * lift;
        cS3DVector3 view{0.0f, 0.0f, 0.0f};
        host->ViewDirection(view);
        transform.translation[2] -= raise * view.z;
        transform.translation[1] -= raise * view.y;
        transform.translation[0] -= raise * view.x;
        transform.flags |= 1;
        ++transform.changeCounter;
        ghost->SetTransform(transform);
        host->MoveModelInRenderer(ghost);
        ghost->LightModel();
        return;
    }
    if (sGhostModelsEnabled && !ghost) return;
    if (turret) ShutdownTurretGhostModel();
    else ShutdownBarrelGhostModel();
}
void cSC4Tank::UpdateTurretGhostModel() { UpdatePartGhost(turretGhost_, 1, kTankTurretGhostLift, true); }
void cSC4Tank::UpdateBarrelGhostModel() { UpdatePartGhost(barrelGhost_, 2, kTankBarrelGhostLift, false); }

}  // namespace sc4
