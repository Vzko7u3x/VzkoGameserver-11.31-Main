#include "Creative.h"

#ifdef CREATIVE_BUILD

#include "Gamemode.h"
#include "PC.h"
#include "Misc.h"
#include <map>

using namespace SDK;

static void(*LoadPlaysetOG)(UPlaysetLevelStreamComponent*) = decltype(LoadPlaysetOG)(__int64(GetModuleHandleW(0)) + 0x1EAE120);

static void CallLoadPlayset(UPlaysetLevelStreamComponent* Comp)
{
	__try
	{
		LoadPlaysetOG(Comp);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		Utils::Log("CREA: LoadPlayset a plante (contenu)");
	}
}

template<typename T>
static T* FindObjectByClassAndName(const char* Name)
{
	for (int i = 0; i < UObject::GObjects->Num(); i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (Obj && Obj->IsA(T::StaticClass()) && Obj->GetName() == Name)
			return (T*)Obj;
	}
	return nullptr;
}

static UClass* FindClassByName(const char* Name)
{
	for (int i = 0; i < UObject::GObjects->Num(); i++)
	{
		UObject* Obj = UObject::GObjects->GetByIndex(i);
		if (Obj && Obj->IsA(UClass::StaticClass()) && Obj->GetName() == Name)
			return (UClass*)Obj;
	}
	return nullptr;
}

static void ZeroCurveRow(void* ScalableFloat)
{
	*(void**)((char*)ScalableFloat + 0x8) = nullptr;
	*(uint64*)((char*)ScalableFloat + 0x10) = 0;
}

static uint8_t* FindWideStringRef(const wchar_t* Str)
{
	auto Module = (uint8_t*)GetModuleHandleW(nullptr);
	auto Nt = (PIMAGE_NT_HEADERS)(Module + ((PIMAGE_DOS_HEADER)Module)->e_lfanew);
	size_t Len = wcslen(Str) * sizeof(wchar_t);
	uint8_t* StrAddr = nullptr;
	auto Sec = IMAGE_FIRST_SECTION(Nt);
	for (int s = 0; s < Nt->FileHeader.NumberOfSections && !StrAddr; s++, Sec++)
	{
		if (Sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)
			continue;
		auto Start = Module + Sec->VirtualAddress;
		auto End = Start + Sec->Misc.VirtualSize - Len;
		for (auto i = Start; i < End; i++)
			if (memcmp(i, Str, Len) == 0) { StrAddr = i; break; }
	}
	if (!StrAddr)
		return nullptr;
	Sec = IMAGE_FIRST_SECTION(Nt);
	for (int s = 0; s < Nt->FileHeader.NumberOfSections; s++, Sec++)
	{
		if (!(Sec->Characteristics & IMAGE_SCN_MEM_EXECUTE))
			continue;
		auto Start = Module + Sec->VirtualAddress;
		auto End = Start + Sec->Misc.VirtualSize - 7;
		for (auto i = Start; i < End; i++)
		{
			if ((i[0] == 0x48 || i[0] == 0x4C) && i[1] == 0x8D && (i[2] & 0xC7) == 0x05)
			{
				if (i + 7 + *(int32_t*)(i + 3) == StrAddr)
					return i;
			}
		}
	}
	return nullptr;
}

static uintptr_t FindStartStreamingAdditionalPlaylistLevel()
{
	auto Ref = FindWideStringRef(L"PLAYLIST: Failed to locate valid level to be streamed %s");
	if (!Ref)
		return 0;
	uint8_t* Part = nullptr;
	for (int i = 0; i < 0x10000; i++)
	{
		auto P = Ref - i;
		if (P[0] == 0x48 && (P[1] == 0x83 || P[1] == 0x81) && P[2] == 0xEC) { Part = P; break; }
	}
	if (!Part)
		return 0;
	for (int i = 0; i < 2000; i++)
	{
		auto P = Part - i;
		if ((P[0] == 0x48 && P[1] == 0x8B && P[2] == 0xC4) || (P[0] == 0x48 && P[1] == 0x89 && P[2] == 0x5C) || (P[0] == 0x40 && P[1] == 0x55))
			return (uintptr_t)P;
	}
	return 0;
}

static void GiveCreativePhone(AFortPlayerControllerAthena* PC);
static void SetCreativeFlags(AFortPlayerControllerAthena* PC, bool bEnabled);

static std::vector<void*> IslandEntered;
static std::map<void*, float> LoadingDroppedAt;
static void(*TeleportToLinkedVolumeOG)(void*, void*, void*) = nullptr;

