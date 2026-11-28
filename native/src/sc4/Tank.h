// cSC4Tank — the U-Drive-It army tank (Mac i386 0x004b1898..0x004b3640, class id 0xebe0dcad; the Army Base unlocks it). A
// cSC4Vehicle with a turret and a barrel model, aimed by the mouse and the barrel keys, that fires a shell effect.
//
// Its own vtable slots (i386, after cSC4Vehicle's 0x318):
//   0x31c InitTurretGhostModel  0x320 ShutdownTurretGhostModel  0x324 UpdateTurretGhostModel
//   0x328 InitBarrelGhostModel  0x32c ShutdownBarrelGhostModel  0x330 UpdateBarrelGhostModel
// Overridden: Init 0xc, Shutdown 0x10, Write 0x120, Read 0x124, GetGZCLSID 0x128, DoAnimationTick 0x13c,
//   GetDebugExtraText 0x190, HandleEnterState 0x1d4, DoPlayerDriveTick 0x1e8, TranslatePlayerDriveCommands 0x200,
//   InitGhostModel / ShutdownGhostModel / UpdateGhostModel 0x214..0x21c, ShowHeadlights 0x2dc (empty: no headlights).
//
// Original layout after cSC4Vehicle (i386):
//   +0x2c8 turret ghost model (counted)     +0x2cc its cS3DModelProcessor
//   +0x30c barrel ghost model (counted)     +0x310 its cS3DModelProcessor
//   +0x350 u8 driven (TranslatePlayerDriveCommands sets it; DoAnimationTick aims only then)
//   +0x354 / +0x358 the mouse position (float)   +0x35c turret angle   +0x360 barrel pitch   +0x364 barrel velocity
//   +0x368 / +0x369 s8 the turret's / the barrel's index in the model list (saved)
//   +0x36c turret model, +0x370 barrel model (counted)   +0x374 the shot effect (counted)
//   +0x378 cSC4ModelRegEffects of the barrel ("tankshot" effect at the barrel's "fx_00_tankshot" point)
//
// Player-drive commands (the drive state's history slots): 5 barrel up, 6 barrel down, 7 fire (12 shells, 2 s reload),
// 8 aim the turret at the ground under the mouse, 9 held 250 ms steps the velocity by 5 (wrapping to the minimum),
// 11 / 12 power up / down; turning (2 / 3) with neither forward nor reverse held turns the tank in place.
//
// Quirks kept: Init sets the barrel pitch to (max - min) * 0.5 (not min + ...); the turret is pitched by half the barrel's
// pitch; the ghost models are made from model KEYS 1 and 2 (the shipped tanks list one key, so they never appear); the
// turret / barrel indices are the only tank state saved (the angles start over on load). Port guards (the original reads
// past the end): the barrel ghost needs three model keys / instances, not two, and the debug text checks the shot effect.
#pragma once
#include <cstdint>

#include "sc4/ModelRegEffects.h"
#include "sc4/Vehicle.h"

namespace sc4 {

constexpr std::uint32_t kTankGZCLSID = 0xebe0dcad;

// The tank's constants (i386 data).
constexpr float kTankBarrelMinUpwardPitch = 0.0f;           // sfBarrelMinUpwardPitch 0x00a706c8
constexpr float kTankBarrelMaxUpwardPitch = 0.4f;           // sfBarrelMaxUpwardPitch 0x00a7087c
constexpr float kTankBarrelMinVelocity = 30.0f;             // sfBarrelMinVelocity 0x00a70894
constexpr float kTankBarrelMaxVelocity = 100.0f;            // sfBarrelMaxVelocity 0x00a70704
constexpr float kTankBarrelVelocityScaling = 0.01f;         // sfBarrelVelocityScalingFactor 0x00a706d0
constexpr float kTankClimbDiveSpeedFactor = 0.0005f;        // sfClimbSpeedFactor = sfDiveSpeedFactor 0x00a70ba8
constexpr float kTankPowerSpeedFactor = 0.02f;              // sfPwrUpSpeedFactor = sfPwrDownSpeedFactor 0x00a709dc
constexpr float kTankFiringMillisecondDelay = 2000.0f;      // sfFiringMillisecondDelay 0x00a70a40
constexpr float kTankVelocityStep = 5.0f;                   // cSTESurfaceWater::kDraftRequired 0x00a706f0 (shared constant)
constexpr float kTankVelocityStepHold = 250.0f;             // 0x00a70828
constexpr float kTankMaxTurretRotationPerMs = 0.002094395f; // TranslatePlayerDriveCommands::sfMaxTurretRotationPerMillisecond
constexpr float kTankTimeBetweenAEMSEvents = 50.0f;         // TranslatePlayerDriveCommands::sfTimeBetweenAEMSEvents 0x00abc2c0
constexpr float kTankTurretSoundThreshold = 0.001745329f;   // 0x00a70bbc (one degree)
constexpr std::int32_t kTankShells = 12;
constexpr std::uint32_t kTankDriveCursor = 0xac0ece77;
constexpr std::uint32_t kTankAemsTurret = 0x0c, kTankAemsBarrel = 0x0f, kTankAemsTurnInPlace = 0x13;
constexpr std::uint32_t kTankNoGhostGroup = 0x4001;         // an occupant of this group gets no turret / barrel ghost
constexpr float kTankTurretGhostLift = 1.15f;               // 0x00a70bec
constexpr float kTankBarrelGhostLift = 1.25f;               // 0x00a70be8

// What the tank reaches beyond the automaton / vehicle hosts.
class ITankHost {
public:
    virtual ~ITankHost() = default;
    // SL::spView3D vslot 0x90 PickTerrain(x, y, out, false): the ground under a view point
    virtual bool PickTerrain(int x, int y, cS3DVector3& out) = 0;
    // SL::AEMS() vslot 0x14 StartSound / 0x18 EndSound
    virtual void AemsEvent(std::uint32_t event, bool start) = 0;
};
ITankHost* TankHost();
void SetTankHost(ITankHost* host);

class cSC4Tank : public cSC4Vehicle {
public:
    explicit cSC4Tank(ITrafficAutomatonHost* host = nullptr, IAutomatonHost* automatonHost = nullptr,
                      IVehicleHost* vehicleHost = nullptr);   // @ 0x004b3640
    ~cSC4Tank() override;                                     // @ 0x0080156c

