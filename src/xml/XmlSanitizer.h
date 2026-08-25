#pragma once
#include <string>

namespace tts {

// Turns legacy TTPlayer skin XML into XML that a strict parser accepts.
// Input must already be valid UTF-8.
std::string sanitizeLegacyXml(const std::string& utf8);

}  // namespace tts
