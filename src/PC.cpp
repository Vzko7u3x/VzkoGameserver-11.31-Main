#include "PC.h"
#include "Creative.h"
#include "Quest.h"
#include "Gamemode.h"
#include "MinHook.h"

using namespace SDK;

void (*LoadingScreenDroppedOG)(AFortPlayerControllerAthena*);
void (*GetPlayerViewPointOG)(AFortPlayerControllerAthena* PC, FVector& Loc, FRotator& Rot);
void (*ServerAttemptInteractOG)(UFortControllerComponent_Interaction* Comp, AActor* ReceivingActor, UPrimitiveComponent* InteractComponent, ETInteractionType InteractType, UObject* OptionalData, EInteractionBeingAttempted InteractionBeingAttempted);
__int64 (*OnDamageServerOG)(ABuildingSMActor* Actor, float Damage, FGameplayTagContainer DamageTags, FVector Momentum, FHitResult HitInfo, AFortPlayerControllerAthena* InstigatedBy, AActor* DamageCauser, FGameplayEffectContextHandle EffectContext);
void (*ClientOnPawnDiedOG)(AFortPlayerControllerAthena*, FFortPlayerDeathReport);
void (*DestroyPickupOG)(AFortPickup*);
static void (*HandleStartingNewPlayerOG)(AFortGameModeAthena*, APlayerController*);
static void CallHspOG(AFortGameModeAthena* GM, APlayerController* NewPlayer);
static void (*EnterAircraftOG)(UObject* PC, AActor* Aircraft);
static void (*ServerAddMapMarkerOG)(UAthenaMarkerComponent* Comp, const FFortClientMarkerRequest& MarkerRequest);
static void (*ServerSetInAircraftOG)(AFortPlayerStateAthena* PlayerState, bool a2);

UClass* LettersClass = nullptr;
UProperty* QuestItem = nullptr;
UProperty* BackendNameProp = nullptr;

void PC::InitLoadingScreenHook()
{
    static auto Base = __int64(GetModuleHandleW(0));
    Utils::Log("Initializing STW Loading Screen Hook...");
    MH_CreateHook((LPVOID)(Base + 0x1E3D9E0), LoadingScreenDropped, (LPVOID*)&LoadingScreenDroppedOG);
}

void PC::InitHooks()
{
	static auto Base = __int64(GetModuleHandleW(0));
	Utils::Log("Initializing PC Hooks...");

	MH_CreateHook((LPVOID)(Base + 0x1E3D9E0), LoadingScreenDropped, (LPVOID*)&LoadingScreenDroppedOG);
	MH_CreateHook((LPVOID)(Base + 0x1E181D0), GetPlayerViewPoint, (LPVOID*)&GetPlayerViewPointOG);
	MH_CreateHook((LPVOID)(Base + 0x2176A20), OnDamageServer, (LPVOID*)&OnDamageServerOG);
	MH_CreateHook((LPVOID)(Base + 0x2446300), ClientOnPawnDied, (LPVOID*)&ClientOnPawnDiedOG);
	MH_CreateHook((LPVOID)(Base + 0x19A0480), HandleStartingNewPlayer, (LPVOID*)&HandleStartingNewPlayerOG);

	Utils::SwapVTable(UFortControllerComponent_Aircraft::StaticClass()->DefaultObject, 0x82, ServerAttemptAircraftJump);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x230,
	                  ServerCreateBuildingActor);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x10A,
	                  ServerAcknowledgePossession);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x1C3,
	                  ServerPlayEmoteItem);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x209,
	                  ServerExecuteInventoryItem);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x232,
	                  ServerEditBuildingActor);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x22C,
	                  ServerRepairBuildingActor);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x235,
	                  ServerEndEditingBuildingActor);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x237,
	                  ServerBeginEditingBuildingActor);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass Athena_PlayerController.Athena_PlayerController_C")->DefaultObject, 0x21D,
	                  ServerAttemptInventoryDrop);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass PlayerPawn_Athena.PlayerPawn_Athena_C")->DefaultObject, 0x1D6,
	                  ServerHandlePickup);
	Utils::SwapVTable(UObject::FindObject<UClass>("BlueprintGeneratedClass PlayerPawn_Athena.PlayerPawn_Athena_C")->DefaultObject, 0x1E1,
	                  ServerSendZiplineState);
}

void PC::ServerSetInAircraft(AFortPlayerStateAthena* PlayerState, bool a2)
{
	AFortPlayerControllerAthena* PC = (AFortPlayerControllerAthena*)PlayerState->Owner;

	if (PC && PC->WorldInventory)
	{
		for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
		{
			if (((UFortWorldItemDefinition*)PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition)->bCanBeDropped)
				Inventory::RemoveItem(PC, PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid);
		}
	}

	return ServerSetInAircraftOG(PlayerState, a2);
}

void PC::ServerAddMapMarker(UAthenaMarkerComponent* Comp, const FFortClientMarkerRequest& MarkerRequest)
{
	AFortPlayerControllerAthena* PC = (AFortPlayerControllerAthena*)Comp->GetOwner();
	AFortPlayerStateAthena* PlayerState = (AFortPlayerStateAthena*)PC->PlayerState;

	FFortWorldMarkerData MarkerData{};
	FFortWorldMarkerDataCtor(&MarkerData);

	FMarkerID MarkerID{};
	MarkerID.PlayerID = PlayerState->PlayerID;
	MarkerID.InstanceID = MarkerRequest.InstanceID;

	MarkerData.MarkerType = MarkerRequest.MarkerType;
	MarkerData.Owner = PlayerState;
	MarkerData.WorldPosition = MarkerRequest.WorldPosition;
	MarkerData.WorldNormal = MarkerRequest.WorldNormal;
	MarkerData.WorldPositionOffset = MarkerRequest.WorldPositionOffset;
	MarkerData.MarkerID = MarkerID;

	for (size_t i = 0; i < PlayerState->PlayerTeam->TeamMembers.Num(); i++)
	{
		if (PlayerState->PlayerTeam->TeamMembers[i]->IsA(AFortPlayerControllerAthena::StaticClass()) && PlayerState->PlayerTeam->TeamMembers[i] != PC)
		{
			((AFortPlayerControllerAthena*)PlayerState->PlayerTeam->TeamMembers[i])->MarkerComponent->ClientAddMarker(MarkerData);
		}
	}
}

void PC::ServerRemoveMapMarker(UAthenaMarkerComponent* Comp, FMarkerID MarkerID, ECancelMarkerReason CancelReason)
{
	AFortPlayerControllerAthena* PC = (AFortPlayerControllerAthena*)Comp->GetOwner();
	AFortPlayerStateAthena* PlayerState = (AFortPlayerStateAthena*)PC->PlayerState;

	for (size_t i = 0; i < PlayerState->PlayerTeam->TeamMembers.Num(); i++)
	{
		AFortPlayerControllerAthena* pc = (AFortPlayerControllerAthena*)PlayerState->PlayerTeam->TeamMembers[i];
		if (pc->IsA(AFortPlayerControllerAthena::StaticClass()) && PlayerState->PlayerTeam->TeamMembers[i] != PC)
		{
			pc->MarkerComponent->ClientCancelMarker(MarkerID);
		}
	}
}