    bool Init() override;                                                    // @ 0x004b20f0
    bool Shutdown() override;                                                // @ 0x004b1ad6
    bool Write(cIGZOStream& stream) const override;                          // @ 0x004b1fbc
    bool Read(cIGZIStream& stream) override;                                 // @ 0x004b2076
    std::uint32_t GetGZCLSID() const override { return kTankGZCLSID; }       // @ 0x008014ec
    bool DoAnimationTick(std::uint32_t unknown, float milliseconds) override;   // @ 0x004b2d8a
    const char* GetDebugExtraText() const override;                          // @ 0x004b1b66
    bool HandleEnterState(tAutomataState* state) override;                   // @ 0x004b18e2
    bool DoPlayerDriveTick(float milliseconds) override;                     // @ 0x004b2f5c
    bool TranslatePlayerDriveCommands(tAutomataStatePlayerDrive* state, float milliseconds) override;   // @ 0x004b2372
    bool InitGhostModel() override { return cSC4Automaton::InitGhostModel(); }       // @ 0x004b189e
    bool ShutdownGhostModel() override;                                              // @ 0x004b18a8
    bool UpdateGhostModel() override { return cSC4Automaton::UpdateGhostModel(); }   // @ 0x004b18d8
    void ShowHeadlights(bool on, bool instant) override { (void)on; (void)instant; }   // @ 0x004b1898

    virtual void InitTurretGhostModel();       // 0x31c @ 0x004b3480
    virtual void ShutdownTurretGhostModel();   // 0x320 @ 0x004b19ce
    virtual void UpdateTurretGhostModel();     // 0x324 @ 0x004b2aa4
    virtual void InitBarrelGhostModel();       // 0x328 @ 0x004b32c0
    virtual void ShutdownBarrelGhostModel();   // 0x32c @ 0x004b1a52
    virtual void UpdateBarrelGhostModel();     // 0x330 @ 0x004b1cd6

    // ---- accessors for the tests and the kit
    float TurretAngle() const { return turretAngle_; }
    float BarrelPitch() const { return barrelPitch_; }
    float BarrelVelocity() const { return barrelVelocity_; }
    void SetTurretAngle(float a) { turretAngle_ = a; }
    void SetBarrelPitch(float p) { barrelPitch_ = p; }
    void SetBarrelVelocity(float v) { barrelVelocity_ = v; }
    bool Driven() const { return driven_; }
    IAutomatonModel* TurretModel() const { return turret_; }
    IAutomatonModel* BarrelModel() const { return barrel_; }
    IRegEffect* ShotEffect() const { return shot_; }
    std::int8_t SavedTurretIndex() const { return savedTurretIndex_; }
    std::int8_t SavedBarrelIndex() const { return savedBarrelIndex_; }

private:
    // One ghost of a part (the tank's +0x2c8 / +0x30c with their processors); `keyIndex` is the model key and instance it copies.
    void InitPartGhost(IAutomatonModel*& ghost, std::size_t keyIndex);
    void ShutdownPartGhost(IAutomatonModel*& ghost);
    void UpdatePartGhost(IAutomatonModel*& ghost, std::size_t index, float lift, bool turret);
    static void ReleaseModel(IAutomatonModel*& model);

    IAutomatonModel* turretGhost_ = nullptr;   // +0x2c8
    IAutomatonModel* barrelGhost_ = nullptr;   // +0x30c
    bool driven_ = false;                      // +0x350
    float mouseX_ = 0.0f, mouseY_ = 0.0f;      // +0x354 / +0x358
    float turretAngle_ = 0.0f;                 // +0x35c
    float barrelPitch_ = 0.0f;                 // +0x360
    float barrelVelocity_ = 0.0f;              // +0x364
    std::int8_t savedTurretIndex_ = -1;        // +0x368
    std::int8_t savedBarrelIndex_ = -1;        // +0x369
    IAutomatonModel* turret_ = nullptr;        // +0x36c
    IAutomatonModel* barrel_ = nullptr;        // +0x370
    IRegEffect* shot_ = nullptr;               // +0x374
    cSC4ModelRegEffects shotEffects_;          // +0x378
};

}  // namespace sc4
