#include "Misc.h"
#include "Creative.h"
#include "Utils.h"
#include <intrin.h>
#include <cstring>
#include "Quest.h"
#include "PC.h"
#include "Gamemode.h"
#include "MinHook.h"

__int64 (*DispatchRequestOG)(__int64 a1, unsigned __int64* a2, int a3);
__int64 (*PEOG)(void*,void*,void*);
__int64 (*CrashProbeOG)(void*, void*);
__int64 (*WarmupSpawnOG)(void*, int);
__int64 (*ServerOnExitVehicleOG)(AFortPlayerPawn* Pawn, unsigned __int8);
void (*OnCapsuleBeginOverlapOG)(UObject* a1, UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, FHitResult SweepResult);
void (*OnPossessedPawnDiedOG)(AAIController* PC, AActor* DamagedActor, float Damage, AController* InstigatedBy, AActor* DamageCauser, FVector HitLocation, UPrimitiveComponent* FHitComponent, FName BoneName, FVector Momentum);
char (*InventoryOG)(AActor* a1, __int64 a2);
void (*StormOG)(__int64, int);
void (*MovingEmoteStoppedOG)(AFortPawn* Pawn, void*, void*);
void (*ABuildingSMActor_PostUpdateOG)(ABuildingSMActor*);
char (*GetSquadIdForCurrentPlayerOG)(AFortGameSessionDedicatedAthena* GameSession, FUniqueNetIdRepl UniqueId);
void (*NetMulticast_Athena_BatchedDamageCuesOG)(AFortPawn* Pawn, void* a2, void* a3);
void (*OnReloadOG)(AFortWeapon* a1, unsigned int a2);
void (*UpdateControlRotationOG)(AAIController* PC, float DeltaTime, bool bUpdatePawn);
void (*OnActorBumpOG)(UPathFollowingComponent* Comp, AActor* SelfActor, AActor* OtherActor, const FVector& NormalImpulse, FHitResult& Hit);
void (*GatherNearestLootOG)(__int64 Eval);

typedef void* (*MallocReallocFn)(void*, void*, size_t, unsigned int);
static MallocReallocFn MallocReallocOG = nullptr;
static void* GMallocInstance = nullptr;

static void* __fastcall CaptureMallocRealloc(void* self, void* ptr, size_t size, unsigned int align)
{
	if (!GMallocInstance)
		GMallocInstance = self;
	return MallocReallocOG(self, ptr, size, align);
}

void Misc::InitHooks()
{
	static auto Base = __int64(GetModuleHandleW(0));
	Utils::Log("Initializing Misc Hooks...");

	MH_CreateHook((LPVOID)(Base + 0x27C47A0), Misc::CollectGarbageInternal, nullptr);
	MH_CreateHook((LPVOID)(Base + 0xE2BF70), Misc::DispatchRequest, (LPVOID*)&DispatchRequestOG);
	MH_CreateHook((LPVOID)(Base + 0x12AB760), Misc::OnPossessedPawnDied, (LPVOID*)&OnPossessedPawnDiedOG);
	MH_CreateHook((LPVOID)(Base + 0x210CC00), Misc::OnReload, (LPVOID*)&OnReloadOG);

	MH_CreateHook((LPVOID)(Base + 0x1C27BE0), Misc::ValidationDetour, nullptr);

	MH_CreateHook((LPVOID)(Base + Offsets::ProcessEvent), Misc::PE, (LPVOID*)&PEOG);

	MH_CreateHook((LPVOID)(Base + 0x4508440), Misc::CrashProbe, (LPVOID*)&CrashProbeOG);

	MH_CreateHook((LPVOID)(Base + 0x14C7DB0), Misc::WarmupSpawnProbe, (LPVOID*)&WarmupSpawnOG);

}