void PC::EnterAircraft(AFortPlayerControllerAthena* PC, AActor* Aircraft)
{
	auto PCV2 = reinterpret_cast<AFortPlayerController*>(((UActorComponent*)PC)->GetOwner());
	
	if (!PCV2)
		return;
	
	EnterAircraftOG(PC, Aircraft);
	
	for (size_t i = 0; i < PCV2->WorldInventory->Inventory.ItemInstances.Num(); i++)
	{
		if (((UFortWorldItemDefinition*)PCV2->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.ItemDefinition)->bCanBeDropped)
		{
			Inventory::RemoveItem(PCV2, PCV2->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.ItemDefinition, PCV2->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.Count);
			break;
		}
	}
}

void PC::HandleStartingNewPlayer(AFortGameModeAthena* GM, APlayerController* NewPlayer)
{
	Utils::Log("HSP: enter");
	Gamemode::EnsureAthenaDataTables();
	auto PlayerController = reinterpret_cast<AFortPlayerControllerAthena*>(NewPlayer);
	if (!PlayerController || !PlayerController->PlayerState)
	{
		Utils::Log("HSP: no player state, calling OG only");
		CallHspOG(GM, NewPlayer);
		return;
	}
	auto PlayerState = reinterpret_cast<AFortPlayerState*>(PlayerController->PlayerState);
	
	PlayerState->WorldPlayerId = PlayerState->PlayerID;

	static bool First = false;
	if (!First)
	{
		auto World = UWorld::GetWorld();
		auto GameState = World ? (AFortGameStateAthena*)World->GameState : nullptr;
		if (!GameState)
		{
			Utils::Log("HSP: no game state");
			CallHspOG(GM, NewPlayer);
			return;
		}

		First = true;
		GameState->DefaultBattleBus = Utils::StaticLoadObject<UAthenaBattleBusItemDefinition>("/Game/Athena/Items/Cosmetics/BattleBuses/BBID_WinterBus.BBID_WinterBus");
		
		for (size_t i = 0; i < GM->BattleBusCosmetics.Num(); i++)
		{
			GM->BattleBusCosmetics[i] = GameState->DefaultBattleBus;
		}
		
		UObject* SnowSetup = Utils::StaticFindObject<UObject>("/Game/Athena/Apollo/Maps/Apollo_POI_Foundations.Apollo_POI_Foundations:PersistentLevel.BP_ApolloSnowSetup_2");
		
		if (SnowSetup)
		{
			UFloatProperty* Prop = Utils::StaticFindObject<UFloatProperty>("/Game/Athena/Apollo/Environments/Blueprints/CalendarEvents/BP_ApolloSnowSetup.BP_ApolloSnowSetup_C:SnowAmount");
			UFloatProperty* Prop2 = Utils::StaticFindObject<UFloatProperty>("/Game/Athena/Apollo/Environments/Blueprints/CalendarEvents/BP_ApolloSnowSetup.BP_ApolloSnowSetup_C:SnowFalling");
			
			if (Prop && Prop2)
			{
				*(float*)(__int64(SnowSetup) + Prop->Offset) = 100.f;
				*(float*)(__int64(SnowSetup) + Prop2->Offset) = 69.f;
				
				UFunction* Func = SnowSetup->Class->GetFunction("BP_ApolloSnowSetup_C", "OnRep_Snow_Amount");
				UFunction* Func2 = SnowSetup->Class->GetFunction("BP_ApolloSnowSetup_C", "OnRep_SnowFalling");
				
				if (Func)
				{
					bool HasAuthority = true;
					SnowSetup->ProcessEvent(Func, &HasAuthority);
					SnowSetup->ProcessEvent(Func2, &HasAuthority);
				}
			}
		}
	}
	
	Utils::Log("HSP: pre-work done, calling OG");
	CallHspOG(GM, NewPlayer);
	Utils::Log("HSP: og returned");
#ifdef CREATIVE_BUILD
	if (IsCreative)
		Creative::OnPlayerJoined(PlayerController);
#endif
}

static void CallHspOG(AFortGameModeAthena* GM, APlayerController* NewPlayer)
{
	__try
	{
		HandleStartingNewPlayerOG(GM, NewPlayer);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		Utils::Log("HSP: OG crashed");
	}
}
	
void PC::ServerReviveFromDBNO(AFortPlayerPawnAthena* Pawn, AFortPlayerControllerAthena* EventInstigator)
{
	AFortPlayerControllerAthena* DeadPC = (AFortPlayerControllerAthena*)Pawn->Controller;
	AFortPlayerStateAthena* DeadPlayerState = (AFortPlayerStateAthena*)DeadPC->PlayerState;
	static auto Class = Utils::StaticLoadObject<UClass>("/Game/Abilities/NPC/Generic/GAB_AthenaDBNORevive.GAB_AthenaDBNORevive_C");
	static auto Class2 = Utils::StaticLoadObject<UClass>("/Game/Abilities/NPC/Generic/GAB_AthenaDBNO.GAB_AthenaDBNO_C");
	static auto Prop = Utils::StaticLoadObject<UProperty>("/Game/Abilities/NPC/Generic/GAB_AthenaDBNORevive.GAB_AthenaDBNORevive_C.PlayerPawn");
	for (size_t i = 0; i < DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items.Num(); i++)
	{
		Utils::Log(DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].Ability->GetFullName());
		Utils::Log(DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].Ability->Class->GetFullName());

		if (DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].Ability->IsA(Class2))
		{
			DeadPlayerState->AbilitySystemComponent->ClientCancelAbility(DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].Handle, DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].ActivationInfo);
			DeadPlayerState->AbilitySystemComponent->ClientEndAbility(DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].Handle, DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].ActivationInfo);
			DeadPlayerState->AbilitySystemComponent->ServerEndAbility(DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].Handle, DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].ActivationInfo, DeadPlayerState->AbilitySystemComponent->ActivatableAbilities.Items[i].ActivationInfo.PredictionKeyWhenActivated);
		}

	}
	Pawn->bIsDBNO = false;
	Pawn->OnRep_IsDBNO();
	DeadPC->RespawnPlayerAfterDeath(false);
	DeadPC->ClientOnPawnRevived(EventInstigator);
}

