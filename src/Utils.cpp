#include "Utils.h"
#include "MinHook.h"
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <thread>
#include <winhttp.h>
#include "real.h"
#pragma comment(lib, "winhttp.lib")

using namespace std;
using namespace SDK;

namespace
{
	using LootTierDataRow = FFortLootTierData;
	using LootPackageDataRow = FFortLootPackageData;

	struct LootDrop
	{
		UFortItemDefinition* Definition;
		int Count;
	};

	std::string LootNameToString(FName Name)
	{
		auto StringLibrary = UKismetStringLibrary::GetDefaultObj();
		return StringLibrary ? StringLibrary->Conv_NameToString(Name).ToString() : std::string();
	}

	double LootRandomUnit()
	{
		return static_cast<double>(std::rand()) / (static_cast<double>(RAND_MAX) + 1.0);
	}

	template <typename T>
	T* PickWeightedLoot(const std::vector<T*>& Rows)
	{
		double TotalWeight = 0.0;
		for (auto* Row : Rows)
		{
			if (Row && std::isfinite(Row->Weight) && Row->Weight > 0.0f)
				TotalWeight += Row->Weight;
		}

		if (TotalWeight <= 0.0)
			return nullptr;

		double RandomWeight = LootRandomUnit() * TotalWeight;
		for (auto* Row : Rows)
		{
			if (!Row || !std::isfinite(Row->Weight) || Row->Weight <= 0.0f)
				continue;

			if (RandomWeight < Row->Weight)
				return Row;
			RandomWeight -= Row->Weight;
		}

		for (auto* Row : Rows)
			if (Row && std::isfinite(Row->Weight) && Row->Weight > 0.0f)
				return Row;

		return nullptr;
	}

	void AddLootDrop(std::vector<LootDrop>& Drops, UFortItemDefinition* Definition, int Count)
	{
		if (!Definition || Count <= 0 || Drops.size() >= 128)
			return;

		Count = (std::min)(Count, 512);
		int MaxStackSize = Definition->MaxStackSize;
		if (MaxStackSize <= 0)
			MaxStackSize = Count;

		for (auto& Drop : Drops)
		{
			if (Drop.Definition != Definition || Drop.Count >= MaxStackSize)
				continue;

			int AddedCount = (std::min)(Count, MaxStackSize - Drop.Count);
			Drop.Count += AddedCount;
			Count -= AddedCount;
			if (Count <= 0)
				return;
		}

		while (Count > 0 && Drops.size() < 128)
		{
			int StackCount = (std::min)(Count, MaxStackSize);
			Drops.push_back({ Definition, StackCount });
			Count -= StackCount;
		}
	}

	void SetupLootPackage(std::vector<LootDrop>& Drops, UDataTable* PackageTable, const std::string& PackageName, int Category, int WorldLevel, int Depth, int& Budget)
	{
		if (!PackageTable || PackageName.empty() || Depth > 16 || Budget <= 0)
			return;

		--Budget;
		auto* PackageRows = reinterpret_cast<TMap<FName, LootPackageDataRow*>*>(&PackageTable->RowMap);
		if (!PackageRows)
			return;

		std::vector<LootPackageDataRow*> Candidates;
		for (auto& Entry : *PackageRows)
		{
			auto* Row = Entry.Value();
			if (!Row || LootNameToString(Row->LootPackageID) != PackageName)
				continue;
			if (Category != -1 && Row->LootPackageCategory != Category)
				continue;
			if (WorldLevel >= 0 && Row->MaxWorldLevel >= 0 && WorldLevel > Row->MaxWorldLevel)
				continue;
			if (WorldLevel >= 0 && Row->MinWorldLevel >= 0 && WorldLevel < Row->MinWorldLevel)
				continue;
			if (!std::isfinite(Row->Weight) || Row->Weight <= 0.0f)
				continue;
			Candidates.push_back(Row);
		}

		auto* Row = PickWeightedLoot(Candidates);
		if (!Row)
			return;

		std::string PackageCall = Row->LootPackageCall.ToString();
		if (!PackageCall.empty())
		{
			int CallCount = (std::min)((std::max)(Row->Count, 0), 64);
			for (int Index = 0; Index < CallCount && Budget > 0; ++Index)
				SetupLootPackage(Drops, PackageTable, PackageCall, 0, WorldLevel, Depth + 1, Budget);
			return;
		}

		if (Row->Count <= 0)
			return;

		UFortItemDefinition* Definition = nullptr;
		auto StringLibrary = UKismetStringLibrary::GetDefaultObj();
		if (StringLibrary && Row->ItemDefinition.ObjectID.AssetPathName.ComparisonIndex != 0)
		{
			std::string ItemPath = StringLibrary->Conv_NameToString(Row->ItemDefinition.ObjectID.AssetPathName).ToString();
			if (!ItemPath.empty())
				Definition = Utils::StaticLoadObject<UFortItemDefinition>(ItemPath);
		}

		if (!Definition)
			return;

		AddLootDrop(Drops, Definition, Row->Count);
		if (Definition->IsA(UFortWeaponItemDefinition::StaticClass()))
		{
			auto* WeaponDefinition = (UFortWeaponItemDefinition*)Definition;
			auto* AmmoDefinition = WeaponDefinition->GetAmmoWorldItemDefinition_BP();
			if (AmmoDefinition && AmmoDefinition != Definition)
				AddLootDrop(Drops, AmmoDefinition, 20);
		}
	}

