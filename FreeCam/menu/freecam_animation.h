#pragma once
#include <string>
#include <vector>
namespace tw { namespace game {
// Creature::PlayAnimation: the game wrapper uses mode 1 for looping.
constexpr int kAnimationCyclicMode = 1;
std::vector<std::string> AnimationNames();
std::string AnimationPlay(const std::string& name);
std::string AnimationStop();
void AnimationTick();
const char* AnimationStatus();
} }