void PC::DestroyPickup(AFortPickup* Pickup)
{
	if(!Pickup->PickupLocationData.PickupTarget)
		return DestroyPickupOG(Pickup);
	AFortPlayerControllerAthena* PC = (AFortPlayerControllerAthena*)Pickup->PickupLocationData.PickupTarget->Controller;
	if (!PC || PC->IsA(AFortAthenaAIBotController::StaticClass()))
		return DestroyPickupOG(Pickup);
	FFortItemEntry& PickupEntry = Pickup->PrimaryPickupItemEntry;
	bool Found = false;

	if (PickupEntry.ItemDefinition->IsStackable())
	{
		for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
		{
			auto& Entry = PC->WorldInventory->Inventory.ReplicatedEntries[i];
			if (Entry.ItemDefinition == PickupEntry.ItemDefinition && Entry.Count < Entry.ItemDefinition->MaxStackSize)
			{
				Found = true;
				Entry.Count += PickupEntry.Count;
				Inventory::UpdateEntry(PC, Entry);
				if (Entry.Count > Entry.ItemDefinition->MaxStackSize)
				{
					if (Entry.ItemDefinition->bAllowMultipleStacks)
					{
						Inventory::GiveItem(PC, Entry.ItemDefinition, Entry.Count - Entry.ItemDefinition->MaxStackSize, 0, false);
					}
					else
					{
						Utils::SpawnPickup(PC->Pawn->K2_GetActorLocation(), Entry.ItemDefinition, EFortPickupSourceTypeFlag::Tossed, EFortPickupSpawnSource::Unset, Entry.Count - Entry.ItemDefinition->MaxStackSize, 0, PC->MyFortPawn);
					}
					Entry.Count = Entry.ItemDefinition->MaxStackSize;
					Inventory::UpdateEntry(PC, Entry);
					PC->WorldInventory->Inventory.MarkItemDirty(Entry);
					PC->WorldInventory->bRequiresLocalUpdate = true;
					PC->WorldInventory->HandleInventoryLocalUpdate();
					break;
				}
			}
		}
		if (!Found)
		{
			Inventory::GiveItem(PC, PickupEntry.ItemDefinition, PickupEntry.Count, PickupEntry.LoadedAmmo, false);
		}
	}
	else
	{
		Inventory::GiveItem(PC, PickupEntry.ItemDefinition, PickupEntry.Count, PickupEntry.LoadedAmmo, false);
	}

	return DestroyPickupOG(Pickup);
}

void PC::ServerAttemptInventoryDrop(AFortPlayerControllerAthena* PC, const FGuid& ItemGuid, int32 Count, bool bTrash)
{
	if (!PC || !PC->Pawn || !PC->WorldInventory)
		return;
	for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
	{
		if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid == ItemGuid)
		{
			Utils::SpawnPickup(PC->Pawn->K2_GetActorLocation(), PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition, EFortPickupSourceTypeFlag::Other, EFortPickupSpawnSource::Unset, PC->WorldInventory->Inventory.ReplicatedEntries[i].Count, PC->WorldInventory->Inventory.ReplicatedEntries[i].LoadedAmmo, PC->MyFortPawn);
			Inventory::RemoveItem(PC, ItemGuid);
			break;
		}
	}
}

void PC::ServerBeginEditingBuildingActor(AFortPlayerControllerAthena* PC, ABuildingSMActor* BuildingActorToEdit)
{
	if (!PC || !PC->MyFortPawn || !BuildingActorToEdit)
		return;

	AFortPlayerStateAthena* PlayerState = (AFortPlayerStateAthena*)PC->PlayerState;
	if (!PlayerState)
		return;

	if (!PC->WorldInventory)
		return;
	for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
	{
		auto Def = PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition;
		if (Def && Def->IsA(UFortEditToolItemDefinition::StaticClass()))
		{
			PC->ServerExecuteInventoryItem(PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid);
			break;
		}
	}
	BuildingActorToEdit->EditingPlayer = PlayerState;
	BuildingActorToEdit->OnRep_EditingPlayer();
	auto EditTool = (AFortWeap_EditingTool*)PC->MyFortPawn->CurrentWeapon;
	if (EditTool && EditTool->IsA(AFortWeap_EditingTool::StaticClass()))
	{
		EditTool->EditActor = BuildingActorToEdit;
		EditTool->OnRep_EditActor();
	}
}

void PC::ServerEndEditingBuildingActor(AFortPlayerControllerAthena* PC, ABuildingSMActor* BuildingActorToEdit)
{
	if (!PC || !PC->MyFortPawn || !BuildingActorToEdit || BuildingActorToEdit->EditingPlayer != (AFortPlayerStateAthena*)PC->PlayerState)
		return;

	BuildingActorToEdit->SetNetDormancy(ENetDormancy::DORM_DormantAll);
	BuildingActorToEdit->EditingPlayer = nullptr;

	AFortWeap_EditingTool* EditTool = (AFortWeap_EditingTool*)PC->MyFortPawn->CurrentWeapon;

	if (!EditTool)
		return;

	EditTool->EditActor = nullptr;
	EditTool->OnRep_EditActor();
}

void PC::ServerEditBuildingActor(AFortPlayerControllerAthena* PC, ABuildingSMActor* BuildingActorToEdit, TSubclassOf<ABuildingSMActor> NewBuildingClass, uint8 RotationIterations, bool bMirrored)
{
	if (!PC || !BuildingActorToEdit || !NewBuildingClass.Get())
		return;

	BuildingActorToEdit->SetNetDormancy(ENetDormancy::DORM_DormantAll);
	BuildingActorToEdit->EditingPlayer = nullptr;

	ABuildingSMActor* NewBuild = ReplaceBuildingActor(BuildingActorToEdit, 1, NewBuildingClass.Get(), 0, RotationIterations, bMirrored, PC);

	if (NewBuild)
		NewBuild->bPlayerPlaced = true;
}

void PC::ServerRepairBuildingActor(AFortPlayerController* PC, ABuildingSMActor* BuildingActorToRepair)
{
	if (!BuildingActorToRepair || BuildingActorToRepair->EditingPlayer || BuildingActorToRepair->bActorIsBeingDestroyed)
		return;

	const float BuildingCost = 10;
	const float RepairCostMultiplier = 0.75;

	const float RepairCost = max(std::floor((BuildingCost * (1 - BuildingActorToRepair->GetHealthPercent())) * RepairCostMultiplier), 1.0f);
	
	BuildingActorToRepair->RepairBuilding(PC, RepairCost);
	Inventory::RemoveItem(PC, UFortKismetLibrary::GetDefaultObj()->K2_GetResourceItemDefinition(BuildingActorToRepair->ResourceType), RepairCost);
}

void PC::ServerHandlePickup(AFortPlayerPawnAthena* Pawn, AFortPickup* Pickup, float InFlyTime, const FVector& InStartDirection, bool bPlayPickupSound)
{
	if (!Pickup || !Pawn || !Pawn->Controller || Pickup->bPickedUp)
		return;

	AFortPlayerControllerAthena* PC = (AFortPlayerControllerAthena*)Pawn->Controller;
	Pickup->PickupLocationData.bPlayPickupSound = bPlayPickupSound;
	Pickup->PickupLocationData.FlyTime = 0.4f;
	Pickup->PickupLocationData.ItemOwner = Pawn;
	Pickup->PickupLocationData.PickupGuid = Pickup->PrimaryPickupItemEntry.ItemGuid;
	Pickup->PickupLocationData.PickupTarget = Pawn;
	Pickup->OnRep_PickupLocationData();

	if (PC->IsA(AFortAthenaAIBotController::StaticClass()))
	{
		for (auto& bot : SpawnedBots)
		{
			if (((void*)bot->PC) == ((void*)PC))
			{
				bot->GiveItem(Pickup->PrimaryPickupItemEntry.ItemDefinition, Pickup->PrimaryPickupItemEntry.Count, Pickup->PrimaryPickupItemEntry.LoadedAmmo);
				if (((UFortWeaponItemDefinition*)Pickup->PrimaryPickupItemEntry.ItemDefinition)->GetAmmoWorldItemDefinition_BP() && ((UFortWeaponItemDefinition*)Pickup->PrimaryPickupItemEntry.ItemDefinition)->GetAmmoWorldItemDefinition_BP() != Pickup->PrimaryPickupItemEntry.ItemDefinition)
				{
					bot->GiveItem(((UFortWeaponItemDefinition*)Pickup->PrimaryPickupItemEntry.ItemDefinition)->GetAmmoWorldItemDefinition_BP(), 9999);
				}
				break;
			}
		}
	}

	if (!PC->IsA(AFortAthenaAIBotController::StaticClass()) && PC->WorldInventory && Pickup->PrimaryPickupItemEntry.ItemDefinition)
	{
		auto Def = Pickup->PrimaryPickupItemEntry.ItemDefinition;
		Inventory::GiveItem(PC, Def, Pickup->PrimaryPickupItemEntry.Count, Pickup->PrimaryPickupItemEntry.LoadedAmmo, Def->IsStackable());
	}

	Pickup->bPickedUp = true;
	Pickup->OnRep_bPickedUp();
}

