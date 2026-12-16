// 顺序是至关重要的
#define MA_NO_JACK
#define MA_NO_PULSEAUDIO
#define MA_NO_ALSA
#define MA_NO_OSS
#define MA_NO_SNDIO
#define MA_NO_AUDIO4

#define MA_ENABLE_VORBIS

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#undef STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_IMPLEMENTATION
#include "stb_vorbis.c"