static void TeleportToLinkedVolumeHook(void* Context, void* Stack, void* Result)
{
	if (TeleportToLinkedVolumeOG)
		TeleportToLinkedVolumeOG(Context, Stack, Result);

	auto Portal = (AFortAthenaCreativePortal*)Context;
	if (!Portal || !Portal->LinkedVolume)
		return;

	auto GameMode = (AFortGameModeAthena*)UWorld::GetWorld()->AuthorityGameMode;
	if (!GameMode)
		return;

	auto PortalLoc = Portal->K2_GetActorLocation();
	AFortPlayerControllerAthena* PlayerController = nullptr;
	float Best = 1e30f;
	for (int i = 0; i < GameMode->AlivePlayers.Num(); i++)
	{
		auto PC = GameMode->AlivePlayers[i];
		if (!PC || !PC->MyFortPawn)
			continue;
		auto L = PC->MyFortPawn->K2_GetActorLocation();
		float D = (L.X - PortalLoc.X) * (L.X - PortalLoc.X) + (L.Y - PortalLoc.Y) * (L.Y - PortalLoc.Y) + (L.Z - PortalLoc.Z) * (L.Z - PortalLoc.Z);
		if (D < Best)
		{
			Best = D;
			PlayerController = PC;
		}
	}
	if (!PlayerController)
		return;

	auto PlayerPawn = PlayerController->MyFortPawn;

	GiveCreativePhone(PlayerController);
	SetCreativeFlags(PlayerController, true);
	if (std::find(IslandEntered.begin(), IslandEntered.end(), (void*)PlayerController) == IslandEntered.end())
		IslandEntered.push_back((void*)PlayerController);

	auto Location = Portal->LinkedVolume->K2_GetActorLocation();
	Location.Z = 10000;

	PlayerController->CreativePlotLinkedVolume = Portal->LinkedVolume;
	PlayerController->OnRep_CreativePlotLinkedVolume();

	PlayerPawn->K2_TeleportTo(Location, FRotator());
	PlayerPawn->BeginSkydiving(false);
	Utils::Log("CREA: TeleportPlayerToLinkedVolume " + PlayerController->PlayerState->GetPlayerName().ToString());
}

void Creative::HookPortalTeleport()
{
	static bool Done = false;
	if (Done)
		return;
	auto Fn = Misc::FindFunction(AFortAthenaCreativePortal::StaticClass(), "TeleportPlayerToLinkedVolume");
	if (!Fn)
	{
		Utils::Log("CREA: TeleportPlayerToLinkedVolume introuvable");
		return;
	}
	Done = true;
	TeleportToLinkedVolumeOG = (void(*)(void*, void*, void*))Fn->ExecFunction;
	Fn->ExecFunction = (decltype(Fn->ExecFunction))&TeleportToLinkedVolumeHook;
	Utils::Log("CREA: hook TeleportPlayerToLinkedVolume ok");
}