	void ChooseLootForContainer(std::vector<LootDrop>& Drops, UDataTable* TierTable, UDataTable* PackageTable, const std::string& TierGroup, int LootTier, int WorldLevel)
	{
		if (!TierTable || !PackageTable || TierGroup.empty())
			return;

		auto* TierRows = reinterpret_cast<TMap<FName, LootTierDataRow*>*>(&TierTable->RowMap);
		if (!TierRows)
			return;

		std::vector<LootTierDataRow*> Candidates;
		for (auto& Entry : *TierRows)
		{
			auto* Row = Entry.Value();
			if (!Row || LootNameToString(Row->TierGroup) != TierGroup || (LootTier != -1 && Row->LootTier != LootTier) || !std::isfinite(Row->Weight) || Row->Weight <= 0.0f)
				continue;
			Candidates.push_back(Row);
		}

		auto* Tier = PickWeightedLoot(Candidates);
		if (!Tier || !std::isfinite(Tier->NumLootPackageDrops) || Tier->NumLootPackageDrops <= 0.0f)
			return;

		int DropCount = 0;
		if (Tier->NumLootPackageDrops < 1.0f)
			DropCount = 1;
		else
		{
			DropCount = static_cast<int>(std::floor(Tier->NumLootPackageDrops));
			double Remainder = Tier->NumLootPackageDrops - DropCount;
			if (Remainder > 0.0 && LootRandomUnit() < Remainder)
				++DropCount;
		}
		DropCount = (std::min)(DropCount, 64);

		int CategoryCount = Tier->LootPackageCategoryWeightArray.Num();
		CategoryCount = (std::max)(CategoryCount, Tier->LootPackageCategoryMinArray.Num());
		CategoryCount = (std::max)(CategoryCount, Tier->LootPackageCategoryMaxArray.Num());
		if (CategoryCount <= 0)
			return;

		std::vector<int> CategoryDrops(CategoryCount, 0);
		int TotalCategoryDrops = 0;
		for (int Category = 0; Category < Tier->LootPackageCategoryMinArray.Num() && Category < CategoryCount; ++Category)
		{
			int Minimum = (std::max)(Tier->LootPackageCategoryMinArray[Category], 0);
			CategoryDrops[Category] = (std::min)(Minimum, 64);
			TotalCategoryDrops += CategoryDrops[Category];
		}

		while (TotalCategoryDrops < DropCount)
		{
			double TotalWeight = 0.0;
			for (int Category = 0; Category < CategoryCount; ++Category)
			{
				int Weight = Category < Tier->LootPackageCategoryWeightArray.Num() ? Tier->LootPackageCategoryWeightArray[Category] : 0;
				int Maximum = Category < Tier->LootPackageCategoryMaxArray.Num() ? Tier->LootPackageCategoryMaxArray[Category] : -1;
				if (Weight > 0 && (Maximum < 0 || CategoryDrops[Category] < Maximum))
					TotalWeight += Weight;
			}

			if (TotalWeight <= 0.0)
				break;

			double RandomWeight = LootRandomUnit() * TotalWeight;
			int SelectedCategory = -1;
			for (int Category = 0; Category < CategoryCount; ++Category)
			{
				int Weight = Category < Tier->LootPackageCategoryWeightArray.Num() ? Tier->LootPackageCategoryWeightArray[Category] : 0;
				int Maximum = Category < Tier->LootPackageCategoryMaxArray.Num() ? Tier->LootPackageCategoryMaxArray[Category] : -1;
				if (Weight <= 0 || (Maximum >= 0 && CategoryDrops[Category] >= Maximum))
					continue;
				if (RandomWeight < Weight)
				{
					SelectedCategory = Category;
					break;
				}
				RandomWeight -= Weight;
			}

			if (SelectedCategory < 0)
				break;
			++CategoryDrops[SelectedCategory];
			++TotalCategoryDrops;
		}

		int Budget = 128;
		std::string PackageName = LootNameToString(Tier->LootPackage);
		for (int Category = 0; Category < CategoryCount && Budget > 0; ++Category)
			for (int Index = 0; Index < CategoryDrops[Category] && Budget > 0; ++Index)
				SetupLootPackage(Drops, PackageTable, PackageName, Category, WorldLevel, 0, Budget);
	}
}

void Utils::SendXP(AFortPlayerStateAthena* PS, int XP)
{
	if (!PS || XP <= 0 || PS->bIsABot)
		return;
	std::string Name = PS->GetPlayerName().ToString();
	if (Name.empty())
		return;
	std::string Escaped;
	for (char C : Name)
	{
		if (C == '"' || C == '\\')
			Escaped += '\\';
		Escaped += C;
	}
	Name = Escaped;
	std::thread([Name, XP]()
	{
		std::string Body = "{\"username\":\"" + Name + "\",\"xp\":" + std::to_string(XP) + "}";
		HINTERNET Session = WinHttpOpen(L"VzkoGameserver-11.31", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!Session)
			return;
		HINTERNET Connect = WinHttpConnect(Session, L"127.0.0.1", 5595, 0);
		HINTERNET Request = Connect ? WinHttpOpenRequest(Connect, L"POST", L"/nonamebackend/gs/xp", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0) : nullptr;
		if (Request && WinHttpSendRequest(Request, L"Content-Type: application/json\r\n", (DWORD)-1L, (LPVOID)Body.c_str(), (DWORD)Body.size(), (DWORD)Body.size(), 0))
			WinHttpReceiveResponse(Request, nullptr);
		if (Request)
			WinHttpCloseHandle(Request);
		if (Connect)
			WinHttpCloseHandle(Connect);
		WinHttpCloseHandle(Session);
	}).detach();
}

void* FortniteRealloc(void* ptr, long long size, unsigned int alignment)
{
	using Fn = void* (*)(void*, long long, unsigned int);
	static Fn fn = (Fn)(__int64(GetModuleHandleW(0)) + 0x25C64B0);
	return fn(ptr, size, alignment);
}

#define _LOGGING true
#if _LOGGING
#define LOG(str) printf("[NoName]: %s\n", str)
#else
#define LOG()
#endif

void Utils::Log(const char* Str)
{
    LOG(Str);
    FILE* f = nullptr;
    fopen_s(&f, "C:\\Users\\10\\Downloads\\Fortnite11.31GameServer\\noname.log", "a");
    if (f)
    {
        fprintf(f, "%s\n", Str);
        fclose(f);
    }
}

