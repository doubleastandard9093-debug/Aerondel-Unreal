#include "Activities/ActivityActors.h"
#include "Features/EconomyFeature.h"
#include "Features/VenturesFeature.h"
#include "Core/AerondelPlayerState.h"
#include "Core/PlayerStatsComponent.h"
#include "Core/AerondelEvents.h"
#include "Rules/AerondelRules.h"
#include "Data/GameDatabase.h"
#include "Data/ContentDefs.h"
#include "Data/ItemDef.h"
#include "Data/SkillDef.h"
#include "Data/QuestDef.h"
#include "Skills/SkillsComponent.h"
#include "Inventory/InventoryComponent.h"
#include "Quests/QuestComponent.h"
#include "Combat/HealthComponent.h"
#include "Components/BoxComponent.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "AerondelActivities"

namespace
{
	const UGameDatabase* ActDb() { return UGameDatabase::Get(); }
	USkillDef* ActSkill(FName Id) { return ActDb() ? ActDb()->FindSkill(Id) : nullptr; }
	UItemDef* ActCoins() { return ActDb() ? ActDb()->FindItem(TEXT("coins")) : nullptr; }
	void ActGiveXp(AAerondelPlayerState* S, FName Id, float Xp) { S->Skills->AddXp(ActSkill(Id), Xp * UAerondelRules::XpMultiplier(S, Id)); }
	bool ActStunned(AAerondelPlayerState* S) { return S->Stats && S->Stats->IsStunned(); }
}

// ------------------------------------------------------------------ agility
const FAgilityObstacle* AAgilityObstacleActor::Obstacle(const UAgilityCourseDef*& OutCourse) const
{
	OutCourse = ActDb() ? ActDb()->FindAgilityCourse(CourseId) : nullptr;
	return OutCourse && OutCourse->Obstacles.IsValidIndex(Index) ? &OutCourse->Obstacles[Index] : nullptr;
}

FText AAgilityObstacleActor::GetInteractLabel() const
{
	const UAgilityCourseDef* C = nullptr;
	const FAgilityObstacle* O = Obstacle(C);
	return O ? FText::Format(LOCTEXT("Obs", "{0} {1}"), O->Verb, O->DisplayName) : DisplayName;
}

void AAgilityObstacleActor::Interact(AActor* InInstigator)
{
	AAerondelPlayerState* S = PS(InInstigator);
	const UAgilityCourseDef* C = nullptr;
	const FAgilityObstacle* O = Obstacle(C);
	if (!S || !O || !S->Stats || ActStunned(S)) return;
	const int32 L = S->Skills->GetLevelById(TEXT("agility"));
	if (L < O->Level) { Msg(FText::Format(LOCTEXT("AgLvl", "You need an Agility level of {0} to use this course."), O->Level)); return; }
	UPlayerStatsComponent* St = S->Stats;
	const float XpMult = 1.f + UAerondelRules::Perk(S, TEXT("agility"), TEXT("agilityXp"));
	APawn* Pawn = Cast<APawn>(InInstigator);
	if (FMath::FRand() >= UAerondelRules::AgilitySuccess(L, O->Level, UAerondelRules::Perk(S, TEXT("agility"), TEXT("failLess"))))
	{
		St->AgilityCourse = NAME_None;
		Msg(FText::Format(LOCTEXT("Slip", "You slip and fall off the {0}."), O->DisplayName));
		ActGiveXp(S, TEXT("agility"), FMath::RoundToFloat(O->Xp * 0.25f * XpMult * 10.f) / 10.f);
		St->ApplyPlayerDamage(FMath::Max(1, FMath::FloorToInt(O->FailDamage * (0.5f + FMath::FRand() * 0.5f))), this);
		OnCrossed(InInstigator, false);
		return;
	}
	if (St->AgilityCourse != CourseId) { St->AgilityCourse = CourseId; St->AgilityNext = 0; }
	if (Index == St->AgilityNext) ++St->AgilityNext; else St->AgilityNext = Index == 0 ? 1 : -1;
	float LapXp = 0.f;
	if (Index == C->Obstacles.Num() - 1 && St->AgilityNext == C->Obstacles.Num()) { LapXp = C->LapXp; St->AgilityNext = 0; }
	if (Pawn) Pawn->TeleportTo(GetActorTransform().TransformPosition(End), Pawn->GetActorRotation());
	Msg(FText::Format(LOCTEXT("Cross", "You {0} the {1}."), O->Verb, O->DisplayName));
	if (LapXp > 0.f) Msg(FText::Format(LOCTEXT("Lap", "Lap complete! You finish the {0} for bonus Agility XP."), C->DisplayName));
	ActGiveXp(S, TEXT("agility"), (O->Xp + LapXp) * XpMult);
	OnCrossed(InInstigator, true);
}