bool Creative::ReadyToStartMatch(AFortGameModeAthena* GM)
{
	if (!Gamemode::Ready || !GM->GameState)
		return false;
	auto GameState = (AFortGameStateAthena*)GM->GameState;

	static bool Done = false;
	if (!Done)
	{
		UFortPlaylistAthena* Playlist = Utils::StaticLoadObject<UFortPlaylistAthena>("/Game/Athena/Playlists/Creative/Playlist_PlaygroundV2.Playlist_PlaygroundV2");
		if (!Playlist)
			Playlist = FindObjectByClassAndName<UFortPlaylistAthena>("Playlist_PlaygroundV2");
		if (!Playlist)
		{
			Utils::Log("CREA: playlist introuvable, nouvel essai");
			return false;
		}

		Playlist->bRespawnInAir = true;
		ZeroCurveRow(&Playlist->RespawnHeight);
		Playlist->RespawnHeight.Value = 20000.f;
		ZeroCurveRow(&Playlist->RespawnTime);
		Playlist->RespawnTime.Value = 3.f;
		Playlist->RespawnType = (EAthenaRespawnType)1;
		Playlist->bAllowJoinInProgress = true;
		Playlist->GarbageCollectionFrequency = 999999999.f;

		GameState->CurrentPlaylistInfo.BasePlaylist = Playlist;
		GameState->CurrentPlaylistInfo.OverridePlaylist = Playlist;
		GameState->CurrentPlaylistInfo.PlaylistReplicationKey++;
		GameState->CurrentPlaylistId = Playlist->PlaylistId;
		GM->WarmupRequiredPlayerCount = 1;
		GameState->CurrentPlaylistInfo.MarkArrayDirty();

		GM->CurrentPlaylistId = Playlist->PlaylistId;
		GM->CurrentPlaylistName = Playlist->PlaylistName;

		GameState->OnRep_CurrentPlaylistId();
		GameState->OnRep_CurrentPlaylistInfo();

		Utils::Log("CREA: additional levels=" + std::to_string(Playlist->AdditionalLevels.Num()));
		auto StartStreaming = (void(*)(AFortGameStateAthena*, FName, bool))FindStartStreamingAdditionalPlaylistLevel();
		Utils::Log(std::string("CREA: StartStreamingAdditionalPlaylistLevel=") + (StartStreaming ? "trouve" : "introuvable"));
		auto KSL = UKismetStringLibrary::GetDefaultObj();
		bool bManual = false;
		for (int i = 0; i < Playlist->AdditionalLevels.Num(); i++)
		{
			std::string Asset = KSL->Conv_NameToString(Playlist->AdditionalLevels[i].ObjectID.AssetPathName).ToString();
			auto Dot = Asset.rfind('.');
			std::string Pkg = Dot == std::string::npos ? Asset : Asset.substr(0, Dot);
			int Before = GameState->AdditionalPlaylistLevelsStreamed.Num();
			if (StartStreaming)
			{
				std::string ErbName = Dot == std::string::npos ? Asset : Asset.substr(Dot);
				std::wstring WErb(ErbName.begin(), ErbName.end());
				StartStreaming(GameState, KSL->Conv_StringToName(FString(WErb.c_str())), false);
			}
			int After = GameState->AdditionalPlaylistLevelsStreamed.Num();
			Utils::Log("CREA: stream natif " + std::to_string(i) + " " + Asset + " streamed " + std::to_string(Before) + "->" + std::to_string(After));
			if (After > Before)
				continue;

			bool bStreamOk = true;
			ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(UWorld::GetWorld(), Playlist->AdditionalLevels[i], FVector(), FRotator(), &bStreamOk);
			if (bStreamOk)
			{
				std::wstring WPkg(Pkg.begin(), Pkg.end());
				GameState->AdditionalPlaylistLevelsStreamed.Add(KSL->Conv_StringToName(FString(WPkg.c_str())));
				bManual = true;
			}
			Utils::Log("CREA: stream manuel " + std::to_string(i) + " ok=" + (bStreamOk ? "Y" : "N") + " " + Pkg);
		}
		if (bManual)
			GameState->OnRep_AdditionalPlaylistLevelsStreamed();

		HookPortalTeleport();
		Done = true;
		Utils::Log("CREA: playlist PlaygroundV2 prete");
	}

	static bool Listened = false;
	if (!Listened)
	{
		auto Engine = Utils::GetEngine();
		auto World = Utils::GetWorld();
		if (!Engine || !World)
		{
			Utils::Log("CREA: engine/world null, nouvel essai");
			return false;
		}
		Listened = true;

		FName Name = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(TEXT("GameNetDriver"));
		UNetDriver* Driver = CreateNetDriver(Engine, World, Name);

		Driver->World = World;
		Driver->NetDriverName = Name;

		FString Error;
		FURL InURL = FURL();
		InURL.Port = 7777;

		InitListen(Driver, World, InURL, true, Error);
		SetWorld(Driver, World);

		World->NetDriver = Driver;
		if (World->LevelCollections.Num() >= 2)
		{
			World->LevelCollections[0].NetDriver = Driver;
			World->LevelCollections[1].NetDriver = Driver;
		}
		if (GM->GameSession)
			GM->GameSession->MaxPlayers = 100;

		GM->bWorldIsReady = true;
		Utils::Log("CREA: ecoute sur le port 7777");
	}

	static bool WarmupReady = false;
	if (!WarmupReady)
	{
		TArray<AActor*> WarmupActors;
		UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), AFortPlayerStartWarmup::StaticClass(), &WarmupActors);
		int WarmupSpots = WarmupActors.Num();
		WarmupActors.FreeArray();

		static ULONGLONG WarmupWaitStart = GetTickCount64();
		if (WarmupSpots <= 0 && GetTickCount64() - WarmupWaitStart < 60000)
			return false;
		WarmupReady = true;
		if (WarmupSpots <= 0)
		{
			Utils::Log("CREA: aucun point de warmup apres 60s, spawn de secours");
			Utils::SpawnActor<AFortPlayerStartWarmup>(FVector{ 0.f, 0.f, 5000.f });
		}
		Utils::Log("CREA: warmup pret, spots=" + std::to_string(WarmupSpots));
	}

	return GM->NumPlayers > 0;
}

static void GiveCreativePhone(AFortPlayerControllerAthena* PC);
static void SetCreativeFlags(AFortPlayerControllerAthena* PC, bool bEnabled);

