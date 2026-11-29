#include "AnimationMotionRevolution.h"
#include <charconv>
#include <cstring>
#include <limits>
#include <numbers>

namespace AnimationMotionRevolution {
    template <typename T>
    [[nodiscard]] constexpr T LinearInterpolate(const T& a_previousDelta, const T& a_currentDelta, float a_progress) noexcept;

    template <>
    [[nodiscard]] constexpr RE::NiPoint3 LinearInterpolate<RE::NiPoint3>(const RE::NiPoint3& a_previousDelta, const RE::NiPoint3& a_currentDelta, float a_progress) noexcept {
        const float inverseProgress = 1.0f - a_progress;
        return RE::NiPoint3{
            a_currentDelta.x * a_progress + a_previousDelta.x * inverseProgress,
            a_currentDelta.y * a_progress + a_previousDelta.y * inverseProgress,
            a_currentDelta.z * a_progress + a_previousDelta.z * inverseProgress
        };
    }

    template <>
    [[nodiscard]] constexpr float LinearInterpolate<float>(const float& a_previousDelta, const float& a_currentDelta, float a_progress) noexcept {
        return a_currentDelta * a_progress + a_previousDelta * (1.0f - a_progress);
    }

    // Piecewise-linear interpolation over sorted keyframes, clamped to [0, endMotionTime].
    template <typename T>
    T MotionTrack<T>::Evaluate(float a_motionTime) const noexcept {
        const float endMotionTime = EndTime();
        if (a_motionTime >= endMotionTime) {
            return keys.back().delta;
        }
        const float currentMotionTime = std::max(0.0f, a_motionTime);

        for (size_t i = 0; i < keys.size(); ++i) {
            const float currentSegmentTime = keys[i].time;
            if (currentMotionTime <= currentSegmentTime) {
                const float previousSegmentTime = i ? keys[i - 1].time : 0.0f;
                const float segmentDuration = currentSegmentTime - previousSegmentTime;
                const float segmentProgress = (segmentDuration > std::numeric_limits<float>::epsilon())
                    ? (currentMotionTime - previousSegmentTime) / segmentDuration
                    : 1.0f;

                const T& currentDelta = keys[i].delta;
                const T previousDelta = i ? keys[i - 1].delta : T{};
                return LinearInterpolate(previousDelta, currentDelta, segmentProgress);
            }
        }

        return keys.back().delta;
    }

    template RE::NiPoint3 MotionTrack<RE::NiPoint3>::Evaluate(float a_motionTime) const noexcept;
    template float MotionTrack<float>::Evaluate(float a_motionTime) const noexcept;

    // Extracts custom translation/rotation data from animation annotations
    AnimMotionData ParseAnnotations(const RE::hkaAnimation* a_animation) {
        AnimMotionData parsedMotionData{.animation = a_animation};
        if (!a_animation) {
            return parsedMotionData;
        }

        constexpr std::string_view animmotionPrefix = "animmotion ";
        constexpr std::string_view animrotationPrefix = "animrotation ";

        for (const RE::hkaAnnotationTrack& annotationTrack : a_animation->annotationTracks) {
            for (const RE::hkaAnnotationTrack::Annotation& annotation : annotationTrack.annotations) {
                const char* rawText = annotation.text.c_str();
                if (rawText[0] != 'a') {
                    continue;
                }

                if (std::strncmp(rawText, animmotionPrefix.data(), animmotionPrefix.size()) == 0) {
                    const char* currentPosition = rawText + animmotionPrefix.size();
                    const char* endPosition = currentPosition + std::strlen(currentPosition);

                    RE::NiPoint3 translation{};
                    auto xResult = std::from_chars(currentPosition, endPosition, translation.x);
                    auto yResult = std::from_chars(xResult.ptr + 1, endPosition, translation.y);
                    std::from_chars(yResult.ptr + 1, endPosition, translation.z);

                    parsedMotionData.translation.Add(annotation.time, translation);
                }
                else if (std::strncmp(rawText, animrotationPrefix.data(), animrotationPrefix.size()) == 0) {
                    const char* currentPosition = rawText + animrotationPrefix.size();
                    const char* endPosition = currentPosition + std::strlen(currentPosition);

                    float yawDegrees = 0.0f;
                    std::from_chars(currentPosition, endPosition, yawDegrees);

                    const float halfYaw = yawDegrees * (std::numbers::pi_v<float> / 360.0f);
                    parsedMotionData.rotation.Add(annotation.time, halfYaw);
                }
            }

            if (!parsedMotionData.Empty()) {
                parsedMotionData.Sort();
                break;      // AMR support only for annotations in the same track, quit the loop when found
            }
        }

        return parsedMotionData;
    }
}