// ------------------------------------------------------------------ thieving
FText AThieveTarget::GetInteractLabel() const
{
	const UThieveTargetDef* T = ActDb() ? ActDb()->FindThieveTarget(TargetId) : nullptr;
	if (T && T->bStall)
	{
		const UWorld* W = GetWorld();
		if (W && W->GetTimeSeconds() < ReadyAt) return FText::Format(LOCTEXT("StallEmpty", "{0} (picked clean)"), T->DisplayName);
		return FText::Format(LOCTEXT("Steal", "Steal-from {0}"), T->DisplayName);
	}
	return FText::Format(LOCTEXT("Pick", "Pickpocket {0}"), T ? T->DisplayName : DisplayName);
}

void AThieveTarget::Interact(AActor* InInstigator)
{
	const UThieveTargetDef* T = ActDb() ? ActDb()->FindThieveTarget(TargetId) : nullptr;
	if (!T) return;
	UWorld* W = GetWorld();
	if (T->bStall && W && W->GetTimeSeconds() < ReadyAt)
	{
		Msg(FText::Format(LOCTEXT("StallWait", "The {0} has been picked clean. Come back in a little while."), T->DisplayName));
		return;
	}
	if (Pickpocket(InInstigator, TargetId, this) && T->bStall && W) ReadyAt = W->GetTimeSeconds() + T->CooldownSeconds;
}

bool AThieveTarget::Pickpocket(AActor* InInstigator, FName InTargetId, AActor* Source)
{
	AAerondelPlayerState* S = PS(InInstigator);
	const UThieveTargetDef* T = ActDb() ? ActDb()->FindThieveTarget(InTargetId) : nullptr;
	if (!S || !T || !S->Stats || !S->Skills || !S->Inventory) return false;
	UAerondelEvents* Ev = UAerondelEvents::Get(InInstigator);
	auto Say = [Ev](const FText& M) { if (Ev) Ev->Message(M); };
	if (ActStunned(S)) { Say(LOCTEXT("Stunned", "You're stunned!")); return false; }
	const int32 L = S->Skills->GetLevelById(TEXT("thieving"));
	if (L < T->Level) { Say(FText::Format(LOCTEXT("ThLvl", "You need a Thieving level of {0} to {1}."), T->Level, T->bStall ? LOCTEXT("ThLvlStall", "steal from that") : LOCTEXT("ThLvlNpc", "pickpocket that"))); return false; }
	const float LootBonus = UAerondelRules::Perk(S, TEXT("thieving"), TEXT("lootChance"));
	if (FMath::FRand() >= UAerondelRules::ThieveChance(L, T->Level, LootBonus * 0.2f))
	{
		Say(T->bStall ? FText::Format(LOCTEXT("StallCaught", "You're spotted stealing from the {0}! You've been stunned!"), T->DisplayName)
		              : FText::Format(LOCTEXT("Caught", "You fail to pick the {0}'s pocket. You've been stunned!"), T->DisplayName));
		S->Stats->StunUntil = S->Stats->GameTick + T->StunTicks;
		S->Stats->ApplyPlayerDamage(FMath::Max(1, FMath::FloorToInt(T->FailDamage * (0.5f + FMath::FRand() * 0.5f))), Source);
		if (UVenturesFeature* V = UVenturesFeature::Get(InInstigator)) V->FineOnFail(Source, T->DisplayName.ToString());
		return false;
	}
	for (const FDropEntry& D : T->Loot)
	{
		if (D.Chance < 1.f && FMath::FRand() >= D.Chance * (1.f + LootBonus)) continue;
		UItemDef* Got = D.OneOf.Num() ? D.OneOf[FMath::RandHelper(D.OneOf.Num())].Get() : D.Item.Get();
		if (!Got) continue;
		int32 Qty = FMath::RandRange(D.Min, D.Max);
		if (Got == ActCoins() && FMath::FRand() < LootBonus) Qty *= 2;
		S->Inventory->Add(Got, Qty);
	}
	Say(T->bStall ? FText::Format(LOCTEXT("Stole", "You steal from the {0}."), T->DisplayName)
	              : FText::Format(LOCTEXT("Picked", "You pick the {0}'s pocket."), T->DisplayName));
	ActGiveXp(S, TEXT("thieving"), T->Xp * (1.f + UAerondelRules::Perk(S, TEXT("thieving"), TEXT("thieveXp"))));
	return true;
}