static std::map<AFortPlayerControllerAthena*, float> NextPortalTry;
static std::map<AFortPlayerControllerAthena*, float> NextRestartTry;
static std::map<AFortPlayerControllerAthena*, float> LastXPGiven;
static std::map<AFortPlayerControllerAthena*, float> DeadSince;
static std::vector<void*> CosmeticPawns;
static std::vector<void*> PlaysetFixed;
static std::vector<AFortPlayerControllerAthena*> TeleportedPlayers;

void Creative::TickFlush(UNetDriver* Driver)
{
	UWorld* World = Driver->World ? Driver->World : UWorld::GetWorld();
	if (!World)
		return;
	auto GameMode = (AFortGameModeAthena*)World->AuthorityGameMode;
	auto GameState = (AFortGameStateAthena*)World->GameState;
	if (!GameMode || !GameState)
		return;

	float Now = UGameplayStatics::GetDefaultObj()->GetTimeSeconds(World);

	if (GameState->GamePhase < EAthenaGamePhase::Aircraft)
		GameState->WarmupCountdownEndTime = Now + 600.f;

	for (int i = 0; i < GameMode->AlivePlayers.Num(); i++)
	{
		auto PC = GameMode->AlivePlayers[i];
		if (!PC)
			continue;
		auto PS = (AFortPlayerStateAthena*)PC->PlayerState;
		if (!PS || PS->bIsABot)
			continue;

		float& Last = LastXPGiven[PC];
		if (Last == 0.f)
			Last = Now;
		else if (Now - Last >= 60.f)
		{
			Last = Now;
			Utils::SendXP(PS, CreativeXPPerMinute);
			Utils::Log("CREA: xp +" + std::to_string(CreativeXPPerMinute) + " " + PS->GetPlayerName().ToString());
		}

		if (!PC->OwnedPortal)
		{
			float& NextTry = NextPortalTry[PC];
			if (Now >= NextTry)
			{
				NextTry = Now + 2.f;
				if (GameState->CreativePortalManager)
					Utils::Log("CREA: retry portail avail=" + std::to_string(GameState->CreativePortalManager->AvailablePortals.Num()) + " all=" + std::to_string(GameState->CreativePortalManager->AllPortals.Num()));
				OnPlayerJoined(PC);
			}
		}

		if (!PC->Pawn)
		{
			float& NextRestart = NextRestartTry[PC];
			if (Now >= NextRestart)
			{
				NextRestart = Now + 3.f;
				Utils::Log("CREA: RestartPlayer " + PS->GetPlayerName().ToString());
				GameMode->RestartPlayer(PC);
				Utils::Log(std::string("CREA: pawn apres restart=") + (PC->Pawn ? "Y" : "N"));
				if (PC->Pawn)
				{
					Utils::Log("CREA: init joueur apres spawn");
					PC::OnLoadingScreenDroppedPE(PC);
				}
			}
			continue;
		}

		if (PC->Pawn && PC->bLoadingScreenDropped && LoadingDroppedAt.find((void*)PC) == LoadingDroppedAt.end())
			LoadingDroppedAt[(void*)PC] = Now;
		float SinceDrop = LoadingDroppedAt.count((void*)PC) ? Now - LoadingDroppedAt[(void*)PC] : 0.f;
		if (PC->Pawn && PC->bLoadingScreenDropped && SinceDrop >= 5.f &&
			std::find(TeleportedPlayers.begin(), TeleportedPlayers.end(), (void*)PC) == TeleportedPlayers.end())
		{
			bool EnteredIsland = std::find(IslandEntered.begin(), IslandEntered.end(), (void*)PC) != IslandEntered.end();
			AFortVolume* TargetVol = nullptr;
			if (EnteredIsland && PC->OwnedPortal && PC->OwnedPortal->LinkedVolume)
			{
				auto LSC = (UPlaysetLevelStreamComponent*)PC->OwnedPortal->LinkedVolume->GetComponentByClass(UPlaysetLevelStreamComponent::StaticClass());
				if (LSC && LSC->StreamedLevel && LSC->StreamedLevel->IsLevelLoaded())
					TargetVol = PC->OwnedPortal->LinkedVolume;
			}
			if (!EnteredIsland)
			{
				static AFortVolume* HubVol = nullptr;
				static bool HubSearched = false;
				if (!HubSearched)
				{
					HubSearched = true;
					TArray<AActor*> Vols;
					UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), AFortVolume::StaticClass(), &Vols);
					for (int i = 0; i < Vols.Num(); i++)
						if (Vols[i]->GetName().find("Hub") != std::string::npos) { HubVol = (AFortVolume*)Vols[i]; break; }
					Utils::Log(std::string("CREA: hub volume=") + (HubVol ? HubVol->GetName() : "introuvable"));
				}
				TargetVol = HubVol;
			}
			if (TargetVol)
			{
				TeleportedPlayers.push_back(PC);
				auto Loc = TargetVol->K2_GetActorLocation();
				Loc.Z = 10000;
				if (EnteredIsland)
				{
					GiveCreativePhone(PC);
					SetCreativeFlags(PC, true);
					PC->CreativePlotLinkedVolume = TargetVol;
					PC->OnRep_CreativePlotLinkedVolume();
				}
				PC->MyFortPawn->K2_TeleportTo(Loc, FRotator());
				((AFortPlayerPawnAthena*)PC->MyFortPawn)->BeginSkydiving(false);
				Utils::Log(std::string("CREA: joueur teleporte ") + (EnteredIsland ? "sur son ile" : "dans le hub"));
			}
		}

		if (PC->OwnedPortal && PC->OwnedPortal->LinkedVolume)
		{
			auto Vol = PC->OwnedPortal->LinkedVolume;
			auto LSC = (UPlaysetLevelStreamComponent*)Vol->GetComponentByClass(UPlaysetLevelStreamComponent::StaticClass());
			if (LSC && LSC->StreamedLevel && std::find(PlaysetFixed.begin(), PlaysetFixed.end(), (void*)LSC) == PlaysetFixed.end() && LSC->StreamedLevel->IsLevelLoaded())
			{
				PlaysetFixed.push_back(LSC);
				auto& CPD = LSC->ClientPlaysetData;
				auto KSL = UKismetStringLibrary::GetDefaultObj();
				std::string Unique = KSL->Conv_NameToString(CPD.UniquePackageName).ToString();
				std::string Asset = KSL->Conv_NameToString(LSC->StreamedLevel->WorldAsset.ObjectID.AssetPathName).ToString();
				Utils::Log(std::string("CREA: ile chargee serveur valid=") + (CPD.bValid ? "Y" : "N") + " unique=" + Unique + " asset=" + Asset);
				if (Unique.empty() || Unique == "None")
				{
					auto Dot = Asset.find('.');
					std::string Pkg = Dot == std::string::npos ? Asset : Asset.substr(0, Dot);
					std::wstring WPkg(Pkg.begin(), Pkg.end());
					CPD.UniquePackageName = KSL->Conv_StringToName(FString(WPkg.c_str()));
				}
				CPD.bValid = 1;
				Vol->SetNetDormancy(ENetDormancy::DORM_Awake);
				Vol->FlushNetDormancy();
				Vol->ForceNetUpdate();
				Utils::Log("CREA: ClientPlaysetData force valid vol=" + Vol->GetName() + " dorm=" + std::to_string((int)Vol->NetDormancy) + ", unique=" + KSL->Conv_NameToString(CPD.UniquePackageName).ToString());
			}
		}

		if (PC->MyFortPawn && PC->ClientQuickBars)
		{
			PC->ClientQuickBars->K2_SetActorLocation(PC->MyFortPawn->K2_GetActorLocation(), false, nullptr, true);
			PC->ClientQuickBars->SetNetDormancy(ENetDormancy::DORM_Awake);
			PC->ClientQuickBars->ForceNetUpdate();
		}
		if (PC->MyFortPawn && PC->WorldInventory)
		{
			PC->WorldInventory->K2_SetActorLocation(PC->MyFortPawn->K2_GetActorLocation(), false, nullptr, true);
			PC->WorldInventory->SetNetDormancy(ENetDormancy::DORM_Awake);
			PC->WorldInventory->ForceNetUpdate();
		}

		if (PC->MyFortPawn && std::find(CosmeticPawns.begin(), CosmeticPawns.end(), (void*)PC->MyFortPawn) == CosmeticPawns.end())
		{
			CosmeticPawns.push_back(PC->MyFortPawn);
			PC::ApplyCosmetics(PC);
		}

		auto It = DeadSince.find(PC);
		if (It != DeadSince.end())
		{
			if (PC->MyFortPawn && PC->MyFortPawn->GetHealth() > 0.f)
			{
				DeadSince.erase(It);
			}
			else if (Now - It->second >= 3.2f)
			{
				DeadSince.erase(It);
				Utils::Log("CREA: respawn manuel");
				PC->RespawnPlayerAfterDeath(true);
			}
		}
	}
}