void PC::ServerSendZiplineState(AFortPlayerPawn* Pawn, FZiplinePawnState InZiplineState)
{
	if (!Pawn)
		return;
	if (InZiplineState.AuthoritativeValue > Pawn->ZiplineState.AuthoritativeValue)
	{
		Pawn->ZiplineState = InZiplineState;
		
		if (!Pawn->ZiplineState.bIsZiplining)
		{
			if (Pawn->ZiplineState.bJumped)
			{
				float ZiplineJumpDampening = -0.5f;
				float ZiplineJumpStrength = 1500.f;

				auto CharacterMovement = Pawn->CharacterMovement;
				auto Velocity = CharacterMovement->Velocity;

				FVector LaunchVelocity = {-750, -750, ZiplineJumpStrength};

				if (ZiplineJumpDampening * Velocity.X >= -750.f)
				{
					LaunchVelocity.X = fminf(ZiplineJumpDampening * Velocity.X, 750);
				}
				if (ZiplineJumpDampening * Velocity.Y >= -750.f)
				{
					LaunchVelocity.Y = fminf(ZiplineJumpDampening * Velocity.Y, 750);
				}
				
				Pawn->LaunchCharacter(LaunchVelocity, false, false);
			}
		}
	}
}

void PC::ClientOnPawnDied(AFortPlayerControllerAthena* DeadPC, FFortPlayerDeathReport DeathReport)
{
	if(IsDadBro)
		return ClientOnPawnDiedOG(DeadPC, DeathReport);

#ifdef CREATIVE_BUILD
	if (IsCreative)
	{
		ClientOnPawnDiedOG(DeadPC, DeathReport);
		Creative::OnPawnDied(DeadPC, DeathReport);
		return;
	}
#endif

	Utils::Log("Pawn died");
	DeadPC->bMarkedAlive = false;

	auto GameState = (AFortGameStateAthena*)UWorld::GetWorld()->GameState;
	auto GameMode = (AFortGameModeAthena*)UWorld::GetWorld()->AuthorityGameMode;
	AFortPlayerStateAthena* DeadState = (AFortPlayerStateAthena*)DeadPC->PlayerState;
	AFortPlayerPawnAthena* KillerPawn = (AFortPlayerPawnAthena*)DeathReport.KillerPawn;
	AFortPlayerStateAthena* KillerState = (AFortPlayerStateAthena*)DeathReport.KillerPlayerState;
	static bool Won = false;

	if (!GameState->IsRespawningAllowed(DeadState))
	{
		if (DeadPC && DeadPC->WorldInventory)
		{
			for (size_t i = 0; i < DeadPC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
			{
				if (((UFortWorldItemDefinition*)DeadPC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition)->bCanBeDropped)
				{
					Utils::SpawnPickup(DeadPC->Pawn->K2_GetActorLocation(), DeadPC->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.ItemDefinition, EFortPickupSourceTypeFlag::Player, EFortPickupSpawnSource::PlayerElimination, DeadPC->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.Count, DeadPC->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.LoadedAmmo, DeadPC->MyFortPawn);
				}
			}
		}
	}

	if (!Won && DeadPC && DeadState)
	{
		if (KillerState && KillerState != DeadState)
		{
			KillerState->KillScore++;
			Utils::SendXP(KillerState, 500);

			for (size_t i = 0; i < KillerState->PlayerTeam->TeamMembers.Num(); i++)
			{
				((AFortPlayerStateAthena*)KillerState->PlayerTeam->TeamMembers[i]->PlayerState)->TeamKillScore++;
				((AFortPlayerStateAthena*)KillerState->PlayerTeam->TeamMembers[i]->PlayerState)->OnRep_TeamKillScore();
			}
			Accolades::GiveAccolade((AFortPlayerControllerAthena*)KillerState->Owner, GetDefFromEvent(EAccoladeEvent::Kill, KillerState->KillScore));

			KillerState->ClientReportKill(DeadState);
			KillerState->OnRep_Kills();

			DeadState->PawnDeathLocation = DeadPC->Pawn->K2_GetActorLocation();
			FDeathInfo& DeathInfo = DeadState->DeathInfo;

			DeathInfo.bDBNO = DeadPC->MyFortPawn->bWasDBNOOnDeath;
			DeathInfo.bInitialized = true;
			DeathInfo.DeathLocation = DeadPC->Pawn->K2_GetActorLocation();
			DeathInfo.DeathTags = DeathReport.Tags;
			DeathInfo.Downer = KillerState;
			DeathInfo.Distance = (KillerPawn ? KillerPawn->GetDistanceTo(DeadPC->Pawn) : ((AFortPlayerPawnAthena*)DeadPC->Pawn)->LastFallDistance);
			DeathInfo.FinisherOrDowner = KillerState;
			DeathInfo.DeathCause = DeadState->ToDeathCause(DeathInfo.DeathTags, DeathInfo.bDBNO);
			DeadState->OnRep_DeathInfo();
		}

		if (Won || !GameState->IsRespawningAllowed(DeadState))
		{
			FAthenaRewardResult Result;
			UFortPlayerControllerAthenaXPComponent* XPComponent = DeadPC->XPComponent;
			Result.TotalBookXpGained = XPComponent->TotalXpEarned;
			Result.TotalSeasonXpGained = XPComponent->TotalXpEarned;

			DeadPC->ClientSendEndBattleRoyaleMatchForPlayer(true, Result);

			FAthenaMatchStats Stats;
			FAthenaMatchTeamStats TeamStats;

			if (DeadState)
			{
				DeadState->Place = GameMode->AliveBots.Num() + GameMode->AlivePlayers.Num();
				DeadState->OnRep_Place();
				if (DeadState->Place > 0 && DeadState->Place <= 100)
					Utils::SendXP(DeadState, (101 - DeadState->Place) * 100);
			}

			for (size_t i = 0; i < 20; i++)
			{
				Stats.Stats[i] = 0;
			}
			
			Stats.Stats[3] = DeadState->KillScore;

			TeamStats.Place = DeadState->Place;
			TeamStats.TotalPlayers = GameState->TotalPlayers;

			DeadPC->ClientSendMatchStatsForPlayer(Stats);
			DeadPC->ClientSendTeamStatsForPlayer(TeamStats);
			FDeathInfo& DeathInfo = DeadState->DeathInfo;

			RemoveFromAlivePlayers(GameMode, DeadPC, (KillerState == DeadState ? nullptr : KillerState), KillerPawn, DeathReport.KillerWeapon ? DeathReport.KillerWeapon : nullptr, DeadState ? DeathInfo.DeathCause : EDeathCause::Rifle, 0);

			AFortGameModeAthena* GameMode = (AFortGameModeAthena*)UWorld::GetWorld()->AuthorityGameMode;
			if (GameMode->AlivePlayers.Num() + GameMode->AliveBots.Num() == 50)
			{
				for (size_t i = 0; i < GameMode->AlivePlayers.Num(); i++)
				{
					Accolades::GiveAccolade(GameMode->AlivePlayers[i], Utils::StaticLoadObject<UFortAccoladeItemDefinition>("/Game/Athena/Items/Accolades/AccoladeId_026_Survival_Default_Bronze.AccoladeId_026_Survival_Default_Bronze"));
				}
			}
			if (GameMode->AlivePlayers.Num() + GameMode->AliveBots.Num() == 25)
			{
				for (size_t i = 0; i < GameMode->AlivePlayers.Num(); i++)
				{
					Accolades::GiveAccolade(GameMode->AlivePlayers[i], Utils::StaticLoadObject<UFortAccoladeItemDefinition>("/Game/Athena/Items/Accolades/AccoladeId_027_Survival_Default_Silver.AccoladeId_027_Survival_Default_Silver"));
				}
			}
			if (GameMode->AlivePlayers.Num() + GameMode->AliveBots.Num() == 10)
			{
				for (size_t i = 0; i < GameMode->AlivePlayers.Num(); i++)
				{
					Accolades::GiveAccolade(GameMode->AlivePlayers[i], Utils::StaticLoadObject<UFortAccoladeItemDefinition>("/Game/Athena/Items/Accolades/AccoladeId_028_Survival_Default_Gold.AccoladeId_028_Survival_Default_Gold"));
				}
			}

			if (KillerState)
			{
				if (KillerState->Place == 1)
				{
					Utils::SendXP(KillerState, 15000);
					if (DeathReport.KillerWeapon)
					{
						((AFortPlayerControllerAthena*)KillerState->Owner)->PlayWinEffects(KillerPawn, DeathReport.KillerWeapon, EDeathCause::Rifle, false);
						((AFortPlayerControllerAthena*)KillerState->Owner)->ClientNotifyWon(KillerPawn, DeathReport.KillerWeapon, EDeathCause::Rifle);
					}

					FAthenaRewardResult Result;
					AFortPlayerControllerAthena* KillerPC = (AFortPlayerControllerAthena*)KillerState->GetOwner();
					KillerPC->ClientSendEndBattleRoyaleMatchForPlayer(true, Result);

					FAthenaMatchStats Stats;
					FAthenaMatchTeamStats TeamStats;

					for (size_t i = 0; i < 20; i++)
					{
						Stats.Stats[i] = 0;
					}

					Stats.Stats[3] = KillerState->KillScore;
					
					TeamStats.Place = 1;
					TeamStats.TotalPlayers = GameState->TotalPlayers;

					KillerPC->ClientSendMatchStatsForPlayer(Stats);
					KillerPC->ClientSendTeamStatsForPlayer(TeamStats);

					GameState->WinningPlayerState = KillerState;
					GameState->WinningTeam = KillerState->TeamIndex;
					GameState->OnRep_WinningPlayerState();
					GameState->OnRep_WinningTeam();
				}
			}
		}
	}

	return ClientOnPawnDiedOG(DeadPC, DeathReport);
}

void PC::ServerCreateBuildingActor(AFortPlayerControllerAthena* PC, FCreateBuildingActorData CreateBuildingData)
{
	if (!PC || PC->IsInAircraft())
		return;

	if (!PC->BroadcastRemoteClientInfo)
		return;
	UClass* BuildingClass = CreateBuildingData.BuildingClassData.BuildingClass.Get();
	if (!BuildingClass)
		BuildingClass = PC->BroadcastRemoteClientInfo->RemoteBuildableClass.Get();
	if (!BuildingClass || !BuildingClass->DefaultObject)
		return;
	char a7;
	TArray<AActor*> BuildingsToRemove;
	if (!CantBuild(UWorld::GetWorld(), BuildingClass, CreateBuildingData.BuildLoc, CreateBuildingData.BuildRot, CreateBuildingData.bMirrored, &BuildingsToRemove, &a7))
	{
		auto ResDef = UFortKismetLibrary::GetDefaultObj()->K2_GetResourceItemDefinition(((ABuildingSMActor*)BuildingClass->DefaultObject)->ResourceType);
		Inventory::RemoveItem(PC, ResDef, 10);

		ABuildingSMActor* NewBuilding = Utils::SpawnActor<ABuildingSMActor>(CreateBuildingData.BuildLoc, CreateBuildingData.BuildRot, PC, BuildingClass);
		if (!NewBuilding)
		{
			BuildingsToRemove.FreeArray();
			return;
		}

		NewBuilding->bPlayerPlaced = true;
		NewBuilding->InitializeKismetSpawnedBuildingActor(NewBuilding, PC, true);
		NewBuilding->TeamIndex = ((AFortPlayerStateAthena*)PC->PlayerState)->TeamIndex;
		NewBuilding->Team = EFortTeam(NewBuilding->TeamIndex);

		for (size_t i = 0; i < BuildingsToRemove.Num(); i++)
		{
			BuildingsToRemove[i]->K2_DestroyActor();
		}
		BuildingsToRemove.FreeArray();
	}
}

static int32 GetObjectSerialNumber(UObject* Obj)
{
	if (!Obj)
		return 0;
	auto Chunks = UObject::GObjects->GetDecrytedObjPtr();
	if (!Chunks)
		return 0;
	FUObjectItem* Chunk = Chunks[Obj->Index / 0x10000];
	if (!Chunk)
		return 0;
	return *(int32*)((uint8*)&Chunk[Obj->Index % 0x10000] + 0x10);
}

static void SpawnWeakSpot(AFortPlayerControllerAthena* PC, ABuildingSMActor* Actor, const FHitResult& HitInfo)
{
	if (!PC || !Actor || !Actor->bAllowWeakSpots)
		return;
	int32 Serial = GetObjectSerialNumber(Actor);
	if (!Serial)
	{
		static int Logged = 0;
		if (Logged++ < 5)
			Utils::Log("WS: no serial number for building");
		return;
	}
	static std::map<ABuildingSMActor*, int> HitCounts;
	FVector Normal = HitInfo.ImpactNormal;
	FVector Up{ 0.f, 0.f, 1.f };
	FVector Side{ Normal.Y * Up.Z - Normal.Z * Up.Y, Normal.Z * Up.X - Normal.X * Up.Z, Normal.X * Up.Y - Normal.Y * Up.X };
	float Angle = (float)(rand() % 360) * 3.14159265f / 180.f;
	float Dist = 100.f + (float)(rand() % 80);
	FBuildingWeakSpotData Data{};
	Data.ParentBuilding.ObjectIndex = Actor->Index;
	Data.ParentBuilding.ObjectSerialNumber = Serial;
	Data.Normal.X = Normal.X;
	Data.Normal.Y = Normal.Y;
	Data.Normal.Z = Normal.Z;
	Data.Position.X = HitInfo.ImpactPoint.X + Side.X * cosf(Angle) * Dist;
	Data.Position.Y = HitInfo.ImpactPoint.Y + Side.Y * cosf(Angle) * Dist;
	Data.Position.Z = HitInfo.ImpactPoint.Z + sinf(Angle) * Dist;
	Data.HitCount = HitCounts[Actor]++;
	PC->ClientSpawnWeakSpotOnBuildingActor(Data);
}

__int64 PC::OnDamageServer(ABuildingSMActor* Actor, float Damage, FGameplayTagContainer DamageTags, FVector Momentum, FHitResult HitInfo, AFortPlayerControllerAthena* InstigatedBy, AActor* DamageCauser, FGameplayEffectContextHandle EffectContext)
{
	if (!Actor || !InstigatedBy || !InstigatedBy->IsA(AFortPlayerControllerAthena::StaticClass()) || !DamageCauser->IsA(AFortWeapon::StaticClass()) || !((AFortWeapon*)DamageCauser)->WeaponData->IsA(UFortWeaponMeleeItemDefinition::StaticClass()) || Actor->bPlayerPlaced)
		return OnDamageServerOG(Actor, Damage, DamageTags, Momentum, HitInfo, InstigatedBy, DamageCauser, EffectContext);
	
	auto Def = UFortKismetLibrary::GetDefaultObj()->K2_GetResourceItemDefinition(Actor->ResourceType);
	
	if (Def)
	{
		auto& BuildingResourceAmountOverride = Actor->BuildingResourceAmountOverride;
		auto GameState = (AFortGameStateAthena*)UWorld::GetWorld()->GameState;

		FString CurveTableAssetPath = UKismetStringLibrary::GetDefaultObj()->Conv_NameToString(GameState->CurrentPlaylistInfo.BasePlaylist->ResourceRates.ObjectID.AssetPathName);
		static auto CurveTable = Utils::StaticLoadObject<UCurveTable>(CurveTableAssetPath.ToString()) ? Utils::StaticLoadObject<UCurveTable>(CurveTableAssetPath.ToString()) : Utils::StaticFindObject<UCurveTable>("/Game/Athena/Balance/DataTables/AthenaResourceRates.AthenaResourceRates");
			
		float Average;
		EEvaluateCurveTableResult OutCurveTable{};
                
		reinterpret_cast<UDataTableFunctionLibrary*>(UDataTableFunctionLibrary::StaticClass()->DefaultObject)->EvaluateCurveTableRow(CurveTable, BuildingResourceAmountOverride.RowName, 0.f, &OutCurveTable, &Average,FString());
		float FinalResourceCount = round(Average / (Actor->GetMaxHealth() / Damage));

		if (FinalResourceCount > 0)
		{
			if (Damage == 100.f)
			{
				Accolades::GiveAccolade(InstigatedBy, Utils::StaticLoadObject<UFortAccoladeItemDefinition>("/Game/Athena/Items/Accolades/AccoladeId_066_WeakSpotsInARow.AccoladeId_066_WeakSpotsInARow"));
			}
			InstigatedBy->ClientReportDamagedResourceBuilding(Actor, Actor->ResourceType, FinalResourceCount, false, Damage == 100.f);
			Inventory::GiveItem(InstigatedBy, Def, FinalResourceCount, 0, true);
		}
		static std::map<ABuildingSMActor*, bool> WeakSpotActive;
		if (Actor->GetHealth() > Damage && (!WeakSpotActive[Actor] || Damage == 100.f))
		{
			WeakSpotActive[Actor] = true;
			SpawnWeakSpot(InstigatedBy, Actor, HitInfo);
		}
	}

	return OnDamageServerOG(Actor, Damage, DamageTags, Momentum, HitInfo, InstigatedBy, DamageCauser, EffectContext);
}

void PC::ServerAttemptInteract(UFortControllerComponent_Interaction* Comp, AActor* ReceivingActor, UPrimitiveComponent* InteractComponent, ETInteractionType InteractType, UObject* OptionalData, EInteractionBeingAttempted InteractionBeingAttempted)
{
	static map<AFortPlayerControllerAthena*, int> ChestsSearched{};
	ServerAttemptInteractOG(Comp, ReceivingActor, InteractComponent, InteractType, OptionalData, InteractionBeingAttempted);
	AFortPlayerControllerAthena* PC = (AFortPlayerControllerAthena*)Comp->GetOwner();
	
	if (PC->MyFortPawn && PC->MyFortPawn->IsInVehicle())
	{
		auto Vehicle = PC->MyFortPawn->GetVehicle();
		Utils::Log(Vehicle->GetName());
		if (Vehicle)
		{
			auto SeatIdx = PC->MyFortPawn->GetVehicleSeatIndex();
			auto WeaponComp = Vehicle->GetSeatWeaponComponent(SeatIdx);
			if (WeaponComp)
			{
				Inventory::GiveItem(PC, WeaponComp->WeaponSeatDefinitions[SeatIdx].VehicleWeapon, 1, 9999);
				for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
				{
					if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition == WeaponComp->WeaponSeatDefinitions[SeatIdx].VehicleWeapon)
					{
						PC->SwappingItemDefinition = PC->MyFortPawn->CurrentWeapon->WeaponData;
						PC->ServerExecuteInventoryItem(PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid);
						break;
					}
				}
			}
		}
	}

	if (ReceivingActor->IsA(LettersClass))
	{
		FName BackendName = *(FName*)(__int64(ReceivingActor) + BackendNameProp->Offset);
		UFortQuestItemDefinition* QuestDef = *(UFortQuestItemDefinition**)(__int64(ReceivingActor) + QuestItem->Offset);
		Quests::ProgressQuest(PC, QuestDef, BackendName);
	}

	if (ReceivingActor->Class->GetName().contains("Tiered_"))
	{
		ChestsSearched[PC]++;
		Accolades::GiveAccolade(PC, GetDefFromEvent(EAccoladeEvent::Search, ChestsSearched[PC], ReceivingActor));
	}
}

