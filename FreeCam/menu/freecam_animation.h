#pragma once
#include <string>
#include <vector>

namespace tw {
namespace game {

// Creature::PlayAnimation modes in UFG engine: 0 = normal (one-shot), 1 = cyclic (loop).
constexpr int kAnimationNormalMode = 0;
constexpr int kAnimationCyclicMode = 1;

// Browsable categories (curated Player & NPC categories + live memory scanner).
std::vector<std::string> AnimationCategoryNames();
int AnimationCategoryIndex();
std::vector<std::string> AnimationSetCategory(int index);

// Animations within the currently selected category.
std::vector<std::string> AnimationNames();

// Loop vs one-shot playback control.
bool AnimationLoop();
std::string AnimationSetLoop(bool loop);

// Playback & live scan controls (executed on the game thread).
std::string AnimationPlay(const std::string& labelOrClip);
std::string AnimationStop();
std::string AnimationRefreshLive();
void AnimationTick();
const char* AnimationStatus();
bool AnimationActive();

}  // namespace game
}  // namespace tw
