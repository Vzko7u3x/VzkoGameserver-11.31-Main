#include "World.h"
#include "MinHook.h"

using namespace SDK;

BYTE* __fastcall ChangeGameSessionId(__int64, __int64)
{
	return 0;
}

void World::InitHooks()
{
	static auto Base = __int64(GetModuleHandleW(0));
	Utils::Log("Initializing World Hooks...");
	
	MH_CreateHook((LPVOID)(Base + 0x3B76FE0), World::GetNetMode, nullptr);
	MH_CreateHook((LPVOID)(Base + 0x34AF6C0), World::GetNetMode, nullptr);
	MH_CreateHook((LPVOID)(Base + 0x19B1660), ChangeGameSessionId, nullptr);
}

__int64 World::GetNetMode(void*)
{
	return 1;
}