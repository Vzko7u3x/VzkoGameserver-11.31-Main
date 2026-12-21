#pragma once
#include "Utils.h"

#ifdef CREATIVE_BUILD

namespace Creative
{
	bool ReadyToStartMatch(SDK::AFortGameModeAthena* GM);
	void HookPortalTeleport();
	void TickFlush(SDK::UNetDriver* Driver);
	void OnPlayerJoined(SDK::AFortPlayerControllerAthena* PC);
	void OnPawnDied(SDK::AFortPlayerControllerAthena* DeadPC, SDK::FFortPlayerDeathReport& DeathReport);
	bool HandleServerRPC(SDK::UObject* Obj, SDK::UFunction* Func, void* EventParams);
}

#endif
