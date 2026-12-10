#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AnimationMotionRevolution {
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

    template <typename T>
    struct MotionTrack {
        struct Keyframe {
            float time;
            T     delta;
        };

        void Add(float a_time, const T& a_delta) {
            if (keys.empty()) {
                keys.reserve(8);
            }
            keys.push_back(Keyframe{a_time, a_delta});
        }

        void Sort() {
            if (keys.size() > 1 && !std::ranges::is_sorted(keys, {}, &Keyframe::time)) {
                std::ranges::stable_sort(keys, {}, &Keyframe::time);
            }
        }

        [[nodiscard]] bool Empty() const noexcept {
            return keys.empty();
        }

        [[nodiscard]] float EndTime() const noexcept {
            return std::max(0.0f, keys.back().time);
        }

        [[nodiscard]] T Evaluate(float a_motionTime) const noexcept;

        std::vector<Keyframe> keys;
    };

    // Stores parsed custom motion keyframes and active reference count for a single bound animation
    struct AnimMotionData {
        const RE::hkaAnimation*   animation = nullptr;
        MotionTrack<RE::NiPoint3> translation;
        MotionTrack<float>        rotation;
        int32_t                   activeCount = 1;

        [[nodiscard]] bool Empty() const noexcept {
            return translation.Empty() && rotation.Empty();
        }

        void Sort() {
            translation.Sort();
            rotation.Sort();
        }
    };

    // Container for each character instance that is playing an animation with custom motion data
    class CharacterClipAnimMotionMap {
    public:
        static CharacterClipAnimMotionMap* GetSingleton() {
            // Intentionally leaked so ~BSFixedString() never touches BSStringPool after game shutdown
            static auto* singleton = new CharacterClipAnimMotionMap();
            return singleton;
        }

        [[nodiscard]] bool Empty() const noexcept {
            return count.load(std::memory_order_acquire) == 0;
        }

        [[nodiscard]] const AnimMotionData* Get(const RE::hkbCharacter* a_hkbCharacter, const RE::BSFixedString& a_clipName) const noexcept {
            if (const auto characterIterator = data.find(a_hkbCharacter); characterIterator != data.end()) {
                for (const auto& entry : characterIterator->second) {
                    if (entry.name == a_clipName) {
                        return &entry.data;
                    }
                }
            }
            return nullptr;
        }

        [[nodiscard]] AnimMotionData* Get(const RE::hkbCharacter* a_hkbCharacter, const char* a_clipName) noexcept {
            if (const auto characterIterator = data.find(a_hkbCharacter); characterIterator != data.end()) {
                const std::string_view clipName{a_clipName};
                for (auto& entry : characterIterator->second) {
                    if (entry.name == clipName) {
                        return &entry.data;
                    }
                }
            }
            return nullptr;
        }

        void AddOrIncrement(const RE::hkbCharacter* a_hkbCharacter, const char* a_clipName, AnimMotionData&& a_animMotionData) {
            auto [characterIterator, inserted] = data.try_emplace(a_hkbCharacter);
            auto& entries = characterIterator->second;
            if (!inserted) {
                const std::string_view clipName{a_clipName};
                for (auto& entry : entries) {
                    if (entry.name == clipName) {
                        if (entry.data.animation == a_animMotionData.animation) {
                            ++entry.data.activeCount;
                        }
                        else {
                            entry.data = std::move(a_animMotionData);
                        }
                        return;
                    }
                }
            }
            else {
                entries.reserve(4);
            }

            entries.push_back(ClipEntry{RE::BSFixedString(a_clipName), std::move(a_animMotionData)});
            if (inserted) {
                count.store(static_cast<uint32_t>(data.size()), std::memory_order_release);
            }
        }

        void Remove(const RE::hkbCharacter* a_hkbCharacter, const char* a_clipName, const RE::hkaAnimation* a_animation, bool a_decrement = true) {
            if (const auto characterIterator = data.find(a_hkbCharacter); characterIterator != data.end()) {
                const std::string_view clipName{a_clipName};
                auto& entries = characterIterator->second;
                for (size_t i = 0; i < entries.size(); ++i) {
                    auto& entry = entries[i];
                    if (entry.name == clipName && entry.data.animation == a_animation) {
                        if (!a_decrement || --entry.data.activeCount <= 0) {
                            EraseEntry(characterIterator, i);
                        }
                        return;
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
        struct ClipEntry {
            RE::BSFixedString name;
            AnimMotionData data;
        };

        using MapType = std::unordered_map<const RE::hkbCharacter*, std::vector<ClipEntry>>;

        void EraseEntry(MapType::iterator a_characterIterator, size_t a_index) {
            auto& entries = a_characterIterator->second;
            if (entries.size() == 1) {
                data.erase(a_characterIterator);
                count.store(static_cast<uint32_t>(data.size()), std::memory_order_release);
            }
            else {
                if (a_index + 1 < entries.size()) {
                    entries[a_index] = std::move(entries.back());
                }
                entries.pop_back();
            }
        }

        std::atomic<uint32_t> count{0};
        MapType data;
    };

    class ActiveZMotionTracker {
    public:
        static void Add(const RE::hkpCharacterContext* a_context) {
            if (count.load(std::memory_order_acquire) > 0) {
                RE::BSReadLockGuard lockguard(lock);
                if (std::ranges::find(contexts, a_context) != contexts.end()) {
                    return;
                }
            }
            RE::BSWriteLockGuard lockguard(lock);
            if (std::ranges::find(contexts, a_context) == contexts.end()) {
                if (contexts.empty()) {
                    contexts.reserve(16);
                }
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
            if (auto contextIterator = std::ranges::find(contexts, a_context); contextIterator != contexts.end()) {
                *contextIterator = contexts.back();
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

    AnimMotionData ParseAnnotations(const RE::hkaAnimation* a_animation);

    // Reconstructs the Z-axis rotation quaternion (w, x, y, z) from half-yaw
    [[nodiscard]] inline RE::NiQuaternion MakeYawQuaternion(float a_halfYaw) noexcept {
        return RE::NiQuaternion{std::cos(a_halfYaw), 0.0f, 0.0f, std::sin(a_halfYaw)};
    }

    [[nodiscard]] inline const RE::hkaAnimation* GetBoundAnimation(const RE::hkbClipGenerator* a_this) noexcept {
        return a_this->binding ? a_this->binding->animation.get() : nullptr;
    }

    // Caller already validates animGraph and activeGraph before entering the clip loop
    [[nodiscard]] inline const RE::hkbCharacter* GethkbCharacter(const RE::BSAnimationGraphManager* a_animationGraphManager) noexcept {
        return &a_animationGraphManager->graphs[a_animationGraphManager->activeGraph]->characterInstance;
    }
}