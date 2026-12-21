#include "Gamemode.h"
#include "Creative.h"
#include "MinHook.h"
#include <iostream>
#include <fstream>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cwchar>
#include <vector>
#include "Misc.h"
#include "PC.h"

using namespace std;
using namespace SDK;

static bool CachedTablesLoaded = false;
static UDataTable* CachedLootTier = nullptr;
static UDataTable* CachedLootPkg = nullptr;
static UDataTable* CachedRanged = nullptr;
static UCurveTable* CachedGameData = nullptr;
static UCurveTable* CachedResRate = nullptr;
static UCurveTable* CachedVehData = nullptr;
static AActor* FallbackWarmupStart = nullptr;
using LoadingScreenAction = void(__fastcall*)(void*);
static LoadingScreenAction ShowPlayerLoadingScreen = (LoadingScreenAction)(__int64(GetModuleHandleW(0)) + 0x1A4E560);
static LoadingScreenAction HidePlayerLoadingScreen = (LoadingScreenAction)(__int64(GetModuleHandleW(0)) + 0x1A3C200);

static void* GetStwLoadingScreen()
{
	auto Engine = Utils::GetEngine();
	auto GameInstance = Engine ? Engine->GameInstance : nullptr;
	return GameInstance ? *(void**)((char*)GameInstance + 0x588) : nullptr;
}

static void StwSetGameplayState(UWorld* World, EFortGameplayState NewState, const char* Why)
{
	if (!World || !World->GameState || !World->GameState->IsA(AFortGameState::StaticClass()))
		return;
	auto GS = (AFortGameState*)World->GameState;
	if (GS->GameplayState == NewState)
		return;
	GS->GameplayState = NewState;
	GS->ForceNetUpdate();
	Utils::Log(std::string("STWL: gameplayState=") + std::to_string((int)NewState) + " (" + Why + ")");
}

static bool StwWorldReady = false;

static std::unordered_map<void*, bool> StwPlayerSetup;

void Gamemode::EnsureAthenaDataTables()
{
	if (!UObject::GObjects)
		return;
	bool& TablesLoaded = CachedTablesLoaded;
	UDataTable*& LootTier = CachedLootTier;
	UDataTable*& LootPkg = CachedLootPkg;
	UDataTable*& Ranged = CachedRanged;
	UCurveTable*& GameData = CachedGameData;
	UCurveTable*& ResRate = CachedResRate;
	UCurveTable*& VehData = CachedVehData;
	if (!TablesLoaded)
	{
		TablesLoaded = true;
		auto Playlist = Utils::StaticFindObject<UFortPlaylistAthena>("/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");
		if (Playlist)
		{
			LootTier = Utils::StaticLoadObject<UDataTable>(UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(Playlist->LootTierData.ObjectID.AssetPathName).ToString());
			LootPkg = Utils::StaticLoadObject<UDataTable>(UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(Playlist->LootPackages.ObjectID.AssetPathName).ToString());
		}
		if (!LootTier || !LootPkg)
		{
			for (int i = 0; i < UObject::GObjects->Num(); ++i)
			{
				UObject* Obj = UObject::GObjects->GetByIndex(i);
				if (!Obj || !Obj->IsA(UDataTable::StaticClass()))
					continue;
				auto N = Obj->GetName();
				if (!LootTier && (N.find("LootTierData") != std::string::npos))
					LootTier = (UDataTable*)Obj;
				if (!LootPkg && (N.find("LootPackages") != std::string::npos))
					LootPkg = (UDataTable*)Obj;
			}
		}
		Ranged = Utils::StaticLoadObject<UDataTable>("/Game/Athena/Balance/DataTables/AthenaRangedWeapons.AthenaRangedWeapons");
		if (!Ranged)
		{
			for (int i = 0; i < UObject::GObjects->Num(); ++i)
			{
				UObject* Obj = UObject::GObjects->GetByIndex(i);
				if (Obj && Obj->IsA(UDataTable::StaticClass()) && Obj->GetName() == "AthenaRangedWeapons")
				{
					Ranged = (UDataTable*)Obj;
					break;
				}
			}
		}
		GameData = Utils::StaticLoadObject<UCurveTable>("/Game/Athena/Balance/DataTables/AthenaGameData.AthenaGameData");
		ResRate = Utils::StaticLoadObject<UCurveTable>("/Game/Athena/Balance/DataTables/AthenaResourceRates.AthenaResourceRates");
		VehData = Utils::StaticLoadObject<UCurveTable>("/Game/Athena/Balance/DataTables/AthenaVehicleData.AthenaVehicleData");
		Utils::Log(std::string("DT: tables loaded loot=") + (LootTier ? "Y" : "N") +
			" lootpkg=" + (LootPkg ? "Y" : "N") + " ranged=" + (Ranged ? "Y" : "N") +
			" gamedata=" + (GameData ? "Y" : "N") + " resrate=" + (ResRate ? "Y" : "N") +
			" vehdata=" + (VehData ? "Y" : "N"));
	}
	for (int i = 0; i < UObject::GObjects->Num(); ++i)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (!Obj || !Obj->IsA(UFortGameInstance::StaticClass()) || Obj->IsDefaultObject())
			continue;
		auto GI = (UFortGameInstance*)Obj;
		if (!GI->AthenaDataTables.LootTierData)
		{
			char buf[160];
			snprintf(buf, sizeof(buf), "DT: GI obj=%p %s raw310=%p", (void*)GI, GI->GetName().c_str(), *(void**)((char*)GI + 0x310));
			Utils::Log(buf);
			GI->AthenaDataTables.LootTierData = LootTier;
			GI->AthenaDataTables.LootPackages = LootPkg;
			GI->AthenaDataTables.RangedWeapons = Ranged;
			GI->AthenaDataTables.GameData = GameData;
			GI->AthenaDataTables.ResourceRates = ResRate;
			GI->AthenaDataTables.VehicleData = VehData;
			Utils::Log("DT: filled GI " + std::to_string((uintptr_t)GI));
		}
	}
}

bool (*ReadyToStartMatchOG)(SDK::AFortGameModeAthena* GM);
bool Gamemode::ReadyToStartMatch(SDK::AFortGameModeAthena* GM)
{
	if (IsSTW)
	{
		static bool Done2 = false;
		if (!Ready || !GM->GameState)
			return false;
		((AFortGameMode*)GM)->bTheaterDataIsReady = true;
		((AFortGameMode*)GM)->bWorldIsReady = true;
		if (GM->GameState->IsA(AFortGameStateOutpost::StaticClass()))
			((AFortGameStateOutpost*)GM->GameState)->bOutpostDefenseActive = true;

		if (!Done2)
		{
			Done2 = true;
			auto Engine = Utils::GetEngine();
			auto World = Utils::GetWorld();
			Utils::Log("STW: gm=" + GM->Class->GetName() + " gs=" + GM->GameState->Class->GetName() + " world=" + (World ? World->GetName() : std::string("null")));
			FName Name = ((UKismetStringLibrary*)UKismetStringLibrary::StaticClass()->DefaultObject)->Conv_StringToName(TEXT("GameNetDriver"));
			UNetDriver* Driver = CreateNetDriver(Engine, World, Name);

			Driver->World = World;
			Driver->NetDriverName = Name;

			FString Error;
			FURL InURL = FURL();
			InURL.Port = 7777;

			InitListen(Driver, World, InURL, true, Error);
			SetWorld(Driver, World);

			World->NetDriver = Driver;
			World->LevelCollections[0].NetDriver = Driver;
			World->LevelCollections[1].NetDriver = Driver;
			Utils::Log("STW: listening on 7777");
		}

		return true;
	}
	else
	{
#ifdef CREATIVE_BUILD
		if (IsCreative)
			return Creative::ReadyToStartMatch((AFortGameModeAthena*)GM);
#endif
		static int RtsmCalls = 0;
		if (RtsmCalls++ < 10)
		{
			auto W = UWorld::GetWorld();
			Utils::Log(std::string("RTSM: enter world=") + (W ? W->GetName() : "null"));
		}
		TArray<AActor*> WarmupActors;
		UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), AFortPlayerStartWarmup::StaticClass(), &WarmupActors);
		int WarmupSpots = WarmupActors.Num();
		WarmupActors.FreeArray();
		if (RtsmCalls < 10)
			Utils::Log(std::string("RTSM: warmup spots=") + std::to_string(WarmupSpots));
		{
			auto World = UWorld::GetWorld();
			auto GI = World ? (UFortGameInstance*)World->OwningGameInstance : nullptr;
			if (GI)
			{
				static bool TablesFilled = false;
				if (!TablesFilled && !GI->AthenaDataTables.LootTierData)
				{
					TablesFilled = true;
					Utils::Log("RTSM: filling data tables");
					for (int i = 0; i < UObject::GObjects->Num(); ++i)
					{
						UObject* Obj = UObject::GObjects->GetByIndex(i);
						if (!Obj) continue;
						auto N = Obj->GetName();
						if (N.find("LootTierData") != string::npos || N.find("RangedWeapons") != string::npos || N.find("LootPackages") != string::npos)
						{
							auto FN = Obj->GetFullName();
							if (FN.find("Default__") == string::npos)
								Utils::Log("DTcand: " + FN);
						}
					}
					Utils::Log("DTcand: done");
					auto Playlist = Utils::StaticFindObject<UFortPlaylistAthena>("/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");
					if (Playlist)
					{
						GI->AthenaDataTables.LootTierData = Utils::StaticLoadObject<UDataTable>(UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(Playlist->LootTierData.ObjectID.AssetPathName).ToString());
						GI->AthenaDataTables.LootPackages = Utils::StaticLoadObject<UDataTable>(UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(Playlist->LootPackages.ObjectID.AssetPathName).ToString());
					}
					GI->AthenaDataTables.RangedWeapons = Utils::StaticLoadObject<UDataTable>("/Game/Athena/Balance/DataTables/AthenaRangedWeapons.AthenaRangedWeapons");
					if (!GI->AthenaDataTables.RangedWeapons)
					{
						for (int i = 0; i < UObject::GObjects->Num(); ++i)
						{
							UObject* Obj = UObject::GObjects->GetByIndex(i);
							if (Obj && Obj->IsA(UDataTable::StaticClass()) && Obj->GetName() == "AthenaRangedWeapons")
							{
								GI->AthenaDataTables.RangedWeapons = (UDataTable*)Obj;
								Utils::Log("RTSM: ranged weapons resolved via GObjects");
								break;
							}
						}
					}
					GI->AthenaDataTables.GameData = Utils::StaticLoadObject<UCurveTable>("/Game/Athena/Balance/DataTables/AthenaGameData.AthenaGameData");
					GI->AthenaDataTables.ResourceRates = Utils::StaticLoadObject<UCurveTable>("/Game/Athena/Balance/DataTables/AthenaResourceRates.AthenaResourceRates");
					GI->AthenaDataTables.VehicleData = Utils::StaticLoadObject<UCurveTable>("/Game/Athena/Balance/DataTables/AthenaVehicleData.AthenaVehicleData");
					Utils::Log(std::string("RTSM: tables now loot=") + (GI->AthenaDataTables.LootTierData ? "Y" : "N") +
						" lootpkg=" + (GI->AthenaDataTables.LootPackages ? "Y" : "N") +
						" ranged=" + (GI->AthenaDataTables.RangedWeapons ? "Y" : "N") +
						" gamedata=" + (GI->AthenaDataTables.GameData ? "Y" : "N") +
						" resrate=" + (GI->AthenaDataTables.ResourceRates ? "Y" : "N") +
						" vehdata=" + (GI->AthenaDataTables.VehicleData ? "Y" : "N"));
				}
				if (RtsmCalls < 10)
				{
					Utils::Log(std::string("RTSM: GI=") + GI->GetName() + " cls=" + GI->Class->GetName());
					Utils::Log(std::string("RTSM: tables loot=") + (GI->AthenaDataTables.LootTierData ? "Y" : "N") +
						" lootpkg=" + (GI->AthenaDataTables.LootPackages ? "Y" : "N") +
						" ranged=" + (GI->AthenaDataTables.RangedWeapons ? "Y" : "N") +
						" gamedata=" + (GI->AthenaDataTables.GameData ? "Y" : "N") +
						" resrate=" + (GI->AthenaDataTables.ResourceRates ? "Y" : "N") +
						" vehdata=" + (GI->AthenaDataTables.VehicleData ? "Y" : "N"));
				}
			}
		}

		auto GameState = (AFortGameStateAthena*)GM->GameState;
		static bool Done = false;
		static bool Done2 = false;
		if (RtsmCalls < 10)
			Utils::Log(std::string("RTSM: gate ready=") + (Ready ? "Y" : "N") + " gs=" + (GameState ? "Y" : "N"));
		if (!Ready || !GameState)
			return false;
		if (!Done)
		{
			UFortPlaylistAthena* Playlist = IsDadBro ? Utils::StaticFindObject<UFortPlaylistAthena>("/Game/Athena/Playlists/DADBRO/Playlist_DADBRO_Squads.Playlist_DADBRO_Squads") : Utils::StaticFindObject<UFortPlaylistAthena>("/Game/Athena/Playlists/Playlist_DefaultSolo.Playlist_DefaultSolo");
			if (RtsmCalls < 10)
				Utils::Log(std::string("RTSM: playlist=") + (Playlist ? "Y" : "N"));
			if (!Playlist)
				return false;

			Done = true;
			GameState->CurrentPlaylistInfo.BasePlaylist = Playlist;
			GameState->CurrentPlaylistInfo.OverridePlaylist = Playlist;
			GameState->CurrentPlaylistInfo.PlaylistReplicationKey++;
			GameState->CurrentPlaylistId = Playlist->PlaylistId;
			GM->WarmupRequiredPlayerCount = 1;

			GameState->CurrentPlaylistInfo.MarkArrayDirty();
			NextIdx = Playlist->DefaultFirstTeam;
			MaxPlayersOnTeam = Playlist->MaxSquadSize;

			bool bDBNO = MaxPlayersOnTeam > 1;

			GameState->bDBNOEnabledForGameMode = bDBNO;
			GameState->bDBNODeathEnabled = bDBNO;

			GM->bAlwaysDBNO = bDBNO;
			GM->bDBNOEnabled = bDBNO;

			GM->CurrentPlaylistId = Playlist->PlaylistId;
			GM->CurrentPlaylistName = Playlist->PlaylistName;

			auto StringLib = UKismetStringLibrary::GetDefaultObj();
			if (StringLib)
			{
				LootTierData = Utils::StaticLoadObject<UDataTable>(StringLib->Conv_NameToString(Playlist->LootTierData.ObjectID.AssetPathName).ToString());
				LootPackages = Utils::StaticLoadObject<UDataTable>(StringLib->Conv_NameToString(Playlist->LootPackages.ObjectID.AssetPathName).ToString());
			}
			Utils::Log(std::string("RTSM: loot tables loot=") + (LootTierData ? "Y" : "N") + " lootpkg=" + (LootPackages ? "Y" : "N"));
		}

		if (!GameState->MapInfo)
		{
			TArray<AActor*> MapInfos;
			UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), AFortAthenaMapInfo::StaticClass(), &MapInfos);
			if (MapInfos.Num() > 0 && MapInfos[0])
			{
				GameState->MapInfo = (AFortAthenaMapInfo*)MapInfos[0];
				Utils::Log("RTSM: found MapInfo via GetAllActorsOfClass");
			}
			else
			{
				Utils::Log("RTSM: no MapInfo in world, spawning AFortAthenaMapInfo");
				GameState->MapInfo = Utils::SpawnActor<AFortAthenaMapInfo>({});
			}
			MapInfos.FreeArray();

			if (GameState->MapInfo)
			{
				GameState->OnRep_MapInfo();
				GM->bMapInfoInitialized = true;
				Utils::Log("RTSM: MapInfo initialized");
			}
			else
			{
				Utils::Log("RTSM: MapInfo unavailable, proceeding anyway");
			}
		}

		if (!Done2)
		{
			Utils::Log("RTSM: OnRep playlist");
			GameState->OnRep_CurrentPlaylistId();
			GameState->OnRep_CurrentPlaylistInfo();

			auto Engine = Utils::GetEngine();
			auto World = Utils::GetWorld();
			Utils::Log("RTSM: got engine/world");
			if (!Engine || !World)
			{
				char nb[160];
				snprintf(nb, sizeof(nb), "RTSM: null engine=%p world=%p viewport=%p - retrying", (void*)Engine, (void*)World, Engine ? (void*)Engine->GameViewport : nullptr);
				Utils::Log(nb);
				return false;
			}
			Done2 = true;
			FName Name = ((UKismetStringLibrary*)UKismetStringLibrary::StaticClass()->DefaultObject)->Conv_StringToName(TEXT("GameNetDriver"));
			UNetDriver* Driver = CreateNetDriver(Engine, World, Name);
			Utils::Log("RTSM: CreateNetDriver done");

			Driver->World = World;
			Driver->NetDriverName = Name;

			FString Error;
			FURL InURL = FURL();
			InURL.Port = 7777;

			InitListen(Driver, World, InURL, true, Error);
			Utils::Log("RTSM: InitListen done");
			SetWorld(Driver, World);

			World->NetDriver = Driver;
			if (World->LevelCollections.Num() >= 2)
			{
				World->LevelCollections[0].NetDriver = Driver;
				World->LevelCollections[1].NetDriver = Driver;
			}
			Utils::Log("RTSM: netdriver attached");
			if (GM->GameSession)
				GM->GameSession->MaxPlayers = 100;
			GameState->PlayersLeft--;
			GameState->OnRep_PlayersLeft();

			if (BotsEnabled)
			{
				UClass* MutatorClass = Utils::StaticLoadObject<UClass>("/Game/Athena/AI/Phoebe/BP_Phoebe_Mutator.BP_Phoebe_Mutator_C");
				BotMutator = MutatorClass ? Utils::SpawnActor<AFortAthenaMutator_Bots>({}, {}, nullptr, MutatorClass) : nullptr;
				Utils::Log(std::string("RTSM: bot mutator=") + (BotMutator ? "Y" : "N"));
				if (BotMutator)
				{
					BotMutator->CachedGameMode = GM;
					BotMutator->CachedGameState = GameState;
				}

				GM->ServerBotManager = (UFortServerBotManagerAthena*)UGameplayStatics::GetDefaultObj()->SpawnObject(UFortServerBotManagerAthena::StaticClass(), GM);
				Utils::Log(std::string("RTSM: bot manager=") + (GM->ServerBotManager ? "Y" : "N"));
				if (GM->ServerBotManager)
				{
					GM->ServerBotManager->CachedBotMutator = BotMutator;
					GM->ServerBotManager->CachedGameMode = GM;
					GM->ServerBotManager->CachedGameState = GameState;
				}

				GM->AIDirector = Utils::SpawnActor<AAthenaAIDirector>({});
				Utils::Log(std::string("RTSM: AI director=") + (GM->AIDirector ? "Y" : "N"));
				if (GM->AIDirector)
					GM->AIDirector->Activate();
			}

			TArray<AActor*> VehicleSpawners;
			UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), AFortAthenaVehicleSpawner::StaticClass(), &VehicleSpawners);

			UClass* MeatballClass = Utils::StaticLoadObject<UClass>("/Game/Athena/DrivableVehicles/Meatball/Meatball_Large/MeatballVehicle_L.MeatballVehicle_L_C");

			if (MeatballClass && MeatballClass->DefaultObject)
			{
				Utils::SwapVTable(MeatballClass->DefaultObject, 0xED, Misc::ServerMove);
			}

			for (size_t i = 0; i < VehicleSpawners.Num(); i++)
			{
				auto Vehicle = VehicleSpawners[i];
				if (((AFortAthenaVehicleSpawner*)Vehicle)->GetVehicleClass() == MeatballClass)
				{
					Utils::SpawnActor<AFortAthenaVehicle>(Vehicle->K2_GetActorLocation(), Vehicle->K2_GetActorRotation(), nullptr, ((AFortAthenaVehicleSpawner*)Vehicle)->GetVehicleClass());
				}
			}

			VehicleSpawners.FreeArray();

			CIDs = Utils::GetAllObjectsOfClass<UAthenaCharacterItemDefinition>();
			Pickaxes = Utils::GetAllObjectsOfClass<UAthenaPickaxeItemDefinition>();
			Backpacks = Utils::GetAllObjectsOfClass<UAthenaBackpackItemDefinition>();
			Gliders = Utils::GetAllObjectsOfClass<UAthenaGliderItemDefinition>();
			Contrails = Utils::GetAllObjectsOfClass<UAthenaSkyDiveContrailItemDefinition>();
			Dances = Utils::GetAllObjectsOfClass<UAthenaDanceItemDefinition>();

			GM->bWorldIsReady = true;
			Utils::Log("RTSM: world ready, supply drops");

			if (GameState->MapInfo && GameState->MapInfo->SupplyDropInfoList.Num() > 0 && GameState->MapInfo->SupplyDropInfoList[0])
			{
				cout << GameState->MapInfo->SupplyDropInfoList.Num() << endl;
				GameState->MapInfo->SupplyDropInfoList[0]->SupplyDropClass = Utils::StaticLoadObject<UClass>("/Game/Athena/SupplyDrops/AthenaSupplyDrop_Holiday.AthenaSupplyDrop_Holiday_C");
			}
			else
			{
				Utils::Log("RTSM: no supply drop info, skipping class swap");
			}

			Utils::Log("Listening on port 7777");
		}

		static bool WarmupReady = false;
		if (!WarmupReady)
		{
			static ULONGLONG WarmupWaitStart = GetTickCount64();
			if (WarmupSpots <= 0 && GetTickCount64() - WarmupWaitStart < 60000)
				return false;
			WarmupReady = true;
			if (WarmupSpots <= 0)
			{
				Utils::Log("RTSM: no warmup spots after 60s, spawning fallback AFortPlayerStartWarmup");
				FallbackWarmupStart = Utils::SpawnActor<AFortPlayerStartWarmup>(FVector{ 0.f, 0.f, 5000.f });
			}
			Utils::Log("RTSM: warmup ready, spots=" + std::to_string(WarmupSpots));

			TArray<AActor*> Containers;
			UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), ABuildingContainer::StaticClass(), &Containers);
			int FloorLootCount = 0;
			for (int i = 0; i < Containers.Num(); i++)
			{
				auto Container = (ABuildingContainer*)Containers[i];
				if (!Container || !Container->Class || Container->bAlreadySearched)
					continue;
				if (Container->Class->GetName().find("FloorLoot") == std::string::npos)
					continue;
				Utils::SpawnFloorLoot(Container);
				FloorLootCount++;
			}
			Containers.FreeArray();
			Utils::Log("RTSM: floor loot spawned=" + std::to_string(FloorLootCount));
		}
	}
	
	return true;
}