__int64 Misc::UserMathErrorFunc(__int64 a1)
{
	static auto BaseAddr = __int64(GetModuleHandleW(0));
	if ((__int64(_ReturnAddress()) - BaseAddr) == 0x146E480)
		printf("yoo\n");
	return 0;
}

void Misc::GatherNearestLoot(__int64 Eval)
{
	UBehaviorTreeComponent* Comp = *(UBehaviorTreeComponent**)(Eval + 0x48);
	UBlackboardComponent* BB = *(UBlackboardComponent**)(__int64(Comp) + 0xB8);
	UFortServerBotManagerAthena* BotManager = *(UFortServerBotManagerAthena**)(Eval + 0x278);
	AFortAthenaAIBotController* CachedPC = *(AFortAthenaAIBotController**)(Eval + 0x50);
	UFortAthenaAIBotLootingDigestedSkillSet* SkillSet = *(UFortAthenaAIBotLootingDigestedSkillSet**)(Eval + 0x288);
	*(UFortServerBotManagerAthena**)(Eval + 0x278) = ((AFortGameModeAthena*)UWorld::GetWorld()->AuthorityGameMode)->ServerBotManager;
	return GatherNearestLootOG(Eval);
}

void Misc::OnActorBump(UFortAthenaAIBotPathFollowingComponent* Comp, AActor* SelfActor, AActor* OtherActor, const FVector& NormalImpulse, FHitResult& Hit)
{
	for (auto& bot : SpawnedBots)
	{
		if (bot->PC == Comp->BotController)
		{
			bot->OnActorBump(OtherActor, Hit);
			break;
		}
	}
	return OnActorBumpOG(Comp, SelfActor, OtherActor, NormalImpulse, Hit);
}

FVector GetPawnViewLocation(APawn* Pawn)
{
	return Pawn->K2_GetActorLocation() + FVector(0.f, 0.f, Pawn->BaseEyeHeight);
}

void Misc::UpdateControlRotation(AAIController* PC, float DeltaTime, bool bUpdatePawn)
{
	APawn* const MyPawn = PC->Pawn;
	if (MyPawn)
	{
		FRotator NewControlRotation = PC->GetControlRotation();

		const FVector FocalPoint = PC->GetFocalPoint();
		NewControlRotation = ToOrientationRotator((FocalPoint - GetPawnViewLocation(MyPawn)));

		PC->SetControlRotation(NewControlRotation);

		if (bUpdatePawn)
		{
			const FRotator CurrentPawnRotation = MyPawn->K2_GetActorRotation();
			
			if (CurrentPawnRotation != NewControlRotation)
			{
				if (MyPawn->bUseControllerRotationPitch || MyPawn->bUseControllerRotationYaw || MyPawn->bUseControllerRotationRoll)
				{
					const FRotator CurrentRotation = MyPawn->K2_GetActorRotation();

					if (!MyPawn->bUseControllerRotationPitch)
					{
						NewControlRotation.Pitch = CurrentRotation.Pitch;
					}

					if (!MyPawn->bUseControllerRotationYaw)
					{
						NewControlRotation.Yaw = CurrentRotation.Yaw;
					}

					if (!MyPawn->bUseControllerRotationRoll)
					{
						NewControlRotation.Roll = CurrentRotation.Roll;
					}

					PC->K2_SetActorRotation(NewControlRotation, true);
				}
			}
		}
	}
}