void PC::ServerPlayEmoteItem(AFortPlayerControllerAthena* PC, UFortItemDefinition* EmoteAsset, float)
{
	if (!PC || !EmoteAsset || !PC->PlayerState)
		return;
	if (EmoteAsset->IsA(UAthenaDanceItemDefinition::StaticClass()))
	{
		if (auto Pawn = PC->MyFortPawn)
		{
			if (auto DanceItemDefinition = reinterpret_cast<UAthenaDanceItemDefinition*>(EmoteAsset))
			{
				Pawn->bMovingEmote = DanceItemDefinition->bMovingEmote;
				Pawn->bMovingEmoteForwardOnly = DanceItemDefinition->bMoveForwardOnly;
				Pawn->EmoteWalkSpeed = DanceItemDefinition->WalkForwardSpeed;
			}
		}
	}
	
	static UClass* EmoteAbilityClass = Utils::StaticLoadObject<UClass>("/Game/Abilities/Emotes/GAB_Emote_Generic.GAB_Emote_Generic_C");
	auto ASC = reinterpret_cast<AFortPlayerStateAthena*>(PC->PlayerState)->AbilitySystemComponent;
	if (!EmoteAbilityClass || !EmoteAbilityClass->DefaultObject || !ASC)
		return;
	
	FGameplayAbilitySpec Spec{};
	AbilitySpecCtor(&Spec, reinterpret_cast<UGameplayAbility*>(EmoteAbilityClass->DefaultObject), 1, -1, EmoteAsset);
	GiveAbilityAndActivateOnce(ASC, &Spec.Handle, Spec);
}

