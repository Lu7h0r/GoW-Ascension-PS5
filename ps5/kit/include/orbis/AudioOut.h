// The audio output calls ps3kit's console backend (libs/audio/cellAudio.c, AUDIO_BACKEND_PS4) uses, for the
// PS5 build: libSceAudioOut keeps the PS4's interface there (see Pad.h).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum OrbisAudioOutPort {
    ORBIS_AUDIO_OUT_PORT_TYPE_MAIN = 0,
    ORBIS_AUDIO_OUT_PORT_TYPE_BGM = 1,
    ORBIS_AUDIO_OUT_PORT_TYPE_VOICE = 2,
    ORBIS_AUDIO_OUT_PORT_TYPE_PERSONAL = 3,
    ORBIS_AUDIO_OUT_PORT_TYPE_PADSPK = 4,
    ORBIS_AUDIO_OUT_PORT_TYPE_AUX = 127
};

enum OrbisAudioOutParamFormat {
    ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_MONO = 0,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO = 1,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_8CH = 2,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_MONO = 3,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_STEREO = 4,
    ORBIS_AUDIO_OUT_PARAM_FORMAT_FLOAT_8CH = 5
};

#define ORBIS_AUDIO_OUT_VOLUME_0DB 32768

int32_t sceAudioOutInit(void);
int32_t sceAudioOutOpen(int32_t user_id, int32_t port_type, int32_t index, uint32_t length, uint32_t sample_rate,
                        uint32_t param_type);
int32_t sceAudioOutClose(int32_t handle);
int32_t sceAudioOutOutput(int32_t handle, const void* samples);
int32_t sceAudioOutSetVolume(int32_t handle, int32_t flag, int32_t* volume);

#ifdef __cplusplus
}
#endif
