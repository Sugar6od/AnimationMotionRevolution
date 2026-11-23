#pragma once
#include "AnimationMotionRevolution.h"
#include <xbyak/xbyak.h>

namespace Hooks {
    class Hook_bhkCharacterStateOnGround {
    public:
        static inline void Install() {
            _SimulateStatePhysics = REL::Relocation{RE::VTABLE_bhkCharacterStateOnGround[0]}.write_vfunc(0x08, SimulateStatePhysics);
        }
    private:
        static void SimulateStatePhysics(RE::bhkCharacterStateOnGround* a_this, RE::bhkCharacterController* a_characterController);
        static inline REL::Relocation<decltype(SimulateStatePhysics)> _SimulateStatePhysics;
        static inline REL::Relocation<void(const AnimationMotionRevolution::hkpMovementUtilInput&, RE::hkVector4&)> _CalculateMovement{REL::ID(81002)};
        static inline REL::Relocation<void(RE::bhkCharacterController*)> _SetWantedState{REL::ID(78280)};
        static inline REL::Relocation<void(RE::bhkCharacterController*)> _ApplyPushVelocity{REL::ID(78283)};
    };

    class Hook_bhkCharacterStateInAir {
    public:
        static inline void Install() {
            _SimulateStatePhysics = REL::Relocation{RE::VTABLE_bhkCharacterStateInAir[0]}.write_vfunc(0x08, SimulateStatePhysics);
        }
    private:
        static void SimulateStatePhysics(RE::bhkCharacterStateInAir* a_this, RE::bhkCharacterController* a_characterController);
        static inline REL::Relocation<decltype(SimulateStatePhysics)> _SimulateStatePhysics;
        static inline REL::Relocation<void(const AnimationMotionRevolution::hkpMovementUtilInput&, RE::hkVector4&)> _CalculateMovement{REL::ID(81002)};
        static inline REL::Relocation<void(RE::bhkCharacterController*)> _SetWantedState{REL::ID(78280)};
    };

    struct ExitUpdateStateAndMovement : Xbyak::CodeGenerator {
        ExitUpdateStateAndMovement(uintptr_t a_clearAddress, uintptr_t a_returnAddress) {
            Xbyak::Label clearLabel;
            Xbyak::Label returnLabel;

            sub(rsp, 0x20);
            mov(rcx, r13);  // r13 = &this->context (rsi + 0x1E0)
            call(ptr[rip + clearLabel]);
            add(rsp, 0x20);

            // Restores the 9 overwritten bytes at 78275 + 0x3E5..0x3EE
            mov(rax, ptr[rbp - 0x78]);
            mov(ecx, 0x768);
            jmp(ptr[rip + returnLabel]);

            L(clearLabel), dq(a_clearAddress);
            L(returnLabel), dq(a_returnAddress);
            ready();
        }
    };

    class Hook_bhkCharacterController {
    public:
        static inline void Install() {
            REL::GetTrampoline().write_call<5>(REL::ID(78275).address() + 0x7C2, GetCharacterState);
            REL::GetTrampoline().write_jmp<5>(REL::ID(78275).address() + 0x3E5, REL::GetTrampoline().allocate(ExitUpdateStateAndMovement((uintptr_t)ClearZMotion, REL::ID(78275).address() + 0x3EE)));
            REL::WriteSafe(REL::ID(78275).address() + 0x3EA, "\x0F\x1F\x40\x00", 4);
        }
    private:
        static RE::hkpCharacterStateType GetCharacterState(RE::hkpCharacterContext* a_context);
        static void ClearZMotion(const RE::hkpCharacterContext* a_context);
    };

    class Hook_bhkCharacterControllerDtor {
    public:
        static inline void Install() {
            _DestroyContext = REL::GetTrampoline().write_call<5>(REL::ID(78258).address() + 0x177, DestroyContext);
        }
    private:
        static void DestroyContext(RE::hkpCharacterContext* a_context);
        static inline REL::Relocation<decltype(DestroyContext)> _DestroyContext;
    };

    struct ActivateClipGenerator : Xbyak::CodeGenerator {
        ActivateClipGenerator(uintptr_t a_hookAddress) {
            Xbyak::Label hookLabel;

            mov(rdx, r15);  // r15 = hkbContext*
            jmp(ptr[rip + hookLabel]);

            L(hookLabel), dq(a_hookAddress);
            ready();
        }
    };

    class Hook_hkbClipGenerator {
    public:
        static inline void Install() {
            _ComputeStartTime = REL::GetTrampoline().write_call<5>(REL::ID(59252).address() + 0x66E, REL::GetTrampoline().allocate(ActivateClipGenerator((uintptr_t)ComputeStartTime)));
            _ResetIgnoreStartTime = REL::GetTrampoline().write_call<5>(REL::ID(59254).address() + 0x1A, ResetIgnoreStartTime);
        }
    private:
        static void ComputeStartTime(const RE::hkbClipGenerator* a_this, const AnimationMotionRevolution::hkbContext* a_hkbContext);
        static void ResetIgnoreStartTime(const RE::hkbClipGenerator* a_this, const AnimationMotionRevolution::hkbContext* a_hkbContext);
        static inline REL::Relocation<void(const RE::hkbClipGenerator*)> _ComputeStartTime;
        static inline REL::Relocation<void(const RE::hkbClipGenerator*)> _ResetIgnoreStartTime;
    };