// ------------------------------------------------------------------ glyphcraft
FText ARuneAltar::GetInteractLabel() const
{
	const URuneAltarDef* A = ActDb() ? ActDb()->FindRuneAltar(AltarId) : nullptr;
	return FText::Format(LOCTEXT("Craft", "Craft-rune {0}"), A ? A->DisplayName : DisplayName);
}

void ARuneAltar::Interact(AActor* InInstigator)
{
	AAerondelPlayerState* S = PS(InInstigator);
	const URuneAltarDef* A = ActDb() ? ActDb()->FindRuneAltar(AltarId) : nullptr;
	if (!S || !A || !A->Rune) { Msg(LOCTEXT("Nothing", "Nothing happens.")); return; }
	const int32 L = S->Skills->GetLevelById(TEXT("glyphcraft"));
	if (L < A->Level) { Msg(FText::Format(LOCTEXT("RcLvl", "You need a Glyphcraft level of {0} to craft {1}s."), A->Level, A->Rune->DisplayName)); return; }
	int32 Used = 0;
	for (const TCHAR* K : { TEXT("clear_essence"), TEXT("glyph_essence") })
	{
		if (A->bPureEssenceOnly && FCString::Strcmp(K, TEXT("glyph_essence")) == 0) continue;
		if (UItemDef* E = ActDb()->FindItem(K)) { const int32 N = S->Inventory->CountOf(E); if (N > 0) Used += S->Inventory->Remove(E, N); }
	}
	if (Used == 0)
	{
		Msg(A->bPureEssenceOnly ? LOCTEXT("NeedPure", "You need clear essence to craft these runes. Mine it at Mining 30 in the essence mine.")
		                        : LOCTEXT("NeedEss", "You don't have any glyph essence. Buy some from a magic shop or mine it."));
		return;
	}
	int32 Qty = Used * UAerondelRules::RunesPerEssence(A, L);
	const float Dbl = UAerondelRules::Perk(S, TEXT("glyphcraft"), TEXT("runeDouble"));
	if (Dbl > 0.f) for (int32 i = 0; i < Used; ++i) if (FMath::FRand() < Dbl) ++Qty;
	S->Inventory->Add(A->Rune, Qty);
	Msg(FText::Format(LOCTEXT("Crafted", "You bind the temple's power into {0} x {1}."), Qty, A->Rune->DisplayName));
	ActGiveXp(S, TEXT("glyphcraft"), Used * A->XpPerEssence * (1.f + UAerondelRules::Perk(S, TEXT("glyphcraft"), TEXT("rcXp"))));
}

// ------------------------------------------------------------------ prayer altar
FText APrayerAltar::GetInteractLabel() const { return LOCTEXT("Pray", "Pray-at Altar"); }

void APrayerAltar::Interact(AActor* InInstigator)
{
	AAerondelPlayerState* S = PS(InInstigator);
	if (!S || !S->Stats) return;
	const int32 Got = S->Stats->RechargePrayer();
	Msg(Got > 0 ? LOCTEXT("Recharged", "You recharge your prayer points.") : LOCTEXT("Full", "You already have full prayer points."));
}