uintptr_t Utils::FindPattern(const char* Pattern)
{
    std::vector<int> Bytes;
    const char* Cur = Pattern;
    while (*Cur)
    {
        while (*Cur == ' ') Cur++;
        if (!*Cur) break;
        if (*Cur == '?')
        {
            Bytes.push_back(-1);
            Cur += (*Cur == '?' && Cur[1] == '?') ? 2 : 1;
        }
        else
        {
            Bytes.push_back((int)strtoul(Cur, (char**)&Cur, 16));
        }
    }
    if (Bytes.empty()) return 0;

    auto Module = (uint8_t*)GetModuleHandleW(nullptr);
    auto Dos = (PIMAGE_DOS_HEADER)Module;
    auto Nt = (PIMAGE_NT_HEADERS)(Module + Dos->e_lfanew);
    auto Section = IMAGE_FIRST_SECTION(Nt);

    for (int s = 0; s < Nt->FileHeader.NumberOfSections; s++, Section++)
    {
        if (!(Section->Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;

        auto Start = Module + Section->VirtualAddress;
        auto End = Start + Section->Misc.VirtualSize - Bytes.size();
        for (auto i = Start; i < End; i++)
        {
            bool Match = true;
            for (size_t j = 0; j < Bytes.size(); j++)
            {
                if (Bytes[j] != -1 && i[j] != (uint8_t)Bytes[j])
                {
                    Match = false;
                    break;
                }
            }
            if (Match)
                return (uintptr_t)i;
        }
    }
    return 0;
}

void Utils::Log(std::string Str)
{
    Log(Str.c_str());
}

UFortEngine* Utils::GetEngine()
{
	if (auto Engine = UEngine::GetEngine())
		return (UFortEngine*)Engine;

	auto World = UWorld::GetWorld();
	if (World && World->OwningGameInstance)
	{
		UObject* Outer = World->OwningGameInstance->Outer;
		if (Outer && Outer->IsA(UEngine::StaticClass()))
			return (UFortEngine*)Outer;
	}
	return nullptr;
}

UWorld* Utils::GetWorld()
{
	if (GetEngine() && GetEngine()->GameViewport && GetEngine()->GameViewport->World)
		return GetEngine()->GameViewport->World;
	return UWorld::GetWorld();
}

void Utils::SwapVTable(void* base, int Idx, void* Detour, void** OG)
{
    if (!base)
        return;

    void** VTable = *(void***)base;
    if (!VTable || !VTable[Idx])
        return;
    if (OG)
    {
        *OG = VTable[Idx];
    }

    DWORD oldProtection;

    VirtualProtect(&VTable[Idx], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtection);

    VTable[Idx] = Detour;

    VirtualProtect(&VTable[Idx], sizeof(void*), oldProtection, NULL);
}

void Utils::SpawnPickup(FVector Loc, UFortItemDefinition* Def, EFortPickupSourceTypeFlag Flag, EFortPickupSpawnSource SpawnSource, int Count, int LoadedAmmo, AFortPawn* Owner)
{
	if (!Def || Count <= 0)
		return;
    AFortPickupAthena* Pickup = Utils::SpawnActor<AFortPickupAthena>(Loc);
	if (!Pickup)
		return;
    Pickup->bRandomRotation = true;
    Pickup->PrimaryPickupItemEntry.ItemDefinition = Def;
    Pickup->PrimaryPickupItemEntry.Count = Count;
    Pickup->PrimaryPickupItemEntry.LoadedAmmo = (std::max)(LoadedAmmo, 0);
    Pickup->OnRep_PrimaryPickupItemEntry();

    if (Flag == EFortPickupSourceTypeFlag::Container)
    {
        Pickup->bTossedFromContainer = true;
        Pickup->OnRep_TossedFromContainer();
    }

    Pickup->TossPickup(Loc, nullptr, -1, true, false, Flag, SpawnSource);
}

void Inventory::InitInventoryForPlayer(SDK::AFortPlayerController* PC)
{
    Utils::Log("IIP: enter");
    FVector InvLoc = {};
    if (PC->MyFortPawn)
        InvLoc = PC->MyFortPawn->K2_GetActorLocation();
    if (!PC->WorldInventory)
    {
        Utils::Log("IIP: spawn WorldInventory");
        PC->WorldInventory = Utils::SpawnActor<AFortInventory>(InvLoc, {}, PC);
    }
    
    if (!PC->ClientQuickBars)
    {
        Utils::Log("IIP: spawn ClientQuickBars");
        PC->ClientQuickBars = Utils::SpawnActor<AFortQuickBars>(InvLoc, {}, PC);
        if (PC->ClientQuickBars)
        {
            PC->ClientQuickBars->bAlwaysRelevant = true;
            PC->ClientQuickBars->SetNetDormancy(ENetDormancy::DORM_Awake);
        }
    }
    if (PC->WorldInventory)
    {
        PC->WorldInventory->bAlwaysRelevant = true;
        PC->WorldInventory->SetNetDormancy(ENetDormancy::DORM_Awake);
    }
    
    Utils::Log("IIP: worldinv update");
    PC->HandleWorldInventoryLocalUpdate();
    Utils::Log("IIP: localupdate done");

    auto GM = (AFortGameModeAthena*)UWorld::GetWorld()->AuthorityGameMode;
    Utils::Log("IIP: got gamemode");

    for (size_t i = 0; i < GM->StartingItems.Num(); i++)
    {
        if (GM->StartingItems[i].Count <= 0)
            continue;
        Inventory::GiveItem(PC, GM->StartingItems[i].Item, GM->StartingItems[i].Count);
    }
    Utils::Log("IIP: starting items done");

    UFortItemDefinition* PickaxeDef = PC->CosmeticLoadoutPC.Pickaxe ? (UFortItemDefinition*)PC->CosmeticLoadoutPC.Pickaxe->WeaponDefinition : nullptr;
    if (!PickaxeDef)
        PickaxeDef = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Harvest_Pickaxe_Athena_C_T01.WID_Harvest_Pickaxe_Athena_C_T01");
    if (PickaxeDef)
        Inventory::GiveItem(PC, PickaxeDef);
    Utils::Log(std::string("IIP: done, items=") + std::to_string(PC->WorldInventory ? PC->WorldInventory->Inventory.ReplicatedEntries.Num() : -1) + " pickaxe=" + (PickaxeDef ? "Y" : "N"));
}

string Utils::SplitString(bool SecondString, string delim, string strtosplit)
{
    auto start = 0U;
    auto end = strtosplit.find(delim);
    if (SecondString)
    {
        while (end != std::string::npos)
        {
            start = end + delim.length();
            end = strtosplit.find(delim, start);
        }
    }

    return strtosplit.substr(start, end);
}

char __fastcall Utils::SpawnLoot(ABuildingContainer* Object)
{
    if (Object->bAlreadySearched)
        return 0;

    Object->bAlreadySearched = true;
    Object->SearchBounceData.SearchAnimationCount++;

    FVector Loc = Object->K2_GetActorLocation() + (Object->GetActorForwardVector() * Object->LootSpawnLocation_Athena.X) + (Object->GetActorRightVector() * Object->LootSpawnLocation_Athena.Y) + (Object->GetActorUpVector() * Object->LootSpawnLocation_Athena.Z);
    Object->BounceContainer();
    Object->OnRep_bAlreadySearched();

    TArray<UFortItemDefinition*> AssaultRifleDefinitions;
    TArray<UFortItemDefinition*> ShotgunDefinitions;
    TArray<UFortItemDefinition*> PistolDefinitions;
    TArray<UFortItemDefinition*> ConsumableDefinitions;

    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_C_Ore_T02.WID_Assault_SemiAuto_Athena_C_Ore_T02"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_Auto_Athena_C_Ore_T02.WID_Assault_Auto_Athena_C_Ore_T02"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_UC_Ore_T03.WID_Assault_SemiAuto_Athena_UC_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_Auto_Athena_UC_Ore_T03.WID_Assault_Auto_Athena_UC_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_R_Ore_T03.WID_Assault_SemiAuto_Athena_R_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_Auto_Athena_R_Ore_T03.WID_Assault_Auto_Athena_R_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_VR_Ore_T03.WID_Assault_SemiAuto_Athena_VR_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_AutoHigh_Athena_VR_Ore_T03.WID_Assault_AutoHigh_Athena_VR_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_SR_Ore_T03.WID_Assault_SemiAuto_Athena_SR_Ore_T03"));
   AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_AutoHigh_Athena_SR_Ore_T03.WID_Assault_AutoHigh_Athena_SR_Ore_T03"));

    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_Standard_Athena_C_Ore_T03.WID_Shotgun_Standard_Athena_C_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_SemiAuto_Athena_UC_Ore_T03.WID_Shotgun_SemiAuto_Athena_UC_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_Standard_Athena_UC_Ore_T03.WID_Shotgun_Standard_Athena_UC_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_SemiAuto_Athena_R_Ore_T03.WID_Shotgun_SemiAuto_Athena_R_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_Standard_Athena_VR_Ore_T03.WID_Shotgun_Standard_Athena_VR_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_SemiAuto_Athena_VR_Ore_T03.WID_Shotgun_SemiAuto_Athena_VR_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_Standard_Athena_SR_Ore_T03.WID_Shotgun_Standard_Athena_SR_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_HighSemiAuto_Athena_VR_Ore_T03.WID_Shotgun_HighSemiAuto_Athena_VR_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_HighSemiAuto_Athena_SR_Ore_T03.WID_Shotgun_HighSemiAuto_Athena_SR_Ore_T03"));

    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_C_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_C_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_SemiAuto_Athena_C_Ore_T02.WID_Pistol_SemiAuto_Athena_C_Ore_T02"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_UC_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_UC_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_SemiAuto_Athena_UC_Ore_T03.WID_Pistol_SemiAuto_Athena_UC_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_R_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_R_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_SemiAuto_Athena_R_Ore_T03.WID_Pistol_SemiAuto_Athena_R_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_VR_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_VR_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_Standard_Athena_VR.WID_Pistol_Standard_Athena_VR"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_SR_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_SR_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_Standard_Athena_SR.WID_Pistol_Standard_Athena_SR"));

    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/ShieldSmall/Athena_ShieldSmall.Athena_ShieldSmall"));
    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/Medkit/Athena_Medkit.Athena_Medkit"));
    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/Bandage/Athena_Bandage.Athena_Bandage"));
    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/Shields/Athena_Shields.Athena_Shields"));

    if (AssaultRifleDefinitions.Num() == 0 || ShotgunDefinitions.Num() == 0)
    {
        return 0;
    }

    int32 TotalAssaultRifleWeight = 0;
    int32 NumRarities = AssaultRifleDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        if (Index >= NumRarities - 4) {
            TotalAssaultRifleWeight += 100; 
        }
        else {
            TotalAssaultRifleWeight += NumRarities - Index;
        }
    }

    int32 TotalShotgunWeight = 0;
    NumRarities = ShotgunDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        if (Index >= NumRarities - 4) {
            TotalShotgunWeight += 100;
        }
        else {
            TotalShotgunWeight += NumRarities - Index;
        }
    }

    int32 TotalPistolWeight = 0;
    NumRarities = PistolDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        if (Index >= NumRarities - 4) {
            TotalPistolWeight += 100; 
        }
        else {
            TotalPistolWeight += NumRarities - Index;
        }
    }

    int32 TotalConsumableWeight = 0;
    NumRarities = ConsumableDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        TotalConsumableWeight += (NumRarities - Index) * 2; 
    }

    int32 TotalWeight = TotalAssaultRifleWeight + TotalShotgunWeight + TotalPistolWeight + TotalConsumableWeight;
    int32 RandomWeight = std::rand() % TotalWeight;

    if (RandomWeight < TotalAssaultRifleWeight)
    {
        int32 AssaultRifleIndex = std::rand() % AssaultRifleDefinitions.Num();
        UFortItemDefinition* RandomItemDefinition = AssaultRifleDefinitions[AssaultRifleIndex];
        Utils::SpawnPickup(Loc, RandomItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 1, 30);

        UFortItemDefinition* AmmoItemDefinition = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Ammo/AthenaAmmoDataBulletsMedium.AthenaAmmoDataBulletsMedium");
        if (AmmoItemDefinition)
        {
            Utils::SpawnPickup(Loc, AmmoItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 20, 30);
        }

        TArray<ConsumableInfo> ConsumableDefinitions = InitializeConsumableDefinitions();

        int32 ConsumableIndex = std::rand() % ConsumableDefinitions.Num();
        ConsumableInfo& RandomConsumableInfo = ConsumableDefinitions[ConsumableIndex];
        UFortItemDefinition* RandomConsumDefinition = RandomConsumableInfo.Definition;
        int Quantity = RandomConsumableInfo.Quantity;
        Utils::SpawnPickup(Loc, RandomConsumDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, Quantity, 1);

    }
    else if (RandomWeight < TotalAssaultRifleWeight + TotalShotgunWeight)
    {
        int32 ShotgunIndex = std::rand() % ShotgunDefinitions.Num();
        UFortItemDefinition* RandomItemDefinition = ShotgunDefinitions[ShotgunIndex];
        Utils::SpawnPickup(Loc, RandomItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 1, 5);

        UFortItemDefinition* AmmoItemDefinition = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Ammo/AthenaAmmoDataShells.AthenaAmmoDataShells");
        if (AmmoItemDefinition)
        {
            Utils::SpawnPickup(Loc, AmmoItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 5, 5);
        }

        TArray<ConsumableInfo> ConsumableDefinitions = InitializeConsumableDefinitions();

        int32 ConsumableIndex = std::rand() % ConsumableDefinitions.Num();
        ConsumableInfo& RandomConsumableInfo = ConsumableDefinitions[ConsumableIndex];
        UFortItemDefinition* RandomConsumDefinition = RandomConsumableInfo.Definition;
        int Quantity = RandomConsumableInfo.Quantity;
        Utils::SpawnPickup(Loc, RandomConsumDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, Quantity, 1);
    }
    else if (RandomWeight < TotalAssaultRifleWeight + TotalShotgunWeight + TotalPistolWeight)
    {
        int32 PistolIndex = std::rand() % PistolDefinitions.Num();
        UFortItemDefinition* RandomItemDefinition = PistolDefinitions[PistolIndex];
        Utils::SpawnPickup(Loc, RandomItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 1, 28);

        UFortItemDefinition* AmmoItemDefinition = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Ammo/AthenaAmmoDataBulletsLight.AthenaAmmoDataBulletsLight");
        if (AmmoItemDefinition)
        {
            Utils::SpawnPickup(Loc, AmmoItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 5, 18);
        }

        TArray<ConsumableInfo> ConsumableDefinitions = InitializeConsumableDefinitions();

        int32 ConsumableIndex = std::rand() % ConsumableDefinitions.Num();
        ConsumableInfo& RandomConsumableInfo = ConsumableDefinitions[ConsumableIndex];
        UFortItemDefinition* RandomConsumDefinition = RandomConsumableInfo.Definition;
        int Quantity = RandomConsumableInfo.Quantity;
        Utils::SpawnPickup(Loc, RandomConsumDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, Quantity, 1);

    }
    else if (RandomWeight < TotalAssaultRifleWeight + TotalShotgunWeight + TotalPistolWeight + TotalConsumableWeight)
    {

        TArray<ConsumableInfo> ConsumableDefinitions = InitializeConsumableDefinitions();

        int32 ConsumableIndex = std::rand() % ConsumableDefinitions.Num();
        ConsumableInfo& RandomConsumableInfo = ConsumableDefinitions[ConsumableIndex];
        UFortItemDefinition* RandomConsumDefinition = RandomConsumableInfo.Definition;
        int Quantity = RandomConsumableInfo.Quantity;
        Utils::SpawnPickup(Loc, RandomConsumDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, Quantity, 1);
    }
    else
    {

    }

    return 1;

}