APawn* Gamemode::SpawnDefaultPawnFor(SDK::AGameMode* a1, SDK::AController* a2, SDK::AActor* a3)
{
	static int Calls = 0;
	if (Calls++ < 5)
		Utils::Log(a3 ? "SDPF: spawn with startspot" : "SDPF: NULL startspot, using fallback");
	if (!a3 || a3 == FallbackWarmupStart)
	{
		TArray<AActor*> Starts;
		UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), AFortPlayerStartWarmup::StaticClass(), &Starts);
		std::vector<AActor*> Real;
		for (int i = 0; i < Starts.Num(); i++)
		{
			if (Starts[i] && Starts[i] != FallbackWarmupStart)
				Real.push_back(Starts[i]);
		}
		Starts.FreeArray();
		if (!Real.empty())
			a3 = Real[rand() % Real.size()];
		if (Calls < 5)
			Utils::Log("SDPF: warmup starts available=" + std::to_string(Real.size()));
	}
	FTransform wow{};
	if (a3)
	{
		wow = a3->GetTransform();
	}
	else
	{
		wow.Translation = FVector{ 0.f, 0.f, 5000.f };
		wow.Scale3D = FVector{ 1.f, 1.f, 1.f };
		wow.Rotation = FQuat{ 0.f, 0.f, 0.f, 1.f };
	}
	return a1->SpawnDefaultPawnAtTransform(a2, wow);
}

__int64 (*OnAircraftEnteredDropZoneOG)(AFortGameModeAthena*);
__int64 (*OnAircraftExitedDropZoneOG)(__int64, __int64);
__int64 Gamemode::OnAircraftEnteredDropZone(AFortGameModeAthena* a1)
{
	for (size_t i = 0; i < SpawnedBots.size(); i++)
	{
		SpawnedBots[i]->State = EBotState::InBus;
	}

	return OnAircraftEnteredDropZoneOG(a1);
}