static void GiveCreativePhone(AFortPlayerControllerAthena* PC)
{
	static UFortItemDefinition* PhoneDef = nullptr;
	static bool Searched = false;
	if (!Searched)
	{
		Searched = true;
		PhoneDef = FindObjectByClassAndName<UFortItemDefinition>("WID_CreativeTool");
		if (!PhoneDef)
			PhoneDef = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/Prototype/WID_CreativeTool.WID_CreativeTool");
		Utils::Log(std::string("CREA: telephone creatif=") + (PhoneDef ? "trouve" : "introuvable"));
	}
	if (!PhoneDef || !PC->WorldInventory)
		return;

	bool HasPhone = false;
	for (int i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
	{
		if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition == PhoneDef)
		{
			HasPhone = true;
			break;
		}
	}
	if (!HasPhone)
	{
		Inventory::GiveItem(PC, PhoneDef, 1, 0);
		PC->ClientCreativePhoneCreated();
	}
}

static void SetCreativeFlags(AFortPlayerControllerAthena* PC, bool bEnabled)
{
	PC->bIsCreativeModeEnabled = bEnabled;
	PC->OnRep_IsCreativeModeEnabled();
	if (bEnabled)
	{
		PC->bIsCreativeQuickbarEnabled = true;
		PC->OnRep_IsCreativeQuickbarEnabled(false);
		PC->bIsCreativeQuickmenuEnabled = true;
		PC->bBuildFree = true;
	}
	else
	{
		bool Old = PC->bIsCreativeQuickbarEnabled;
		PC->bIsCreativeQuickbarEnabled = false;
		PC->OnRep_IsCreativeQuickbarEnabled(Old);
		PC->bIsCreativeQuickmenuEnabled = false;
	}
}