[[maybe_unused]] static char __fastcall SpawnFloorLootLegacy(ABuildingContainer* Object)
{
    if (Object->bAlreadySearched)
        return 0;

    Object->bAlreadySearched = true;
    Object->SearchBounceData.SearchAnimationCount++;

    FVector Loc = Object->K2_GetActorLocation() + (Object->GetActorForwardVector() * Object->LootSpawnLocation_Athena.X) + (Object->GetActorRightVector() * Object->LootSpawnLocation_Athena.Y) + (Object->GetActorUpVector() * Object->LootSpawnLocation_Athena.Z);
    Object->BounceContainer();
    Object->OnRep_bAlreadySearched();

    TArray<UFortItemDefinition*> AssaultRifleDefinitions;
    TArray<UFortItemDefinition*> ShotgunDefinitions;
    TArray<UFortItemDefinition*> PistolDefinitions;
    TArray<UFortItemDefinition*> ConsumableDefinitions;

    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_C_Ore_T02.WID_Assault_SemiAuto_Athena_C_Ore_T02"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_Auto_Athena_C_Ore_T02.WID_Assault_Auto_Athena_C_Ore_T02"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_UC_Ore_T03.WID_Assault_SemiAuto_Athena_UC_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_Auto_Athena_UC_Ore_T03.WID_Assault_Auto_Athena_UC_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_SemiAuto_Athena_R_Ore_T03.WID_Assault_SemiAuto_Athena_R_Ore_T03"));
    AssaultRifleDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Assault_Auto_Athena_R_Ore_T03.WID_Assault_Auto_Athena_R_Ore_T03"));

    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_Standard_Athena_C_Ore_T03.WID_Shotgun_Standard_Athena_C_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_SemiAuto_Athena_UC_Ore_T03.WID_Shotgun_SemiAuto_Athena_UC_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_Standard_Athena_UC_Ore_T03.WID_Shotgun_Standard_Athena_UC_Ore_T03"));
    ShotgunDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Shotgun_SemiAuto_Athena_R_Ore_T03.WID_Shotgun_SemiAuto_Athena_R_Ore_T03"));

    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_C_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_C_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_SemiAuto_Athena_C_Ore_T02.WID_Pistol_SemiAuto_Athena_C_Ore_T02"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_UC_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_UC_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_SemiAuto_Athena_UC_Ore_T03.WID_Pistol_SemiAuto_Athena_UC_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_AutoHeavyPDW_Athena_R_Ore_T03.WID_Pistol_AutoHeavyPDW_Athena_R_Ore_T03"));
    PistolDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Weapons/WID_Pistol_SemiAuto_Athena_R_Ore_T03.WID_Pistol_SemiAuto_Athena_R_Ore_T03"));

    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/ShieldSmall/Athena_ShieldSmall.Athena_ShieldSmall"));
    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/Medkit/Athena_Medkit.Athena_Medkit"));
    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/Bandage/Athena_Bandage.Athena_Bandage"));
    ConsumableDefinitions.Add(Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Consumables/Shields/Athena_Shields.Athena_Shields"));

    if (AssaultRifleDefinitions.Num() == 0 || ShotgunDefinitions.Num() == 0)
    {
        return 0;
    }

    int32 TotalAssaultRifleWeight = 0;
    int32 NumRarities = AssaultRifleDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        if (Index >= NumRarities - 4) {
            TotalAssaultRifleWeight += 100; 
        }
        else {
            TotalAssaultRifleWeight += NumRarities - Index;
        }
    }

    int32 TotalShotgunWeight = 0;
    NumRarities = ShotgunDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        if (Index >= NumRarities - 4) {
            TotalShotgunWeight += 100; 
        }
        else {
            TotalShotgunWeight += NumRarities - Index;
        }
    }

    int32 TotalPistolWeight = 0;
    NumRarities = PistolDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        if (Index >= NumRarities - 4) {
            TotalPistolWeight += 100; 
        }
        else {
            TotalPistolWeight += NumRarities - Index;
        }
    }

    int32 TotalConsumableWeight = 0;
    NumRarities = ConsumableDefinitions.Num();
    for (int32 Index = 0; Index < NumRarities; ++Index)
    {
        TotalConsumableWeight += (NumRarities - Index) * 2; 
    }

    int32 TotalWeight = TotalAssaultRifleWeight + TotalShotgunWeight + TotalPistolWeight + TotalConsumableWeight;
    int32 RandomWeight = std::rand() % TotalWeight;

    if (RandomWeight < TotalAssaultRifleWeight)
    {
        int32 AssaultRifleIndex = std::rand() % AssaultRifleDefinitions.Num();
        UFortItemDefinition* RandomItemDefinition = AssaultRifleDefinitions[AssaultRifleIndex];
        Utils::SpawnPickup(Loc, RandomItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 1, 30);

        UFortItemDefinition* AmmoItemDefinition = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Ammo/AthenaAmmoDataBulletsMedium.AthenaAmmoDataBulletsMedium");
        if (AmmoItemDefinition)
        {
            Utils::SpawnPickup(Loc, AmmoItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 20, 30);
        }
    }
    else if (RandomWeight < TotalAssaultRifleWeight + TotalShotgunWeight)
    {
        int32 ShotgunIndex = std::rand() % ShotgunDefinitions.Num();
        UFortItemDefinition* RandomItemDefinition = ShotgunDefinitions[ShotgunIndex];
        Utils::SpawnPickup(Loc, RandomItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 1, 5);

        UFortItemDefinition* AmmoItemDefinition = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Ammo/AthenaAmmoDataShells.AthenaAmmoDataShells");
        if (AmmoItemDefinition)
        {
            Utils::SpawnPickup(Loc, AmmoItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 5, 5);
        }
    }
    else if (RandomWeight < TotalAssaultRifleWeight + TotalShotgunWeight + TotalPistolWeight)
    {
        int32 PistolIndex = std::rand() % PistolDefinitions.Num();
        UFortItemDefinition* RandomItemDefinition = PistolDefinitions[PistolIndex];
        Utils::SpawnPickup(Loc, RandomItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 1, 28);

        UFortItemDefinition* AmmoItemDefinition = Utils::StaticLoadObject<UFortItemDefinition>("/Game/Athena/Items/Ammo/AthenaAmmoDataBulletsLight.AthenaAmmoDataBulletsLight");
        if (AmmoItemDefinition)
        {
            Utils::SpawnPickup(Loc, AmmoItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, 5, 18);
        }
    }
    else if (RandomWeight < TotalAssaultRifleWeight + TotalShotgunWeight + TotalPistolWeight + TotalConsumableWeight)
    {

        TArray<ConsumableInfo> ConsumableDefinitions = InitializeConsumableDefinitions();

        int32 ConsumableIndex = std::rand() % ConsumableDefinitions.Num();
        ConsumableInfo& RandomConsumableInfo = ConsumableDefinitions[ConsumableIndex];
        UFortItemDefinition* RandomItemDefinition = RandomConsumableInfo.Definition;
        int Quantity = RandomConsumableInfo.Quantity;
        Utils::SpawnPickup(Loc, RandomItemDefinition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, Quantity, 1);
    }
    else
    {
    }

    return 1;

}