// ------------------------------------------------------------------ shops
UShopDef* AShopCounter::GetShop() const { return ActDb() ? ActDb()->FindShop(ShopId) : nullptr; }

FText AShopCounter::GetInteractLabel() const
{
	const UShopDef* Sh = GetShop();
	return FText::Format(LOCTEXT("Trade", "Trade {0}"), Sh ? Sh->DisplayName : DisplayName);
}

void AShopCounter::Interact(AActor* InInstigator)
{
	if (UVenturesFeature* V = UVenturesFeature::Get(this)) if (V->OathOn()) { Msg(LOCTEXT("OathShop", "The shopkeeper asks you to step out of the Oathframe first.")); return; }
	if (!GetShop()) { Msg(LOCTEXT("Closed", "The shop is closed.")); return; }
	OnShopOpened.Broadcast(this, InInstigator);
	if (UAerondelEvents* Ev = UAerondelEvents::Get(this)) Ev->OnServiceRequested.Broadcast(TEXT("shop"), this); // C++ UMG shop panel
}

TArray<int32> AShopCounter::VisibleStock(AActor* Player) const
{
	TArray<int32> Out;
	const UShopDef* Sh = GetShop();
	AAerondelPlayerState* S = PS(Player);
	if (!Sh || !S) return Out;
	const bool bQuestCape = ActDb() && S->Quests->QuestPoints() >= ActDb()->TotalQuestPoints();
	for (int32 i = 0; i < Sh->Stock.Num(); ++i)
	{
		const FShopStock& E = Sh->Stock[i];
		if (!E.Item) continue;
		if (!E.UnlockQuest.IsNone())
		{
			const UQuestDef* Q = ActDb()->FindQuest(E.UnlockQuest);
			if (!Q || S->Quests->GetState(Q) != EQuestState::Completed) continue;
		}
		if (!E.RequiresSkill99.IsNone() && S->Skills->GetLevelById(E.RequiresSkill99) < 99) continue;
		if (E.bRequiresQuestCape && !bQuestCape) continue;
		if (UVenturesFeature* V = UVenturesFeature::Get(this))
		{
			const int32 Price = E.Price > 0 ? E.Price : (E.Item ? FMath::Max(1, E.Item->Value) : 1);
			if (V->BannerHideStock(ShopId, this, Price)) continue;
		}
		Out.Add(i);
	}
	return Out;
}

int32 AShopCounter::PriceOf(AActor* Player, int32 StockIndex) const
{
	const UShopDef* Sh = GetShop();
	if (!Sh || !Sh->Stock.IsValidIndex(StockIndex)) return 0;
	const FShopStock& E = Sh->Stock[StockIndex];
	const int32 Base = E.Price > 0 ? E.Price : (E.Item ? FMath::Max(1, E.Item->Value) : 1);
	const int32 P = UAerondelRules::BuyPrice(PS(Player), Base);
	// Economy: the price climbs as the line sells out, never under 115% of what the shop pays back.
	if (const UEconomyFeature* Econ = UEconomyFeature::Get(this))
		return Econ->UnitPrice(ShopId, E, P, E.Item ? UAerondelRules::SellPrice(PS(Player), E.Item) : 0);
	return P;
}

