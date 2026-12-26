// The user service calls ps3kit's pad backend uses, for the PS5 build (see Pad.h).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ORBIS_USER_SERVICE_MAX_LOGIN_USERS 4
typedef int32_t OrbisUserServiceUserId;
typedef struct OrbisUserServiceLoginUserIdList {
    OrbisUserServiceUserId userId[ORBIS_USER_SERVICE_MAX_LOGIN_USERS];
} OrbisUserServiceLoginUserIdList;

int32_t sceUserServiceInitialize(void* params);
int32_t sceUserServiceGetInitialUser(int32_t* user_id);
int32_t sceUserServiceGetLoginUserIdList(OrbisUserServiceLoginUserIdList* list);

#ifdef __cplusplus
}
#endif