void Creative::OnPlayerJoined(AFortPlayerControllerAthena* PlayerController)
{
	if (!PlayerController || !PlayerController->PlayerState)
		return;
	auto GameState = (AFortGameStateAthena*)UWorld::GetWorld()->GameState;
	auto PlayerState = (AFortPlayerStateAthena*)PlayerController->PlayerState;
	if (!GameState)
	{
		Utils::Log("CREA: pas de gamestate au join");
		return;
	}
	auto Manager = GameState->CreativePortalManager;
	if (!Manager)
	{
		Utils::Log("CREA: pas de portal manager");
		return;
	}

	AFortAthenaCreativePortal* Portal = nullptr;
	if (Manager->AvailablePortals.Num() > 0)
	{
		Portal = Manager->AvailablePortals[0];
		Manager->AvailablePortals.Remove(0);
		Manager->UsedPortals.Add(Portal);
	}
	else
	{
		for (int i = 0; i < Manager->AllPortals.Num(); i++)
		{
			auto Candidate = Manager->AllPortals[i];
			if (Candidate && Candidate->OwningPlayer.ReplicationBytes.Num() == 0)
			{
				Portal = Candidate;
				Manager->UsedPortals.Add(Portal);
				break;
			}
		}
	}

	if (!Portal)
	{
		Utils::Log("CREA: aucun portail libre");
		return;
	}

	Utils::Log("CREA: portail attribue a " + PlayerState->GetPlayerName().ToString());

	Portal->bIsPublishedPortal = false;
	Portal->OnRep_PublishedPortal();
	Portal->OwningPlayer = PlayerState->UniqueId;
	Portal->OnRep_OwningPlayer();
	Portal->bPortalOpen = true;
	Portal->OnRep_PortalOpen();
	Portal->SetNetDormancy(ENetDormancy::DORM_Awake);
	Portal->FlushNetDormancy();
	Portal->ForceNetUpdate();

	if (!Portal->LinkedVolume)
	{
		Utils::Log("CREA: portail sans volume lie");
		PlayerController->OwnedPortal = Portal;
		return;
	}

	auto Volume = Portal->LinkedVolume;
	auto LevelSaveComponent = (UFortLevelSaveComponent*)Volume->GetComponentByClass(UFortLevelSaveComponent::StaticClass());

	static UFortCreativeRealEstatePlotItemDefinition* PlotDef = nullptr;
	static bool PlotSearched = false;
	if (!PlotSearched)
	{
		PlotSearched = true;
		PlotDef = FindObjectByClassAndName<UFortCreativeRealEstatePlotItemDefinition>("Temperate_Medium");
		if (!PlotDef)
			PlotDef = Utils::StaticLoadObject<UFortCreativeRealEstatePlotItemDefinition>("/Game/Playgrounds/Items/Plots/Temperate_Medium.Temperate_Medium");
		Utils::Log(std::string("CREA: plot Temperate_Medium=") + (PlotDef ? "trouve" : "introuvable"));
	}

	if (!LevelSaveComponent)
	{
		Utils::Log("CREA: pas de UFortLevelSaveComponent sur le volume");
	}
	else if (!LevelSaveComponent->RestrictedPlotDefinition && PlotDef)
	{
		LevelSaveComponent->AccountIdOfOwner = PlayerState->UniqueId;
		LevelSaveComponent->bIsLoaded = true;
		LevelSaveComponent->bLoadPlaysetFromPlot = true;
		LevelSaveComponent->bAutoLoadFromRestrictedPlotDefinition = true;
		LevelSaveComponent->RestrictedPlotDefinition = PlotDef;
	}

	auto LevelStreamComponent = (UPlaysetLevelStreamComponent*)Volume->GetComponentByClass(UPlaysetLevelStreamComponent::StaticClass());
	if (!LevelStreamComponent)
	{
		Utils::Log("CREA: pas de UPlaysetLevelStreamComponent sur le volume");
	}
	else if (PlotDef)
	{
		UFortPlaysetItemDefinition* IslandPlayset = nullptr;
		auto PathName = UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(PlotDef->BasePlayset.ObjectID.AssetPathName).ToString();
		if (!PathName.empty())
			IslandPlayset = Utils::StaticLoadObject<UFortPlaysetItemDefinition>(PathName);
		if (!IslandPlayset)
			Utils::Log("CREA: playset de l'ile introuvable (" + PathName + ")");
		else
		{
			LevelStreamComponent->SetPlayset(IslandPlayset);
			CallLoadPlayset(LevelStreamComponent);
			auto& CPD = LevelStreamComponent->ClientPlaysetData;
			auto VL = Volume->K2_GetActorLocation();
			Utils::Log("CREA: volume loc=" + std::to_string((int)VL.X) + "," + std::to_string((int)VL.Y) + "," + std::to_string((int)VL.Z));
			Utils::Log(std::string("CREA: playset ") + IslandPlayset->GetName() + " clientdata valid=" + (CPD.bValid ? "Y" : "N") +
				" pkg=" + UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(CPD.PackageName).ToString() +
				" loc=" + std::to_string((int)CPD.Location.X) + "," + std::to_string((int)CPD.Location.Y) + "," + std::to_string((int)CPD.Location.Z) +
				" streamed=" + (LevelStreamComponent->StreamedLevel ? "Y" : "N"));
		}
	}

	static UClass* SettingsMachineClass = nullptr;
	static bool SettingsSearched = false;
	if (!SettingsSearched)
	{
		SettingsSearched = true;
		SettingsMachineClass = FindClassByName("MinigameSettingsMachine_C");
		Utils::Log(std::string("CREA: MinigameSettingsMachine_C=") + (SettingsMachineClass ? "trouve" : "introuvable"));
	}
	if (SettingsMachineClass)
	{
		auto SettingsMachine = Utils::SpawnActor<AFortMinigameSettingsBuilding>(Volume->K2_GetActorLocation(), {}, Volume, SettingsMachineClass);
		if (SettingsMachine)
		{
			SettingsMachine->SettingsVolume = Volume;
			SettingsMachine->OnRep_SettingsVolume();
			SettingsMachine->CreativeLinkComponent = (UFortCreativeVolumeLinkComponent*)Volume->GetComponentByClass(UFortCreativeVolumeLinkComponent::StaticClass());
			auto MinigameVolumeComponent = (UFortMinigameVolumeComponent*)Volume->GetComponentByClass(UFortMinigameVolumeComponent::StaticClass());
			if (MinigameVolumeComponent)
				MinigameVolumeComponent->CurrentMinigameSettingsMachine = SettingsMachine;
		}
		else
		{
			Utils::Log("CREA: echec spawn settings machine");
		}
	}

	Volume->VolumeState = EVolumeState::Ready;
	Volume->OnRep_VolumeState();

	PlayerController->OwnedPortal = Portal;

	PlayerController->CreativePlotLinkedVolume = PlayerController->GetCurrentVolume();
	PlayerController->OnRep_CreativePlotLinkedVolume();

	Utils::Log("CREA: portail configure");
}