char __fastcall Utils::SpawnFloorLoot(ABuildingContainer* Object)
{
	if (!Object || Object->bAlreadySearched)
		return 0;

	Object->bAlreadySearched = true;
	Object->OnRep_bAlreadySearched();
	Object->SearchBounceData.SearchAnimationCount++;
	Object->BounceContainer();

	UWorld* World = Utils::GetWorld();
	auto* GameInstance = World && World->OwningGameInstance ? (UFortGameInstance*)World->OwningGameInstance : nullptr;
	auto* GameState = World && World->GameState ? (AFortGameStateAthena*)World->GameState : nullptr;
	int WorldLevel = GameState ? GameState->WorldLevel : 0;

	UDataTable* TierTable = LootTierData;
	UDataTable* PackageTable = LootPackages;
	if (GameInstance)
	{
		if (!TierTable)
			TierTable = GameInstance->AthenaDataTables.LootTierData;
		if (!PackageTable)
			PackageTable = GameInstance->AthenaDataTables.LootPackages;
	}

	std::string TierGroup = LootNameToString(Object->SearchLootTierGroup);
	if (TierGroup == "Loot_Treasure")
		TierGroup = "Loot_AthenaTreasure";
	else if (TierGroup == "Loot_Ammo")
		TierGroup = "Loot_AthenaAmmoLarge";

	if (!TierTable || !PackageTable || TierGroup.empty())
		return 1;

	FVector Location = Object->K2_GetActorLocation()
		+ (Object->GetActorForwardVector() * Object->LootSpawnLocation_Athena.X)
		+ (Object->GetActorRightVector() * Object->LootSpawnLocation_Athena.Y)
		+ (Object->GetActorUpVector() * Object->LootSpawnLocation_Athena.Z);

	std::vector<LootDrop> Drops;
	ChooseLootForContainer(Drops, TierTable, PackageTable, TierGroup, -1, WorldLevel);

	for (size_t Index = 0; Index < Drops.size(); ++Index)
	{
		auto& Drop = Drops[Index];
		if (!Drop.Definition || Drop.Count <= 0)
			continue;

		float Angle = static_cast<float>(LootRandomUnit() * 6.28318530718);
		float Distance = 20.0f + static_cast<float>(std::rand() % 41);
		FVector SpawnLocation = Location;
		SpawnLocation.X += std::cos(Angle) * Distance;
		SpawnLocation.Y += std::sin(Angle) * Distance;
		SpawnLocation.Z += 15.0f + static_cast<float>(Index % 5) * 4.0f;
		Utils::SpawnPickup(SpawnLocation, Drop.Definition, EFortPickupSourceTypeFlag::Container, EFortPickupSpawnSource::Chest, Drop.Count);
	}

	return 1;
}