void PC::ServerPlaySquadQuickChatMessage(AFortPlayerControllerAthena* PlayerController, FAthenaQuickChatActiveEntry ChatEntry, __int64)
{
	auto PlayerState = reinterpret_cast<AFortPlayerStateAthena*>(PlayerController->PlayerState);
	
	switch (ChatEntry.Index)
	{
	case 0:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::ChatBubble;
		break;
	case 1:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::EnemySpotted;
		break;
	case 2:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::NeedMaterials;
		break;
	case 3:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::NeedBandages;
		break;
	case 4:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::NeedShields;
		break;
	case 5:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::NeedAmmoHeavy;
		break;
	case 6:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::NeedAmmoLight;
		break;
	case 7:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::FIRST_CHAT_MESSAGE;
		break;
	case 8:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::NeedAmmoMedium;
		break;
	case 9:
		PlayerState->ReplicatedTeamMemberState = ETeamMemberState::NeedAmmoShells;
		break;
	default:
		break;
	}
	
	PlayerState->OnRep_ReplicatedTeamMemberState();

	static auto EmojiComm = Utils::StaticFindObject<UAthenaEmojiItemDefinition>("/Game/Athena/Items/Cosmetics/Dances/Emoji/Emoji_Comm.Emoji_Comm");
	
	if (EmojiComm)
	{
		PlayerController->ServerPlayEmoteItem(EmojiComm, 0);
	}
}

