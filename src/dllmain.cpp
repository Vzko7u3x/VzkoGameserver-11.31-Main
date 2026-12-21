#include <Windows.h>
#include "MinHook.h"
#include "Utils.h"
#include "NetDriver.h"
#include "Gamemode.h"
#include "World.h"
#include "Misc.h"
#include "PC.h"
#include <cstdio>
#include <vector>
#include <cstring>
#include <string>

using namespace std;
using namespace SDK;

static LONG WINAPI CrashLogger(EXCEPTION_POINTERS* Ep)
{
    static int Logged = 0;
    if (!Ep || !Ep->ExceptionRecord || Logged++ >= 20)
        return EXCEPTION_CONTINUE_SEARCH;

    DWORD Code = Ep->ExceptionRecord->ExceptionCode;
    if (Code != 0xC0000005 && Code != 0xC0000094 && Code != 0xC000001D && Code != 0xC00000FD)
        return EXCEPTION_CONTINUE_SEARCH;

    void* Addr = Ep->ExceptionRecord->ExceptionAddress;
    unsigned char* Base = (unsigned char*)GetModuleHandleW(0);
    long long Rva = (unsigned char*)Addr - Base;
    char buf[256];
    snprintf(buf, sizeof(buf), "CRASH: code=0x%08X addr=%p rva=0x%llx tid=%lu",
             Code, Addr, (long long)(Rva > 0 ? Rva : 0), GetCurrentThreadId());
    Utils::Log(buf);
    return EXCEPTION_CONTINUE_SEARCH;
}

DWORD InitThread(LPVOID)
{
    srand(time(0));
    
    AllocConsole();
    FILE* console;
    freopen_s(&console, "CONOUT$", "w", stdout);
    MH_Initialize();
    AddVectoredExceptionHandler(1, CrashLogger);
    Utils::Log("Initializing...");
#ifdef CREATIVE_BUILD
    Utils::Log("VzkoGameserver-11.31 : Creative server");
#endif

    Sleep(15000);

    Gamemode::InitHooks();
    NetDriver::InitHooks();
    World::InitHooks();
    if (!IsSTW)
        PC::InitHooks();
    else
        PC::InitLoadingScreenHook();
    Misc::InitHooks();
    Abilities::InitHooks();
    
    *(bool*)(__int64(GetModuleHandleW(0)) + 0x6F41270) = false;
    *(bool*)(__int64(GetModuleHandleW(0)) + 0x6F41271) = true;

    SpectatingName = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(TEXT("Spectating"));

    auto Engine = Utils::GetEngine();
    if (Engine && Engine->GameInstance)
        Utils::Log("LOCAL: players before=" + std::to_string(Engine->GameInstance->LocalPlayers.Num()));
    if (!IsSTW && Engine && Engine->GameInstance && Engine->GameInstance->LocalPlayers.Num() > 0)
        Engine->GameInstance->LocalPlayers.Remove(0);
    if (Engine && Engine->GameInstance)
        Utils::Log("LOCAL: players after=" + std::to_string(Engine->GameInstance->LocalPlayers.Num()));

    Utils::Log(std::string("DT: deferred to game thread, engine=") + (Engine ? "Y" : "N"));

    if (IsSTW)
    {
        Utils::Log("STW: travel deferred to game thread");

        auto RuntimeOptions = UFortRuntimeOptions::GetRuntimeOptions();
        if (RuntimeOptions)
        {
            RuntimeOptions->bEnableAthenaLoadingScreenInSTW = true;
            Utils::Log("STW: Athena loading screen=" + std::to_string(RuntimeOptions->bEnableAthenaLoadingScreenInSTW));
        }
        else
        {
            Utils::Log("STW: runtime options unavailable");
        }

        if (auto DefaultGameState = AFortGameStateOutpost::GetDefaultObj())
        {
            DefaultGameState->bShowLoadingScreenUntilAllLevelAreLoaded = true;
            Utils::Log("STW: default loadingUntilAllLevels=" + std::to_string(DefaultGameState->bShowLoadingScreenUntilAllLevelAreLoaded));
        }

        Gamemode::StwTravelRequested = true;
        Utils::Log("STW: travel requested on game thread");
    }
    else
    {
        UKismetSystemLibrary::GetDefaultObj()->ExecuteConsoleCommand(Utils::GetWorld(), TEXT("open Apollo_Terrain"), nullptr);
    }

    MH_EnableHook(MH_ALL_HOOKS);
    Utils::Log("All hooks enabled");

    Sleep(1500);
    Gamemode::Ready = true;
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD Reason, LPVOID lpReserved)
{
    switch (Reason)
    {
    case DLL_PROCESS_ATTACH:
        CreateThread(0, 0, InitThread, 0, 0, 0);
        break;
    default:
        break;
    }
    return TRUE;
}