void __fastcall Misc::OnReload(AFortWeapon* a1, unsigned int a2)
{
	if (!a1)
		return OnReloadOG(a1, a2);
	
	auto Pawn = (AFortPlayerPawnAthena*)a1->GetOwner();

	if (!Pawn || !Pawn->CurrentWeapon)
		return OnReloadOG(a1, a2);
		
	auto PC = (AFortPlayerControllerAthena*)Pawn->Controller;

	if (!PC || !PC->IsA(AFortPlayerControllerAthena::StaticClass()) || !PC->WorldInventory || PC->bInfiniteAmmo)
		return OnReloadOG(a1, a2);
	
	auto ItemDefiniton = a1->WeaponData;
	auto AmmoDef = ItemDefiniton->GetAmmoWorldItemDefinition_BP();

	if (!ItemDefiniton || !AmmoDef)
		return OnReloadOG(a1, a2);
	
	bool Remove = false;

	for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
	{
		if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition == AmmoDef)
		{
			PC->WorldInventory->Inventory.ReplicatedEntries[i].Count -= a2;
			PC->WorldInventory->Inventory.MarkItemDirty(PC->WorldInventory->Inventory.ReplicatedEntries[i]);
			PC->WorldInventory->HandleInventoryLocalUpdate();
			Inventory::UpdateEntry(PC, PC->WorldInventory->Inventory.ReplicatedEntries[i]);
			if (PC->WorldInventory->Inventory.ReplicatedEntries[i].Count <= 0)
			{
				Inventory::RemoveItem(PC, PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid);
			}
			break;
		}
	}

	for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
	{
		if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid == Pawn->CurrentWeapon->ItemEntryGuid)
		{
			PC->WorldInventory->Inventory.ReplicatedEntries[i].LoadedAmmo += a2;
			PC->WorldInventory->Inventory.MarkItemDirty(PC->WorldInventory->Inventory.ReplicatedEntries[i]);
			PC->WorldInventory->HandleInventoryLocalUpdate();
			Inventory::UpdateEntry(PC, PC->WorldInventory->Inventory.ReplicatedEntries[i]);
			break;
		}
	}

	return OnReloadOG(a1, a2);
}

void __fastcall Misc::Storm(__int64 a1, int a2)
{
	auto GM = ((AFortGameModeAthena*)UWorld::GetWorld()->AuthorityGameMode);

	for (size_t i = 0; i < GM->AlivePlayers.Num(); i++)
	{
		Accolades::GiveAccolade(GM->AlivePlayers[i], Utils::StaticLoadObject<UFortAccoladeItemDefinition>("/Game/Athena/Items/Accolades/AccoladeID_SurviveStormCircle.AccoladeID_SurviveStormCircle"));
	}

	return StormOG(a1, a2);
}

void Misc::OnPossessedPawnDied(AAIController* PC, AActor* DamagedActor, float Damage, AController* InstigatedBy, AActor* DamageCauser, FVector HitLocation, UPrimitiveComponent* FHitComponent, FName BoneName, FVector Momentum)
{
	if (!InstigatedBy)
		return OnPossessedPawnDiedOG(PC, DamagedActor, Damage, InstigatedBy, DamageCauser, HitLocation, FHitComponent, BoneName, Momentum);

	for (auto& bot : SpawnedBots)
	{
		if (bot && bot->PC && bot->TickEnabled && bot->PC == PC)
		{
			bot->OnDied((AFortPlayerStateAthena*)InstigatedBy->PlayerState);
			break;
		}
	}

	return OnPossessedPawnDiedOG(PC, DamagedActor, Damage, InstigatedBy, DamageCauser, HitLocation, FHitComponent, BoneName, Momentum);
}

static void StwHexDump(const char* Tag, void* Data, int Size)
{
	static const char* Digits = "0123456789ABCDEF";
	auto* Bytes = (unsigned char*)Data;
	std::string Line = Tag;
	for (int i = 0; i < Size; i++)
	{
		Line += ' ';
		Line += Digits[Bytes[i] >> 4];
		Line += Digits[Bytes[i] & 0xF];
		if ((i & 31) == 31)
		{
			Utils::Log(Line);
			Line = Tag;
		}
	}
	if (Size & 31)
		Utils::Log(Line);
}

static void StwLogPEException(UObject* Obj, UFunction* Func)
{
	Utils::Log("PE: exception in " + (Func ? Func->GetName() : std::string("?")) +
		" obj=" + (Obj ? Obj->GetFullName() : std::string("?")));
}

