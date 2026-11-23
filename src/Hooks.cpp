#include "Hooks.h"
#include <algorithm>
#include <utility>

namespace Hooks {
    // Called when animations are activated by clip generators
    void Hook_hkbClipGenerator::ComputeStartTime(const RE::hkbClipGenerator* a_this, const AnimationMotionRevolution::hkbContext* a_hkbContext) {
        const RE::hkbCharacter* hkbCharacter = a_hkbContext->character;     // 59252 already dereferences a_hkbContext and character
        const RE::hkaAnimation* boundAnimation = AnimationMotionRevolution::GetBoundAnimation(a_this);
        auto* characterClipAnimMotionMap = AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton();

        bool isSameAnimation = false;
        const RE::hkaAnimation* previousAnimation = nullptr;
        if (!characterClipAnimMotionMap->Empty()) {
            RE::BSReadLockGuard lockguard(characterClipAnimMotionMap->lock);
            if (const auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, a_this->name)) {
                if (animMotionData->animation == boundAnimation) {
                    isSameAnimation = true;
                }
                else {
                    previousAnimation = animMotionData->animation;
                }
            }
        }

        // Animation activation is multithreaded, therefore keep track of the number of times they are activated
        if (isSameAnimation) {
            bool updatedExisting = false;
            {
                RE::BSWriteLockGuard lockguard(characterClipAnimMotionMap->lock);
                if (auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, a_this->name);
                    animMotionData && animMotionData->animation == boundAnimation) {
                    animMotionData->activeCount++;
                    updatedExisting = true;
                }
            }
            if (updatedExisting) {
                _ComputeStartTime(a_this);
                return;
            }
        }

        AnimationMotionRevolution::AnimMotionData parsedMotionData{boundAnimation};
        if (boundAnimation) {
            for (const RE::hkaAnnotationTrack& annotationTrack : boundAnimation->annotationTracks) {
                for (const RE::hkaAnnotationTrack::Annotation& annotation : annotationTrack.annotations) {
                    auto dataParsed = AnimationMotionRevolution::ParseAnnotation(annotation);

                    if (auto* translation = std::get_if<AnimationMotionRevolution::Translation>(&dataParsed)) {
                        parsedMotionData.Add(translation);
                    }
                    else if (auto* rotation = std::get_if<AnimationMotionRevolution::Rotation>(&dataParsed)) {
                        parsedMotionData.Add(rotation);
                    }
                }

                if (!parsedMotionData.Empty()) {
                    parsedMotionData.SortListsByTime();
                    break;      // AMR support only for annotations in the same track, quit the loop when found
                }
            }
        }

        if (!parsedMotionData.Empty()) {
            RE::BSWriteLockGuard lockguard(characterClipAnimMotionMap->lock);
            AnimationMotionRevolution::AnimMotionData* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, a_this->name);

            if (animMotionData && animMotionData->animation == boundAnimation) {
                animMotionData->activeCount++;
            }
            else {
                characterClipAnimMotionMap->Add(hkbCharacter, a_this->name, std::move(parsedMotionData));
            }
        }
        // Clear stale motion if this clip switched to an animation without custom motion
        else if (previousAnimation) {
            RE::BSWriteLockGuard lockguard(characterClipAnimMotionMap->lock);
            if (auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, a_this->name);
                animMotionData && animMotionData->animation == previousAnimation) {
                characterClipAnimMotionMap->Remove(hkbCharacter, a_this->name);
            }
        }

        _ComputeStartTime(a_this);
    }

    // Called when animations are deactivated by clip generators
    void Hook_hkbClipGenerator::ResetIgnoreStartTime(const RE::hkbClipGenerator* a_this, const AnimationMotionRevolution::hkbContext* a_hkbContext) {
        auto* characterClipAnimMotionMap = AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton();
        if (!characterClipAnimMotionMap->Empty()) {
            if (const RE::hkaAnimation* boundAnimation = AnimationMotionRevolution::GetBoundAnimation(a_this)) {
                const RE::hkbCharacter* hkbCharacter = a_hkbContext->character;
                bool hasMatchingEntry = false;
                {
                    RE::BSReadLockGuard lockguard(characterClipAnimMotionMap->lock);
                    if (const auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, a_this->name)) {
                        hasMatchingEntry = (animMotionData->animation == boundAnimation);
                    }
                }

                // Animation deactivation is also multithreaded, erase from the list when deactivated same times as activated
                if (hasMatchingEntry) {
                    RE::BSWriteLockGuard lockguard(characterClipAnimMotionMap->lock);
                    if (auto* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, a_this->name);
                        animMotionData && animMotionData->animation == boundAnimation) {
                        if (--animMotionData->activeCount <= 0) {
                            characterClipAnimMotionMap->Remove(hkbCharacter, a_this->name);
                        }
                    }
                }
            }
        }

        _ResetIgnoreStartTime(a_this);
    }

    void Hook_MotionDataContainer::ProcessTranslationData(AnimationMotionRevolution::MotionDataContainer* a_this, float a_startTime, float a_endTime, RE::NiPoint3& a_startTranslation, RE::NiPoint3& a_endTranslation, const RE::BSFixedString* a_clipName, RE::Character* a_character, const RE::BSAnimationGraphManager* a_animationGraphManager) {
        auto* characterClipAnimMotionMap = AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton();
        if (!characterClipAnimMotionMap->Empty()) {
            bool hasCustomMotion = false;
            bool hasActiveZMotion = false;
            const RE::hkbCharacter* hkbCharacter = AnimationMotionRevolution::GethkbCharacter(a_animationGraphManager);

            {
                RE::BSReadLockGuard lockguard(characterClipAnimMotionMap->lock);
                AnimationMotionRevolution::AnimMotionData* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, *a_clipName);

                if (animMotionData && !animMotionData->translationList.empty()) {
                    hasCustomMotion = true;
                    a_startTranslation = animMotionData->EvaluateTranslation(a_startTime);
                    a_endTranslation = animMotionData->EvaluateTranslation(a_endTime);

                    hasActiveZMotion = (std::min(a_startTime, a_endTime) <= animMotionData->GetTranslationEndTime()) &&
                        (a_startTranslation.z != 0.0f || a_endTranslation.z != 0.0f);
                }
            }

            if (hasCustomMotion) {
                if (hasActiveZMotion) {
                    if (auto* characterController = a_character->GetCharController()) {
                        AnimationMotionRevolution::ActiveZMotionTracker::Add(&characterController->context);
                    }
                }
                return;
            }
        }

        // 32703 already zero-initializes a_startTranslation and a_endTranslation before +0x293
        if (a_this->translationSegCount > static_cast<uint32_t>(a_this->IsTranslationDataAligned())) {
            _ProcessTranslationData(&a_this->translationDataPtr, a_startTime, a_startTranslation);
            _ProcessTranslationData(&a_this->translationDataPtr, a_endTime, a_endTranslation);
        }
    }

    void Hook_MotionDataContainer::ProcessRotationData(AnimationMotionRevolution::MotionDataContainer* a_this, float a_startTime, float a_endTime, RE::NiQuaternion& a_startRotation, RE::NiQuaternion& a_endRotation, const RE::BSFixedString* a_clipName, const RE::BSAnimationGraphManager* a_animationGraphManager) {
        auto* characterClipAnimMotionMap = AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton();
        if (!characterClipAnimMotionMap->Empty()) {
            const RE::hkbCharacter* hkbCharacter = AnimationMotionRevolution::GethkbCharacter(a_animationGraphManager);

            RE::BSReadLockGuard lockguard(characterClipAnimMotionMap->lock);
            AnimationMotionRevolution::AnimMotionData* animMotionData = characterClipAnimMotionMap->Get(hkbCharacter, *a_clipName);

            if (animMotionData && !animMotionData->rotationList.empty()) {
                a_startRotation = animMotionData->EvaluateRotation(a_startTime);
                a_endRotation = animMotionData->EvaluateRotation(a_endTime);
                return;
            }
        }

        // 32703 already identity-initializes a_startRotation and a_endRotation before +0x35C
        if (a_this->rotationSegCount > static_cast<uint32_t>(a_this->IsRotationDataAligned())) {
            _ProcessRotationData(&a_this->rotationDataPtr, a_startTime, a_startRotation);
            _ProcessRotationData(&a_this->rotationDataPtr, a_endTime, a_endRotation);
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
        RE::hkVector4 desiredVelocity = a_characterController->velocityMod;
        desiredVelocity.quad.m128_f32[0] = a_characterController->velocityMod.quad.m128_f32[1];
        desiredVelocity.quad.m128_f32[1] = a_characterController->velocityMod.quad.m128_f32[0];
        desiredVelocity.quad.m128_f32[3] = 0.0f;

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
            (a_characterController->wantState != RE::hkpCharacterStateType::kJumping ||
                a_characterController->flags.all(RE::CHARACTER_FLAGS::kCanJump))) {
            _SetWantedState(a_characterController);
        }
    }

    void Hook_bhkCharacterStateInAir::SimulateStatePhysics(RE::bhkCharacterStateInAir* a_this, RE::bhkCharacterController* a_characterController) {
        if (!AnimationMotionRevolution::ActiveZMotionTracker::Contains(&a_characterController->context)) [[likely]] {
            _SimulateStatePhysics(a_this, a_characterController);
            return;
        }

        // Allow landing transition when supported and not moving upward
        if (a_characterController->flags.all(RE::CHARACTER_FLAGS::kSupport) &&
            a_characterController->velocityMod.quad.m128_f32[2] <= 0.0f) {
            a_characterController->flags.set(RE::CHARACTER_FLAGS::kHitDamage);
            a_characterController->wantState = RE::hkpCharacterStateType::kOnGround;
        }

        // 78275 resets wantState to kTotal after SimulateStatePhysics returns
        if (a_characterController->wantState != RE::hkpCharacterStateType::kTotal &&
            a_characterController->wantState != RE::hkpCharacterStateType::kJumping) {
            a_characterController->fallTime = 0.0f;
            _SetWantedState(a_characterController);
            return;
        }

        // Preserve Z velocity with full gain while skipping gravity and fallTime accumulation
        RE::hkVector4 desiredVelocity = a_characterController->velocityMod;
        desiredVelocity.quad.m128_f32[0] = a_characterController->velocityMod.quad.m128_f32[1];
        desiredVelocity.quad.m128_f32[1] = a_characterController->velocityMod.quad.m128_f32[0];
        desiredVelocity.quad.m128_f32[3] = 0.0f;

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

        // Reset fallStartHeight when actively thrusting upward (e.g. air jump), otherwise track peak height like vanilla
        RE::hkVector4 currentPosition{};
        a_characterController->GetPosition(currentPosition, true);
        const float currentHeight = currentPosition.quad.m128_f32[2] * 69.99125f;
        if (a_characterController->velocityMod.quad.m128_f32[2] > 0.0f ||
            currentHeight > a_characterController->fallStartHeight) {
            a_characterController->fallStartHeight = currentHeight;
        }
        a_characterController->fallTime = 0.0f;
    }
}