bool AShopCounter::Buy(AActor* Player, int32 StockIndex, int32 Amount)
{
	AAerondelPlayerState* S = PS(Player);
	const UShopDef* Sh = GetShop();
	if (!S || !Sh || Amount <= 0 || !VisibleStock(Player).Contains(StockIndex)) return false;
	UItemDef* It = Sh->Stock[StockIndex].Item;
	UItemDef* Gold = ActCoins();
	UEconomyFeature* Econ = UEconomyFeature::Get(this);
	const FShopStock& Line = Sh->Stock[StockIndex];
	const int32 Base = Line.Price > 0 ? Line.Price : (It ? FMath::Max(1, It->Value) : 1);
	if (Econ && Econ->StockLeft(ShopId, Line, Base) <= 0) { Msg(LOCTEXT("SoldOut", "That's sold out. Check back in a couple of minutes.")); return false; }
	// Unit by unit: each one bought nudges the next price up.
	int32 N = 0, Cost = 0, Coins = S->Inventory->CountOf(Gold);
	while (N < Amount)
	{
		if (Econ && Econ->StockLeft(ShopId, Line, Base) <= 0) break;
		const int32 Each = PriceOf(Player, StockIndex);
		if (Cost + Each > Coins) break;
		Cost += Each; ++N;
		if (Econ) Econ->NoteBought(ShopId, It, 1);
	}
	if (N <= 0) { Msg(LOCTEXT("Poor", "You don't have enough coins.")); return false; }
	if (!S->Inventory->CanAdd(It, N))
	{
		if (Econ) Econ->NoteBought(ShopId, It, -N);
		Msg(LOCTEXT("NoRoom", "You don't have enough inventory space.")); return false;
	}
	S->Inventory->Remove(Gold, Cost);
	if (It->ToolType != EToolType::None && S->Stats && S->Stats->AddTool(It))
		Msg(FText::Format(LOCTEXT("ToolBelt", "The {0} goes on your toolbelt."), It->DisplayName));
	else
		S->Inventory->Add(It, N, false);
	return true;
}

bool AShopCounter::Sell(AActor* Player, UItemDef* SoldItem, int32 Amount)
{
	AAerondelPlayerState* S = PS(Player);
	UItemDef* Gold = ActCoins();
	if (!S || !SoldItem || !Gold || SoldItem == Gold || Amount <= 0) return false;
	if (SoldItem->bUntradeable) { if (UAerondelEvents* Ev = UAerondelEvents::Get(this)) Ev->Message(LOCTEXT("NoSell", "The shop won't buy that.")); return false; }
	const int32 N = S->Inventory->Remove(SoldItem, FMath::Min(Amount, S->Inventory->CountOf(SoldItem)));
	if (N <= 0) return false;
	S->Inventory->Add(Gold, N * UAerondelRules::SellPrice(S, SoldItem), false);
	return true;
}

// ------------------------------------------------------------------ places
AQuestPlaceVolume::AQuestPlaceVolume()
{
	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	RootComponent = Box;
	Box->SetBoxExtent(FVector(400, 400, 200));
	Box->SetCollisionProfileName(TEXT("Trigger"));
	Box->SetGenerateOverlapEvents(true);
}

void AQuestPlaceVolume::NotifyActorBeginOverlap(AActor* OtherActor)
{
	Super::NotifyActorBeginOverlap(OtherActor);
	const APawn* Pawn = Cast<APawn>(OtherActor);
	if (!Pawn || !Pawn->IsPlayerControlled() || PlaceId.IsNone()) return;
	// Debounce: overlaps re-fire when the capsule brushes nested / overlapping volumes (town square inside town heart)
	// or gets nudged by crowded NPCs. Only announce a real change of place, and the same place again after 60 s.
	static TWeakObjectPtr<UWorld> LastWorld;
	static TMap<FName, double> Announced; // place -> last time it was announced
	static double LastTime = -1000.0;
	UWorld* W = GetWorld();
	const double Now = W ? W->GetTimeSeconds() : 0.0;
	if (LastWorld.Get() != W) { LastWorld = W; Announced.Reset(); LastTime = -1000.0; }
	if (const double* T = Announced.Find(PlaceId)) if (Now - *T < 60.0) return;
	const bool bNested = Now - LastTime < 3.0; // entered a second volume within 3 s: count the visit, skip the chat line
	Announced.Add(PlaceId, Now);
	LastTime = Now;
	if (UAerondelEvents* Ev = UAerondelEvents::Get(this))
	{
		if (!DisplayName.IsEmpty() && !bNested) Ev->Message(FText::Format(LOCTEXT("Enter", "You arrive at {0}."), DisplayName));
		Ev->OnPlaceVisited.Broadcast(PlaceId);
	}
}

#undef LOCTEXT_NAMESPACE
