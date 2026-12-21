#pragma once
#include "Utils.h"
#include "SDK.hpp"

#ifndef TEXT
#define TEXT(x) L##x
#endif

namespace Gamemode
{
	inline bool Ready = false;
	inline bool StwTravelRequested = false;
	void StartStwTravel();
	void InitHooks();
	void EnsureAthenaDataTables();
	void StwTick();
	void StwPlayerTick(SDK::UNetDriver* Driver);
	void StwPump();
	void StwOnClientLoading(SDK::AFortPlayerController* PC, bool bFinished);
	void StwDumpBeaconRpc(const std::string& Name, void* Parms);
	bool ReadyToStartMatch(SDK::AFortGameModeAthena* GM);
	SDK::APawn* SpawnDefaultPawnFor(SDK::AGameMode*,SDK::AController*,SDK::AActor*);
	__int64 __fastcall OnAircraftEnteredDropZone(AFortGameModeAthena*);
	__int64 __fastcall OnAircraftExitedDropZone(__int64, AFortAthenaAircraft*);
}