void Creative::OnPawnDied(AFortPlayerControllerAthena* DeadPC, FFortPlayerDeathReport& DeathReport)
{
	if (!DeadPC)
		return;
	auto World = UWorld::GetWorld();
	float Now = World ? UGameplayStatics::GetDefaultObj()->GetTimeSeconds(World) : 0.f;
	DeadSince[DeadPC] = Now;
	for (auto It2 = TeleportedPlayers.begin(); It2 != TeleportedPlayers.end(); ++It2)
		if (*It2 == DeadPC) { TeleportedPlayers.erase(It2); break; }
	Utils::Log("CREA: mort enregistree, respawn dans 3s");
}

static void TeleportPlayerToLinkedVolume(AFortAthenaCreativePortal* Portal, AFortPlayerPawn* PlayerPawn)
{
	if (!Portal || !PlayerPawn)
		return;
	auto PlayerController = (AFortPlayerControllerAthena*)PlayerPawn->Controller;
	if (!PlayerController)
		return;
	if (!Portal->LinkedVolume)
	{
		Utils::Log("CREA: teleport refuse, pas de volume lie");
		return;
	}

	GiveCreativePhone(PlayerController);
	SetCreativeFlags(PlayerController, true);

	auto Location = Portal->LinkedVolume->K2_GetActorLocation();
	Location.Z = 10000.f;

	PlayerController->CreativePlotLinkedVolume = Portal->LinkedVolume;
	PlayerController->OnRep_CreativePlotLinkedVolume();

	PlayerPawn->K2_TeleportTo(Location, FRotator());
	PlayerPawn->BeginSkydiving(false);
	Utils::Log("CREA: joueur teleporte sur son ile");
}