void Inventory::GiveItem(SDK::AFortPlayerController* PC, SDK::UFortItemDefinition* Def, int Count, int LoadedAmmo, bool Stack)
{
    bool Found = false;
    if (!Stack)
    {
        UFortWorldItem* Item = (UFortWorldItem*)Def->CreateTemporaryItemInstanceBP(Count, 0);
        Item->OwnerInventory = PC->WorldInventory;
        Item->SetOwningControllerForTemporaryItem(PC);
        Item->ItemEntry.LoadedAmmo = LoadedAmmo;
        PC->WorldInventory->Inventory.ReplicatedEntries.Add(Item->ItemEntry);
        PC->WorldInventory->Inventory.ItemInstances.Add(Item);
        PC->WorldInventory->Inventory.MarkItemDirty(Item->ItemEntry);
        PC->WorldInventory->HandleInventoryLocalUpdate();
    }
    else
    {
        for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
        {
            if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition == Def)
            {
                Found = true;
                PC->WorldInventory->Inventory.ReplicatedEntries[i].Count += Count;
                Inventory::UpdateEntry(PC, PC->WorldInventory->Inventory.ReplicatedEntries[i]);
                if (PC->WorldInventory->Inventory.ReplicatedEntries[i].Count > Def->MaxStackSize)
                {
                    Utils::SpawnPickup(PC->Pawn->K2_GetActorLocation(), PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition, EFortPickupSourceTypeFlag::Tossed, EFortPickupSpawnSource::Unset, PC->WorldInventory->Inventory.ReplicatedEntries[i].Count - PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition->MaxStackSize, 0, PC->MyFortPawn);
                    PC->WorldInventory->Inventory.ReplicatedEntries[i].Count = Def->MaxStackSize;
                    Inventory::UpdateEntry(PC, PC->WorldInventory->Inventory.ReplicatedEntries[i]);
                }
                PC->WorldInventory->Inventory.MarkItemDirty(PC->WorldInventory->Inventory.ReplicatedEntries[i]);
                PC->WorldInventory->HandleInventoryLocalUpdate();
                break;
            }
        }

        if (!Found)
            Inventory::GiveItem(PC, Def, Count, LoadedAmmo, false);
    }
}

