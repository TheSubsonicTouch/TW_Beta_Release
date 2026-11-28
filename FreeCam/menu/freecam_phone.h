#pragma once
#include <string>
namespace tw { namespace game {
// Experimental, opt-in native stat gate test. Does not implement a phone UI or calls.
std::string PhoneTryEnable();
std::string PhoneUndo();
bool PhoneAttemptActive();
} }
