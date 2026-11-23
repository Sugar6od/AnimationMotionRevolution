#include "Hooks.h"

void OnSKSEMessage(SKSE::MessagingInterface::Message* a_message) {
    switch (a_message->type) {
    case SKSE::MessagingInterface::kPreLoadGame:
    case SKSE::MessagingInterface::kNewGame:
        AnimationMotionRevolution::ActiveZMotionTracker::Clear();
        AnimationMotionRevolution::CharacterClipAnimMotionMap::GetSingleton()->Clear();
        break;
    }
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse) {
    SKSE::Init(a_skse);
    REL::GetTrampoline().create(317);

    auto* messagingInterface = SKSE::GetMessagingInterface();
    if (!messagingInterface->RegisterListener(OnSKSEMessage)) {
        return false;
    }

    Hooks::Install();

    return true;
}