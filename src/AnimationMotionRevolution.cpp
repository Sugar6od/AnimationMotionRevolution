#include "AnimationMotionRevolution.h"
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace AnimationMotionRevolution {
    // Piecewise-linear interpolation over sorted keyframes, clamped to [0, endMotionTime].
    template <typename T>
    [[nodiscard]] static T EvaluateMotion(const std::vector<Motion<T>>& a_motionList, float a_motionTime) noexcept {
        const float endMotionTime = std::max(0.0f, a_motionList.back().time);
        const float currentMotionTime = std::clamp(a_motionTime, 0.0f, endMotionTime);

        for (size_t i = 0; i < a_motionList.size(); ++i) {
            const float currentSegmentTime = a_motionList[i].time;
            if (currentMotionTime <= currentSegmentTime) {
                const float previousSegmentTime = i ? a_motionList[i - 1].time : 0.0f;
                const float segmentDuration = currentSegmentTime - previousSegmentTime;
                const float segmentProgress = (segmentDuration > std::numeric_limits<float>::epsilon())
                    ? (currentMotionTime - previousSegmentTime) / segmentDuration
                    : 1.0f;

                const T& currentDelta = a_motionList[i].delta;
                const T previousDelta = i ? a_motionList[i - 1].delta : T{};
                return currentDelta * segmentProgress + previousDelta * (1.0f - segmentProgress);
            }
        }

        return a_motionList.back().delta;
    }

    RE::NiPoint3 AnimMotionData::EvaluateTranslation(float a_motionTime) const noexcept {
        return EvaluateMotion(translationList, a_motionTime);
    }

    // Reconstructs the Z-axis rotation quaternion (w, x, y, z) from linearly interpolated half-yaw
    RE::NiQuaternion AnimMotionData::EvaluateRotation(float a_motionTime) const noexcept {
        const float halfYaw = EvaluateMotion(rotationList, a_motionTime);
        return RE::NiQuaternion{std::cos(halfYaw), 0.0f, 0.0f, std::sin(halfYaw)};
    }

    // Extracts custom translation/rotation data from animation annotations
    std::variant<std::monostate, Translation, Rotation> ParseAnnotation(const RE::hkaAnnotationTrack::Annotation& a_annotation) {
        const char* rawText = a_annotation.text.c_str();
        if (rawText[0] != 'a') {
            return {};
        }

        constexpr std::string_view animmotionPrefix = "animmotion ";
        constexpr std::string_view animrotationPrefix = "animrotation ";

        if (std::strncmp(rawText, animmotionPrefix.data(), animmotionPrefix.size()) == 0) {
            const char* currentPosition = rawText + animmotionPrefix.size();
            const char* endPosition = currentPosition + std::strlen(currentPosition);

            RE::NiPoint3 translation{};
            auto xResult = std::from_chars(currentPosition, endPosition, translation.x);
            auto yResult = std::from_chars(xResult.ptr + 1, endPosition, translation.y);
            std::from_chars(yResult.ptr + 1, endPosition, translation.z);

            return Translation{a_annotation.time, translation};
        }
        else if (std::strncmp(rawText, animrotationPrefix.data(), animrotationPrefix.size()) == 0) {
            const char* currentPosition = rawText + animrotationPrefix.size();
            const char* endPosition = currentPosition + std::strlen(currentPosition);

            float yawDegrees = 0.0f;
            std::from_chars(currentPosition, endPosition, yawDegrees);

            const float halfYaw = yawDegrees * (std::numbers::pi_v<float> / 360.0f);
            return Rotation{a_annotation.time, halfYaw};
        }

        return {};
    }

    const RE::hkaAnimation* GetBoundAnimation(const RE::hkbClipGenerator* a_this) noexcept {
        return a_this->binding ? a_this->binding->animation.get() : nullptr;
    }

    // Caller already validates animGraph and activeGraph before entering the clip loop
    const RE::hkbCharacter* GethkbCharacter(const RE::BSAnimationGraphManager* a_animationGraphManager) noexcept {
        return &a_animationGraphManager->graphs[a_animationGraphManager->activeGraph]->characterInstance;
    }
}