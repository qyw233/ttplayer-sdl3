#pragma once
#include <cstdio>
#define TTS_LOG(fmt, ...) std::fprintf(stderr, "[tts] " fmt "\n", ##__VA_ARGS__)
#define TTS_WARN(fmt, ...) std::fprintf(stderr, "[tts][warn] " fmt "\n", ##__VA_ARGS__)
