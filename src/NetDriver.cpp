#include "NetDriver.h"

#include "Gamemode.h"
#include "PC.h"
#include "Creative.h"
#include "MinHook.h"

using namespace SDK;

using namespace std;

void (*TickFlushOG)(UNetDriver* Driver, float a2);

void NetDriver::InitHooks()
{
	static auto Base = __int64(GetModuleHandleW(0));
	Utils::Log("Initializing NetDriver Hooks...");

	MH_CreateHook((LPVOID)(Base + 0x3883CD0), NetDriver::TickFlush, (LPVOID*)&TickFlushOG);
	MH_CreateHook((LPVOID)(Base + 0x372FB80), NetDriver::kick, nullptr);
}

void NetDriver::TickFlush(UNetDriver* Driver, float a2)
{
	static void* CachedReplicationDriver = nullptr;
	static void (*ServerReplicateActors)(void*) = nullptr;
	if (Driver->ReplicationDriver != CachedReplicationDriver)
	{
		CachedReplicationDriver = Driver->ReplicationDriver;
		ServerReplicateActors = Driver->ReplicationDriver ? (void(*)(void*))(*(void***)Driver->ReplicationDriver)[0x59] : nullptr;
	}
	if (ServerReplicateActors && Driver->ReplicationDriver)
		ServerReplicateActors(Driver->ReplicationDriver);
	TickFlushOG(Driver, a2);

	if (IsSTW)
		Gamemode::StwPlayerTick(Driver);

#ifdef CREATIVE_BUILD
	if (IsCreative)
		Creative::TickFlush(Driver);
#endif

	if (BotsEnabled && !IsSTW)
	{
		static bool First = false;
		static bool First2 = false;
		static TArray<AActor*> PlayerStarts;
		UWorld* World = Driver->World ? Driver->World : UWorld::GetWorld();
		if (!World)
			return;

		auto GameMode = (AFortGameModeAthena*)World->AuthorityGameMode;
		auto GameState = (AFortGameStateAthena*)World->GameState;
		if (!GameMode || !GameState)
			return;

		static ULONGLONG LastPosLog = 0;
		if (GetTickCount64() - LastPosLog > 5000)
		{
			LastPosLog = GetTickCount64();
			Utils::Log("TF: alive=" + std::to_string(GameMode->AlivePlayers.Num()) + " bots=" + std::to_string(GameMode->AliveBots.Num()) + " spawned=" + std::to_string(SpawnedBots.size()) + " starts=" + std::to_string(PlayerStarts.Num()) + " phase=" + std::to_string((int)GameState->GamePhase) + " left=" + std::to_string(GameState->PlayersLeft));
			for (int i = 0; i < GameMode->AlivePlayers.Num(); i++)
			{
				auto P = GameMode->AlivePlayers[i];
				auto Pawn = P ? P->MyFortPawn : nullptr;
				if (!Pawn || !Pawn->RootComponent)
					continue;
				auto L = Pawn->RootComponent->RelativeLocation;
				char buf[200];
				snprintf(buf, sizeof(buf), "POS: player %d pawn=(%.0f, %.0f, %.0f) move=%d", i, L.X, L.Y, L.Z, Pawn->CharacterMovement ? (int)Pawn->CharacterMovement->MovementMode : -1);
				Utils::Log(buf);
			}
		}

		static ULONGLONG LastStartScan = 0;
		if (!First || (PlayerStarts.Num() <= 1 && GetTickCount64() - LastStartScan > 5000))
		{
			PlayerStarts.FreeArray();
			UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(World, AFortPlayerStartWarmup::StaticClass(), &PlayerStarts);
			LastStartScan = GetTickCount64();
			First = true;
		}

		int BotCount = GameMode->AliveBots.Num() > (int)SpawnedBots.size() ? GameMode->AliveBots.Num() : (int)SpawnedBots.size();
		int AliveBotCount = 0;
		for (auto B : SpawnedBots)
			if (B && !B->Dead)
				AliveBotCount++;
		if (GameMode->AliveBots.Num() > 0 && GameMode->AliveBots.Num() < AliveBotCount)
			AliveBotCount = GameMode->AliveBots.Num();
		int AliveCount = GameMode->AlivePlayers.Num();
		if (GameState->PlayersLeft != AliveCount)
		{
			GameState->PlayersLeft = AliveCount;
			GameState->OnRep_PlayersLeft();
		}
		if (GameState->PlayerBotsLeft != AliveBotCount)
		{
			GameState->PlayerBotsLeft = AliveBotCount;
			GameState->OnRep_PlayerBotsLeft();
		}
		if (GameState->GamePhase < EAthenaGamePhase::Aircraft && GameMode->AlivePlayers.Num() > 0 && (GameMode->AlivePlayers.Num() + BotCount) < 100)
		{
			GameState->WarmupCountdownEndTime = UGameplayStatics::GetDefaultObj()->GetTimeSeconds(World) + 12;

			if (PlayerStarts.Num() > 0 && BotMutator)
			{
				AActor* SpawnLocator = PlayerStarts[UKismetMathLibrary::GetDefaultObj()->RandomIntegerInRange(0, PlayerStarts.Num() - 1)];

				if (SpawnLocator)
				{
					Utils::Log("Spawning New Bot");
					SpawnedBots.push_back(new Bot(SpawnLocator));
				}
			}
		}

		if (!First2 && GameMode->AlivePlayers.Num() > 0 && GameState->GamePhase == EAthenaGamePhase::Warmup && GameState->WarmupCountdownEndTime - UGameplayStatics::GetDefaultObj()->GetTimeSeconds(UWorld::GetWorld()) <= 0)
		{
			First2 = true;
			UKismetSystemLibrary::GetDefaultObj()->ExecuteConsoleCommand(UWorld::GetWorld(), TEXT("startaircraft"), nullptr);
		}

		if (GameState->GamePhase == EAthenaGamePhase::Aircraft)
		{
			static float AircraftPhaseStart = -1.f;
			static std::vector<void*> Ejected;
			float Now = UGameplayStatics::GetDefaultObj()->GetTimeSeconds(World);
			if (AircraftPhaseStart < 0.f)
				AircraftPhaseStart = Now;
			auto Aircraft = GameState->GetAircraft(0);
			static ULONGLONG LastAircraftLog = 0;
			if (GetTickCount64() - LastAircraftLog > 5000)
			{
				LastAircraftLog = GetTickCount64();
				char buf[300];
				if (Aircraft)
				{
					auto L = Aircraft->K2_GetActorLocation();
					snprintf(buf, sizeof(buf), "AC: pos=(%.0f, %.0f, %.0f) now=%.1f start=%.1f drop=%.1f-%.1f end=%.1f", L.X, L.Y, L.Z, Now, Aircraft->FlightStartTime, Aircraft->DropStartTime, Aircraft->DropEndTime, Aircraft->FlightEndTime);
				}
				else
					snprintf(buf, sizeof(buf), "AC: no aircraft now=%.1f", Now);
				Utils::Log(buf);
			}
			float EjectTime = AircraftPhaseStart + 40.f;
			if (Aircraft && Aircraft->DropEndTime > Now - 600.f && Aircraft->DropEndTime < EjectTime + 50.f && Aircraft->DropEndTime > AircraftPhaseStart)
				EjectTime = Aircraft->DropEndTime;
			if (Now >= EjectTime)
			{
				for (int i = 0; i < GameMode->AlivePlayers.Num(); i++)
				{
					auto P = GameMode->AlivePlayers[i];
					if (!P || P->Pawn || !P->IsInAircraft())
						continue;
					if (std::find(Ejected.begin(), Ejected.end(), (void*)P) != Ejected.end())
						continue;
					auto Comp = (UFortControllerComponent_Aircraft*)P->GetComponentByClass(UFortControllerComponent_Aircraft::StaticClass());
					if (!Comp)
						continue;
					Ejected.push_back(P);
					Utils::Log("AC: auto eject player");
					PC::ServerAttemptAircraftJump(Comp, P->GetControlRotation());
				}
			}
		}

		{
			static std::vector<void*> CosmeticPawns;
			for (int ci = 0; ci < GameMode->AlivePlayers.Num(); ci++)
			{
				auto CP = GameMode->AlivePlayers[ci];
				if (!CP || !CP->MyFortPawn)
					continue;
				if (std::find(CosmeticPawns.begin(), CosmeticPawns.end(), (void*)CP->MyFortPawn) != CosmeticPawns.end())
					continue;
				CosmeticPawns.push_back(CP->MyFortPawn);
				PC::ApplyCosmetics(CP);
			}
		}
		if (BotsEnabled)
		{
			for (size_t i = 0; i < SpawnedBots.size(); i++)
			{
				SpawnedBots[i]->Tick();
			}
		}
	}
}

char __fastcall NetDriver::kick(__int64, __int64, __int64)
{
	static int KickCalls = 0;
	if (KickCalls++ < 5)
		Utils::Log("KickPlayer hook called");
	return 0;
}