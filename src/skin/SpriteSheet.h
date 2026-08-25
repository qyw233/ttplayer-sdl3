#pragma once
#include "skin/SkinTypes.h"
#include <array>
#include <string>

namespace tts {

enum class SplitResult { Failed, OpaqueRuns, EqualPartitions, ForcedPartitions };

int fixedButtonStateCount(const std::string& type);
int fixedThumbStateCount(const std::string& type);
bool isButtonType(const std::string& type);

// Splits a horizontal sprite sheet into `expected` images.
SplitResult splitHorizontal(const RgbaImage& sheet, int expected,
                            std::array<ImagePtr, 4>& out, int& stateCount);

// Assigns a single image to all four states.
void assignSingleState(const ImagePtr& sheet, std::array<ImagePtr, 4>& out, int& stateCount);

// Splits scrollbar buttons_image: 2 rows x 3 states (normal/hover/pressed).
bool splitScrollbarButtons(const RgbaImage& sheet,
                           std::array<std::array<ImagePtr, 3>, 2>& out);

// Copies a sub-rect of an image.
ImagePtr subImage(const RgbaImage& src, int x, int y, int w, int h);

}  // namespace tts