static __int64 StwInvokePE(UObject* Obj, UFunction* Func, void* EventParams)
{
	__try
	{
		return PEOG(Obj, Func, EventParams);
	}
	__except (1)
	{
		StwLogPEException(Obj, Func);
		return 0;
	}
}

static void StwSafeTick()
{
	__try
	{
		if (Gamemode::StwTravelRequested)
			Gamemode::StartStwTravel();
		Gamemode::StwTick();
		Gamemode::StwPump();
	}
	__except (1)
	{
		Utils::Log("STW: tick exception swallowed");
	}
}

__int64 Misc::PE(UObject* Obj, UFunction* Func, void* EventParams)
{
	if (IsSTW)
	{
		StwSafeTick();
	}
	static FName LSDName;
	static bool LSDNameInit = false;
	if (!LSDNameInit)
	{
		LSDNameInit = true;
		LSDName = UKismetStringLibrary::GetDefaultObj()->Conv_StringToName(TEXT("ServerLoadingScreenDropped"));
	}
	if (!IsSTW && Func->Name.ComparisonIndex == LSDName.ComparisonIndex && Func->Name.Number == LSDName.Number)
	{
		Utils::Log("PE: ServerLoadingScreenDropped");
		PC::OnLoadingScreenDroppedPE((AFortPlayerControllerAthena*)Obj);
	}
	if (IsSTW)
	{
		auto Name = Func->GetName();
		if (Obj && Obj->Class)
		{
			auto Cls = Obj->Class->GetName();
			if (Cls.find("Beacon") != std::string::npos)
			{
				Utils::Log("STWQ: " + Cls + "::" + Name + " obj=" + Obj->GetName() +
					" parms=" + std::to_string((uintptr_t)EventParams));
				if (Name.find("Reservation") != std::string::npos && EventParams)
					StwHexDump("STWH:", EventParams, 0xC0);
				if (Name == "ServerNotifyJoiningServer")
				{
					bool AckOk = SendRpc(Obj, "ClientAckJoiningServer", nullptr);
					Utils::Log("LBJ: ClientAckJoiningServer sent=" + std::to_string((int)AckOk));
				}
			}
		}
		bool bClientLoadingRpc = (Name == "ServerSetClientHasFinishedLoading");
		bool bClientLoadingValue = bClientLoadingRpc ? *(bool*)EventParams : false;
		if (Name == "ServerEmptyServerReservationRequest" || Name == "ServerReservationRequest")
			Gamemode::StwDumpBeaconRpc(Name, EventParams);
		if (Name.contains("LoadingScreen") || Name.contains("ClientHasFinishedLoading") ||
			Name.contains("ClientPawnLoaded") || Name.contains("Travel") || Name.contains("SubGame"))
		{
			Utils::Log("PE: " + Name + " obj=" + Obj->GetFullName());
			if (bClientLoadingRpc)
			{
				Utils::Log("PE: finishedLoading=" + std::to_string(bClientLoadingValue));
			}
			else if (Name == "ServerClientPawnLoaded")
			{
				Utils::Log("PE: pawnLoaded=" + std::to_string(*(bool*)EventParams));
			}
		}
		if (bClientLoadingRpc)
		{
			__int64 Ret = StwInvokePE(Obj, Func, EventParams);
			if (Obj && Obj->IsA(AFortPlayerController::StaticClass()))
				Gamemode::StwOnClientLoading((AFortPlayerController*)Obj, bClientLoadingValue);
			return Ret;
		}
	}
#ifdef CREATIVE_BUILD
	if (IsCreative && Creative::HandleServerRPC(Obj, Func, EventParams))
		return 0;
#endif
	if (Func->GetName().contains("SendCustomStatEvent") || Func->GetName().contains("SendComplexCustomStatEvent"))
	{
		Utils::Log(Func->GetFullName());
		Utils::Log(Obj->GetFullName());
		cout << __int64(Func->ExecFunction) - __int64(GetModuleHandleW(0)) << endl;
	}

	return StwInvokePE(Obj, Func, EventParams);
}