__int64 Gamemode::OnAircraftExitedDropZone(__int64 a1, AFortAthenaAircraft* a2)
{
	for (size_t i = 0; i < SpawnedBots.size(); i++)
	{
		SpawnedBots[i]->State = EBotState::Landed;
		SpawnedBots[i]->ForceJump(a2);
	}
	
	if (IsDadBro)
	{
		AFortAthenaMutator_DadBro* Wow = (AFortAthenaMutator_DadBro*)((AFortGameStateAthena*)UWorld::GetWorld()->GameState)->GetMutatorByClass(UWorld::GetWorld()->AuthorityGameMode, AFortAthenaMutator_DadBro::StaticClass());
		Wow->DadBroSpawnLocation.Z = -193.048096f;
		AFortAIPawn* Real = Utils::SpawnActor<AFortAIPawn>(Wow->DadBroSpawnLocation, {}, nullptr, Utils::StaticLoadObject<UClass>("/Game/Athena/DADBRO/DADBRO_Pawn.DADBRO_Pawn_C"), ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		Wow->DadBroPawn = Real;
		Wow->DadBroCodeState = EDadBroState::Active;
		Wow->OnRep_DadBroPawn();
		Wow->OnRep_DadBroCodeState();
	}

	return OnAircraftExitedDropZoneOG(a1, (__int64)a2);
}

typedef void (*EnsureTablesFn)(void*);
static EnsureTablesFn EnsureTablesOG = nullptr;
static void EnsureTablesGuard(void* Obj)
{
	if (Obj && !*(void**)((char*)Obj + 0x300))
	{
		Utils::Log("DT: null LootTierData - skipping unsafe native UI lookup");
		return;
	}
	EnsureTablesOG(Obj);
}

static void StwHookCheck(const char* Name, MH_STATUS St)
{
	if (St == MH_OK)
		return;
	Utils::Log(std::string("HOOK: ") + Name + " failed status=" + std::to_string((int)St) + " " + MH_StatusToString(St));
}

static void StwPatchBytes(unsigned long long Rva, const unsigned char* Bytes, int Count)
{
	void* P = (void*)(__int64(GetModuleHandleW(0)) + Rva);
	DWORD Old = 0;
	if (!VirtualProtect(P, Count, PAGE_EXECUTE_READWRITE, &Old))
	{
		Utils::Log("PATCH: protect failed");
		return;
	}
	memcpy(P, Bytes, Count);
	VirtualProtect(P, Count, Old, &Old);
	FlushInstructionCache(GetCurrentProcess(), P, Count);
	Utils::Log("PATCH: ok");
}

static bool StwHeadless()
{
	static int Cached = -1;
	if (Cached < 0)
	{
		const wchar_t* Cmd = GetCommandLineW();
		Cached = (Cmd && std::wcsstr(Cmd, L"-nullrhi")) ? 1 : 0;
	}
	return Cached == 1;
}

static void (*InitializeUIOG)(void*) = nullptr;

static void InitializeUIHook(void* Self)
{
	int* Num = (int*)((char*)Self + 0x40);
	int Saved = Num ? *Num : 0;
	if (Saved > 0 && StwHeadless())
	{
		*Num = 0;
		if (InitializeUIOG)
			InitializeUIOG(Self);
		*Num = Saved;
		Utils::Log("UI: headless UI init skipped, players restored=" + std::to_string(Saved));
		return;
	}
	if (InitializeUIOG)
		InitializeUIOG(Self);
}

static void (*StwLobbyLoginOG)(void*, void*, void*, void*, void*) = nullptr;
static int StwLobbyLoginCount = 0;

static std::string StwHex(unsigned long long Value)
{
	char Buf[32];
	snprintf(Buf, sizeof(Buf), "0x%llX", Value);
	return std::string(Buf);
}

static std::string StwRvaOf(void* P)
{
	__int64 Off = __int64(P) - __int64(GetModuleHandleW(0));
	if (Off < 0 || Off > 0x84A0000)
		return "out";
	return StwHex((unsigned long long)Off);
}

static std::string StwObjName(void* P)
{
	if (!P || IsBadReadPtr(P, 0x30))
		return "null";
	void* VT = *(void**)P;
	__int64 Off = __int64(VT) - __int64(GetModuleHandleW(0));
	if (Off < 0 || Off > 0x84A0000)
		return "notobj";
	return ((SDK::UObject*)P)->GetFullName();
}

static unsigned long long StwReadQ(void* P, int Off)
{
	if (!P || IsBadReadPtr((char*)P + Off, 8))
		return 0;
	return *(unsigned long long*)((char*)P + Off);
}

static int StwReadI(void* P, int Off)
{
	if (!P || IsBadReadPtr((char*)P + Off, 4))
		return -1;
	return *(int*)((char*)P + Off);
}

static std::string StwDumpArg(const char* Tag, void* P)
{
	std::string S = std::string(Tag) + "=" + StwHex((unsigned long long)P);
	if (!P || IsBadReadPtr(P, 0x18))
		return S + " bad";
	unsigned long long Q0 = *(unsigned long long*)P;
	unsigned long long Q1 = *(unsigned long long*)((char*)P + 8);
	int Num = (int)(Q1 & 0xFFFFFFFF);
	int Max = (int)(Q1 >> 32);
	S += " q0=" + StwHex(Q0) + " num=" + std::to_string(Num) + " max=" + std::to_string(Max);
	if (Q0 > 0x10000 && Num > 0 && Num < 0x2000 && Max >= Num && !IsBadReadPtr((void*)Q0, Num * 2 + 2))
	{
		std::wstring W((const wchar_t*)Q0, (size_t)Num);
		bool Ascii = true;
		for (size_t i = 0; i < W.size(); i++)
			if (W[i] < 0x20 || W[i] > 0x7E)
				Ascii = false;
		if (Ascii)
			S += " str=[" + std::string(W.begin(), W.end()) + "]";
	}
	return S;
}

static std::string StwWide(const wchar_t* P, int Cap)
{
	if (!P || IsBadReadPtr(P, 2))
		return "?";
	std::string S;
	for (int i = 0; i < Cap; i++)
	{
		if (IsBadReadPtr(P + i, 2))
			return S + "<bad>";
		wchar_t C = P[i];
		if (!C)
			break;
		S += (C >= 0x20 && C < 0x7F) ? (char)C : '?';
	}
	return S;
}

static std::string StwWideHex(const wchar_t* P, int Cap)
{
	if (!P || IsBadReadPtr(P, 2))
		return "?";
	std::string S;
	char Buf[8];
	for (int i = 0; i < Cap; i++)
	{
		if (IsBadReadPtr(P + i, 2))
			break;
		wchar_t C = P[i];
		if (!C)
			break;
		snprintf(Buf, sizeof(Buf), "%04X", (unsigned)(unsigned short)C);
		S += Buf;
		S += ' ';
	}
	return S;
}

static volatile long StwLobbyGate = 0;
static int (*StwStricmpOG)(const wchar_t*, const wchar_t*) = nullptr;

static int StwStricmpHook(const wchar_t* A, const wchar_t* B)
{
	int R = StwStricmpOG ? StwStricmpOG(A, B) : 1;
	if (StwLobbyGate && A && B)
	{
		std::string SA = StwWide(A, 96);
		std::string SB = StwWide(B, 96);
		Utils::Log("LBC: r=" + std::to_string(R) + " srv=[" + SA + "] cli=[" + SB + "]");
	}
	return R;
}

static char (*StwGate658OG)(void*, void*, void*) = nullptr;
static void* (*StwGate678OG)(void*, void*, void*, void*) = nullptr;

static char StwGate658Hook(void* Self, void* A2, void* A3)
{
	char R = StwGate658OG ? StwGate658OG(Self, A2, A3) : 0;
	Utils::Log("LBG: g658 ret=" + std::to_string((int)R) + " a3=" + StwHex((unsigned long long)A3));
	return R;
}

static void* StwGate678Hook(void* Self, void* A2, void* A3, void* A4)
{
	void* R = StwGate678OG ? StwGate678OG(Self, A2, A3, A4) : nullptr;
	std::string St = "?";
	if (Self && !IsBadReadPtr(Self, 0x280))
		St = StwObjName((void*)StwReadQ(Self, 0x270));
	Utils::Log("LBG: g678 ret=" + StwHex((unsigned long long)R) + " " + StwObjName(R) + " a2=" + StwObjName(A2) + " a4=" + StwHex((unsigned long long)A4) + " st=" + St);
	return R;
}

static void* (*StwPsFactoryOG)(void*, void*, void*, void*) = nullptr;
static int StwPsFactoryCount = 0;

static void* StwPsFactoryHook(void* Host, void* Client, void* UniqueId, void* OutId)
{
	void* R = StwPsFactoryOG ? StwPsFactoryOG(Host, Client, UniqueId, OutId) : nullptr;
	if (StwPsFactoryCount++ < 6)
	{
		std::string St = "?";
		std::string Extra;
		if (Host && !IsBadReadPtr(Host, 0x280))
		{
			void* S = (void*)StwReadQ(Host, 0x270);
			St = StwObjName(S);
			if (S && !IsBadReadPtr(S, 0x360))
			{
				Extra = " f0=" + std::to_string(StwReadI(S, 0xF0) & 0xFF) + " s350=" + StwObjName((void*)StwReadQ(S, 0x350));
				Extra += " n348=" + std::to_string(StwReadI(S, 0x348)) + " cls=" + StwObjName((void*)StwReadQ(S, 0x220));
				unsigned long long SVT = StwReadQ(S, 0);
				if (SVT && !IsBadReadPtr((void*)SVT, 0x630))
				{
					void** SS = (void**)SVT;
					Extra += " s148=" + StwRvaOf(SS[0x148 / 8]) + " s620=" + StwRvaOf(SS[0x620 / 8]);
				}
			}
		}
		Utils::Log("LBF: state=" + St + Extra + " client=" + StwObjName(Client) + " ret=" + StwHex((unsigned long long)R) + " " + StwObjName(R));
	}
	return R;
}

static char (*StwAddPlayerOG)(void*, void*) = nullptr;
static int StwAddPlayerCount = 0;

static char StwAddPlayerHook(void* Session, void* UniqueId)
{
	char R = StwAddPlayerOG ? StwAddPlayerOG(Session, UniqueId) : 0;
	if (StwAddPlayerCount++ < 4)
	{
		void* BH = (void*)StwReadQ(Session, 0x288);
		void* St = (void*)StwReadQ(BH, 0x240);
		std::string Info = "beacon=" + StwObjName(BH) + " state=" + StwObjName(St);
		if (St)
			Info += " consumed=" + std::to_string(StwReadI(St, 0x30)) +
				" maxres=" + std::to_string(StwReadI(St, 0x34)) +
				" nres=" + std::to_string(StwReadI(St, 0x60)) +
				" resdata=" + StwHex(StwReadQ(St, 0x58));
		Utils::Log("LBP: sess=" + StwObjName(Session) + " " + Info + " uid=" + StwHex((unsigned long long)UniqueId) + " ret=" + std::to_string((int)R));
	}
	return R ? R : 1;
}

static void (*StwKickOG)(void*, void*, void*) = nullptr;

static void StwKickHook(void* Host, void* Client, void* Reason)
{
	Utils::Log("LBK: kick host=" + StwObjName(Host) + " client=" + StwObjName(Client) + " reason=" + StwHex((unsigned long long)Reason));
	if (StwKickOG)
		StwKickOG(Host, Client, Reason);
}

static int StwSpawnGuard = 0;
static void* (*StwSpawnActorOG)(void*, void*, void*, void*, void*, void*) = nullptr;

static void* StwSpawnActorHook(void* World, void* Class, void* Loc, void* Rot, void* P5, void* P6)
{
	void* R = StwSpawnActorOG ? StwSpawnActorOG(World, Class, Loc, Rot, P5, P6) : nullptr;
	if (StwSpawnGuard)
		Utils::Log("LBSA: world=" + StwObjName(World) + " class=" + StwObjName(Class) + " p5=" + StwHex((unsigned long long)P5) + " p6=" + StwHex((unsigned long long)P6) + " ret=" + StwHex((unsigned long long)R) + " " + StwObjName(R));
	return R;
}

static void (*StwStartLobbyOG)(void*) = nullptr;

static void StwStartLobbyHook(void* State)
{
	Utils::Log("LBT: StartLobby state=" + StwObjName(State) + " f0=" + std::to_string(StwReadI(State, 0xF0) & 0xFF) + " started=" + std::to_string(StwReadI(State, 0x230) & 0xFF));
	if (StwStartLobbyOG)
		StwStartLobbyOG(State);
}

static void* (*StwPsSpawnOG)(void*, void*, void*) = nullptr;
static int StwPsSpawnCount = 0;

static void* StwPsSpawnHook(void* Self, void* A2, void* Client)
{
	void* R = nullptr;
	StwSpawnGuard = 1;
	if (StwPsSpawnOG)
		R = StwPsSpawnOG(Self, A2, Client);
	StwSpawnGuard = 0;
	if (StwPsSpawnCount++ < 6)
	{
		std::string Cls = "?";
		std::string W = "?";
		std::string Extra;
		if (Self && !IsBadReadPtr(Self, 0x228))
		{
			void* C = (void*)StwReadQ(Self, 0x220);
			Cls = StwObjName(C);
			Extra = " f0=" + std::to_string(StwReadI(Self, 0xF0) & 0xFF) + " c38=" + StwHex(StwReadQ(C, 0x38)) + " c30=" + StwHex(StwReadQ(C, 0x30));
			unsigned long long VT = StwReadQ(Self, 0);
			if (VT && !IsBadReadPtr((void*)VT, 0x150))
			{
				void* GW = ((void**)VT)[0x148 / 8];
				if (GW && !IsBadReadPtr(GW, 8))
					W = StwObjName(((void* (*)(void*))GW)(Self));
			}
		}
		Utils::Log("LBS: cls=" + Cls + Extra + " world=" + W + " uid=" + StwHex((unsigned long long)A2) + "/" + StwHex((unsigned long long)Client) + " ret=" + StwHex((unsigned long long)R) + " " + StwObjName(R));
	}
	if (R && Self && !IsBadReadPtr(Self, 0x360))
	{
		*(float*)((char*)Self + 0x234) = 4.0f;
		std::string S618 = "?";
		std::string S370 = "?";
		unsigned long long VT = StwReadQ(Self, 0);
		if (VT && !IsBadReadPtr((void*)VT, 0x620))
		{
			S618 = StwRvaOf(((void**)VT)[0x618 / 8]);
			S370 = StwRvaOf(((void**)VT)[0x370 / 8]);
		}
		Utils::Log("LBSW: wait forced to 4.0 state=" + StwObjName(Self) +
			" max=" + std::to_string(StwReadI(Self, 0x218)) +
			" started=" + std::to_string(StwReadI(Self, 0x230) & 0xFF) +
			" s618=" + S618 + " s370=" + S370);
	}
	return R;
}

static void (*StwLoginDoneOG)(void*, void*, char) = nullptr;
static void* StwLobbyHostRef = nullptr;
static void* StwLobbyClientRef = nullptr;
static void* StwLobbyStateRef = nullptr;
static unsigned long long StwLobbyJoinAt = 0;
static int StwLobbyJoinStage = 0;
static int StwLobbyJoinTry = 0;

static void StwLobbyJoinPump()
{
	if (!StwLobbyJoinStage || !StwLobbyClientRef)
		return;
	if (GetTickCount64() < StwLobbyJoinAt)
		return;
	void* St = StwLobbyStateRef;
	if (St && !IsBadReadPtr(St, 0x360))
	{
		if (!(StwReadI(St, 0x230) & 0xFF) && StwStartLobbyOG)
		{
			StwStartLobbyOG(St);
			Utils::Log("LBJ: StartLobby forced started=" + std::to_string(StwReadI(St, 0x230) & 0xFF));
		}
	}
	if (StwLobbyJoinStage == 1)
	{
		std::string Info = " logged=" + std::to_string(StwReadI(StwLobbyClientRef, 0x2A8) & 0xFF) +
			" joinState=" + std::to_string(StwReadI(StwLobbyClientRef, 0x2A9) & 0xFF) +
			" f300=" + StwObjName((void*)StwReadQ(StwLobbyClientRef, 0x300)) +
			" n308=" + std::to_string(StwReadI(StwLobbyClientRef, 0x308)) +
			" f310=" + StwObjName((void*)StwReadQ(StwLobbyClientRef, 0x310)) +
			" n318=" + std::to_string(StwReadI(StwLobbyClientRef, 0x318));
		Utils::Log("LBJ: armed" + Info + " client=" + StwObjName(StwLobbyClientRef));
		StwLobbyJoinStage = 2;
		StwLobbyJoinAt = GetTickCount64() + 15000;
		return;
	}
	if (StwLobbyJoinStage == 2)
	{
		if (GetTickCount64() >= StwLobbyJoinAt)
		{
			Utils::Log("LBJ: no ServerNotifyJoiningServer from client");
			StwLobbyJoinStage = 0;
		}
		return;
	}
}

static void StwLoginDoneHook(void* Client, void* UniqueId, char Success)
{
	std::string Ps = "null";
	if (Client && !IsBadReadPtr(Client, 0x2B0))
		Ps = StwObjName((void*)StwReadQ(Client, 0x2A0));
	Utils::Log("LBD: ok=" + std::to_string((int)Success) + " client=" + StwObjName(Client) + " ps=" + Ps);
	if (StwLoginDoneOG)
		StwLoginDoneOG(Client, UniqueId, Success);
	if (Success && Client && !StwLobbyJoinStage)
	{
		StwLobbyClientRef = Client;
		StwLobbyStateRef = StwLobbyHostRef ? (void*)StwReadQ(StwLobbyHostRef, 0x270) : nullptr;
		StwLobbyJoinStage = 1;
		StwLobbyJoinTry = 0;
		StwLobbyJoinAt = GetTickCount64() + 1500;
		Utils::Log("LBJ: queued client=" + StwObjName(Client) + " state=" + StwObjName(StwLobbyStateRef));
	}
}

static void StwLobbyLoginHook(void* Host, void* Client, void* A3, void* A4, void* A5)
{
	StwLobbyHostRef = Host;
	if (StwLobbyLoginCount++ < 6 && Host && !IsBadReadPtr(Host, 0x300))
	{
		Utils::Log("LB: host=" + StwObjName(Host) + " client=" + StwObjName(Client));
		Utils::Log("LB: f230=" + StwHex(StwReadQ(Host, 0x230)) + " n238=" + std::to_string(StwReadI(Host, 0x238)) + " f240=" + StwHex(StwReadQ(Host, 0x240)) + " state270=" + StwObjName((void*)StwReadQ(Host, 0x270)));
		Utils::Log("LB: f2d0=" + StwHex(StwReadQ(Host, 0x2D0)) + " n2d8=" + std::to_string(StwReadI(Host, 0x2D8)));
		void* St = (void*)StwReadQ(Host, 0x270);
		if (St && !IsBadReadPtr(St, 0x360))
			Utils::Log("LB: state max=" + std::to_string(StwReadI(St, 0x218)) + " started=" + std::to_string(StwReadI(St, 0x230)) + " wait=" + std::to_string(StwReadI(St, 0x234)) + " cls=" + StwObjName((void*)StwReadQ(St, 0x220)) + " p238=" + StwHex(StwReadQ(St, 0x238)));
		unsigned long long VT = StwReadQ(Host, 0);
		if (VT && !IsBadReadPtr((void*)VT, 0x760))
		{
			void** Slots = (void**)VT;
			Utils::Log("LB: s148=" + StwRvaOf(Slots[0x148 / 8]) + " s610=" + StwRvaOf(Slots[0x610 / 8]) + " s620=" + StwRvaOf(Slots[0x620 / 8]) + " s658=" + StwRvaOf(Slots[0x658 / 8]) + " s660=" + StwRvaOf(Slots[0x660 / 8]) + " s678=" + StwRvaOf(Slots[0x678 / 8]) + " s740=" + StwRvaOf(Slots[0x740 / 8]));
		}
		std::string Hx;
		for (int O = 0x218; O < 0x280; O += 8)
		{
			char Buf[24];
			sprintf_s(Buf, "%llX ", StwReadQ(Host, O));
			Hx += Buf;
		}
		Utils::Log("LB: mem218=" + Hx);
		Utils::Log("LB: " + StwDumpArg("a3", A3) + " " + StwDumpArg("a4", A4));
		Utils::Log("LB: " + StwDumpArg("a5", A5));
		Utils::Log("LB: base=" + StwHex((unsigned long long)GetModuleHandleW(0)) + " a3hex=" + StwWideHex((const wchar_t*)StwReadQ(A3, 0), 40));
		if (Client && !IsBadReadPtr(Client, 0x2E0))
			Utils::Log("LB: client 2a0=" + StwObjName((void*)StwReadQ(Client, 0x2A0)) + " b2a8=" + std::to_string(StwReadI(Client, 0x2A8)) + " f298=" + StwHex(StwReadQ(Client, 0x298)));
	}
	StwLobbyGate = 1;
	if (StwLobbyLoginOG)
		StwLobbyLoginOG(Host, Client, A3, A4, A5);
	StwLobbyGate = 0;
}

static void (*StwLobbyAuthOG)(void*, void*, void*) = nullptr;
static int StwLobbyAuthCount = 0;

static void StwLobbyAuthHook(void* Out, void* World, void* X)
{
	if (StwLobbyAuthOG)
		StwLobbyAuthOG(Out, World, X);
	if (StwLobbyAuthCount++ < 6 && Out && !IsBadReadPtr(Out, 0x10))
		Utils::Log("LBA: world=" + StwObjName(World) + " x=" + StwHex((unsigned long long)X) + " netid=" + StwHex(StwReadQ(Out, 0)) + " ctl=" + StwHex(StwReadQ(Out, 8)));
}

static void StwValidateAccept(void* Context, void* Stack, void* Result)
{
	if (Result)
		*(bool*)Result = true;
}

static bool StwCheatRpcPatched = false;
static int StwCheatRpcTries = 0;
static unsigned long long StwCheatRpcNext = 0;

static bool StwAllowLobbyCheatRpc()
{
	if (StwCheatRpcPatched)
		return true;
	const unsigned long long Now = GetTickCount64();
	if (Now < StwCheatRpcNext)
		return false;
	StwCheatRpcNext = Now + 2000;
	StwCheatRpcTries++;
	static const char* Names[] = { "FortLobbyBeaconClientPvE", "FortLobbyBeaconClient", "LobbyBeaconClient" };
	for (int i = 0; i < 3; i++)
	{
		UClass* Cls = UObject::FindClassFast(Names[i]);
		if (!Cls)
			continue;
		UFunction* Fn = Misc::FindFunction(Cls, "ServerCheat_Validate");
		if (!Fn)
			continue;
		void* Old = (void*)Fn->ExecFunction;
		Fn->ExecFunction = &StwValidateAccept;
		StwCheatRpcPatched = true;
		Utils::Log(std::string("SCV: ServerCheat_Validate accepted on ") + Names[i] +
			" fn=" + StwHex((unsigned long long)Fn) + " old=" + StwRvaOf(Old) +
			" try=" + std::to_string(StwCheatRpcTries));
		return true;
	}
	if (StwCheatRpcTries == 8)
		Utils::Log("SCV: lobby beacon client class still absent, retrying every 2s");
	return false;
}

void Gamemode::InitHooks()
{
	static auto Base = __int64(GetModuleHandleW(0));
	Utils::Log("Initializing Gamemode Hooks...");

	if (IsSTW)
	{
		StwAllowLobbyCheatRpc();
		StwHookCheck("LobbyProcessLogin", MH_CreateHook((LPVOID)(Base + 0xB20390), (LPVOID)StwLobbyLoginHook, (LPVOID*)&StwLobbyLoginOG));
		StwHookCheck("LobbyAuthNetId", MH_CreateHook((LPVOID)(Base + 0xB1E6B0), (LPVOID)StwLobbyAuthHook, (LPVOID*)&StwLobbyAuthOG));
		StwHookCheck("LobbyStricmp", MH_CreateHook((LPVOID)(Base + 0x258B240), (LPVOID)StwStricmpHook, (LPVOID*)&StwStricmpOG));
		StwHookCheck("LobbyGate658", MH_CreateHook((LPVOID)(Base + 0x1C7A3C0), (LPVOID)StwGate658Hook, (LPVOID*)&StwGate658OG));
		StwHookCheck("LobbyGate678", MH_CreateHook((LPVOID)(Base + 0x1C60620), (LPVOID)StwGate678Hook, (LPVOID*)&StwGate678OG));
		StwHookCheck("LobbyLoginDone", MH_CreateHook((LPVOID)(Base + 0xB269B0), (LPVOID)StwLoginDoneHook, (LPVOID*)&StwLoginDoneOG));
		StwHookCheck("LobbyPsFactory", MH_CreateHook((LPVOID)(Base + 0xB1E7B0), (LPVOID)StwPsFactoryHook, (LPVOID*)&StwPsFactoryOG));
		StwHookCheck("LobbyPsSpawn", MH_CreateHook((LPVOID)(Base + 0xB1DBC0), (LPVOID)StwPsSpawnHook, (LPVOID*)&StwPsSpawnOG));
		StwHookCheck("LobbyAddPlayer", MH_CreateHook((LPVOID)(Base + 0x1C1F620), (LPVOID)StwAddPlayerHook, (LPVOID*)&StwAddPlayerOG));
		StwHookCheck("LobbyKick", MH_CreateHook((LPVOID)(Base + 0x1C27A00), (LPVOID)StwKickHook, (LPVOID*)&StwKickOG));
		StwHookCheck("LobbyStart", MH_CreateHook((LPVOID)(Base + 0xB214B0), (LPVOID)StwStartLobbyHook, (LPVOID*)&StwStartLobbyOG));
		StwHookCheck("LobbySpawnActor", MH_CreateHook((LPVOID)(Base + 0x37E6060), (LPVOID)StwSpawnActorHook, (LPVOID*)&StwSpawnActorOG));
		{
			static const unsigned char StwNop2[2] = { 0x90, 0x90 };
			static const unsigned char StwNop6[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
			static const unsigned char StwJmp2[2] = { 0xEB, 0x02 };
			static const unsigned char StwJmpResv[6] = { 0xE9, 0xA3, 0x00, 0x00, 0x00, 0x90 };
			StwPatchBytes(0xB205BB, StwNop2, 2);
			StwPatchBytes(0xB205DE, StwNop6, 6);
			StwPatchBytes(0xB20640, StwNop6, 6);
			StwPatchBytes(0xB1EBAE, StwNop6, 6);
			StwPatchBytes(0xB1DC80, StwJmp2, 2);
			StwPatchBytes(0x1C30C70, StwJmpResv, 6);
		}
	}
	StwHookCheck("InitializeUI", MH_CreateHook((LPVOID)(Base + 0x197CB20), (LPVOID)InitializeUIHook, (LPVOID*)&InitializeUIOG));
	StwHookCheck("ReadyToStartMatch", MH_CreateHook((LPVOID)(Base + 0x1540390), Gamemode::ReadyToStartMatch, (LPVOID*)&ReadyToStartMatchOG));
	StwHookCheck("SpawnDefaultPawnFor", MH_CreateHook((LPVOID)(Base + 0x154A770), Gamemode::SpawnDefaultPawnFor, nullptr));
	StwHookCheck("OnAircraftEnteredDropZone", MH_CreateHook((LPVOID)(Base + 0x15353E0), Gamemode::OnAircraftEnteredDropZone, (LPVOID*)&OnAircraftEnteredDropZoneOG));
	StwHookCheck("OnAircraftExitedDropZone", MH_CreateHook((LPVOID)(Base + 0x1535480), Gamemode::OnAircraftExitedDropZone, (LPVOID*)&OnAircraftExitedDropZoneOG));
	StwHookCheck("EnsureTablesGuard", MH_CreateHook((LPVOID)(Base + 0x44FF870), EnsureTablesGuard, (LPVOID*)&EnsureTablesOG));
}

static bool StwMissionPicked = false;

static std::string StwNarrow(const wchar_t* W)
{
	if (!W)
		return "-";
	std::wstring Tmp(W);
	return std::string(Tmp.begin(), Tmp.end());
}

static void StwSelectMission()
{
	if (StwMissionPicked)
		return;
	StwMissionPicked = true;

	StwMissionIndex = 0;
	StwMissionGen[0] = 0;
	StwTileIndex = 0;

	FILE* F = nullptr;
	if (fopen_s(&F, "C:\\Users\\10\\Downloads\\Fortnite11.31GameServer\\stw_mission.txt", "r") == 0 && F)
	{
		char Line[512];
		while (fgets(Line, sizeof(Line), F))
		{
			std::string S(Line);
			while (!S.empty() && (S.back() == '\n' || S.back() == '\r' || S.back() == ' ' || S.back() == '\t'))
				S.pop_back();
			size_t Start = S.find_first_not_of(" \t");
			if (Start == std::string::npos)
				continue;
			S = S.substr(Start);
			if (S[0] == '#' || S[0] == ';')
				continue;
			size_t Eq = S.find('=');
			if (Eq == std::string::npos)
				continue;
			std::string Key = S.substr(0, Eq);
			std::string Val = S.substr(Eq + 1);
			while (!Key.empty() && (Key.back() == ' ' || Key.back() == '\t'))
				Key.pop_back();
			while (!Val.empty() && (Val.front() == ' ' || Val.front() == '\t'))
				Val.erase(Val.begin());
			if (Val.empty())
				continue;
			std::wstring W(Val.begin(), Val.end());
			if (Key == "index")
			{
				int Idx = atoi(Val.c_str());
				if (Val.find_first_not_of("0123456789") == std::string::npos && Idx >= 0 && Idx < StwMissionCount)
					StwMissionIndex = Idx;
				else
					for (int i = 0; i < StwMissionCount; i++)
						if (W == StwMissionList[i].Name)
							StwMissionIndex = i;
			}
			else if (Key == "theater")
				wcsncpy_s(StwTheaterId, W.c_str(), _TRUNCATE);
			else if (Key == "missiongen")
				wcsncpy_s(StwMissionGen, W.c_str(), _TRUNCATE);
			else if (Key == "tile")
				StwTileIndex = atoi(Val.c_str());
			else if (Key == "gadgets")
				StwGadgetsEnabled = atoi(Val.c_str()) != 0;
		}
		fclose(F);
	}
	else
	{
		fopen_s(&F, "C:\\Users\\10\\Downloads\\Fortnite11.31GameServer\\stw_mission.txt", "w");
		if (F)
		{
			fprintf(F, "# index 0=outpost_stonewood 1=stonewood_forest 2=stonewood_grassland\n");
			fprintf(F, "# 3=stonewood_industrial 4=stonewood_suburban 5=stonewood_urban\n");
			fprintf(F, "# 6..10=plankerton 11..14=canny 15=twine_outpost\n");
			fprintf(F, "index=0\n");
			fprintf(F, "theater=33A2311D4AE64B361CCE27BC9F313C8B\n");
			fprintf(F, "tile=0\n");
			fprintf(F, "gadgets=0\n");
			fclose(F);
		}
	}

	StwMap = StwMissionList[StwMissionIndex].Map;
	StwGameMode = StwMissionList[StwMissionIndex].GameMode;

	std::string Table;
	for (int i = 0; i < StwMissionCount; i++)
		Table += " " + std::to_string(i) + "=" + StwNarrow(StwMissionList[i].Name);
	Utils::Log("STWM: mission table" + Table);
	std::wstring TW(StwTheaterId);
	std::wstring GW(StwMissionGen);
	std::string TheaterNarrow(TW.begin(), TW.end());
	std::string GenNarrow(GW.begin(), GW.end());
	Utils::Log("STWM: picked index=" + std::to_string(StwMissionIndex) +
		" map=" + StwNarrow(StwMissionList[StwMissionIndex].Map) +
		" mode=" + StwNarrow(StwMissionList[StwMissionIndex].GameMode) +
		" theater=" + TheaterNarrow +
		" gen=" + GenNarrow +
		" tile=" + std::to_string(StwTileIndex));
}

static void StwPushMissionToBeacon()
{
	auto World = Utils::GetWorld();
	if (!World)
		return;
	auto GS = (AFortGameState*)World->GameState;
	if (!GS || !GS->IsA(AFortGameState::StaticClass()))
		return;
	auto GM = (AGameModeBase*)World->AuthorityGameMode;
	auto Session = GM ? GM->GameSession : nullptr;
	if (!Session)
		return;
	void* LobbyHost = *(void**)((char*)Session + 0x290);
	if (!LobbyHost || IsBadReadPtr(LobbyHost, 0x280))
		return;
	void* State = *(void**)((char*)LobbyHost + 0x270);
	if (!State || IsBadReadPtr(State, 0x400))
		return;

	FString* GenPath = (FString*)((char*)State + 0x3C8);
	*(bool*)((char*)State + 0x3C0) = true;
	*(int*)((char*)State + 0x3C4) = 50;
	*(uint8*)((char*)State + 0x3E0) = 0;
	if (wcslen(StwMissionGen) > 0)
	{
		*GenPath = FString(StwMissionGen);
		((AFortLobbyBeaconState*)State)->OnRep_MissionGeneratorClassPath();
	}
	Utils::Log("STWM: beacon gen=" + GenPath->ToString() +
		" paused=" + std::to_string(*(bool*)((char*)State + 0x3C0)) +
		" level=" + std::to_string(*(int*)((char*)State + 0x3C4)) +
		" cached=" + (*(void**)((char*)State + 0x3D8) ? "Y" : "N"));
}

static void StwReadBeaconMission()
{
	auto World = Utils::GetWorld();
	if (!World)
		return;
	auto GM = (AGameModeBase*)World->AuthorityGameMode;
	auto Session = GM ? GM->GameSession : nullptr;
	if (!Session)
	{
		Utils::Log("STWM: no session, mission stays local");
		return;
	}
	void* LobbyHost = *(void**)((char*)Session + 0x290);
	if (!LobbyHost || IsBadReadPtr(LobbyHost, 0x280))
	{
		Utils::Log("STWM: no lobby host");
		return;
	}
	void* State = *(void**)((char*)LobbyHost + 0x270);
	if (!State || IsBadReadPtr(State, 0x400))
	{
		Utils::Log("STWM: no lobby state");
		return;
	}
	FString* GenPath = (FString*)((char*)State + 0x3C8);
	std::wstring Gen = GenPath->IsValid() ? GenPath->ToWString() : L"";
	std::string G(Gen.begin(), Gen.end());
	Utils::Log("STWM: beacon gen=" + (G.empty() ? std::string("-") : G));
	if (!Gen.empty() && Gen != L"None")
		wcsncpy_s(StwMissionGen, Gen.c_str(), _TRUNCATE);
}

static void StwResolveMissionMap()
{
	if (wcslen(StwMissionGen) == 0)
	{
		Utils::Log("STWM: no beacon generator, keeping " + StwNarrow(StwMap));
		return;
	}
	Utils::Log("STWM: beacon generator=" + StwNarrow(StwMissionGen) +
		" ignored, mission comes from stw_mission.txt");
}

void Gamemode::StartStwTravel()
{
	if (!StwTravelRequested)
		return;
	StwTravelRequested = false;
	StwMissionPicked = false;
	StwSelectMission();
	StwReadBeaconMission();
	StwResolveMissionMap();
	auto World = Utils::GetWorld();
	if (!World)
	{
		StwTravelRequested = true;
		Utils::Log("STW: travel world unavailable");
		return;
	}
	if (auto LoadingScreen = GetStwLoadingScreen())
	{
		bool WasShowing = *(bool*)((char*)LoadingScreen + 0x40);
		if (WasShowing)
			HidePlayerLoadingScreen(LoadingScreen);
		ShowPlayerLoadingScreen(LoadingScreen);
		bool IsShowing = *(bool*)((char*)LoadingScreen + 0x40);
		Utils::Log("STW: native loading screen show was=" + std::to_string(WasShowing) + " now=" + std::to_string(IsShowing));
	}
	else
	{
		Utils::Log("STW: native loading screen unavailable");
	}
	Utils::Log("STW: game-thread travel start");
	StwPushMissionToBeacon();
	std::wstring Cmd = std::wstring(L"open ") + StwMap + L"?game=" + StwGameMode;
	Utils::Log("STW: game-thread open " + std::string(Cmd.begin(), Cmd.end()));
	UKismetSystemLibrary::GetDefaultObj()->ExecuteConsoleCommand(World, FString(Cmd.c_str()), nullptr);
}

static void StwListMissionGenerators()
{
	static bool Done = false;
	if (Done)
		return;
	Done = true;
	UClass* Meta = UClass::StaticClass();
	UClass* Base = UFortMissionGenerator::StaticClass();
	if (!Meta || !Base)
		return;
	std::string Line;
	int Found = 0;
	int Total = UObject::GObjects->Num();
	for (int i = 0; i < Total && Found < 64; i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (!Obj || !Obj->Class || Obj->Class != Meta)
			continue;
		auto C = (UClass*)Obj;
		UObject* CDO = C->DefaultObject;
		if (!CDO || !CDO->IsA(Base))
			continue;
		std::string Full = C->GetFullName();
		size_t Sp = Full.find(' ');
		std::string Path = Sp == std::string::npos ? Full : Full.substr(Sp + 1);
		if (Path.rfind("Default__", 0) == 0 || Path.find("SK_") == 0)
			continue;
		Line += Path + " ";
		Found++;
	}
	Utils::Log("STWGEN: generators=" + std::to_string(Found) + " " + Line);
}

static void StwApplyMissionGenerator(UWorld* World)
{
	auto GSZ = (AFortGameStateZone*)World->GameState;
	if (!GSZ)
	{
		Utils::Log("STWGEN: no game state zone");
		return;
	}
	if (wcslen(StwMissionGen) == 0)
	{
		Utils::Log("STWGEN: no missiongen configured");
		return;
	}
	auto K = UKismetStringLibrary::GetDefaultObj();
	GSZ->MissionGeneratorClass.ObjectID.AssetPathName = K->Conv_StringToName(FString(StwMissionGen));
	GSZ->OnRep_MissionGenerator();
	Utils::Log("STWGEN: applied " + StwNarrow(StwMissionGen) +
		" resolved=" + (GSZ->MissionGeneratorClass.Get() ? "1" : "0"));
}

static void StwZoneFix(UWorld* World)
{
	auto K = UKismetStringLibrary::GetDefaultObj();
	auto GS = (AFortGameState*)World->GameState;
	auto WM = GS ? GS->WorldManager : nullptr;
	if (!WM)
	{
		Utils::Log("STWZ: no world manager");
		return;
	}
	auto WR = WM->CurrentWorldRecord;
	std::string Theme = WR ? K->Conv_NameToString(WR->ZoneInstanceInfo.ZoneThemeClass.ObjectID.AssetPathName).ToString() : "-";
	Utils::Log("STWZ: wmState=" + std::to_string((int)WM->WorldManagerState) + " construct=" + std::to_string((int)WM->bConstructTileWorld) +
		" worldRec=" + (WR ? WR->GetName() : std::string("null")) + " theme=" + Theme +
		" theater=" + (WR ? WR->ZoneInstanceInfo.TheaterId.ToString() : std::string("-")) +
		" worldId=" + (WR ? WR->ZoneInstanceInfo.WorldId.ToString() : std::string("-")) +
		" tile=" + (WR ? std::to_string(WR->ZoneInstanceInfo.TileIndex) : std::string("-")));
	StwListMissionGenerators();
	StwApplyMissionGenerator(World);
	const bool IsOutpost = wcsstr(StwMap, L"Outpost") != nullptr;
	if (WR && !IsOutpost)
	{
		if (wcslen(StwTheaterId) > 0)
			WR->ZoneInstanceInfo.TheaterId = FString(StwTheaterId);
		WR->ZoneInstanceInfo.TileIndex = StwTileIndex;
		Utils::Log("STWZ: mission theater=" + WR->ZoneInstanceInfo.TheaterId.ToString() +
			" tile=" + std::to_string(WR->ZoneInstanceInfo.TileIndex));
	}
	if (WR && IsOutpost && (Theme.empty() || Theme == "None"))
	{
		WR->ZoneInstanceInfo.ZoneThemeClass.ObjectID.AssetPathName = K->Conv_StringToName(L"/Game/World/ZoneThemes/Outposts/BP_ZT_TheOutpost_PvE_01.BP_ZT_TheOutpost_PvE_01_C");
		Utils::Log("STWZ: set theme BP_ZT_TheOutpost_PvE_01");
	}

	ULevel* PL = World->PersistentLevel;
	if (PL)
	{
		std::unordered_map<std::string, int> Hist;
		for (int i = 0; i < PL->Actors.Num(); i++)
			if (PL->Actors[i])
				Hist[PL->Actors[i]->Class->GetName()]++;
		std::vector<std::pair<int, std::string>> Sorted;
		for (auto& H : Hist)
			Sorted.push_back({ H.second, H.first });
		std::sort(Sorted.rbegin(), Sorted.rend());
		std::string Line = "STWZ: actors=" + std::to_string(PL->Actors.Num()) + " top:";
		for (size_t i = 0; i < Sorted.size() && i < 25; i++)
			Line += " " + Sorted[i].second + "=" + std::to_string(Sorted[i].first);
		Utils::Log(Line);
	}
}

void Gamemode::StwTick()
{
	static bool Done = false;
	static bool Running = false;
	if (Done || Running || !Ready)
		return;
	Running = true;
	UWorld* World = Utils::GetWorld();
	if (!World || !World->AuthorityGameMode || !World->GameState)
	{
		Running = false;
		return;
	}
	AGameModeBase* GM = World->AuthorityGameMode;
	if (!GM->IsA(AFortGameModePvE::StaticClass()) && !GM->IsA(AFortGameModeOutpost::StaticClass()))
	{
		Running = false;
		return;
	}
	if (auto LoadingScreen = GetStwLoadingScreen())
	{
		HidePlayerLoadingScreen(LoadingScreen);
		Utils::Log("STW: native loading screen hide");
	}
	if (World->GameState->IsA(AFortGameState::StaticClass()))
	{
		auto GameState = (AFortGameState*)World->GameState;
		GameState->bShowLoadingScreenUntilAllLevelAreLoaded = true;
		Utils::Log("STW: loadingUntilAllLevels=" + std::to_string(GameState->bShowLoadingScreenUntilAllLevelAreLoaded));
	}
	if (auto UIContext = UFortGlobalUIContext::GetDefaultObj())
	{
		auto LoadingFunc = UFortGlobalUIContext::StaticClass()->GetFunction("FortGlobalUIContext", "IsCurrentlyShowingLoadingScreen");
		if (LoadingFunc)
		{
			bool Loading = false;
			auto Flags = LoadingFunc->FunctionFlags;
			LoadingFunc->FunctionFlags |= 0x400;
			UIContext->ProcessEvent(LoadingFunc, &Loading);
			LoadingFunc->FunctionFlags = Flags;
			Utils::Log("STW: loadingUI=" + std::to_string(Loading));
		}
	}
	if (auto Engine = Utils::GetEngine())
	{
		if (Engine->GameInstance)
		{
			std::string Line = "LOCAL: STW keep players=" + std::to_string(Engine->GameInstance->LocalPlayers.Num());
			for (int i = 0; i < Engine->GameInstance->LocalPlayers.Num(); i++)
			{
				auto LP = Engine->GameInstance->LocalPlayers[i];
				Line += " [" + std::to_string(i) + "]=" + (LP ? LP->GetName() : std::string("null"));
				if (LP)
					Line += " pc=" + (LP->PlayerController ? LP->PlayerController->GetName() : std::string("null"));
			}
			Utils::Log(Line);
		}
	}
	Done = true;
	((AFortGameMode*)GM)->bTheaterDataIsReady = true;
	((AFortGameMode*)GM)->bWorldIsReady = true;
	if (World->GameState->IsA(AFortGameStateOutpost::StaticClass()))
		((AFortGameStateOutpost*)World->GameState)->bOutpostDefenseActive = true;
	Utils::Log("STW: gm=" + GM->Class->GetName() + " gs=" + World->GameState->Class->GetName() + " world=" + World->GetName());
	StwZoneFix(World);
	auto Engine = Utils::GetEngine();
	FName Name = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(TEXT("GameNetDriver"));
	((AFortGameMode*)GM)->bEnableReplicationGraph = true;
	UNetDriver* Driver = CreateNetDriver(Engine, World, Name);
	if (!Driver)
	{
		Utils::Log("STW: CreateNetDriver failed");
		return;
	}
	Driver->World = World;
	Driver->NetDriverName = Name;
	
	FString Error;
	FURL InURL = FURL();
	InURL.Port = 7777;
	bool Ok = InitListen(Driver, World, InURL, true, Error);
	SetWorld(Driver, World);
	World->NetDriver = Driver;
	World->LevelCollections[0].NetDriver = Driver;
	World->LevelCollections[1].NetDriver = Driver;
	Utils::Log(std::string("STW: listen 7777 ") + (Ok ? "ok" : "failed"));
	Utils::Log(std::string("STW: replicationDriver=") + (Driver->ReplicationDriver ? Driver->ReplicationDriver->GetName() : std::string("NULL")));
	StwSetGameplayState(World, EFortGameplayState::EnteringZone, "zone ready");
	StwWorldReady = true;
}

template<typename TPath>
static UObject* StwLoadSoft(const TPath& P)
{
	std::string Path = UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(P.AssetPathName).ToString();
	if (Path.empty() || Path == "None")
		return nullptr;
	if (Path.find('.') == std::string::npos)
	{
		size_t Slash = Path.find_last_of('/');
		if (Slash == std::string::npos)
			return nullptr;
		Path = Path + "." + Path.substr(Slash + 1);
	}
	return Utils::StaticLoadObject<UObject>(Path);
}

static bool StwSafeProcessEvent(UObject* Obj, UFunction* Func, void* Parms)
{
	__try { Obj->ProcessEvent(Func, Parms); return true; }
	__except (1) { return false; }
}

static void StwWorldDiag(UWorld* World)
{
	auto GS = (AFortGameState*)World->GameState;
	auto WM = GS ? GS->WorldManager : nullptr;
	auto K = UKismetStringLibrary::GetDefaultObj();
	if (WM)
	{
		Utils::Log("STWW: construct=" + std::to_string((int)WM->bConstructTileWorld) + " streamBld=" + std::to_string((int)WM->bStreamInBuildings) +
			" tileMgr=" + (WM->TileManager ? WM->TileManager->GetName() : std::string("null")) +
			" size=" + std::to_string(WM->X_Size) + "x" + std::to_string(WM->Y_Size) + " maxTiles=" + std::to_string(WM->MaxTiles) +
			" rows=" + std::to_string(WM->Y.Num()) + " theme=" + (WM->Theme ? WM->Theme->GetFullName() : std::string("null")) +
			" pieTheme=" + (WM->ZoneThemeForPIE.Get() ? WM->ZoneThemeForPIE.Get()->GetName() : std::string("null")) +
			" worldRec=" + (WM->CurrentWorldRecord ? WM->CurrentWorldRecord->GetName() : std::string("null")) +
			" zoneRec=" + (WM->CurrentZoneRecord ? WM->CurrentZoneRecord->GetName() : std::string("null")) +
			" zoneIdx=" + std::to_string(WM->CurrentZoneIndex) + " missions=" + std::to_string((int)WM->bHasCreatedMissions));
		for (int i = 0; i < WM->StreamedLevels.Num(); i++)
			Utils::Log("STWW: wmLevel " + K->Conv_NameToString(WM->StreamedLevels[i].PackageName).ToString() + " state=" + std::to_string((int)WM->StreamedLevels[i].LevelState));
	}

	UObject* Reg = UAssetRegistryHelpers::GetAssetRegistry().GetObjectRef();
	UFunction* Func = UObject::FindObject<UFunction>("Function AssetRegistry.AssetRegistry.GetAssetsByClass");
	Utils::Log(std::string("STWA: reg=") + (Reg ? Reg->GetName() : "null") + " func=" + (Func ? "Y" : "N"));
	if (!Reg || !Func)
		return;
	struct { FName ClassName; TArray<FAssetData> OutAssetData; bool bSearchSubClasses; bool ReturnValue; uint8 Pad[6]; } P{};
	P.ClassName = K->Conv_StringToName(L"World");
	P.bSearchSubClasses = false;
	if (!StwSafeProcessEvent(Reg, Func, &P))
	{
		Utils::Log("STWA: query crashed");
		return;
	}
	int Shown = 0;
	for (int i = 0; i < P.OutAssetData.Num() && Shown < 200; i++)
	{
		std::string Pkg = K->Conv_NameToString(P.OutAssetData[i].PackageName).ToString();
		if (Pkg.find("/Game/Maps/Zones/") == std::string::npos)
			continue;
		if (Pkg.find("_Cine") != std::string::npos)
			continue;
		Utils::Log("STWA: " + Pkg);
		Shown++;
	}
	Utils::Log("STWA: worlds=" + std::to_string(P.OutAssetData.Num()) + " shown=" + std::to_string(Shown));
}

static bool StwHasGroundDest = false;
static FVector StwGroundDest{};

static bool StwTraceGroundZ(UWorld* World, float X, float Y, float FromZ, float* OutZ)
{
	FHitResult Hit{};
	TArray<AActor*> Ignore;
	FVector Start{ X, Y, FromZ };
	FVector End{ X, Y, FromZ - 50000.f };
	bool bHit = UKismetSystemLibrary::LineTraceSingle(World, Start, End, ETraceTypeQuery::TraceTypeQuery1, true, Ignore, EDrawDebugTrace::None, &Hit, true, FLinearColor(), FLinearColor(), 0.f);
	if (!bHit)
		return false;
	*OutZ = Hit.ImpactPoint.Z + 200.f;
	return true;
}

static void StwPlaceOnGround(AFortPlayerController* PC, AFortPlayerPawn* Pawn, UWorld* World)
{
	bool& HasDest = StwHasGroundDest;
	FVector& Dest = StwGroundDest;
	if (!HasDest)
	{
		ULevel* PL = World->PersistentLevel;
		if (!PL)
			return;
		FVector Candidate{};
		bool Found = false;
		double SX = 0, SY = 0, SZ = 0;
		int N = 0, Logged = 0;
		for (int i = 0; i < PL->Actors.Num(); i++)
		{
			AActor* A = PL->Actors[i];
			if (!A || A == Pawn || !A->RootComponent)
				continue;
			std::string C = A->Class->GetName();
			FVector L = A->K2_GetActorLocation();
			bool Interesting = C.find("SpawnPad") != std::string::npos || C.find("PlayerStart") != std::string::npos ||
				C.find("OutpostCore") != std::string::npos || C.find("StormShield") != std::string::npos || C.find("Amplifier") != std::string::npos;
			if (Interesting && Logged < 15)
			{
				Logged++;
				Utils::Log("STWG: " + C + " " + A->GetName() + " at " + std::to_string(L.X) + "," + std::to_string(L.Y) + "," + std::to_string(L.Z));
			}
			bool AtOrigin = fabs(L.X) < 1 && fabs(L.Y) < 1;
			if (!Found && !AtOrigin && (C.find("SpawnPad") != std::string::npos || C.find("PlayerStart") != std::string::npos))
			{
				Candidate = L;
				Found = true;
			}
			if (C == "FortStaticMeshActor" && !AtOrigin)
			{
				SX += L.X; SY += L.Y; SZ += L.Z; N++;
			}
		}
		if (!Found && N > 0)
			Candidate = FVector{ (float)(SX / N), (float)(SY / N), (float)(SZ / N) };
		Utils::Log("STWG: candidate=" + std::to_string(Candidate.X) + "," + std::to_string(Candidate.Y) + "," + std::to_string(Candidate.Z) + " fromStart=" + std::to_string(Found) + " meshes=" + std::to_string(N));

		FHitResult Hit{};
		TArray<AActor*> Ignore;
		Ignore.Add(Pawn);
		FVector Start{ Candidate.X, Candidate.Y, Candidate.Z + 20000.f };
		FVector End{ Candidate.X, Candidate.Y, Candidate.Z - 50000.f };
		bool bHit = UKismetSystemLibrary::LineTraceSingle(World, Start, End, ETraceTypeQuery::TraceTypeQuery1, true, Ignore, EDrawDebugTrace::None, &Hit, true, FLinearColor(), FLinearColor(), 0.f);
		Dest = bHit ? FVector{ Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z + 200.f } : FVector{ Candidate.X, Candidate.Y, Candidate.Z + 500.f };
		Utils::Log("STWG: trace hit=" + std::to_string(bHit) + " hitActor=" + (bHit && Hit.Actor.Get() ? Hit.Actor.Get()->GetName() : std::string("-")) +
			" dest=" + std::to_string(Dest.X) + "," + std::to_string(Dest.Y) + "," + std::to_string(Dest.Z));
		HasDest = true;
	}
	if (!Pawn || !PC)
		return;
	static void* PlacedPawn = nullptr;
	if (PlacedPawn == Pawn)
		return;
	PlacedPawn = Pawn;
	FRotator Rot = PC->ControlRotation;
	Rot.Pitch = 0;
	Rot.Roll = 0;
	FVector Cur = Pawn->K2_GetActorLocation();
	bool AtOrigin = fabs(Cur.X) < 1.f && fabs(Cur.Y) < 1.f;
	if (!AtOrigin)
	{
		float GroundZ = 0.f;
		if (StwTraceGroundZ(World, Cur.X, Cur.Y, Cur.Z + 400.f, &GroundZ))
		{
			bool bTooLow = Cur.Z < GroundZ - 120.f;
			bool bTooHigh = Cur.Z > GroundZ + 2000.f;
			if (!bTooLow && !bTooHigh)
			{
				Utils::Log("STWG: keep spawn x=" + std::to_string(Cur.X) + " y=" + std::to_string(Cur.Y) +
					" z=" + std::to_string(Cur.Z) + " ground=" + std::to_string(GroundZ));
				return;
			}
			Dest = FVector{ Cur.X, Cur.Y, GroundZ };
			Utils::Log("STWG: snap to floor from=" + std::to_string(Cur.Z) + " to=" + std::to_string(GroundZ) +
				" low=" + std::to_string((int)bTooLow) + " high=" + std::to_string((int)bTooHigh));
		}
	}
	bool Ok = Pawn->K2_TeleportTo(Dest, Rot);
	PC->ClientSetLocation(Dest, Rot);
	Pawn->ForceNetUpdate();
	Utils::Log("STWG: teleport ok=" + std::to_string(Ok) + " from=" + std::to_string(Cur.X) + "," +
		std::to_string(Cur.Y) + "," + std::to_string(Cur.Z));
}

static void StwHookPlayer(AFortPlayerController* Ctrl, APawn* Pawn)
{
	static bool CtrlDone = false, PawnDone = false;
	if (Ctrl && !CtrlDone)
	{
		CtrlDone = true;
		Utils::SwapVTable(Ctrl, 0x230, PC::ServerCreateBuildingActor);
		Utils::SwapVTable(Ctrl, 0x10A, PC::ServerAcknowledgePossession);
		Utils::SwapVTable(Ctrl, 0x209, PC::ServerExecuteInventoryItem);
		Utils::SwapVTable(Ctrl, 0x232, PC::ServerEditBuildingActor);
		Utils::SwapVTable(Ctrl, 0x22C, PC::ServerRepairBuildingActor);
		Utils::SwapVTable(Ctrl, 0x235, PC::ServerEndEditingBuildingActor);
		Utils::SwapVTable(Ctrl, 0x237, PC::ServerBeginEditingBuildingActor);
		Utils::SwapVTable(Ctrl, 0x21D, PC::ServerAttemptInventoryDrop);
		Utils::Log("STWH: controller hooks on " + Ctrl->Class->GetName());
	}
	if (Pawn && !PawnDone)
	{
		PawnDone = true;
		Utils::SwapVTable(Pawn, 0x1D6, PC::ServerHandlePickup);
		Utils::Log("STWH: pawn hooks on " + Pawn->Class->GetName());
	}
}

static void StwGiveBuildItems(AFortPlayerController* Ctrl)
{
	const char* Items[] = {
		"/Game/Items/Weapons/BuildingTools/BuildingItemData_Wall.BuildingItemData_Wall",
		"/Game/Items/Weapons/BuildingTools/BuildingItemData_Floor.BuildingItemData_Floor",
		"/Game/Items/Weapons/BuildingTools/BuildingItemData_Stair_W.BuildingItemData_Stair_W",
		"/Game/Items/Weapons/BuildingTools/BuildingItemData_RoofS.BuildingItemData_RoofS",
		"/Game/Items/Weapons/BuildingTools/EditTool.EditTool",
	};
	const char* Mats[] = {
		"/Game/Items/ResourcePickups/WoodItemData.WoodItemData",
		"/Game/Items/ResourcePickups/StoneItemData.StoneItemData",
		"/Game/Items/ResourcePickups/MetalItemData.MetalItemData",
	};
	int Given = 0;
	int Slot = 0;
	for (auto P : Items)
	{
		auto D = Utils::StaticLoadObject<UFortItemDefinition>(P);
		if (!D)
			continue;
		Inventory::GiveItem((AFortPlayerControllerAthena*)Ctrl, D, 1);
		Given++;
		std::string N = D->GetName();
		if (N.find("BuildingItemData_") != std::string::npos && Slot < 4)
		{
			bool Ok = UFortKismetLibrary::EquipItemToQuickBarSlot(Ctrl, D, EFortQuickBars::Secondary, Slot);
			Utils::Log("STWH: secondary slot=" + std::to_string(Slot) + " " + N + " ok=" + std::to_string(Ok));
			Slot++;
		}
	}
	Ctrl->ClientForceUpdateQuickbar(EFortQuickBars::Secondary);
	for (auto P : Mats)
		if (auto D = Utils::StaticLoadObject<UFortItemDefinition>(P)) { Inventory::GiveItem((AFortPlayerControllerAthena*)Ctrl, D, 999); Given++; }
	Utils::Log("STWH: build items given=" + std::to_string(Given) + " total=" +
		std::to_string(Ctrl->WorldInventory ? Ctrl->WorldInventory->Inventory.ReplicatedEntries.Num() : -1));
}

static int StwGrantAbilitySet(AFortPlayerController* Ctrl, UFortAbilitySet* Set, const char* Why)
{
	auto PS = Ctrl ? (AFortPlayerState*)Ctrl->PlayerState : nullptr;
	auto ASC = PS ? PS->AbilitySystemComponent : nullptr;
	if (!ASC || !Set)
		return 0;
	int Given = 0;
	for (int i = 0; i < Set->GameplayAbilities.Num(); i++)
	{
		UClass* Cls = Set->GameplayAbilities[i].Get();
		if (!Cls || !Cls->DefaultObject)
			continue;
		FGameplayAbilitySpec Spec{};
		AbilitySpecCtor(&Spec, (UGameplayAbility*)Cls->DefaultObject, 1, -1, nullptr);
		GiveAbility(ASC, &Spec.Handle, Spec);
		Given++;
	}
	if (Given > 0)
		Utils::Log(std::string("STWA: ") + Why + " set=" + Set->GetName() + " abilities=" + std::to_string(Given));
	return Given;
}

static int StwGrantAbilitySetsFromRegistry(AFortPlayerController* Ctrl, const wchar_t* Needle, int MaxSets, std::string* Listed)
{
	UObject* Reg = UAssetRegistryHelpers::GetAssetRegistry().GetObjectRef();
	UFunction* Func = UObject::FindObject<UFunction>("Function AssetRegistry.AssetRegistry.GetAssetsByClass");
	if (!Reg || !Func)
	{
		Utils::Log("STWB: asset registry unavailable");
		return 0;
	}
	auto K = UKismetStringLibrary::GetDefaultObj();
	struct
	{
		FName ClassName;
		TArray<FAssetData> OutAssetData;
		bool bSearchSubClasses;
		bool ReturnValue;
		uint8 Pad[6];
	} P{};
	P.ClassName = K->Conv_StringToName(L"FortAbilitySet");
	P.bSearchSubClasses = true;
	if (!StwSafeProcessEvent(Reg, Func, &P))
	{
		Utils::Log("STWB: registry query crashed");
		return 0;
	}
	int Granted = 0, Sets = 0;
	for (int i = 0; i < P.OutAssetData.Num() && Sets < MaxSets; i++)
	{
		std::string Path = K->Conv_NameToString(P.OutAssetData[i].ObjectPath).ToString();
		if (Path.empty() || Path == "None")
			continue;
		std::wstring W(Path.begin(), Path.end());
		if (Needle && W.find(Needle) == std::wstring::npos)
			continue;
		if (Listed && Listed->size() < 1400)
			*Listed += Path + " ";
		Sets++;
		auto Set = Utils::StaticLoadObject<UFortAbilitySet>(Path);
		if (!Set)
			continue;
		Granted += StwGrantAbilitySet(Ctrl, Set, "registry");
	}
	Utils::Log("STWB: registry sets=" + std::to_string(Sets) + " abilities=" + std::to_string(Granted));
	return Granted;
}

static void StwGrantBaseAbilities(AFortPlayerController* Ctrl)
{
	static const char* Paths[] = {
		"/Game/Abilities/Player/Generic/Traits/DefaultPlayer/GAS_DefaultPlayer.GAS_DefaultPlayer",
		"/Game/Abilities/Player/Generic/Traits/DefaultPlayer/GAS_DefaultPlayer",
		"/Game/Abilities/Player/Generic/DefaultPlayer/GAS_DefaultPlayer.GAS_DefaultPlayer",
	};
	int Direct = 0;
	for (int i = 0; i < 3 && Direct == 0; i++)
	{
		auto Set = Utils::StaticLoadObject<UFortAbilitySet>(Paths[i]);
		if (Set)
			Direct = StwGrantAbilitySet(Ctrl, Set, "GAS_DefaultPlayer");
	}
	Utils::Log("STWB: direct=" + std::to_string(Direct));
	std::string Listed;
	StwGrantAbilitySetsFromRegistry(Ctrl, L"DefaultPlayer", 12, &Listed);
	if (Listed.empty())
		StwGrantAbilitySetsFromRegistry(Ctrl, L"Player/Generic", 12, &Listed);
	if (!Listed.empty())
		Utils::Log("STWB: list " + Listed);
}

static void StwGiveIngredients(AFortPlayerController* Ctrl)
{
	if (!Ctrl || !Ctrl->WorldInventory)
		return;
	UClass* Cls = UFortIngredientItemDefinition::StaticClass();
	int Total = UObject::GObjects->Num();
	int Given = 0, Seen = 0;
	std::string Names;
	for (int i = 0; i < Total; i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (!Obj || Obj->Class != Cls)
			continue;
		auto Def = (UFortItemDefinition*)Obj;
		std::string N = Def->GetName();
		if (N.rfind("Default__", 0) == 0)
			continue;
		Seen++;
		int Count = Def->MaxStackSize > 0 ? Def->MaxStackSize : 9999;
		if (Count > 9999)
			Count = 9999;
		Inventory::GiveItem(Ctrl, Def, Count, 0, true);
		if (Names.size() < 900)
			Names += N + "=" + std::to_string(Count) + " ";
		Given++;
	}
	Utils::Log("STWI: ingredientDefs=" + std::to_string(Seen) + " given=" + std::to_string(Given) +
		" total=" + std::to_string(Ctrl->WorldInventory->Inventory.ReplicatedEntries.Num()));
	if (!Names.empty())
		Utils::Log("STWI: list " + Names);
}

static void StwGrantHeroAbilities(AFortPlayerController* Ctrl)
{
	auto PS = (AFortPlayerState*)Ctrl ? (AFortPlayerState*)Ctrl->PlayerState : nullptr;
	auto Hero = PS ? PS->HeroType : nullptr;
	if (!Hero)
	{
		Utils::Log("STWA: no hero type");
		return;
	}
	auto Def = Hero->HeroGameplayDefinition;
	if (!Def)
	{
		Utils::Log("STWA: hero has no gameplay definition");
		return;
	}
	int Total = 0;
	for (int i = 0; i < Def->TierAbilityKits.Num(); i++)
	{
		auto Kit = (UFortAbilityKit*)StwLoadSoft(Def->TierAbilityKits[i].GrantedAbilityKit.ObjectID);
		if (!Kit)
			continue;
		Total += StwGrantAbilitySet(Ctrl, Kit, "hero");
		for (int g = 0; g < Kit->Gadgets.Num(); g++)
		{
			auto Gadget = (UFortGadgetItemDefinition*)StwLoadSoft(Kit->Gadgets[g].ObjectID);
			if (!Gadget)
				continue;
			auto GSet = (UFortAbilitySet*)StwLoadSoft(Gadget->AbilitySet.ObjectID);
			if (GSet)
				Total += StwGrantAbilitySet(Ctrl, GSet, "kitGadget");
		}
	}
	auto Perk = UFortHeroGameplayDefinition::GetAbilityKitForHeroPerk(Hero);
	if (Perk)
		Total += StwGrantAbilitySet(Ctrl, Perk, "heroPerk");
	auto Cmd = UFortHeroGameplayDefinition::GetAbilityKitForCommanderPerk(Hero);
	if (Cmd)
		Total += StwGrantAbilitySet(Ctrl, Cmd, "commanderPerk");
	Utils::Log("STWA: hero kits=" + std::to_string(Def->TierAbilityKits.Num()) + " abilities=" + std::to_string(Total));
}

static void StwGrantGadgets(AFortPlayerController* Ctrl)
{
	auto PS = (AFortPlayerState*)Ctrl ? (AFortPlayerState*)Ctrl->PlayerState : nullptr;
	auto ASC = PS ? PS->AbilitySystemComponent : nullptr;
	if (!ASC)
	{
		Utils::Log("STWG: no ability system component");
		return;
	}
	UClass* Cls = UFortGadgetItemDefinition::StaticClass();
	int Total = UObject::GObjects->Num();
	int Defs = 0, Sets = 0, Abilities = 0;
	std::string Names;
	for (int i = 0; i < Total; i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (!Obj || Obj->Class != Cls)
			continue;
		auto Gadget = (UFortGadgetItemDefinition*)Obj;
		std::string N = Gadget->GetName();
		if (N.rfind("Default__", 0) == 0)
			continue;
		Defs++;
		auto Set = (UFortAbilitySet*)StwLoadSoft(Gadget->AbilitySet.ObjectID);
		int Would = 0;
		if (Set)
			Would += Set->GameplayAbilities.Num();
		if (Gadget->GameplayAbility.Get())
			Would++;
		if (Names.size() < 1400)
			Names += N + "(" + std::to_string(Would) + ") ";
		if (!StwGadgetsEnabled || Would <= 0)
			continue;
		int Got = StwGrantAbilitySet(Ctrl, Set, "gadgetSet");
		UClass* AbilityCls = Gadget->GameplayAbility.Get();
		if (AbilityCls && AbilityCls->DefaultObject)
		{
			FGameplayAbilitySpec Spec{};
			AbilitySpecCtor(&Spec, (UGameplayAbility*)AbilityCls->DefaultObject, 1, -1, nullptr);
			GiveAbility(ASC, &Spec.Handle, Spec);
			Got++;
		}
		if (Got > 0)
		{
			Sets++;
			Abilities += Got;
		}
		if (Abilities >= 16)
			break;
	}
	Utils::Log("STWG: gadgetDefs=" + std::to_string(Defs) + " granted=" + std::to_string(Sets) +
		" abilities=" + std::to_string(Abilities) + " enabled=" + std::to_string(StwGadgetsEnabled));
	if (!Names.empty())
		Utils::Log("STWG: list " + Names);
}

static void (*StwCraftOG)(void*, void*, void*) = nullptr;
static bool StwCraftInstalled = false;

static std::wstring StwLower(std::wstring S)
{
	for (size_t i = 0; i < S.size(); i++)
		if (S[i] >= L'A' && S[i] <= L'Z')
			S[i] = S[i] - L'A' + L'a';
	return S;
}

static std::wstring StwStripTemplatePrefix(const std::wstring& Id)
{
	size_t Colon = Id.find(L':');
	if (Colon == std::wstring::npos)
		return Id;
	std::wstring Head = StwLower(Id.substr(0, Colon));
	if (Head == L"schematic" || Head == L"weapon" || Head == L"item" || Head == L"worlditem" ||
		Head == L"trap" || Head == L"ingredient" || Head == L"gadget" || Head == L"hero")
		return Id.substr(Colon + 1);
	return Id;
}

static UFortSchematicItemDefinition* StwFindSchematic(const std::wstring& Id)
{
	std::wstring Want = StwLower(StwStripTemplatePrefix(Id));
	if (Want.empty())
		return nullptr;
	size_t Slash = Want.find(L'/');
	if (Slash != std::wstring::npos)
	{
		std::string Path(Want.begin(), Want.end());
		size_t Dot = Path.find_last_of('.');
		if (Dot != std::string::npos)
			Path = Path.substr(0, Dot) + "." + Path.substr(Path.find_last_of('/') + 1);
		if (auto Direct = Utils::StaticLoadObject<UFortSchematicItemDefinition>(Path))
			return Direct;
	}
	UClass* Cls = UFortSchematicItemDefinition::StaticClass();
	int Total = UObject::GObjects->Num();
	for (int i = 0; i < Total; i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (!Obj || Obj->Class != Cls)
			continue;
		std::string N = Obj->GetName();
		if (N.rfind("Default__", 0) == 0)
			continue;
		std::wstring W = StwLower(std::wstring(N.begin(), N.end()));
		if (W == Want)
			return (UFortSchematicItemDefinition*)Obj;
	}
	return nullptr;
}

static UFortWorldItemDefinition* StwFindWorldItemByName(const std::wstring& Id)
{
	std::wstring Want = StwLower(StwStripTemplatePrefix(Id));
	if (Want.empty())
		return nullptr;
	UClass* Cls = UFortWorldItemDefinition::StaticClass();
	int Total = UObject::GObjects->Num();
	for (int i = 0; i < Total; i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (!Obj || Obj->Class != Cls)
			continue;
		std::string N = Obj->GetName();
		if (N.rfind("Default__", 0) == 0)
			continue;
		std::wstring W = StwLower(std::wstring(N.begin(), N.end()));
		if (W == Want)
			return (UFortWorldItemDefinition*)Obj;
	}
	return nullptr;
}

static bool StwReadWide(unsigned long long Data, wchar_t* Buf, int BufChars)
{
	__try
	{
		int i = 0;
		for (; i < BufChars - 1; i++)
		{
			wchar_t C = ((const wchar_t*)Data)[i];
			if (!C)
				break;
			Buf[i] = C;
		}
		Buf[i] = 0;
		return i >= 2;
	}
	__except (1)
	{
		return false;
	}
}

static bool StwScanString(const void* Base, int MaxOff, int* FoundOff, std::wstring* Out)
{
	wchar_t Buf[256];
	for (int Off = 0; Off + 16 <= MaxOff; Off += 4)
	{
		unsigned long long Data = *(const unsigned long long*)((const unsigned char*)Base + Off);
		int Num = *(const int*)((const unsigned char*)Base + Off + 8);
		int Max = *(const int*)((const unsigned char*)Base + Off + 12);
		if (Data < 0x10000ull || Data > 0x7FFFFFFF0000ull)
			continue;
		if (Num < 4 || Num > 200 || Max < Num || Max > 4096)
			continue;
		if (!StwReadWide(Data, Buf, 256))
			continue;
		*FoundOff = Off;
		Out->assign(Buf);
		return true;
	}
	return false;
}

static bool StwReadFString(unsigned char* Base, std::wstring* Out)
{
	__try
	{
		unsigned long long Data = *(unsigned long long*)Base;
		int Num = *(int*)(Base + 8);
		int Max = *(int*)(Base + 12);
		if (Data < 0x10000ull || Data > 0x7FFFFFFF0000ull)
			return false;
		if (Num < 2 || Num > 512 || Max < Num || Max > 4096)
			return false;
		wchar_t Buf[512];
		int i = 0;
		for (; i < Num - 1 && i < 511; i++)
		{
			wchar_t C = ((const wchar_t*)Data)[i];
			if (!C)
				break;
			Buf[i] = C;
		}
		Buf[i] = 0;
		if (i < 2)
			return false;
		Out->assign(Buf);
		return true;
	}
	__except (1)
	{
		return false;
	}
}

static unsigned char* StwCraftLocals(void* Frame, int* UsedOff)
{
	unsigned char* Hit = nullptr;
	int HitOff = -1;
	__try
	{
		const int Cand[4] = { 0x28, 0x20, 0x18, 0x30 };
		for (int i = 0; i < 4 && !Hit; i++)
		{
			unsigned char* L = *(unsigned char**)((unsigned char*)Frame + Cand[i]);
			if (!L || L < (unsigned char*)0x10000)
				continue;
			unsigned long long Data = *(unsigned long long*)L;
			int Num = *(int*)(L + 8);
			int Max = *(int*)(L + 12);
			if (Data < 0x10000ull || Data > 0x7FFFFFFF0000ull)
				continue;
			if (Num < 2 || Num > 512 || Max < Num || Max > 4096)
				continue;
			wchar_t First = ((const wchar_t*)Data)[0];
			if (First < 32 || First > 126)
				continue;
			Hit = L;
			HitOff = Cand[i];
		}
	}
	__except (1) {}
	if (Hit)
		*UsedOff = HitOff;
	return Hit;
}

static void StwCraftHook(void* Context, void* Stack, void* Result)
{
	auto Ctrl = (AFortPlayerController*)Context;
	if (!Ctrl || !Stack || !Ctrl->WorldInventory)
	{
		if (StwCraftOG)
			StwCraftOG(Context, Stack, Result);
		return;
	}
	int LocOff = -1;
	unsigned char* Locals = StwCraftLocals(Stack, &LocOff);
	std::wstring Id;
	if (!Locals || !StwReadFString(Locals, &Id))
	{
		Utils::Log("STWC: no locals frame, falling back to native");
		if (StwCraftOG)
			StwCraftOG(Context, Stack, Result);
		return;
	}
	int Slot = *(int*)(Locals + 0x10);
	int Amount = *(int*)(Locals + 0x14);
	Utils::Log("STWC: id=" + std::string(Id.begin(), Id.end()) + " locals=+" + std::to_string(LocOff) +
		" slot=" + std::to_string(Slot) + " amount=" + std::to_string(Amount));
	auto Schematic = Id.empty() ? nullptr : StwFindSchematic(Id);
	auto WorldDef = Schematic ? Schematic->GetResultWorldItemDefinition() : nullptr;
	if (!WorldDef)
	{
		WorldDef = StwFindWorldItemByName(Id);
		if (WorldDef)
			Utils::Log("STWC: resolved as world item directly");
	}
	if (!WorldDef)
	{
		Utils::Log("STWC: unresolved, falling back to native");
		if (StwCraftOG)
			StwCraftOG(Context, Stack, Result);
		return;
	}
	if (Amount <= 0)
		Amount = 1;
	if (Amount > 99)
		Amount = 99;
	bool bStack = WorldDef->MaxStackSize > 1;
	Inventory::GiveItem(Ctrl, WorldDef, Amount, 0, bStack);
	if (!bStack)
	{
		int Want = (Slot >= 0 && Slot < 6) ? Slot : 0;
		bool Equipped = UFortKismetLibrary::EquipItemToQuickBarSlot(Ctrl, WorldDef, EFortQuickBars::Primary, Want);
		Ctrl->ClientForceUpdateQuickbar(EFortQuickBars::Primary);
		Utils::Log("STWC: quickbar slot=" + std::to_string(Want) + " ok=" + std::to_string(Equipped));
	}
	else
	{
		Ctrl->ClientForceUpdateQuickbar(EFortQuickBars::Primary);
	}
	Utils::Log("STWC: crafted " + WorldDef->GetName() + " x" + std::to_string(Amount) +
		" slot=" + std::to_string(Slot) + " stack=" + std::to_string(bStack) +
		" from=" + (Schematic ? Schematic->GetName() : std::string("-")) +
		" total=" + std::to_string(Ctrl->WorldInventory->Inventory.ReplicatedEntries.Num()));
}

static void StwInstallCraftHook(AFortPlayerController* Ctrl)
{
	if (StwCraftInstalled || !Ctrl)
		return;
	UFunction* Fn = Misc::FindFunction(Ctrl->Class, "ServerCraftSchematic");
	if (!Fn)
	{
		Utils::Log("STWC: ServerCraftSchematic not found on " + Ctrl->Class->GetName());
		return;
	}
	StwCraftOG = (void(*)(void*, void*, void*))Fn->ExecFunction;
	Fn->ExecFunction = &StwCraftHook;
	StwCraftInstalled = true;
	Utils::Log("STWC: hooked ServerCraftSchematic fn=" + StwHex((unsigned long long)Fn) +
		" old=" + StwRvaOf((void*)StwCraftOG));
}

static UClass* StwFindHuskClass(std::string* OutName)
{
	static const char* Want[] = {
		"/Game/Characters/Enemies/Husk/Blueprints/HuskPawn.HuskPawn_C",
		"/Game/Characters/Enemies/Husk/Blueprints/HuskPawn_Husky.HuskPawn_Husky_C",
		"/Game/Characters/Enemies/Husk/Blueprints/HuskPawn_Dwarf.HuskPawn_Dwarf_C",
	};
	for (int i = 0; i < 3; i++)
	{
		UClass* C = Utils::StaticLoadObject<UClass>(Want[i]);
		if (C)
		{
			*OutName = Want[i];
			return C;
		}
	}
	UClass* Meta = UClass::StaticClass();
	int Total = UObject::GObjects->Num();
	for (int i = 0; i < Total; i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (!Obj || !Obj->Class || Obj->Class != Meta)
			continue;
		std::string N = Obj->GetName();
		if (N.find("Husk") == std::string::npos || N.find("_C") == std::string::npos)
			continue;
		if (N.rfind("Default__", 0) == 0)
			continue;
		*OutName = N;
		return (UClass*)Obj;
	}
	return nullptr;
}

static void StwSpawnHusks(AFortPlayerController* PC, UWorld* World, int Count)
{
	std::string Name;
	UClass* Cls = StwFindHuskClass(&Name);
	if (!Cls)
	{
		Utils::Log("STWH: no husk class found");
		return;
	}
	FVector Base{};
	if (PC && PC->Pawn)
		Base = PC->Pawn->K2_GetActorLocation();
	int Made = 0;
	for (int i = 0; i < Count; i++)
	{
		double Ang = (double)i * 1.2566370614;
		FVector Loc{ Base.X + (float)(std::cos(Ang) * 700.0),
			Base.Y + (float)(std::sin(Ang) * 700.0), Base.Z + 120.f };
		APawn* P = Utils::SpawnActor<APawn>(Loc, {}, nullptr, Cls, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!P)
			continue;
		P->SpawnDefaultController();
		P->ForceNetUpdate();
		*(uint8_t*)((char*)P + 0x5A) |= 1;
		if (P->Controller && PC && PC->Pawn)
		{
			auto AC = (AFortAIController*)P->Controller;
			AC->SetGoalActor(PC->Pawn, true);
			AC->SetAlwaysGameplayRelevant(true);
			AC->SetFullPeripheralVision(true);
			if (Made == 0)
				Utils::Log("STWH: goal set to " + PC->Pawn->GetName());
		}
		if (Made == 0)
			Utils::Log("STWH: first=" + P->GetName() +
				" team=" + std::to_string(*(uint8_t*)((char*)P + 0x1A12)) +
				" dmg=" + std::to_string(*(uint8_t*)((char*)P + 0x5A) & 1) +
				" ctrl=" + (P->Controller ? P->Controller->Class->GetName() : std::string("null")));
		Made++;
	}
	Utils::Log("STWH: class=" + Name + " requested=" + std::to_string(Count) +
		" spawned=" + std::to_string(Made) + " base=" + std::to_string(Base.X) + "," +
		std::to_string(Base.Y) + "," + std::to_string(Base.Z));
}

static void StwSetupPlayer(AFortPlayerController* PC, UWorld* World)
{
	static std::unordered_map<void*, bool> Done;
	auto PS = (AFortPlayerState*)PC->PlayerState;
	auto Pawn = (AFortPlayerPawn*)PC->Pawn;
	if (!PS || !Pawn || !Pawn->IsA(AFortPlayerPawn::StaticClass()))
		return;

	if (!Done[PC])
	{
		Done[PC] = true;
		UFortHeroType* Hero = nullptr;
		const char* HeroPaths[] = {
			"/Game/Heroes/Commando/ItemDefinition/HID_Commando_ShockDamage_SR_T01.HID_Commando_ShockDamage_SR_T01",
			"/Game/Heroes/Commando/ItemDefinition/HID_Commando_GrenadeGun_SR_T01.HID_Commando_GrenadeGun_SR_T01",
			"/Game/Heroes/Constructor/ItemDefinition/HID_Constructor_008_SR_T01.HID_Constructor_008_SR_T01",
		};
		for (int p = 0; !Hero && p < 3; p++)
			Hero = Utils::StaticLoadObject<UFortHeroType>(HeroPaths[p]);
		for (int i = 0; !Hero && i < UObject::GObjects->Num(); i++)
		{
			UObject* Obj = UObject::GObjects->GetByIndex(i);
			if (Obj && Obj->IsA(UFortHeroType::StaticClass()) && Obj->GetName().rfind("Default__", 0) != 0)
				Hero = (UFortHeroType*)Obj;
		}
		Utils::Log("STWS: hero=" + (Hero ? Hero->GetFullName() : std::string("NOT FOUND")));

		int Parts = 0;
		if (Hero)
		{
			PS->HeroType = Hero;
			PS->OnRep_HeroType();
			for (int s = 0; s < Hero->Specializations.Num(); s++)
			{
				auto Spec = (UFortHeroSpecialization*)StwLoadSoft(Hero->Specializations[s].ObjectID);
				if (!Spec)
					continue;
				for (int c = 0; c < Spec->CharacterParts.Num(); c++)
				{
					auto Part = (UCustomCharacterPart*)StwLoadSoft(Spec->CharacterParts[c].ObjectID);
					if (!Part)
						continue;
					Pawn->ServerChoosePart(Part->CharacterPartType, Part);
					Parts++;
				}
			}
			UFortKismetLibrary::UpdatePlayerCustomCharacterPartsVisualization(PS);
		}
		Utils::Log("STWS: parts=" + std::to_string(Parts));

		Inventory::InitInventoryForPlayer(PC);
		PC->OverriddenBackpackSize = 200;
		if (World && World->GameState)
			((AFortGameStateZone*)World->GameState)->bUseMaxBackpackSize = true;
		if (auto ZoneCDO = (AFortGameStateZone*)AFortGameStateZone::StaticClass()->DefaultObject)
			ZoneCDO->bUseMaxBackpackSize = true;
		Utils::Log("STWI: backpack=" + std::to_string(PC->OverriddenBackpackSize) +
			" maxSize=" + std::to_string((int)((AFortGameStateZone*)World->GameState)->bUseMaxBackpackSize));
		StwGiveBuildItems(PC);
		StwGiveIngredients(PC);
		StwHookPlayer(PC, Pawn);
		StwInstallCraftHook(PC);
		StwGrantHeroAbilities(PC);
		StwGrantGadgets(PC);
		StwGrantBaseAbilities(PC);
		Pawn->ForceNetUpdate();
		PC->ForceNetUpdate();
		Utils::Log("STWS: setup done");
		if (Pawn->CharacterMovement)
		{
			auto Move = Pawn->CharacterMovement;
			Move->bIgnoreClientMovementErrorChecksAndCorrection = true;
			Move->bServerAcceptClientAuthoritativePosition = true;
			Move->NavAgentProps.bCanJump = true;
			Move->NavAgentProps.bCanCrouch = true;
			if (Move->JumpZVelocity < 300.f)
				Move->JumpZVelocity = 420.f;
			Pawn->JumpMaxCount = 2;
			if (Move->GravityScale < 0.5f)
				Move->GravityScale = 1.f;
			if (Pawn->bIsCrouched)
			{
				Pawn->bIsCrouched = false;
				Pawn->UnCrouch(false);
			}
			bool bStuck = Move->MovementMode == EMovementMode::MOVE_None ||
				(Move->MovementMode == EMovementMode::MOVE_Falling && Move->Velocity.Z > -1.f && Move->Velocity.Z < 1.f);
			if (bStuck)
			{
				Move->SetMovementMode(EMovementMode::MOVE_Walking, 0);
				Move->Velocity.Z = 0.f;
			}
			Utils::Log("STWJ: mode=" + std::to_string((int)Move->MovementMode) +
				" was=" + std::to_string((int)bStuck) +
				" canJump=" + std::to_string(Move->NavAgentProps.bCanJump) +
				" zvel=" + std::to_string(Move->JumpZVelocity) +
				" jumpMax=" + std::to_string(Pawn->JumpMaxCount) +
				" crouched=" + std::to_string(Pawn->bIsCrouched) +
				" pawn=" + Pawn->Class->GetName());
		}
		StwPlaceOnGround(PC, Pawn, World);
		StwPlayerSetup[PC] = true;
	}

	static std::unordered_map<void*, int> StreamSent;
	int& Sent = StreamSent[PC];
	if (Sent < 3)
	{
		Sent++;
		if (Sent == 1)
			StwWorldDiag(World);
		TArray<AActor*> Foundations;
		UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(World, ABuildingFoundation::StaticClass(), &Foundations);
		int Streamed = 0, WithLevel = 0;
		for (int f = 0; f < Foundations.Num(); f++)
		{
			auto Fd = (ABuildingFoundation*)Foundations[f];
			if (!Fd)
				continue;
			std::string Lvl = UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(Fd->LevelToStream).ToString();
			if (!Lvl.empty() && Lvl != "None")
				WithLevel++;
			if (Fd->bServerStreamedInLevel)
				Streamed++;
			if (Sent == 1 && f < 5)
				Utils::Log("STWF: " + Fd->GetName() + " level=" + Lvl + " streamed=" + std::to_string((int)Fd->bServerStreamedInLevel));
			Fd->bServerStreamedInLevel = true;
			Fd->FlushNetDormancy();
			Fd->ForceNetUpdate();
		}
		Utils::Log("STWF: foundations=" + std::to_string(Foundations.Num()) + " withLevel=" + std::to_string(WithLevel) + " streamed=" + std::to_string(Streamed));

		for (int l = 0; l < World->StreamingLevels.Num(); l++)
		{
			ULevelStreaming* LS = World->StreamingLevels[l];
			if (!LS)
				continue;
			std::string Asset = UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(LS->WorldAsset.ObjectID.AssetPathName).ToString();
			std::string Pkg = Asset.substr(0, Asset.find('.'));
			if (Sent == 1)
				Utils::Log("STWL: " + Pkg + " loaded=" + std::to_string(LS->LoadedLevel != nullptr));
			if (Pkg.empty() || Pkg == "None")
				continue;
			std::wstring WPkg(Pkg.begin(), Pkg.end());
			FName PkgName = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(FString(WPkg.c_str()));
			PC->ClientUpdateLevelStreamingStatus(PkgName, true, true, false, -1);
		}
	}

	static ULONGLONG LastDiag = 0;
	static int DiagCount = 0;
	if (DiagCount < 10 && GetTickCount64() - LastDiag > 3000)
	{
		LastDiag = GetTickCount64();
		DiagCount++;
		if (DiagCount <= 2)
			StwPlaceOnGround(PC, Pawn, World);
		if (DiagCount == 3)
			StwSpawnHusks(PC, World, 3);
		auto GS = (AFortGameState*)World->GameState;
		auto WM = GS ? GS->WorldManager : nullptr;
		FVector L = Pawn->K2_GetActorLocation();
		Utils::Log("STWD: x=" + std::to_string(L.X) + " y=" + std::to_string(L.Y) + " z=" + std::to_string(L.Z) +
			" wm=" + (WM ? WM->GetName() : std::string("null")) +
			" wmState=" + (WM ? std::to_string((int)WM->WorldManagerState) : std::string("-")) +
			" wmLevels=" + (WM ? std::to_string(WM->StreamedLevels.Num()) : std::string("-")) +
			" streaming=" + std::to_string(World->StreamingLevels.Num()));
		Utils::Log("STWM: role=" + std::to_string((int)Pawn->Role) + " remote=" + std::to_string((int)Pawn->RemoteRole) + " mode=" + (Pawn->CharacterMovement ? std::to_string((int)Pawn->CharacterMovement->MovementMode) : std::string("-")) + " velZ=" + (Pawn->CharacterMovement ? std::to_string(Pawn->CharacterMovement->Velocity.Z) : std::string("-")) + " ctrl=" + (Pawn->Controller == PC ? "PC" : "other") + " owner=" + (Pawn->Owner == PC ? "PC" : "other"));
	}
}

static bool StwSafeBeaconSpawn(void* Session, void* Arg2)
{
	using BeaconSpawnFn = void(__fastcall*)(void*, void*);
	BeaconSpawnFn Fn = (BeaconSpawnFn)(__int64(GetModuleHandleW(0)) + 0x1C23EE0);
	__try { Fn(Session, Arg2); return true; }
	__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static std::string StwBeaconHostInfo(void* Host)
{
	if (!Host) return "null";
	void* Driver = *(void**)((char*)Host + 0x228);
	return "drv=" + std::to_string((uintptr_t)Driver);
}

static bool StwInitReservationState(UWorld* World, void* Session, void* ReservationHost)
{
	if (!World || !Session || !ReservationHost) return false;
	void* State = *(void**)((char*)ReservationHost + 0x240);
	if (!State) return false;
	auto GS = (AFortGameState*)World->GameState;
	auto GM = (AFortGameMode*)World->AuthorityGameMode;
	APlayerState* Owner = GS && GS->PlayerArray.Num() > 0 ? GS->PlayerArray[0] : nullptr;
	if (Owner)
	{
		std::memcpy((char*)State + 0x78, (char*)Owner + 0x270, 0x28);
		std::memcpy((char*)State + 0xC8, (char*)Owner + 0x270, 0x28);
	}
	*(FName*)((char*)State + 0x28) = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(TEXT("GameSession"));
	*(int*)((char*)State + 0x30) = 0;
	*(int*)((char*)State + 0x34) = 4;
	*(int*)((char*)State + 0x38) = 1;
	*(int*)((char*)State + 0x3C) = 4;
	*(int*)((char*)State + 0x48) = 0;
	*(int*)((char*)State + 0xA0) = 2;
	*(bool*)((char*)State + 0xF0) = false;
	*(uint8_t*)((char*)State + 0xF1) = 0;
	*(bool*)((char*)State + 0xF2) = true;
	auto Params = (FFortHostSessionParams*)((char*)Session + 0x250);
	Params->SessionName = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(TEXT("GameSession"));
	Params->ControllerId = 0;
	((AGameSession*)Session)->MaxPlayers = 4;
	if (GS)
		GS->GameSessionId = FString(L"4E4F4E414D455354574D415443483031");
	if (GM)
	{
		GM->CurrentPlaylistId = 2;
		GM->CurrentPlaylistName = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(TEXT("Playlist_DefaultSolo"));
	}
	Utils::Log("STWB: reservation state initialized owner=" + std::string(Owner ? Owner->GetName() : "PENDING") +
		" playlist=2 session=4E4F4E414D455354574D415443483031");
	return true;
}

static void StwRefreshReservationOwner(UWorld* World, void* Session)
{
	if (!World || !Session) return;
	void* ReservationHost = *(void**)((char*)Session + 0x288);
	if (!ReservationHost) return;
	void* State = *(void**)((char*)ReservationHost + 0x240);
	auto GS = (AFortGameState*)World->GameState;
	APlayerState* Owner = GS && GS->PlayerArray.Num() > 0 ? GS->PlayerArray[0] : nullptr;
	if (!State || !Owner) return;
	std::memcpy((char*)State + 0x78, (char*)Owner + 0x270, 0x28);
	std::memcpy((char*)State + 0xC8, (char*)Owner + 0x270, 0x28);
}

void Gamemode::StwDumpBeaconRpc(const std::string& Name, void* Parms)
{
	Utils::Log("STWR: rpc=" + Name + " params=" + std::to_string((uintptr_t)Parms));
	if (!Parms)
		return;
	auto SessionId = (FString*)Parms;
	Utils::Log("STWR: req sessionId=" + SessionId->ToString());
	if (Name == "ServerEmptyServerReservationRequest")
	{
		char* Res = (char*)Parms + 0x10;
		Utils::Log("STWR: req playlist=" + std::to_string(*(int32*)(Res + 0x00)) +
			" zone=" + ((FString*)(Res + 0x08))->ToString() +
			" wuid=" + ((FString*)(Res + 0x18))->ToString() +
			" priv=" + std::to_string(*(bool*)(Res + 0x50)) +
			" pool=" + std::to_string(*(uint8*)(Res + 0x51)) +
			" v2=" + std::to_string(*(bool*)(Res + 0x52)));
		char* Party = (char*)Parms + 0x68;
		Utils::Log("STWR: req team=" + std::to_string(*(int32*)(Party + 0x00)) +
			" members=" + std::to_string(*(int32*)(Party + 0x38)) +
			" removed=" + std::to_string(*(int32*)(Party + 0x48)));
	}

	UWorld* World = Utils::GetWorld();
	AGameModeBase* Base = World ? World->AuthorityGameMode : nullptr;
	AGameSession* Session = Base ? Base->GameSession : nullptr;
	if (!Session)
	{
		Utils::Log("STWR: state session=null");
		return;
	}
	void* Host = *(void**)((char*)Session + 0x288);
	void* State = Host ? *(void**)((char*)Host + 0x240) : nullptr;
	if (!State)
	{
		Utils::Log("STWR: state=null host=" + std::to_string((uintptr_t)Host));
		return;
	}
	auto GS = (AFortGameState*)World->GameState;
	Utils::Log("STWR: state name=" + UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(*(FName*)((char*)State + 0x28)).ToString() +
		" consumed=" + std::to_string(*(int32*)((char*)State + 0x30)) +
		" max=" + std::to_string(*(int32*)((char*)State + 0x34)) +
		" teams=" + std::to_string(*(int32*)((char*)State + 0x38)) +
		" perTeam=" + std::to_string(*(int32*)((char*)State + 0x3C)) +
		" playlist=" + std::to_string(*(int32*)((char*)State + 0xA0)) +
		" zone=" + ((FString*)((char*)State + 0xA8))->ToString() +
		" wuid=" + ((FString*)((char*)State + 0xB8))->ToString() +
		" gsid=" + (GS ? GS->GameSessionId.ToString() : std::string("null")));
}

static void StwBeaconHostsTick(UWorld* World)
{
	static int Attempts = 0;
	static bool Spawned = false;
	static ULONGLONG LastTry = 0;
	if (Spawned)
		return;
	ULONGLONG Now = GetTickCount64();
	if (Now - LastTry < 2000)
		return;
	LastTry = Now;

	AGameModeBase* GM = World->AuthorityGameMode;
	AGameSession* Session = GM ? GM->GameSession : nullptr;
	if (!Session || !Session->IsA(AFortGameSession::StaticClass()))
	{
		if (++Attempts >= 60)
			Spawned = true;
		return;
	}
	char* S = (char*)Session;
	void* ResHost = *(void**)(S + 0x288);
	void* LobbyHost = *(void**)(S + 0x290);
	void* SpecHost = *(void**)(S + 0x298);
	if (ResHost && LobbyHost)
	{
		if (StwInitReservationState(World, Session, ResHost))
		{
			Spawned = true;
			Utils::Log("STWB: beacon hosts up res=" + std::to_string((uintptr_t)ResHost) +
				" lobby=" + std::to_string((uintptr_t)LobbyHost) +
				" spec=" + std::to_string((uintptr_t)SpecHost) +
				" resPort=" + StwBeaconHostInfo(ResHost) +
				" lobbyPort=" + StwBeaconHostInfo(LobbyHost));
			if (auto Engine = Utils::GetEngine())
			{
				auto GI = Engine->GameInstance;
				int Num = GI ? GI->LocalPlayers.Num() : 0;
				std::string Line = "STWB: identity players=" + std::to_string(Num);
				for (int i = 0; i < Num; i++)
				{
					auto LP = GI->LocalPlayers[i];
					Line += " [" + std::to_string(i) + "]=" + (LP ? LP->GetName() : std::string("null"));
					if (LP)
						Line += " pc=" + (LP->PlayerController ? LP->PlayerController->GetName() : std::string("null"));
				}
				Utils::Log(Line);
			}
		}
		return;
	}
	if (Attempts >= 5)
	{
		if (!ResHost || !LobbyHost)
			Spawned = true;
		Utils::Log("STWB: beacon spawn waiting after 5 tries");
		return;
	}
	Attempts++;
	void* Arg2 = *(void**)(S + 0x260);
	Utils::Log("STWB: spawn beacons session=" + Session->GetName() +
		" cls=" + Session->Class->GetName() +
		" arg2=" + std::to_string((uintptr_t)Arg2) +
		" res=" + (ResHost ? "Y" : "N") + " lobby=" + (LobbyHost ? "Y" : "N") +
		" spec=" + (SpecHost ? "Y" : "N") + " try=" + std::to_string(Attempts));
	const char* HostCDOs[] = { "Default__FortPartyBeaconHost", "Default__FortLobbyBeaconHost", "Default__FortSpectatorBeaconHost" };
	for (int c = 0; c < 3; c++)
	{
		UObject* CDO = UObject::FindObjectFast<UObject>(HostCDOs[c]);
		if (CDO)
			*(int*)((char*)CDO + 0x248) = 15000;
	}
	if (!StwSafeBeaconSpawn(Session, Arg2))
	{
		Utils::Log("STWB: beacon spawn crashed");
		Spawned = true;
		return;
	}
	ResHost = *(void**)(S + 0x288);
	LobbyHost = *(void**)(S + 0x290);
	SpecHost = *(void**)(S + 0x298);
	Utils::Log("STWB: after spawn res=" + std::to_string((uintptr_t)ResHost) +
		" lobby=" + std::to_string((uintptr_t)LobbyHost) +
		" spec=" + std::to_string((uintptr_t)SpecHost) +
		" resPort=" + StwBeaconHostInfo(ResHost) +
		" lobbyPort=" + StwBeaconHostInfo(LobbyHost));
	if (ResHost && LobbyHost)
		Spawned = StwInitReservationState(World, Session, ResHost);
}

static APawn* StwSpawnPawnFor(AFortPlayerController* PC, UWorld* World, AGameMode* GM, int Attempt)
{
	if (!PC || !World || !GM)
		return nullptr;
	if (PC->Pawn)
		return PC->Pawn;

	TArray<AActor*> Starts;
	UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(World, APlayerStart::StaticClass(), &Starts);
	AActor* Start = nullptr;
	for (int s = 0; s < Starts.Num(); s++)
	{
		if (Starts[s] && Starts[s]->IsA(AFortPlayerStart::StaticClass()))
		{
			Start = Starts[s];
			break;
		}
	}
	if (!Start && Starts.Num() > 0)
		Start = Starts[0];

	FTransform T{};
	T.Rotation.W = 1.0f;
	T.Scale3D = FVector{ 1.0f, 1.0f, 1.0f };
	if (Start)
	{
		T = Start->GetTransform();
		float GroundZ = 0.f;
		if (StwTraceGroundZ(World, T.Translation.X, T.Translation.Y, 20000.f, &GroundZ))
			T.Translation.Z = GroundZ;
		else
			T.Translation.Z += 100.0f;
	}
	else
	{
		StwPlaceOnGround(nullptr, nullptr, World);
		if (StwHasGroundDest)
			T.Translation = StwGroundDest;
		else
			T.Translation.Z = 2000.0f;
	}

	static UClass* StwPawnClass = nullptr;
	if (!StwPawnClass)
	{
		StwPawnClass = UObject::FindObjectFast<UClass>("PlayerPawn_Generic_C");
		const char* Paths[] = {
			"/Game/Abilities/Player/Pawns/PlayerPawn_Generic.PlayerPawn_Generic_C",
			"/Game/Characters/Player/PlayerPawn_Generic.PlayerPawn_Generic_C",
			"/Game/Characters/PlayerPawn_Generic.PlayerPawn_Generic_C",
		};
		for (int p = 0; !StwPawnClass && p < 3; p++)
			StwPawnClass = Utils::StaticLoadObject<UClass>(Paths[p]);
		Utils::Log("STWP: pawn class=" + (StwPawnClass ? StwPawnClass->GetFullName() : std::string("NOT FOUND")));
	}
	if (StwPawnClass)
		GM->DefaultPawnClass = StwPawnClass;

	APawn* Pawn = GM->SpawnDefaultPawnAtTransform(PC, T);
	if (Pawn)
		PC->Possess(Pawn);

	Utils::Log("STWP: attempt=" + std::to_string(Attempt) +
		" starts=" + std::to_string(Starts.Num()) +
		" start=" + (Start ? Start->GetName() : std::string("none")) +
		" at=" + std::to_string(T.Translation.X) + "," + std::to_string(T.Translation.Y) + "," + std::to_string(T.Translation.Z) +
		" pawn=" + (Pawn ? Pawn->GetName() : std::string("null")) +
		" possessed=" + std::to_string(PC->Pawn == Pawn && Pawn != nullptr));
	return Pawn;
}

static std::unordered_map<void*, int> StwAttempts;
static std::unordered_map<void*, bool> StwClientReady;

void Gamemode::StwPlayerTick(UNetDriver* Driver)
{
	static ULONGLONG LastTry = 0;

	UWorld* World = (Driver && Driver->World) ? Driver->World : Utils::GetWorld();
	if (!World || !World->AuthorityGameMode || !StwWorldReady)
		return;

	AGameModeBase* Base = World->AuthorityGameMode;
	if (!Base->IsA(AFortGameModePvE::StaticClass()) && !Base->IsA(AFortGameModeOutpost::StaticClass()))
		return;

	StwBeaconHostsTick(World);
	StwRefreshReservationOwner(World, Base->GameSession);

	ULONGLONG Now = GetTickCount64();
	if (Now - LastTry < 1000)
		return;
	LastTry = Now;

	AGameMode* GM = (AGameMode*)Base;

	TArray<AFortPlayerController*> Players;
	auto FortGM = (AFortGameMode*)Base;
	for (int i = 0; i < FortGM->ConnectedPlayerControllers.Num(); i++)
	{
		auto P = FortGM->ConnectedPlayerControllers[i];
		if (P && P->IsA(AFortPlayerController::StaticClass()))
			Players.Add((AFortPlayerController*)P);
	}
	if (Players.Num() == 0 && Driver)
	{
		for (int i = 0; i < Driver->ClientConnections.Num(); i++)
		{
			UNetConnection* Conn = Driver->ClientConnections[i];
			APlayerController* PC = Conn ? Conn->PlayerController : nullptr;
			if (PC && PC->IsA(AFortPlayerController::StaticClass()))
				Players.Add((AFortPlayerController*)PC);
		}
	}
	if (Players.Num() == 0 && World->PersistentLevel)
	{
		ULevel* Level = World->PersistentLevel;
		for (int i = 0; i < Level->Actors.Num(); i++)
		{
			AActor* A = Level->Actors[i];
			if (A && A->IsA(AFortPlayerController::StaticClass()))
				Players.Add((AFortPlayerController*)A);
		}
	}
	if (Players.Num() == 0)
		return;

	for (int pi = 0; pi < Players.Num(); pi++)
	{
		auto FPC = Players[pi];
		if (!FPC)
			continue;

		if (!FPC->WorldInventory)
		{
			FPC->WorldInventory = Utils::SpawnActor<AFortInventory>({}, {}, FPC);
			if (FPC->WorldInventory)
			{
				FPC->WorldInventory->InventoryType = EFortInventoryType::World;
				FPC->WorldInventory->SetOwner(FPC);
				FPC->bHasInitializedWorldInventory = true;
				FPC->WorldInventory->HandleInventoryLocalUpdate();
				FPC->WorldInventory->ForceNetUpdate();
				FPC->ForceNetUpdate();
			}
			Utils::Log(std::string("STWP: spawned WorldInventory=") + (FPC->WorldInventory ? FPC->WorldInventory->GetName() : "null"));
		}

		if (FPC->Pawn)
		{
			StwSetupPlayer(FPC, World);
			bool bClientReady = FPC->bHasClientFinishedLoading || StwClientReady[FPC];
			if (!FPC->bHasServerFinishedLoading && bClientReady && StwPlayerSetup[FPC])
			{
				FPC->bHasClientFinishedLoading = true;
				FPC->bHasServerFinishedLoading = true;
				FPC->ForceNetUpdate();
				StwSetGameplayState(World, EFortGameplayState::NormalGameplay, "player ready");
				Utils::Log("STWP: bHasServerFinishedLoading=1");
			}
			continue;
		}

		int& Count = StwAttempts[FPC];
		if (Count >= 5)
			continue;
		Count++;

		if (!GM->HasMatchStarted())
		{
			Utils::Log("STWP: StartMatch state=" + GM->MatchState.ToString());
			GM->StartMatch();
			Utils::Log("STWP: match state now=" + GM->MatchState.ToString());
			if (FPC->Pawn)
			{
				Utils::Log("STWP: pawn spawned by StartMatch");
				continue;
			}
		}

		StwSpawnPawnFor(FPC, World, GM, Count);
	}
}

void Gamemode::StwPump()
{
	static ULONGLONG Last = 0;
	ULONGLONG Now = GetTickCount64();
	if (Now - Last < 500)
		return;
	Last = Now;
	if (!StwCheatRpcPatched)
		StwAllowLobbyCheatRpc();
	StwPlayerTick(nullptr);
	StwLobbyJoinPump();
}

void Gamemode::StwOnClientLoading(AFortPlayerController* PC, bool bFinished)
{
	if (!PC)
		return;
	UWorld* World = Utils::GetWorld();
	if (!World || !World->AuthorityGameMode)
		return;

	Utils::Log(std::string("STWL: client finishedLoading=") + (bFinished ? "1" : "0") +
		" client=" + std::to_string(PC->bHasClientFinishedLoading) +
		" server=" + std::to_string(PC->bHasServerFinishedLoading));

	StwClientReady[PC] = bFinished;

	if (!bFinished)
	{
		PC->bHasServerFinishedLoading = false;
		StwSetGameplayState(World, EFortGameplayState::EnteringZone, "client loading");
		PC->ForceNetUpdate();
		return;
	}

	if (PC->Pawn && StwPlayerSetup[PC])
	{
		PC->bHasClientFinishedLoading = true;
		PC->bHasServerFinishedLoading = true;
		PC->ForceNetUpdate();
		StwSetGameplayState(World, EFortGameplayState::NormalGameplay, "client loaded");
		Utils::Log("STWL: bHasServerFinishedLoading=1 after client load");
	}
	else
	{
		StwAttempts[PC] = 0;
		Utils::Log("STWL: pawn/setup pending, retry queued");
	}
}