static void ServerTeleportToPlaygroundLobbyIsland(AFortPlayerControllerAthena* PlayerController)
{
	if (!PlayerController)
		return;
	auto GameMode = (AFortGameModeAthena*)UWorld::GetWorld()->AuthorityGameMode;

	static UFortItemDefinition* PhoneDef = nullptr;
	static bool Searched = false;
	if (!Searched)
	{
		Searched = true;
		PhoneDef = FindObjectByClassAndName<UFortItemDefinition>("WID_CreativeTool");
	}

	if (PhoneDef && PlayerController->WorldInventory)
	{
		for (int i = 0; i < PlayerController->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
		{
			if (PlayerController->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition == PhoneDef)
			{
				Inventory::RemoveItem(PlayerController, PlayerController->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid);
				break;
			}
		}
	}

	SetCreativeFlags(PlayerController, false);

	if (GameMode && PlayerController->Pawn)
	{
		AActor* Start = GameMode->ChoosePlayerStart(PlayerController);
		if (Start)
			PlayerController->Pawn->K2_TeleportTo(Start->K2_GetActorLocation(), Start->K2_GetActorRotation());
	}

	PlayerController->CreativePlotLinkedVolume = PlayerController->GetCurrentVolume();
	PlayerController->OnRep_CreativePlotLinkedVolume();
	Utils::Log("CREA: joueur renvoye au hub");
}

static void ServerGiveCreativeItem(AFortPlayerControllerAthena* PlayerController, void* EventParams)
{
	if (!PlayerController || !EventParams)
		return;
	auto Entry = (FFortItemEntry*)EventParams;
	if (!Entry->ItemDefinition)
		return;
	Inventory::GiveItem(PlayerController, Entry->ItemDefinition, (std::max)(Entry->Count, 1), Entry->LoadedAmmo);
	Utils::Log("CREA: item creatif donne " + Entry->ItemDefinition->GetName());
}

bool Creative::HandleServerRPC(UObject* Obj, UFunction* Func, void* EventParams)
{
	if (!Obj || !Func)
		return false;

	static FName NTeleport, NLobby, NGive, NSpeed, NSprint;
	static bool NamesInit = false;
	if (!NamesInit)
	{
		NamesInit = true;
		auto Lib = UKismetStringLibrary::GetDefaultObj();
		NTeleport = Lib->Conv_StringToName(TEXT("TeleportPlayerToLinkedVolume"));
		NLobby = Lib->Conv_StringToName(TEXT("ServerTeleportToPlaygroundLobbyIsland"));
		NGive = Lib->Conv_StringToName(TEXT("ServerGiveCreativeItem"));
		NSpeed = Lib->Conv_StringToName(TEXT("ServerCreativeSetFlightSpeedIndex"));
		NSprint = Lib->Conv_StringToName(TEXT("ServerCreativeSetFlightSprint"));
	}

	auto Match = [&](FName& N) { return Func->Name.ComparisonIndex == N.ComparisonIndex && Func->Name.Number == N.Number; };

	if (Match(NTeleport))
	{
		auto PlayerPawn = EventParams ? *(AFortPlayerPawn**)EventParams : nullptr;
		TeleportPlayerToLinkedVolume((AFortAthenaCreativePortal*)Obj, PlayerPawn);
		return true;
	}
	if (Match(NLobby))
	{
		ServerTeleportToPlaygroundLobbyIsland((AFortPlayerControllerAthena*)Obj);
		return true;
	}
	if (Match(NGive))
	{
		ServerGiveCreativeItem((AFortPlayerControllerAthena*)Obj, EventParams);
		return true;
	}
	if (Match(NSpeed))
	{
		auto PC = (AFortPlayerControllerAthena*)Obj;
		PC->FlyingModifierIndex = EventParams ? *(int32*)EventParams : 0;
		PC->OnRep_FlyingModifierIndex();
		return true;
	}
	if (Match(NSprint))
	{
		auto PC = (AFortPlayerControllerAthena*)Obj;
		PC->bIsFlightSprinting = EventParams ? *(bool*)EventParams : false;
		PC->OnRep_IsFlightSprinting();
		return true;
	}
	return false;
}

#endif
