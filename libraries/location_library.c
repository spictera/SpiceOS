/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "location_library.h"
#include <proto/exec.h>
#include <exec/execbase.h>
#include <devices/driver.h>

typedef struct UserLocation {
	struct UserLocation *next;
	uint64_t uid;
	LocationSettings_t value;
} UserLocation;

static UserLocation *users;
static volatile uint32_t lock;
static int Identity(uint64_t *uid)
{
	MessagePort_t *p = CreateMsgPort();

	if(!p)return 0;

	p->capture_sender_credentials = 1;
	Message_t m = {0};
	uint64_t group,app;
	int ok = PutMsg(p,&m) && GetMsg(p) == &m && GetMessageCredentials(&m,uid,&group,&app);
	DeleteMsgPort(p);

	return ok;
}

static void LockLocation(void)
{
	while(__atomic_exchange_n(&lock,1,__ATOMIC_ACQUIRE))
		WaitWord(&lock,1);
}

static void UnlockLocation(void)
{
	__atomic_store_n(&lock,0,__ATOMIC_RELEASE);
	WakeWord(&lock,1);
}

static int Get(LocationSettings_t *out)
{
	if(!DeviceBufferValid(out,sizeof(*out),__CHERI_CAP_PERMISSION_PERMIT_STORE__)) return LOCATION_INVALID;

	uint64_t uid;

	if(!Identity(&uid)) return LOCATION_INVALID;

	LocationSettings_t value={0};
	LockLocation();
	for(UserLocation *u = users;u;u=u->next)
		if(u->uid == uid)
		{
			value = u->value;
			break;
		}
	UnlockLocation();
	*out = value;

	return LOCATION_OK; 
} 

static int Set(const LocationSettings_t *in)
{
	if(!DeviceBufferValid(in,sizeof(*in),__CHERI_CAP_PERMISSION_PERMIT_LOAD__)) return LOCATION_INVALID;

	LocationSettings_t v = *in;
	uint64_t uid;

	if((v.enabled != 0 && v.enabled != 1)||(v.has_manual_fix != 0 && v.has_manual_fix != 1)||
		v.latitude_microdegrees < -90000000||v.latitude_microdegrees > 90000000||
		v.longitude_microdegrees < -180000000||v.longitude_microdegrees > 180000000||
		(v.has_manual_fix && !v.accuracy_meters)||!Identity(&uid))
		return LOCATION_INVALID;

	/* Allocate outside the lock; a concurrent first setter can win. */

	UserLocation *fresh = AllocVec(sizeof(*fresh),MEMF_CLEAR);
	LockLocation();
	UserLocation *u = users;
	while(u && u->uid != uid) u = u->next;

	if(!u && fresh)
	{
		u = fresh;
		fresh = NULL;
		u->uid = uid;
		u->next = users;
		users = u;
	}
	if(u)u->value = v;

	UnlockLocation();

	if(fresh)FreeVec(fresh);
	return u ? LOCATION_OK : LOCATION_UNAVAILABLE;
}

static int Fix(LocationSettings_t *out)
{
	LocationSettings_t v;
	int result = Get(&v);

	if(result)return result;
	if(!DeviceBufferValid(out,sizeof(*out),__CHERI_CAP_PERMISSION_PERMIT_STORE__))return LOCATION_INVALID;
	if(!v.enabled||!v.has_manual_fix)
	{
		*out = (LocationSettings_t){0};

		return v.enabled ? LOCATION_UNAVAILABLE : LOCATION_DISABLED;
	}
	*out = v;

	return LOCATION_OK;
}

LocationLibrary_t LocationLibrary = {
	.library = {
		.name    = LOCATION_LIBRARY_NAME,
		.version = LOCATION_LIBRARY_VERSION
	},
	.GetSettings = Get,
	.SetSettings = Set,
	.GetFix      = Fix
};