UFunction* Misc::FindFunction(UStruct* Struct, const char* FuncName)
{
	for (UStruct* S = Struct; S; S = S->Super)
	{
		if (!S->Children)
			continue;
		for (UField* F = S->Children; F; F = F->Next)
		{
			if (F->GetName() == FuncName)
				return (UFunction*)F;
		}
	}
	return nullptr;
}

bool Misc::SendRpc(UObject* Obj, const char* FuncName, void* Params)
{
	if (!Obj || !Obj->Class || !PEOG)
		return false;
	UFunction* Func = FindFunction(Obj->Class, FuncName);
	if (!Func)
		return false;
	PEOG(Obj, Func, Params);
	return true;
}

static bool ProbeIsValidUObject(void* obj)
{
	__try
	{
		if (!obj || !UObject::GObjects)
			return false;
		int32 idx = *(int32*)((char*)obj + 0xC);
		return idx >= 0 && idx < UObject::GObjects->Num() && UObject::GObjects->GetByIndex(idx) == obj;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}
}

static void* ProbeGetUIField(void* obj)
{
	__try
	{
		return *(void**)((char*)obj + 0x310);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return nullptr;
	}
}

static __int64 CallCrashProbeOG(void* obj, void* arg)
{
	__try
	{
		return CrashProbeOG(obj, arg);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		Utils::Log("PROBE: OG fault contained");
		return 0;
	}
}

__int64 Misc::CrashProbe(void* obj, void* arg)
{
	static int Calls = 0;
	bool ShouldLog = Calls++ < 40;
	bool isUObject = ProbeIsValidUObject(obj);

	if (!isUObject || !ProbeGetUIField(obj))
	{
		if (ShouldLog)
			Utils::Log("PROBE: null [obj+0x310] - skipping unsafe native UI call");
		return 0;
	}

	if (ShouldLog)
	{
		std::string name = ((UObject*)obj)->GetFullName();
		char buf[512];
		snprintf(buf, sizeof(buf), "PROBE: obj=%p arg=%p name=%s", obj, arg, name.c_str());
		Utils::Log(buf);
	}
	return CallCrashProbeOG(obj, arg);
}

void* FortniteRealloc(void* ptr, long long size, unsigned int alignment);

static void* GetWarmupArrayStorage()
{
	static void* Storage = nullptr;
	if (!Storage)
	{
		const size_t StorageSize = 40 * 4096;
		Storage = FortniteRealloc(nullptr, StorageSize, 16u);
		if (Storage)
		{
			std::memset(Storage, 0, StorageSize);
			Utils::Log("WARMUP: allocated decoration array via game allocator");
		}
		else
		{
			Utils::Log("WARMUP: game allocator returned null for decoration array");
		}
	}
	return Storage;
}

static void* GetWarmupHolder(void* thisPtr)
{
	__try
	{
		return *(void**)((char*)thisPtr + 0x130);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return nullptr;
	}
}