void Inventory::UpdateEntry(AFortPlayerController* PC, FFortItemEntry& Entry)
{
    for (size_t i = 0; i < PC->WorldInventory->Inventory.ItemInstances.Num(); i++)
    {
        if (PC->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.ItemGuid == Entry.ItemGuid)
        {
            PC->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.Count = Entry.Count;
            PC->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.LoadedAmmo = Entry.LoadedAmmo;
            break;
        }
    }
}

void Inventory::RemoveItem(AFortPlayerController* PC, FGuid Guid)
{
    for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
    {
        if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemGuid == Guid)
        {
            PC->WorldInventory->Inventory.ReplicatedEntries.RemoveSingle(i);
            break;
        }
    }

    for (size_t i = 0; i < PC->WorldInventory->Inventory.ItemInstances.Num(); i++)
    {
        if (PC->WorldInventory->Inventory.ItemInstances[i]->ItemEntry.ItemGuid == Guid)
        {
            PC->WorldInventory->Inventory.ItemInstances.RemoveSingle(i);
            break;
        }
    }

    PC->WorldInventory->Inventory.MarkArrayDirty();
    PC->WorldInventory->bRequiresLocalUpdate = true;
    PC->WorldInventory->HandleInventoryLocalUpdate();
}

void Inventory::RemoveItem(SDK::AFortPlayerController* PC, SDK::UFortItemDefinition* Def, int Count)
{
    if (!PC || !PC->WorldInventory)
        return;
    bool Remove = false;
    for (size_t i = 0; i < PC->WorldInventory->Inventory.ReplicatedEntries.Num(); i++)
    {
        if (PC->WorldInventory->Inventory.ReplicatedEntries[i].ItemDefinition == Def)
        {
            PC->WorldInventory->Inventory.ReplicatedEntries[i].Count -= Count;
            Inventory::UpdateEntry(PC, PC->WorldInventory->Inventory.ReplicatedEntries[i]);
            if (PC->WorldInventory->Inventory.ReplicatedEntries[i].Count <= 0)
            {
                Remove = true;
                PC->WorldInventory->Inventory.ReplicatedEntries.RemoveSingle(i);
            }

            if (!Remove)
                PC->WorldInventory->Inventory.MarkItemDirty(PC->WorldInventory->Inventory.ReplicatedEntries[i]);
                
            break;
        }
    }

    if (Remove)
    {
        for (size_t i = 0; i < PC->WorldInventory->Inventory.ItemInstances.Num(); i++)
        {
            if (PC->WorldInventory->Inventory.ItemInstances[i]->GetItemDefinitionBP() == Def)
            {
                PC->WorldInventory->Inventory.ItemInstances.RemoveSingle(i);
                break;
            }
        }
    }

    PC->WorldInventory->bRequiresLocalUpdate = true;
    PC->WorldInventory->HandleInventoryLocalUpdate();
    if (Remove)
        PC->WorldInventory->Inventory.MarkArrayDirty();
}