void PC::ApplyCosmetics(AFortPlayerControllerAthena* PC)
{
	if (!PC || !PC->MyFortPawn)
		return;
	auto& L = PC->CosmeticLoadoutPC;
	char buf[400];
	snprintf(buf, sizeof(buf), "COS: pickaxe=%s glider=%s contrail=%s", L.Pickaxe ? L.Pickaxe->GetName().c_str() : "null", L.Glider ? L.Glider->GetName().c_str() : "null", L.SkyDiveContrail ? L.SkyDiveContrail->GetName().c_str() : "null");
	Utils::Log(buf);
	auto Pawn = (AFortPlayerPawn*)PC->MyFortPawn;
	if (L.Glider)
		Pawn->CosmeticLoadout.Glider = L.Glider;
	if (L.SkyDiveContrail)
		Pawn->CosmeticLoadout.SkyDiveContrail = L.SkyDiveContrail;
	if (L.Pickaxe)
		Pawn->CosmeticLoadout.Pickaxe = L.Pickaxe;
	Pawn->OnRep_CosmeticLoadout();
	if (!L.Pickaxe || !L.Pickaxe->WeaponDefinition || !PC->WorldInventory)
		return;
	auto& Entries = PC->WorldInventory->Inventory.ReplicatedEntries;
	for (int i = 0; i < Entries.Num(); i++)
	{
		auto Def = Entries[i].ItemDefinition;
		if (!Def || !Def->IsA(UFortWeaponMeleeItemDefinition::StaticClass()))
			continue;
		if (Def == (UFortItemDefinition*)L.Pickaxe->WeaponDefinition)
			return;
		FGuid G = Entries[i].ItemGuid;
		Inventory::RemoveItem(PC, G);
		Inventory::GiveItem(PC, L.Pickaxe->WeaponDefinition);
		return;
	}
}

void PC::ServerAttemptAircraftJump(UFortControllerComponent_Aircraft* Comp, FRotator ROt)
{
	auto PC = Comp ? (AFortPlayerControllerAthena*)Comp->GetOwner() : nullptr;
	if (!PC)
		return;
	if (PC->WorldInventory)
	{
		std::vector<FGuid> ToRemove;
		auto& Entries = PC->WorldInventory->Inventory.ReplicatedEntries;
		for (int i = 0; i < Entries.Num(); i++)
		{
			auto Def = Entries[i].ItemDefinition;
			if (!Def || Def->IsA(UFortWeaponMeleeItemDefinition::StaticClass()) || Def->IsA(UFortBuildingItemDefinition::StaticClass()) || Def->IsA(UFortEditToolItemDefinition::StaticClass()))
				continue;
			ToRemove.push_back(Entries[i].ItemGuid);
		}
		for (auto& Guid : ToRemove)
			Inventory::RemoveItem(PC, Guid);
	}
	Utils::GetWorld()->AuthorityGameMode->RestartPlayer(PC);
	
	if (PC->MyFortPawn)
	{
		auto GameState = (AFortGameStateAthena*)Utils::GetWorld()->GameState;
		auto Aircraft = GameState ? GameState->GetAircraft(0) : nullptr;
		if (Aircraft)
			PC->MyFortPawn->K2_TeleportTo(Aircraft->K2_GetActorLocation(), FRotator{ 0.f, ROt.Yaw, 0.f });
		Utils::Log(Aircraft ? "AJ: teleported to aircraft" : "AJ: no aircraft");
		((AFortPlayerPawnAthena*)PC->MyFortPawn)->BeginSkydiving(true);
	}
}

