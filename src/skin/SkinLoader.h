#pragma once
#include "skin/SkinTypes.h"
#include <functional>
#include <string>

namespace tts {

class ZipArchive;

// Decodes an image blob (BMP/PNG/JPG/GIF/ICO) to RGBA.
ImagePtr decodeImage(const uint8_t* data, size_t size, const std::string& nameHint);

// Replaces the legacy transparent color with alpha=0.
void applyTransparentColor(RgbaImage& img, Color key);

// Decode XML bytes to UTF-8, trying UTF-8 then GB18030 / Windows ACP.
std::string decodeXmlBytes(const uint8_t* data, size_t size);

// Loads a .skn package and optional .skn.xml sidecar.
// The sidecar overlays layout and lyric/playlist/visual colors.
bool loadSkinPackage(const std::string& sknPath, SkinData& out, std::string& error);

// Loads an already-extracted skin directory.
bool loadSkinDirectory(const std::string& dirPath, SkinData& out, std::string& error);

// Reads/decodes/sanitizes a text file. Used for sidecar XML files.
bool readXmlFile(const std::string& path, std::string& utf8, std::string& error);

}  // namespace tts