__int64 __fastcall Misc::WarmupSpawnProbe(void* thisPtr, int index)
{
	static int Logged = 0;
	void* holder = GetWarmupHolder(thisPtr);
	if (holder)
	{
		__try
		{
			void* nested = *(void**)((char*)holder + 0x1CC0);
			if (nested)
			{
				void** ArrayPtr = (void**)((char*)nested + 0x588);
				if (!*ArrayPtr)
				{
					void* Storage = GetWarmupArrayStorage();
					if (Storage)
					{
						*ArrayPtr = Storage;
						if (Logged++ < 10)
							Utils::Log("WARMUP: patched null decoration array (nested)");
					}
					else if (Logged++ < 10)
					{
						Utils::Log("WARMUP: allocator unavailable - decoration array left null");
					}
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}
	if (index < 0 || index >= 4096)
		index = 0;
	return WarmupSpawnOG(thisPtr, index);
}

char __fastcall Misc::Inventory(AActor* a1, __int64 a2)
{
	*(AActor**)(__int64(a1) + 0x488) = Utils::SpawnActor<AFortInventory>({}, {}, a1);
	return InventoryOG(a1, a2);
}

void Misc::ServerMove(AActor* real, FReplicatedPhysicsPawnState InState)
{
	UPrimitiveComponent* Mesh = (UPrimitiveComponent*)real->RootComponent;

	InState.Rotation.X -= 2.5;
	InState.Rotation.Y /= 0.3;
	InState.Rotation.Z -= -2.0;
	InState.Rotation.W /= -1.2;

	FTransform Transform{};
	Transform.Translation = InState.Translation;
	Transform.Rotation = InState.Rotation;
	Transform.Scale3D = FVector{ 1, 1, 1 };

	Mesh->K2_SetWorldTransform(Transform, false, nullptr, true);
	Mesh->bComponentToWorldUpdated = true;
	Mesh->SetPhysicsLinearVelocity(InState.LinearVelocity, 0, FName());
	Mesh->SetPhysicsAngularVelocity(InState.AngularVelocity, 0, FName());
}

void __fastcall Misc::ABuildingSMActor_PostUpdate(ABuildingSMActor* Actor)
{
	if (Actor->IsA(ABuildingContainer::StaticClass()) && ((ABuildingContainer*)Actor)->bStartAlreadySearched_Athena == 1)
	{
		Utils::SpawnFloorLoot((ABuildingContainer*)Actor);
	}

	return ABuildingSMActor_PostUpdateOG(Actor);
}

char Misc::GetSquadIdForCurrentPlayer(AFortGameSessionDedicatedAthena* GameSession, FUniqueNetIdRepl UniqueId)
{
	TArray<AActor*> PCs;
	UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(UWorld::GetWorld(), AFortPlayerController::StaticClass(), &PCs);
	
	for (int i = 0; i < PCs.Num(); i++)
	{
		auto PC = (AFortPlayerController*)PCs[i];
		auto PlayerState = (AFortPlayerStateAthena*)PC->PlayerState;

		if (PlayerState && PlayerState->AreUniqueIDsIdentical(PC->PlayerState->UniqueId, UniqueId))
		{
			return PlayerState->TeamIndex - 2;
		}
	}
	
	PCs.FreeArray();
	return 0;
}

void Misc::NetMulticast_Athena_BatchedDamageCues(AFortPawn* Pawn, void* a2, void* a3)
{
	if (!Pawn || Pawn->Controller->IsA(AAIController::StaticClass()))
		return;
	
	auto PC = (AFortPlayerController*)Pawn->Controller;
	auto CurrentWeapon = Pawn->CurrentWeapon;
	
	if (PC && CurrentWeapon)
	{
		for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
		{
			auto& ItemEntry = PC->WorldInventory->Inventory.ReplicatedEntries[i];
			
			if (ItemEntry.ItemGuid == CurrentWeapon->ItemEntryGuid)
			{
				ItemEntry.LoadedAmmo = Pawn->CurrentWeapon->AmmoCount;
				Inventory::UpdateEntry(PC, ItemEntry);
				
				PC->WorldInventory->HandleInventoryLocalUpdate();
				PC->WorldInventory->Inventory.MarkItemDirty(ItemEntry);
				break;
			}
		}
	}
	
	return NetMulticast_Athena_BatchedDamageCuesOG(Pawn, a2, a3);
}

float Misc::GetMaxTickRate()
{
	return 30.f;
}

void __fastcall Misc::ServerOnExitVehicle(AFortPlayerPawn* Pawn, unsigned __int8 a2)
{
	if (Pawn->GetVehicleSeatIndex() == 0)
	{
		 Inventory::RemoveItem((AFortPlayerController*)Pawn->Controller, Pawn->CurrentWeapon->GetInventoryGUID());
		
		auto PC = ((AFortPlayerControllerAthena*)Pawn->Controller);
		for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
		{
			if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition == PC->SwappingItemDefinition)
			{
				Pawn->EquipWeaponDefinition((UFortWeaponItemDefinition*)PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition, PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid);
				break;
			}
		}
	}
	ServerOnExitVehicleOG(Pawn, a2);
}

void Misc::MovingEmoteStopped(AFortPawn* Pawn, void* a2, void* a3)
{
	Pawn->bMovingEmote = false;
	Pawn->bMovingEmoteForwardOnly = false;
	
	return MovingEmoteStoppedOG(Pawn, a2, a3);
}

void Misc::OnCapsuleBeginOverlap(AFortPlayerPawnAthena* a1, UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, FHitResult SweepResult)
{
	if (a1->Controller->IsA(AFortAthenaAIBotController::StaticClass()))
		return OnCapsuleBeginOverlapOG(a1, OverlappedComp, OtherActor, OtherComp, OtherBodyIndex, bFromSweep, SweepResult);
	
	Utils::Log(OtherActor->GetName());
	Utils::Log(OtherComp->GetName());

	static UClass* CoinClass = Utils::StaticLoadObject<UClass>("/Game/Athena/Items/QuestInteractables/ItemCollection/BP_ItemCollection_Touch.BP_ItemCollection_Touch_C");
	static UClass* BoatTimedClass = Utils::StaticLoadObject<UClass>("/Game/Athena/Items/QuestInteractables/TimedChallenge/BoatTrial/Prop_QuestInteractable_TimeTrials_Boat.Prop_QuestInteractable_TimeTrials_Boat_C");
	static UClass* FireClass = Utils::StaticLoadObject<UClass>("/Game/Athena/Items/QuestInteractables/FlamingHoops/Boat/Actor_QuestObject_Touch_FlamingHoopsBoat_Parent.Actor_QuestObject_Touch_FlamingHoopsBoat_Parent_C");

	if (OtherActor->IsA(CoinClass) && OtherComp->GetName() == "CollectOverlap")
	{
		Utils::Log("XP Coin!");
		AFortPlayerControllerAthena* PC = (AFortPlayerControllerAthena*)a1->Controller;
		
		static UProperty* BackendNameProp = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/ItemCollection/BP_ItemCollection_Touch.BP_ItemCollection_Touch_C.QuestBackendName");
		static UProperty* QuestItemProp = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/ItemCollection/BP_ItemCollection_Touch.BP_ItemCollection_Touch_C.CollectItemQuest");

		FName BackendName = *(FName*)(__int64(OtherActor) + BackendNameProp->Offset);

		UFortQuestItemDefinition* QuestDef = *(UFortQuestItemDefinition**)(__int64(OtherActor) + QuestItemProp->Offset);
		if (!QuestDef)
			return;
		Quests::ProgressQuest(PC, QuestDef, BackendName);
		OtherActor->ProcessEvent(OtherActor->Class->GetFunction("BP_ItemCollection_Touch_C", "ParentQuestUpdated"), nullptr);
	}
	else if (a1->IsInVehicle() && OtherActor->IsA(BoatTimedClass))
	{
		string OverlapName = OtherComp->GetName();
		if (OverlapName.contains("CP"))
		{
			string Number = Utils::SplitString(true, "CP", OverlapName);
			string Ok = Utils::SplitString(false, (OverlapName.contains("Collision") ? "Collision" : "Coll"), Number);
			int Idx = stoi(Ok) - 1;
			
			Utils::Log("Index is " + to_string(Idx));

			OtherActor->ProcessEvent(OtherActor->Class->GetFunction("Prop_QuestInteractable_TimeTrials_Boat_C", "GateHit"), &Idx);
			
			if (Idx == 7)
			{
				static UProperty* QuestItemProp = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/TimedChallenge/BoatTrial/Prop_QuestInteractable_TimeTrials_Boat.Prop_QuestInteractable_TimeTrials_Boat_C.QuestItem");
				static UProperty* QuestBackendObjectiveName = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/TimedChallenge/BoatTrial/Prop_QuestInteractable_TimeTrials_Boat.Prop_QuestInteractable_TimeTrials_Boat_C.QuestBackendObjectiveName");

				auto Backendname = *(FName*)(__int64(OtherActor) + QuestBackendObjectiveName->Offset);
				auto Quest = *(UFortQuestItemDefinition**)(__int64(OtherActor) + QuestItemProp->Offset);
				auto QuestManager = ((AFortPlayerControllerAthena*)a1->Controller)->GetQuestManager(ESubGame::Athena);

				if (!QuestManager->GetQuestWithDefinition(Quest)->HasCompletedObjectiveWithName(Backendname))
				{
					Quests::ProgressQuest((AFortPlayerControllerAthena*)a1->Controller, Quest, Backendname);
					
					OtherActor->ProcessEvent(OtherActor->Class->GetFunction("Prop_QuestInteractable_TimeTrials_Boat_C", "PlaySuccessFX"), &a1->Controller);
					OtherActor->ProcessEvent(OtherActor->Class->GetFunction("Prop_QuestInteractable_TimeTrials_Boat_C", "ParentQuestUpdated"), nullptr);
					OtherActor->ProcessEvent(OtherActor->Class->GetFunction("Prop_QuestInteractable_TimeTrials_Boat_C", "AwardQuest"), &a1);
				}
			}
		}
	}
	else if (a1->IsInVehicle() && OtherActor->IsA(FireClass))
	{
		static UProperty* QuestItemProp = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/Generic/Actor_QuestObject_Touch_Parent.Actor_QuestObject_Touch_Parent_C.QuestItem");
		static UProperty* QuestBackendObjectiveName = Utils::StaticLoadObject<UProperty>("/Game/Athena/Items/QuestInteractables/Generic/Actor_QuestObject_Touch_Parent.Actor_QuestObject_Touch_Parent_C.ObjBackendName");

		auto Backendname = *(FName*)(__int64(OtherActor) + QuestBackendObjectiveName->Offset);
		auto Quest = *(UFortQuestItemDefinition**)(__int64(OtherActor) + QuestItemProp->Offset);
		auto QuestManager = ((AFortPlayerControllerAthena*)a1->Controller)->GetQuestManager(ESubGame::Athena);

		if (!QuestManager->GetQuestWithDefinition(Quest)->HasCompletedObjectiveWithName(Backendname))
		{
			Quests::ProgressQuest((AFortPlayerControllerAthena*)a1->Controller, Quest, Backendname);
			OtherActor->ProcessEvent(OtherActor->Class->GetFunction("Actor_QuestObject_Touch_FlamingHoops_Parent_C", "ObjectiveSuccessfullyCompleted"), &a1->Controller);
		}
	}

	return OnCapsuleBeginOverlapOG(a1, OverlappedComp, OtherActor, OtherComp, OtherBodyIndex, bFromSweep, SweepResult);
}

__int64 __fastcall Misc::DispatchRequest(__int64 a1, unsigned __int64* a2, int a3)
{
	return DispatchRequestOG(a1,a2,3);
}

__int64 __fastcall Misc::Context(__int64)
{
	return 1;
}

__int64 __fastcall Misc::CollectGarbageInternal(unsigned int, unsigned __int8)
{
	return 1;
}
char __fastcall Misc::ValidationDetour(__int64* a1, __int64 a2)
{
	static int Calls = 0;
	if (Calls++ < 5)
		Utils::Log("ValidationDetour called");
	return 0;
}

void Misc::DisconnectDialog()
{
}
