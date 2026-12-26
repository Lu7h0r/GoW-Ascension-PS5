// The pad calls ps3kit's console backend (libs/input/cellPad.c, PAD_BACKEND_PS4) uses, for the PS5 build:
// libScePad keeps the PS4's interface there (the DualSense reads as a DualShock 4: the same buttons, sticks
// and triggers). Declared here because the PS5 payload SDK has no pad header; the names follow the
// OpenOrbis ones the PS4 build compiles against. OrbisPadData is the PS4's ScePadData with room to spare
// after it, in case the PS5 writes a longer record.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ORBIS_PAD_PORT_TYPE_STANDARD 0
#define ORBIS_PAD_PORT_TYPE_SPECIAL 2

enum OrbisPadButton {
    ORBIS_PAD_BUTTON_L3 = 0x0002,
    ORBIS_PAD_BUTTON_R3 = 0x0004,
    ORBIS_PAD_BUTTON_OPTIONS = 0x0008,
    ORBIS_PAD_BUTTON_UP = 0x0010,
    ORBIS_PAD_BUTTON_RIGHT = 0x0020,
    ORBIS_PAD_BUTTON_DOWN = 0x0040,
    ORBIS_PAD_BUTTON_LEFT = 0x0080,
    ORBIS_PAD_BUTTON_L2 = 0x0100,
    ORBIS_PAD_BUTTON_R2 = 0x0200,
    ORBIS_PAD_BUTTON_L1 = 0x0400,
    ORBIS_PAD_BUTTON_R1 = 0x0800,
    ORBIS_PAD_BUTTON_TRIANGLE = 0x1000,
    ORBIS_PAD_BUTTON_CIRCLE = 0x2000,
    ORBIS_PAD_BUTTON_CROSS = 0x4000,
    ORBIS_PAD_BUTTON_SQUARE = 0x8000,
    ORBIS_PAD_BUTTON_TOUCH_PAD = 0x100000
};

typedef struct { uint8_t x, y; } OrbisPadStick;
typedef struct { uint8_t l2, r2; } OrbisPadAnalog;
typedef struct { uint16_t x, y; uint8_t finger; uint8_t pad[3]; } OrbisPadTouch;
typedef struct {
    uint8_t fingers;
    uint8_t pad1[3];
    uint32_t pad2;
    OrbisPadTouch touch[2];
} OrbisPadTouchData;

typedef struct OrbisPadData {
    uint32_t buttons;
    OrbisPadStick leftStick;
    OrbisPadStick rightStick;
    OrbisPadAnalog analogButtons;
    uint16_t padding;
    float quat[4];
    float vel[3];
    float acell[3];
    OrbisPadTouchData touch;
    uint8_t connected;
    uint64_t timestamp;
    uint8_t ext[16];
    uint8_t count;
    uint8_t unknown[15];
    uint8_t ps5_spare[128];   // not the PS4's: room for a longer record on the PS5
} OrbisPadData;

typedef struct OrbisPadVibeParam {
    uint8_t lgMotor;
    uint8_t smMotor;
} OrbisPadVibeParam;

int32_t scePadInit(void);
int32_t scePadOpen(int32_t user_id, int32_t type, int32_t index, void* param);
int32_t scePadClose(int32_t handle);
int32_t scePadReadState(int32_t handle, OrbisPadData* data);
int32_t scePadSetVibration(int32_t handle, const OrbisPadVibeParam* param);

#ifdef __cplusplus
}
#endif