void Abilities::InitAbilitiesForPlayer(SDK::AFortPlayerController* PC)
{
    Utils::Log("IAP: enter");
    auto PlayerState = (AFortPlayerStateAthena*)PC->PlayerState;
    static auto AbilitySet = Utils::StaticLoadObject<UFortAbilitySet>("/Game/Abilities/Player/Generic/Traits/DefaultPlayer/GAS_AthenaPlayer.GAS_AthenaPlayer");

    if (PlayerState && AbilitySet)
    {
        for (size_t i = 0; i < AbilitySet->GameplayAbilities.Num(); i++)
        {
            Utils::Log(AbilitySet->GameplayAbilities[i].Get()->GetName());
            FGameplayAbilitySpec wow{};
            AbilitySpecCtor(&wow, (UGameplayAbility*)AbilitySet->GameplayAbilities[i].Get()->DefaultObject, 1, -1, nullptr);
            GiveAbility(PlayerState->AbilitySystemComponent, &wow.Handle, wow);
        }
    }
    Utils::Log("IAP: done");
}

FGameplayAbilitySpec* FindAbilitySpecFromHandle(UFortAbilitySystemComponentAthena* ASC, FGameplayAbilitySpecHandle& Handle)
{
    for (size_t i = 0; i < ASC->ActivatableAbilities.Items.Num(); i++)
    {
        if (ASC->ActivatableAbilities.Items[i].Handle.Handle == Handle.Handle)
            return &ASC->ActivatableAbilities.Items[i];
    }
    return nullptr;
}

void Accolades::GiveAccolade(AFortPlayerControllerAthena* PC, UFortAccoladeItemDefinition* Def)
{
    if (!Def)
        return;
    FAthenaAccolades Accolade{};
    Accolade.AccoladeDef = Def;
    Accolade.Count = 1;
    string DefName = Def->GetName();
    Accolade.TemplateId = wstring(DefName.begin(), DefName.end()).c_str();

    auto ID = UKismetSystemLibrary::GetDefaultObj()->GetPrimaryAssetIdFromObject(Def);

    FXPEventInfo EventInfo{};
    EventInfo.Accolade = ID;
    EventInfo.EventName = Def->Name;
    EventInfo.EventXpValue = Def->GetAccoladeXpValue();
    EventInfo.Priority = Def->Priority;
    EventInfo.SimulatedText = Def->GetShortDescription();
    EventInfo.RestedValuePortion = EventInfo.EventXpValue;
    EventInfo.RestedXPRemaining = EventInfo.EventXpValue;
    EventInfo.SeasonBoostValuePortion = 20;
    EventInfo.TotalXpEarnedInMatch = EventInfo.EventXpValue + PC->XPComponent->TotalXpEarned;

    PC->XPComponent->MedalBonusXP += 1250;
    PC->XPComponent->MatchXp += EventInfo.EventXpValue;
    PC->XPComponent->TotalXpEarned += EventInfo.EventXpValue + 1250;

    PC->XPComponent->PlayerAccolades.Add(Accolade);
    PC->XPComponent->MedalsEarned.Add(Def);

    PC->XPComponent->ClientMedalsRecived(PC->XPComponent->PlayerAccolades);
    PC->XPComponent->OnXPEvent(EventInfo);
}

void InternalServerTryActivateAbilityHook(UFortAbilitySystemComponentAthena* AbilitySystemComponent, FGameplayAbilitySpecHandle Handle, bool InputPressed, FPredictionKey& PredictionKey, FGameplayEventData* TriggerEventData)
{
    FGameplayAbilitySpec* Spec = FindAbilitySpecFromHandle(AbilitySystemComponent, Handle);
    if (!Spec)
        return AbilitySystemComponent->ClientActivateAbilityFailed(Handle, PredictionKey.Current);

    UGameplayAbility* AbilityToActivate = Spec->Ability;

    UGameplayAbility* InstancedAbility = nullptr;
    Spec->InputPressed = true;

    if (!InternalTryActivateAbility(AbilitySystemComponent, Handle, PredictionKey, &InstancedAbility, nullptr, TriggerEventData))
    {
        AbilitySystemComponent->ClientActivateAbilityFailed(Handle, PredictionKey.Current);
        Spec->InputPressed = false;
    }
    AbilitySystemComponent->ActivatableAbilities.MarkItemDirty(*Spec);
}

void Bots::SpawnBots()
{
    UWorld* World = UWorld::GetWorld();
    if (!World || !BotMutator)
        return;

    TArray<AActor*> PlayerStarts;
    UGameplayStatics::GetDefaultObj()->GetAllActorsOfClass(World, AFortPlayerStartWarmup::StaticClass(), &PlayerStarts);

    if (PlayerStarts.Num() > 0)
    {
        AActor* SpawnLocator = PlayerStarts[UKismetMathLibrary::GetDefaultObj()->RandomIntegerInRange(0, PlayerStarts.Num() - 1)];

        if (SpawnLocator)
        {
            Utils::Log("Spawning New Bot");
            SpawnedBots.push_back(new Bot(SpawnLocator));
        }
    }
    else
    {
        Utils::Log("Bots: no warmup spots, skipping spawn");
    }
    PlayerStarts.FreeArray();
}

uint8 Teams::PickTeam(SDK::AFortGameModeAthena* Gamemode, uint8 PreferredTeam, SDK::AFortPlayerControllerAthena* PC)
{
    uint8 Ret = NextIdx;
    CurrentPlayersOnTeam++;

    if (CurrentPlayersOnTeam == MaxPlayersOnTeam)
    {
        NextIdx++;
        CurrentPlayersOnTeam = 0;
    }
    return Ret;
}

void Abilities::InitHooks()
{
    Utils::Log("Initializing Abilities Hooks...");
    Utils::SwapVTable(UFortAbilitySystemComponentAthena::GetDefaultObj(), 0xF7, InternalServerTryActivateAbilityHook);

    static auto Base = __int64(GetModuleHandleW(0));

    MH_CreateHook((LPVOID)(Base + 0x174AAA0), Utils::SpawnLoot, nullptr);
}