    struct ProcessTranslationPair : Xbyak::CodeGenerator {
        ProcessTranslationPair(uintptr_t a_hookAddress, uintptr_t a_returnAddress) {
            Xbyak::Label hookLabel;
            Xbyak::Label returnLabel;

            // rcx = MotionDataContainer*, xmm1 = startTime
            movss(xmm2, ptr[rbx]);          // endTime
            lea(r9, ptr[rsp + 0x60]);       // startTranslation (local_158)
            lea(rax, ptr[rsp + 0x30]);      // endTranslation (local_188)
            lea(rdx, ptr[rbx - 0x14]);      // clipName (BSFixedString*)
            mov(r10, ptr[rbp + 0xC0]);      // animationGraphManager (local_res8)

            sub(rsp, 0x40);
            mov(ptr[rsp + 0x20], rax);      // endTranslation
            mov(ptr[rsp + 0x28], rdx);      // clipName
            mov(ptr[rsp + 0x30], r13);      // r13 = Character*
            mov(ptr[rsp + 0x38], r10);      // animationGraphManager
            call(ptr[rip + hookLabel]);
            add(rsp, 0x40);

            jmp(ptr[rip + returnLabel]);

            L(hookLabel), dq(a_hookAddress);
            L(returnLabel), dq(a_returnAddress);
            ready();
        }
    };

    struct ProcessRotationPair : Xbyak::CodeGenerator {
        ProcessRotationPair(uintptr_t a_hookAddress, uintptr_t a_returnAddress) {
            Xbyak::Label hookLabel;
            Xbyak::Label returnLabel;

            // rcx = MotionDataContainer*, xmm1 = startTime, r8 = &startRotation (local_168)
            movss(xmm2, ptr[rbx]);          // endTime
            mov(r9, r8);                    // startRotation (local_168)
            lea(rax, ptr[rbp - 0x60]);      // endRotation (local_118)
            lea(rdx, ptr[rbx - 0x14]);      // clipName (BSFixedString*)
            mov(r10, ptr[rbp + 0xC0]);      // animationGraphManager (local_res8)

            sub(rsp, 0x40);
            mov(ptr[rsp + 0x20], rax);      // endRotation
            mov(ptr[rsp + 0x28], rdx);      // clipName
            mov(ptr[rsp + 0x30], r10);      // animationGraphManager
            call(ptr[rip + hookLabel]);
            add(rsp, 0x40);

            jmp(ptr[rip + returnLabel]);

            L(hookLabel), dq(a_hookAddress);
            L(returnLabel), dq(a_returnAddress);
            ready();
        }
    };

    class Hook_MotionDataContainer {
    public:
        static inline void Install() {
            REL::GetTrampoline().write_jmp<5>(REL::ID(32703).address() + 0x293, REL::GetTrampoline().allocate(ProcessTranslationPair((uintptr_t)ProcessTranslationData, REL::ID(32703).address() + 0x2AF)));
            REL::GetTrampoline().write_jmp<5>(REL::ID(32703).address() + 0x35C, REL::GetTrampoline().allocate(ProcessRotationPair((uintptr_t)ProcessRotationData, REL::ID(32703).address() + 0x372)));
        }
    private:
        static void ProcessTranslationData(AnimationMotionRevolution::MotionDataContainer* a_this, float a_startTime, float a_endTime, RE::NiPoint3& a_startTranslation, RE::NiPoint3& a_endTranslation, const RE::BSFixedString* a_clipName, RE::Character* a_character, const RE::BSAnimationGraphManager* a_animationGraphManager);
        static void ProcessRotationData(AnimationMotionRevolution::MotionDataContainer* a_this, float a_startTime, float a_endTime, RE::NiQuaternion& a_startRotation, RE::NiQuaternion& a_endRotation, const RE::BSFixedString* a_clipName, const RE::BSAnimationGraphManager* a_animationGraphManager);
        static inline REL::Relocation<void(uintptr_t*, float, RE::NiPoint3&)> _ProcessTranslationData{REL::ID(32582)};
        static inline REL::Relocation<void(uintptr_t*, float, RE::NiQuaternion&)> _ProcessRotationData{REL::ID(32583)};
    };

    inline void Install() {
        Hook_bhkCharacterStateOnGround::Install();
        Hook_bhkCharacterStateInAir::Install();
        Hook_bhkCharacterController::Install();
        Hook_bhkCharacterControllerDtor::Install();
        Hook_hkbClipGenerator::Install();
        Hook_MotionDataContainer::Install();
        REX::INFO("Hooks Installed");
    }
}