#pragma once

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace AnimationMotionRevolution {
    template <typename T>
    struct Motion {
        float time;
        T delta;
    };

    using Translation = Motion<RE::NiPoint3>;
    using Rotation = Motion<float>;

    struct hkbContext {
        RE::hkbCharacter* character;               // 00
    };

    struct hkpMovementUtilInput {
        RE::hkVector4 forward;                     // 00
        RE::hkVector4 up;                          // 10
        RE::hkVector4 surfaceNormal;               // 20
        RE::hkVector4 currentVelocity;             // 30
        RE::hkVector4 desiredVelocity;             // 40
        RE::hkVector4 surfaceVelocity;             // 50
        float         gain;                        // 60
        float         maxVelocityDelta;            // 64
        uint64_t      pad68;                       // 68
    };

    // Bit 0 clear = aligned, vanilla checks segCount > IsDataAligned()
    struct MotionDataContainer {
        uintptr_t translationDataPtr;              // 00
        uint32_t  translationSegCount;             // 08
        uint32_t  pad0C;                           // 0C
        uintptr_t rotationDataPtr;                 // 10
        uint32_t  rotationSegCount;                // 18
        uint32_t  pad1C;                           // 1C

        [[nodiscard]] bool IsTranslationDataAligned() const noexcept {
            return (translationDataPtr & 1) == 0;
        }

        [[nodiscard]] bool IsRotationDataAligned() const noexcept {
            return (rotationDataPtr & 1) == 0;
        }
    };

    // Stores parsed custom motion keyframes and active reference count for a single bound animation
    class AnimMotionData {
    public:
        AnimMotionData() = default;

        explicit AnimMotionData(const RE::hkaAnimation* a_animation) :
            animation{a_animation} {
        }

        void Add(const Translation* a_translation) {
            translationList.push_back(*a_translation);
        }

        void Add(const Rotation* a_rotation) {
            rotationList.push_back(*a_rotation);
        }

        [[nodiscard]] bool Empty() const noexcept {
            return translationList.empty() && rotationList.empty();
        }

        void SortListsByTime() {
            std::ranges::stable_sort(translationList, {}, &Translation::time);
            std::ranges::stable_sort(rotationList, {}, &Rotation::time);
        }

        [[nodiscard]] float GetTranslationEndTime() const noexcept {
            return translationList.empty() ? 0.0f : std::max(0.0f, translationList.back().time);
        }

        [[nodiscard]] RE::NiPoint3 EvaluateTranslation(float a_motionTime) const noexcept;
        [[nodiscard]] RE::NiQuaternion EvaluateRotation(float a_motionTime) const noexcept;

        const RE::hkaAnimation* animation = nullptr;
        std::vector<Translation> translationList;
        std::vector<Rotation> rotationList;
        int32_t activeCount = 1;
    };

    // Container for each character instance that is playing an animation with custom motion data
    class CharacterClipAnimMotionMap {
    public:
        static CharacterClipAnimMotionMap* GetSingleton() {
            static CharacterClipAnimMotionMap singleton;
            return &singleton;
        }

        [[nodiscard]] bool Empty() const noexcept {
            return count.load(std::memory_order_acquire) == 0;
        }

        template <typename StringT>
        void Add(const RE::hkbCharacter* a_hkbCharacter, const StringT& a_clipName, AnimMotionData a_animMotionData) {
            try {
                auto& clipMap = data[a_hkbCharacter];
                clipMap.insert_or_assign(a_clipName.c_str(), std::move(a_animMotionData));
                count.store(static_cast<uint32_t>(data.size()), std::memory_order_release);
            }
            catch (...) {
            }
        }

        template <typename StringT>
        AnimMotionData* Get(const RE::hkbCharacter* a_hkbCharacter, const StringT& a_clipName) {
            if (auto characterIterator = data.find(a_hkbCharacter); characterIterator != data.end()) {
                if (auto clipIterator = characterIterator->second.find(std::string_view{a_clipName.c_str()}); clipIterator != characterIterator->second.end()) {
                    return &clipIterator->second;
                }
            }
            return nullptr;
        }

        template <typename StringT>
        void Remove(const RE::hkbCharacter* a_hkbCharacter, const StringT& a_clipName) {
            if (auto characterIterator = data.find(a_hkbCharacter); characterIterator != data.end()) {
                if (auto clipIterator = characterIterator->second.find(std::string_view{a_clipName.c_str()}); clipIterator != characterIterator->second.end()) {
                    if (characterIterator->second.size() == 1) {
                        data.erase(characterIterator);
                        count.store(static_cast<uint32_t>(data.size()), std::memory_order_release);
                    }
                    else {
                        characterIterator->second.erase(clipIterator);
                    }
                }
            }
        }

        void Clear() {
            RE::BSWriteLockGuard lockguard(lock);
            data.clear();
            count.store(0, std::memory_order_release);
        }

        mutable RE::BSReadWriteLock lock;

    private:
        std::atomic<uint32_t> count{0};
        std::map<const RE::hkbCharacter*, std::map<std::string, AnimMotionData, std::less<>>> data;
    };

    class ActiveZMotionTracker {
    public:
        static void Add(const RE::hkpCharacterContext* a_context) {
            if (count.load(std::memory_order_acquire) != 0) {
                RE::BSReadLockGuard lockguard(lock);
                if (std::ranges::find(contexts, a_context) != contexts.end()) {
                    return;
                }
            }
            RE::BSWriteLockGuard lockguard(lock);
            if (std::ranges::find(contexts, a_context) == contexts.end()) {
                contexts.push_back(a_context);
                count.store(static_cast<uint32_t>(contexts.size()), std::memory_order_release);
            }
        }

        static void Remove(const RE::hkpCharacterContext* a_context) {
            if (count.load(std::memory_order_acquire) == 0) [[likely]] {
                return;
            }
            {
                RE::BSReadLockGuard lockguard(lock);
                if (std::ranges::find(contexts, a_context) == contexts.end()) [[likely]] {
                    return;
                }
            }
            RE::BSWriteLockGuard lockguard(lock);
            if (auto it = std::ranges::find(contexts, a_context); it != contexts.end()) {
                *it = contexts.back();
                contexts.pop_back();
                count.store(static_cast<uint32_t>(contexts.size()), std::memory_order_release);
            }
        }

        [[nodiscard]] static bool Contains(const RE::hkpCharacterContext* a_context) {
            if (count.load(std::memory_order_acquire) == 0) [[likely]] {
                return false;
            }
            RE::BSReadLockGuard lockguard(lock);
            return std::ranges::find(contexts, a_context) != contexts.end();
        }

        static void Clear() {
            RE::BSWriteLockGuard lockguard(lock);
            contexts.clear();
            count.store(0, std::memory_order_release);
        }

    private:
        static inline std::atomic<uint32_t> count{0};
        static inline RE::BSReadWriteLock lock;
        static inline std::vector<const RE::hkpCharacterContext*> contexts;
    };

    std::variant<std::monostate, Translation, Rotation> ParseAnnotation(const RE::hkaAnnotationTrack::Annotation& a_annotation);
    const RE::hkaAnimation* GetBoundAnimation(const RE::hkbClipGenerator* a_this) noexcept;
    const RE::hkbCharacter* GethkbCharacter(const RE::BSAnimationGraphManager* a_animationGraphManager) noexcept;
}