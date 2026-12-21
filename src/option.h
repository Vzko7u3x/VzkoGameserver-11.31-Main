#pragma once
#include <string>
#include <vector>

inline bool UseBotNames = true;
inline int CreativeXPPerMinute = 300;

inline std::vector<std::wstring> BotNames = {
	L"Ninja", L"Tfue", L"Mongraal", L"Bugha", L"Clix", L"Benjyfishy", L"Mrsavage", L"Aqua", L"Nyhrox", L"Zayt",
	L"Saf", L"Ronaldo", L"Khanada", L"Sceptic", L"Reverse2k", L"Kami", L"Mero", L"Deyy", L"Stretch", L"Cented",
	L"Vivid", L"Vzkothebestahha", L"Dakotaz", L"Myth", L"Daequan", L"Hamlinz", L"Symfuhny", L"Bizzle", L"Elevate", L"Arkhram",
	L"Unknown", L"Letw1k3", L"Kinstaar", L"Tayson", L"Hen", L"Rojo", L"Mitr0", L"Vadeal", L"Th0masHD", L"Jaomock",
	L"Peterbot", L"Pollo", L"Merstach", L"Queasy", L"Veno", L"Setty", L"Malibuca", L"Kiryache", L"Andilex", L"Fazer"
};

struct StwMissionEntry
{
	const wchar_t* Name;
	const wchar_t* Map;
	const wchar_t* GameMode;
};

inline StwMissionEntry StwMissionList[] = {
	{ L"outpost_stonewood",  L"Zone_Outpost_Stonewood",       L"/Script/FortniteGame.FortGameModeOutpost" },
	{ L"outpost_plankerton", L"Zone_Outpost_Plankerton_AD",   L"/Script/FortniteGame.FortGameModeOutpost" },
	{ L"outpost_canny",      L"Zone_Outpost_CannyValley",     L"/Script/FortniteGame.FortGameModeOutpost" },
	{ L"outpost_twine",      L"Zone_Outpost_TwinePeaks",      L"/Script/FortniteGame.FortGameModeOutpost" },
	{ L"farmstead",          L"Zone_Onboarding_FarmsteadFort", L"/Script/FortniteGame.FortGameModePvE" },
	{ L"city_park",          L"Zone_TheCityPark",             L"/Script/FortniteGame.FortGameModePvE" },
	{ L"ghost_town",         L"Zone_Arid_TheGhostTown",       L"/Script/FortniteGame.FortGameModePvE" },
	{ L"durrr_burger",       L"Zone_Temperate_TheDurrrBurger", L"/Script/FortniteGame.FortGameModePvE" },
	{ L"corrupted_arid",     L"Zone_Arid_Corrupted",          L"/Script/FortniteGame.FortGameModePvE" },
	{ L"canny_discovery",    L"Zone_TheCannyValleyDiscovery", L"/Script/FortniteGame.FortGameModePvE" },
	{ L"survival_winter",    L"Zone_Survival_Winter_Temperate", L"/Script/FortniteGame.FortGameModePvE" },
	{ L"dudebro_lake",       L"Zone_DUDEBRO_Lake",            L"/Script/FortniteGame.FortGameModePvE" },
};

inline int StwMissionCount = (int)(sizeof(StwMissionList) / sizeof(StwMissionList[0]));
inline int StwMissionIndex = 0;

inline const wchar_t* StwMap = L"Zone_Outpost_Stonewood";
inline const wchar_t* StwGameMode = L"/Script/FortniteGame.FortGameModeOutpost";
inline wchar_t StwMissionGen[256] = L"";
inline wchar_t StwTheaterId[64] = L"33A2311D4AE64B361CCE27BC9F313C8B";
inline int StwTileIndex = 0;
inline bool StwGadgetsEnabled = false;
