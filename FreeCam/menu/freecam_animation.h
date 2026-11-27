#pragma once
#include <string>
#include <vector>
namespace tw { namespace game {
std::vector<std::string> AnimationNames();
std::string AnimationPlay(const std::string& name);
std::string AnimationStop();
void AnimationTick();
const char* AnimationStatus();
} }
