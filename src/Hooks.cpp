#include "Hooks.h"
#include <atomic>
#include <immintrin.h>
#include <utility>

namespace Hooks {
    // Called when animations are activated by clip generators
    void Hook_hkbClipGenerator::ComputeStartTime(const RE::hkbClipGenerator* a_this, const AnimationMotionRevolution::hkbContext* a_hkbContext) {
        const RE::hkbCharacter* hkbCharacter = a_hkbContext->character;     // 59252 already dereferences a_hkbContext and character
        const RE::hkaAnimation* boundAnimation = AnimationMotionRevolution::GetBoundAnimation(a_this);
        const char* clipName = a_this->name.c_str();
        auto* characterClipAnimMotionMap = AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton();

        bool isSameAnimation = false;
        const RE::hkaAnimation* previousAnimation = nullptr;
        if (!characterClipAnimMotionMap->Empty()) {
            RE::BSReadLockGuard lockguard(characterClipAnimMotionMap->lock);
            if (auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, clipName)) {
                if (animMotionData->animation == boundAnimation) {
                    std::atomic_ref(animMotionData->activeCount).fetch_add(1, std::memory_order_acq_rel);
                    isSameAnimation = true;
                }
                else {
                    previousAnimation = animMotionData->animation;
                }
            }
        }

        // Animation activation is multithreaded, therefore keep track of the number of times they are activated
        if (isSameAnimation) {
            _ComputeStartTime(a_this);
            return;
        }

        if (boundAnimation) {
            auto parsedMotionData = AnimationMotionRevolution::ParseAnnotations(boundAnimation);
            if (!parsedMotionData.Empty()) {
                {
                    RE::BSWriteLockGuard lockguard(characterClipAnimMotionMap->lock);
                    characterClipAnimMotionMap->AddOrIncrement(hkbCharacter, clipName, std::move(parsedMotionData));
                }
                _ComputeStartTime(a_this);
                return;
            }
        }
        // Clear stale motion if this clip switched to an animation without custom motion
        if (previousAnimation) {
            RE::BSWriteLockGuard lockguard(characterClipAnimMotionMap->lock);
            characterClipAnimMotionMap->Remove(hkbCharacter, clipName, previousAnimation, false);
        }