void PC::OnLoadingScreenDroppedPE(AFortPlayerControllerAthena* PC)
{
	static bool Done = false;
	if (Done)
		return;
	Done = true;
	Utils::Log("LSD: enter");
	((UFortKismetLibrary*)UFortKismetLibrary::StaticClass()->DefaultObject)->UpdatePlayerCustomCharacterPartsVisualization((AFortPlayerState*)PC->PlayerState);
	Utils::Log("LSD: charparts done");
	Inventory::InitInventoryForPlayer(PC);
	Utils::Log("LSD: inventory done");
	Abilities::InitAbilitiesForPlayer(PC);
	Utils::Log("LSD: abilities done");
	
	((AFortPlayerStateAthena*)PC->PlayerState)->SquadId = ((AFortPlayerStateAthena*)PC->PlayerState)->TeamIndex - 2;
	((AFortPlayerStateAthena*)PC->PlayerState)->OnRep_TeamIndex(0);
	((AFortPlayerStateAthena*)PC->PlayerState)->OnRep_SquadId();
	((AFortPlayerStateAthena*)PC->PlayerState)->OnRep_PlayerTeam();
	((AFortPlayerStateAthena*)PC->PlayerState)->OnRep_PlayerTeamPrivate();
	
	FGameMemberInfo Wow{ -1,-1,-1 };
	Wow.MemberUniqueId = PC->PlayerState->UniqueId;
	Wow.SquadId = ((AFortPlayerStateAthena*)PC->PlayerState)->SquadId;
	Wow.TeamIndex = ((AFortPlayerStateAthena*)PC->PlayerState)->TeamIndex;
	
	((AFortGameStateAthena*)UWorld::GetWorld()->GameState)->GameMemberInfoArray.Members.Add(Wow);
	((AFortGameStateAthena*)UWorld::GetWorld()->GameState)->GameMemberInfoArray.MarkItemDirty(Wow);

	PC->XPComponent->bRegisteredWithQuestManager = true;
	PC->XPComponent->OnRep_bRegisteredWithQuestManager();

	static bool First = false;
	if (!First)
	{
		First = true;
		LettersClass = Utils::StaticLoadObject<UClass>("/Game/Athena/Items/QuestInteractables/FortnightLetters/FortniteLettersBPs/Prop_QuestInteractable_Letters_Parent.Prop_QuestInteractable_Letters_Parent_C");
		QuestItem = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/Generic/Prop_QuestInteractable_Parent.Prop_QuestInteractable_Parent_C.QuestItem");
		BackendNameProp = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/Generic/Prop_QuestInteractable_Parent.Prop_QuestInteractable_Parent_C.QuestBackendObjectiveName");
	}
	Utils::Log("LSD: all done");
}

void PC::LoadingScreenDropped(AFortPlayerControllerAthena* PC)
{
	Utils::Log("LSD: native enter dropped=" + std::to_string(PC->bLoadingScreenDropped) +
		" client=" + std::to_string(PC->bHasClientFinishedLoading) +
		" server=" + std::to_string(PC->bHasServerFinishedLoading));
	LoadingScreenDroppedOG(PC);
	Utils::Log("LSD: native exit dropped=" + std::to_string(PC->bLoadingScreenDropped) +
		" client=" + std::to_string(PC->bHasClientFinishedLoading) +
		" server=" + std::to_string(PC->bHasServerFinishedLoading));
	if (!IsSTW)
		OnLoadingScreenDroppedPE(PC);
}

void PC::ServerAcknowledgePossession(AFortPlayerControllerAthena* PC, APawn* Pawn)
{
	PC->AcknowledgedPawn = Pawn;
#ifdef CREATIVE_BUILD
	if (Pawn && PC->PlayerState)
	{
		Utils::Log("ASP: possession, init joueur");
		OnLoadingScreenDroppedPE(PC);
	}
#endif
}

void PC::ServerExecuteInventoryItem(AFortPlayerControllerAthena* PC, FGuid Guid)
{
	if (!PC->Pawn || !PC->MyFortPawn || !PC->WorldInventory || PC->IsInAircraft())
		return;

	for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
	{
		auto ItemEntry = PC->WorldInventory->Inventory.ReplicatedEntries[i];
		
		if (ItemEntry.ItemGuid == Guid)
		{
			if (ItemEntry.ItemDefinition->IsA(UFortDecoItemDefinition::StaticClass()))
			{
				PC->MyFortPawn->PickUpActor(nullptr, (UFortDecoItemDefinition*)ItemEntry.ItemDefinition);
				if (!PC->MyFortPawn->CurrentWeapon)
					break;
				PC->MyFortPawn->CurrentWeapon->ItemEntryGuid = Guid;

				if (PC->MyFortPawn->CurrentWeapon->IsA(AFortDecoTool_ContextTrap::StaticClass()))
				{
					reinterpret_cast<AFortDecoTool_ContextTrap*>(PC->MyFortPawn->CurrentWeapon)->ContextTrapItemDefinition = (UFortContextTrapItemDefinition*)ItemEntry.ItemDefinition;
				}
			}
			PC->MyFortPawn->EquipWeaponDefinition((UFortWeaponItemDefinition*)ItemEntry.ItemDefinition, Guid);
			break;
		}
	}
}

void PC::GetPlayerViewPoint(AFortPlayerControllerAthena* PC, FVector& Loc, FRotator& Rot)
{
	GetPlayerViewPointOG(PC, Loc, Rot);
	if (!PC)
		return;
	if (PC->StateName.ComparisonIndex == SpectatingName.ComparisonIndex)
	{
		Loc = PC->LastSpectatorSyncLocation;
		Rot = PC->LastSpectatorSyncRotation;
	}
	else if (PC->Pawn && PC->Pawn->RootComponent)
	{
		Loc = PC->Pawn->RootComponent->RelativeLocation;
		Rot = PC->ControlRotation;
	}
}

void PC::ServerCheat(AFortPlayerControllerAthena* PC, FString Msg)
{
	string CheatStr = Msg.ToString();

	if (CheatStr == "StartEvent")
	{
		UObject* Test = UObject::FindObject<UObject>("BP_NewYearTimer_C Athena_NYE_Celebration.Athena_NYE_Celebration.PersistentLevel.BP_NewYearTimer_2");
		Test->ProcessEvent(Test->Class->GetFunction("BP_NewYearTimer_C", "startNYE"), nullptr);
	}
	else if (CheatStr == "spawnbot")
	{
		Bots::SpawnBots();
	}
	else if (CheatStr == "startaircraft")
	{
		UKismetSystemLibrary::GetDefaultObj()->ExecuteConsoleCommand(UWorld::GetWorld(), TEXT("startaircraft"), nullptr);
	}
	else if (CheatStr == "pausesafezone")
	{
		UKismetSystemLibrary::GetDefaultObj()->ExecuteConsoleCommand(UWorld::GetWorld(), TEXT("pausesafezone"), nullptr);
	}
	else if (CheatStr.contains("give "))
	{
		string wid = Utils::SplitString(true, "give ", CheatStr);
		Utils::Log(wid);
		UFortWeaponItemDefinition* WeaponDef = UObject::FindObject<UFortWeaponItemDefinition>(wid + "." + wid);
		if (WeaponDef)
		{
			Inventory::GiveItem(PC, WeaponDef, 1, wid.contains("WID_Hook_Gun_Slide") || wid.contains("WID_Athena_HappyGhost") || wid.contains("WID_Hook_Gun_VR_Ore_T03") ? 10 : 0);
			if ((!wid.contains("WID_Hook_Gun_Slide") && !wid.contains("WID_Athena_HappyGhost") && !wid.contains("WID_Hook_Gun_VR_Ore_T03")) && WeaponDef->GetAmmoWorldItemDefinition_BP() && WeaponDef->GetAmmoWorldItemDefinition_BP() != WeaponDef)
			{
				Inventory::GiveItem(PC, WeaponDef->GetAmmoWorldItemDefinition_BP(), 999);
			}
		}
	}
	else if (CheatStr.contains("accolade"))
	{
		Accolades::GiveAccolade(PC, Utils::StaticLoadObject<UFortAccoladeItemDefinition>("/Game/Athena/Items/Accolades/AccoladeId_014_Elimination_Bronze.AccoladeId_014_Elimination_Bronze"));
	}
}