        _ComputeStartTime(a_this);
    }

    // Called when animations are deactivated by clip generators
    void Hook_hkbClipGenerator::ResetIgnoreStartTime(const RE::hkbClipGenerator* a_this, const AnimationMotionRevolution::hkbContext* a_hkbContext) {
        auto* characterClipAnimMotionMap = AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton();
        if (!characterClipAnimMotionMap->Empty()) {
            if (const RE::hkaAnimation* boundAnimation = AnimationMotionRevolution::GetBoundAnimation(a_this)) {
                const RE::hkbCharacter* hkbCharacter = a_hkbContext->character;
                const char* clipName = a_this->name.c_str();
                bool needsWriteRemove = false;
                {
                    RE::BSReadLockGuard lockguard(characterClipAnimMotionMap->lock);
                    if (auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, clipName);
                        animMotionData && animMotionData->animation == boundAnimation) {
                        std::atomic_ref activeCount(animMotionData->activeCount);
                        int32_t expected = activeCount.load(std::memory_order_relaxed);
                        while (expected > 1 && !activeCount.compare_exchange_weak(
                            expected, expected - 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                        }
                        needsWriteRemove = (expected <= 1);
                    }
                }

                // Animation deactivation is also multithreaded, erase from the list when deactivated same times as activated
                if (needsWriteRemove) {
                    RE::BSWriteLockGuard lockguard(characterClipAnimMotionMap->lock);
                    characterClipAnimMotionMap->Remove(hkbCharacter, clipName, boundAnimation);
                }
            }
        }

        _ResetIgnoreStartTime(a_this);
    }

    void Hook_MotionDataContainer::ProcessMotionData(AnimationMotionRevolution::MotionDataContainer* a_this, float a_startTime, float a_endTime, float a_blendWeight, RE::NiPoint3& a_outDeltaTranslation, RE::NiQuaternion& a_startRotation, RE::NiQuaternion& a_endRotation, const RE::BSFixedString* a_clipName, RE::Character* a_character, const RE::BSAnimationGraphManager* a_animationGraphManager) {
        bool hasCustomTranslation = false;
        bool hasCustomRotation = false;
        bool hasActiveZMotion = false;

        auto* characterClipAnimMotionMap = AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton();
        if (!characterClipAnimMotionMap->Empty()) {
            const RE::hkbCharacter* hkbCharacter = AnimationMotionRevolution::GethkbCharacter(a_animationGraphManager);
            RE::BSReadLockGuard lockguard(characterClipAnimMotionMap->lock);
            if (const auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, *a_clipName)) {
                if (!animMotionData->translation.Empty()) {
                    hasCustomTranslation = true;
                    const float translationEndTime = animMotionData->translation.EndTime();

                    if (a_startTime >= translationEndTime && a_endTime >= translationEndTime) {
                        a_outDeltaTranslation = {};
                    }
                    else {
                        const RE::NiPoint3 startTranslation = animMotionData->translation.Evaluate(a_startTime);
                        const RE::NiPoint3 endTranslation = animMotionData->translation.Evaluate(a_endTime);
                        a_outDeltaTranslation.x = (endTranslation.x - startTranslation.x) * a_blendWeight;
                        a_outDeltaTranslation.y = (endTranslation.y - startTranslation.y) * a_blendWeight;
                        a_outDeltaTranslation.z = (endTranslation.z - startTranslation.z) * a_blendWeight;
                        hasActiveZMotion = (startTranslation.z != 0.0f || endTranslation.z != 0.0f);
                    }
                }

                if (!animMotionData->rotation.Empty()) {
                    hasCustomRotation = true;
                    const float rotationEndTime = animMotionData->rotation.EndTime();

                    if (a_startTime >= rotationEndTime && a_endTime >= rotationEndTime) {
                        const RE::NiQuaternion endRotation = AnimationMotionRevolution::MakeYawQuaternion(animMotionData->rotation.keys.back().delta);
                        a_startRotation = endRotation;
                        a_endRotation = endRotation;
                    }
                    else {
                        a_startRotation = AnimationMotionRevolution::MakeYawQuaternion(animMotionData->rotation.Evaluate(a_startTime));
                        a_endRotation = AnimationMotionRevolution::MakeYawQuaternion(animMotionData->rotation.Evaluate(a_endTime));
                    }
                }
            }
        }

        if (hasActiveZMotion) {
            // 42246 itself null-checks GetCharController() right after 32703 if skipping this check would
            // insert a bogus offset pointer (0x1E0) and permanently defeat the count == 0 fast path.
            if (auto* characterController = a_character->GetCharController()) {
                AnimationMotionRevolution::ActiveZMotionTracker::Add(&characterController->context);
            }
        }

        if (!hasCustomTranslation) {
            if (a_this->translationSegCount > static_cast<uint32_t>(a_this->IsTranslationDataAligned())) {
                RE::NiPoint3 startTranslation{};
                RE::NiPoint3 endTranslation{};
                _ProcessTranslationData(&a_this->translationDataPtr, a_startTime, startTranslation);
                _ProcessTranslationData(&a_this->translationDataPtr, a_endTime, endTranslation);
                a_outDeltaTranslation.x = (endTranslation.x - startTranslation.x) * a_blendWeight;
                a_outDeltaTranslation.y = (endTranslation.y - startTranslation.y) * a_blendWeight;
                a_outDeltaTranslation.z = (endTranslation.z - startTranslation.z) * a_blendWeight;
            }
            else {
                a_outDeltaTranslation = {};
            }
        }

        if (!hasCustomRotation) {
            if (a_this->rotationSegCount > static_cast<uint32_t>(a_this->IsRotationDataAligned())) {
                _ProcessRotationData(&a_this->rotationDataPtr, a_startTime, a_startRotation);
                _ProcessRotationData(&a_this->rotationDataPtr, a_endTime, a_endRotation);
            }
            else {
                constexpr RE::NiQuaternion identityRotation{1.0f, 0.0f, 0.0f, 0.0f};
                a_startRotation = identityRotation;
                a_endRotation = identityRotation;
            }
        }
    }

    RE::hkpCharacterStateType Hook_bhkCharacterController::GetCharacterState(RE::hkpCharacterContext* a_context) {
        return AnimationMotionRevolution::ActiveZMotionTracker::Contains(a_context)
            ? RE::hkpCharacterStateType::kSwimming      // Spoof kSwimming so UpdateStateAndMovement skips zeroing Z velocity
            : a_context->currentState;
    }

    void Hook_bhkCharacterController::ClearZMotion(const RE::hkpCharacterContext* a_context) {
        AnimationMotionRevolution::ActiveZMotionTracker::Remove(a_context);
    }

    // Ensure destroyed controllers never leave dangling context pointers in ActiveZMotionTracker
    void Hook_bhkCharacterControllerDtor::DestroyContext(RE::hkpCharacterContext* a_context) {
        AnimationMotionRevolution::ActiveZMotionTracker::Remove(a_context);
        _DestroyContext(a_context);
    }

    void Hook_bhkCharacterStateOnGround::SimulateStatePhysics(RE::bhkCharacterStateOnGround* a_this, RE::bhkCharacterController* a_characterController) {
        if (!AnimationMotionRevolution::ActiveZMotionTracker::Contains(&a_characterController->context)) [[likely]] {
            _SimulateStatePhysics(a_this, a_characterController);
            return;
        }

        // Mirrors the kChaseBip branch of vanilla bhkCharacterStateOnGround::SimulateStatePhysics
        // preserving Z velocity while skipping ground raycast, gravity, and slope projection.
        auto& unk31E = *REX::ADJUST_POINTER<uint8_t>(a_characterController, 0x31E);
        if (unk31E != 0) {
            RE::hkVector4 currentPosition{};
            a_characterController->GetPosition(currentPosition, true);
            if ((currentPosition - a_characterController->pushDelta).SqrLength3() > 0.9144f * 0.9144f ||
                a_characterController->wantState != RE::hkpCharacterStateType::kTotal) {
                unk31E = 0;
            }
        }

        // Vanilla swaps X and Y components of velocityMod and zeroes W before passing to CalculateMovement
        const __m128 velocityMod = a_characterController->velocityMod.quad;
        const __m128 swappedVelocity = _mm_shuffle_ps(velocityMod, velocityMod, _MM_SHUFFLE(3, 2, 0, 1));
        const __m128 zeroWMask = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
        const RE::hkVector4 desiredVelocity{_mm_and_ps(swappedVelocity, zeroWMask)};

        const RE::hkVector4 upVector{0.0f, 0.0f, 1.0f, 0.0f};
        AnimationMotionRevolution::hkpMovementUtilInput movementInput{};
        movementInput.forward = a_characterController->forwardVec;
        movementInput.up = upVector;
        movementInput.surfaceNormal = upVector;
        movementInput.currentVelocity = a_characterController->outVelocity;
        movementInput.desiredVelocity = desiredVelocity;
        movementInput.surfaceVelocity = a_characterController->surfaceInfo.surfaceVelocity;
        movementInput.gain = 1.0f;
        movementInput.maxVelocityDelta = 500.0f;

        _CalculateMovement(movementInput, a_characterController->outVelocity);
        _ApplyPushVelocity(a_characterController);

        if (a_characterController->wantState != RE::hkpCharacterStateType::kTotal &&
            (a_characterController->wantState != RE::hkpCharacterStateType::kJumping || a_characterController->flags.all(RE::CHARACTER_FLAGS::kCanJump))) {
            _SetWantedState(a_characterController);
        }
    }

    void Hook_bhkCharacterStateInAir::SimulateStatePhysics(RE::bhkCharacterStateInAir* a_this, RE::bhkCharacterController* a_characterController) {
        if (!AnimationMotionRevolution::ActiveZMotionTracker::Contains(&a_characterController->context)) [[likely]] {
            _SimulateStatePhysics(a_this, a_characterController);
            return;
        }

        // Allow landing transition when supported and not moving upward
        if (a_characterController->flags.all(RE::CHARACTER_FLAGS::kSupport) && a_characterController->velocityMod.quad.m128_f32[2] <= 0.0f) {
            a_characterController->flags.set(RE::CHARACTER_FLAGS::kHitDamage);
            a_characterController->wantState = RE::hkpCharacterStateType::kOnGround;
        }

        if (a_characterController->wantState != RE::hkpCharacterStateType::kTotal) {
            if (a_characterController->wantState == RE::hkpCharacterStateType::kJumping) {
                a_characterController->wantState = RE::hkpCharacterStateType::kTotal;
            }
            else {
                a_characterController->fallTime = 0.0f;
                _SetWantedState(a_characterController);
                return;
            }
        }

        // Preserve Z velocity with full gain while skip vanilla gravity and reset fallTime
        const __m128 velocityMod = a_characterController->velocityMod.quad;
        const __m128 swappedVelocity = _mm_shuffle_ps(velocityMod, velocityMod, _MM_SHUFFLE(3, 2, 0, 1));
        const __m128 zeroWMask = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
        const RE::hkVector4 desiredVelocity{_mm_and_ps(swappedVelocity, zeroWMask)};

        const RE::hkVector4 upVector{0.0f, 0.0f, 1.0f, 0.0f};
        AnimationMotionRevolution::hkpMovementUtilInput movementInput{};
        movementInput.forward = a_characterController->forwardVec;
        movementInput.up = upVector;
        movementInput.surfaceNormal = upVector;
        movementInput.currentVelocity = a_characterController->outVelocity;
        movementInput.desiredVelocity = desiredVelocity;
        movementInput.surfaceVelocity = a_characterController->surfaceInfo.surfaceVelocity;
        movementInput.gain = 1.0f;
        movementInput.maxVelocityDelta = 500.0f;

        _CalculateMovement(movementInput, a_characterController->outVelocity);

        // Reset fallStartHeight unless Z-motion is descending, otherwise track peak height like vanilla
        RE::hkVector4 currentPosition{};
        a_characterController->GetPosition(currentPosition, true);
        const float currentHeight = currentPosition.quad.m128_f32[2] * 69.99125f;
        if (a_characterController->velocityMod.quad.m128_f32[2] >= 0.0f ||
            currentHeight > a_characterController->fallStartHeight) {
            a_characterController->fallStartHeight = currentHeight;
        }

        a_characterController->fallTime = 0.0f;
    }
}