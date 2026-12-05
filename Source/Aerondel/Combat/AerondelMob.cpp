#include "Combat/AerondelMob.h"
#include "Combat/AerondelMobRegistry.h"
#include "Combat/HealthComponent.h"
#include "Combat/AerondelFloatText.h"
#include "Rules/AerondelRules.h"
#include "Core/PlayerStatsComponent.h"
#include "Data/GameDatabase.h"
#include "Data/SkillDef.h"
#include "Combat/PlayerCombatComponent.h"
#include "Data/MobDef.h"
#include "Data/ItemDef.h"
#include "Core/AerondelEvents.h"
#include "Features/VenturesFeature.h"
#include "Models/AerondelModelLibrary.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/AerondelPlayerState.h"
#include "Skills/SkillsComponent.h"
#include "Inventory/EquipmentComponent.h"
#include "Interaction/GroundItem.h"
#include "Activities/ActivityActors.h"
#include "Player/AerondelCharacter.h"
#include "AIController.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"
#include "Components/TextRenderComponent.h"
#include "Camera/PlayerCameraManager.h"

AAerondelMob::AAerondelMob()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.1f; // AI at 10 Hz is plenty and cheap on Quest.
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	AIControllerClass = AAIController::StaticClass();
	Health = CreateDefaultSubobject<UHealthComponent>(TEXT("Health"));
	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(GetCapsuleComponent());
	Nameplate = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Nameplate"));
	Nameplate->SetupAttachment(GetCapsuleComponent());
	Nameplate->SetHorizontalAlignment(EHTA_Center);
	Nameplate->SetVerticalAlignment(EVRTA_TextBottom);
	Nameplate->SetWorldSize(32.f);
	Nameplate->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Nameplate->SetCastShadow(false);
	// Body: no physics; blocks Visibility (cursor clicks) and overlaps WorldDynamic (VR hands/tools).
	Body->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Body->SetCollisionResponseToAllChannels(ECR_Ignore);
	Body->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Body->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
	Body->SetGenerateOverlapEvents(true);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (Cube.Succeeded()) Body->SetStaticMesh(Cube.Object);
	GetCharacterMovement()->MaxWalkSpeed = 250.f;
	GetCharacterMovement()->bOrientRotationToMovement = true;
	bUseControllerRotationYaw = false;
}

void AAerondelMob::OnConstruction(const FTransform& Xf)
{
	Super::OnConstruction(Xf);
	ApplyDefinitionShape();
}

void AAerondelMob::ApplyDefinitionShape()
{
	if (!Definition) return;
	// Placeholder body: a tinted box sized from the data (cube mesh is 100 cm).
	const FVector S = Definition->BodySize;
	GetCapsuleComponent()->SetCapsuleSize(FMath::Min(S.X, S.Y) * 0.5f, FMath::Max(S.Z * 0.5f, FMath::Min(S.X, S.Y) * 0.5f));
	Body->SetRelativeScale3D(FVector(S.Y, S.X, S.Z) / 100.f);
	RefreshNameplate();
	// M_Tint (Vector param "Color") is created by generate_starter_data.py; quietly skip if it doesn't exist yet.
	if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Gielinor/Materials/M_Tint.M_Tint"), nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
		M->SetVectorParameterValue(TEXT("Color"), Definition->Tint);
		Body->SetMaterial(0, M);
	}
}

void AAerondelMob::RefreshNameplate()
{
	if (Nameplate && Definition)
	{
		Nameplate->SetText(FText::Format(NSLOCTEXT("Aerondel", "MobPlate", "{0} (lvl {1})  {2}/{3}"),
			Definition->DisplayName, Definition->CombatLevel, GetHp(), GetMaxHp()));
		const int32 L = Definition->CombatLevel;
		Nameplate->SetTextRenderColor(L >= 500 ? FColor(200, 90, 255) : L >= 200 ? FColor(255, 70, 50) : L >= 60 ? FColor(255, 160, 40) : L >= 20 ? FColor(255, 235, 90) : FColor(140, 255, 120));
		Nameplate->SetRelativeLocation(FVector(0, 0, GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight() + 30.f));
	}
}

void AAerondelMob::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UAerondelMobRegistry* Reg = UAerondelMobRegistry::GetFor(GetWorld())) Reg->UnregisterMob(this);
	Super::EndPlay(EndPlayReason);
}

void AAerondelMob::BeginPlay()
{
	Super::BeginPlay();
	if (UAerondelMobRegistry* Reg = UAerondelMobRegistry::GetFor(GetWorld())) Reg->RegisterMob(this);
	if (!Definition && !DefinitionId.IsNone())
	{
		if (UGameDatabase* Db = UGameDatabase::Get()) Definition = Db->FindMob(DefinitionId);
		if (Definition) ApplyDefinitionShape();
		else UE_LOG(LogTemp, Warning, TEXT("[Aerondel] Placement: mob %s has unknown id %s"), *GetName(), *DefinitionId.ToString());
	}
	Home = GetActorLocation();
	Health->SetMax(Definition ? Definition->Hitpoints : 5, true);
	Health->OnDied.AddDynamic(this, &AAerondelMob::HandleDied);
	Health->OnHealthChanged.AddDynamic(this, &AAerondelMob::OnHealthChanged);
	TryRig();
	RefreshNameplate(); // pre-placed mobs saved before the plate existed only get it set here
	if (Nameplate) { Nameplate->SetHiddenInGame(false); Nameplate->SetVisibility(true); }
}

void AAerondelMob::TryRig()
{
	USkeletalMeshComponent* Sk = GetMesh();
	if (!Definition || !Sk) return;
	bRigged = UAerondelModelLibrary::ApplyRig(Sk, TEXT("mob:") + Definition->Id.ToString());
	UCapsuleComponent* Cap = GetCapsuleComponent();
	if (bRigged && !UAerondelModelLibrary::FitRig(Sk, Definition->BodySize.Z, Cap->GetUnscaledCapsuleHalfHeight()))
	{
		UAerondelModelLibrary::ClearRig(Sk);
		bRigged = false;
	}
	UE_LOG(LogTemp, Log, TEXT("[Aerondel] Spawn mob %s (%s): rig %s"), *GetName(), *Definition->Id.ToString(), bRigged ? TEXT("applied") : TEXT("FAILED, placeholder box"));
	if (!bRigged)
	{
		if (Body) Body->SetVisibility(true);
		return;
	}
	Sk->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FLinearColor TintC; float TintK = 0.f;
	if (UAerondelModelLibrary::MobTint(Definition->Id, TintC, TintK)) UAerondelModelLibrary::ApplyTint(Sk, TintC, TintK); // e.g. pale-blue Ice Giant on the giant rig
	Body->SetVisibility(false); // the box stays as the (invisible) click / VR-hand collider
}

AAIController* AAerondelMob::AI() const { return Cast<AAIController>(GetController()); }


static bool MobHasNav(const UWorld* W)
{
	const UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(W);
	return Nav && Nav->GetDefaultNavDataInstance() != nullptr;
}

static void MobSteerOrPath(AAerondelMob* Mob, AAIController* C, const FVector& Dest, float Acceptance)
{
	if (!Mob || !C) return;
	if (MobHasNav(Mob->GetWorld())) { C->MoveToLocation(Dest, Acceptance); return; }
	FVector To = Dest - Mob->GetActorLocation(); To.Z = 0.f;
	if (To.SizeSquared() <= Acceptance * Acceptance) return;
	Mob->AddMovementInput(To.GetSafeNormal(), 1.f);
}


static UPlayerStatsComponent* LocalStats(const UWorld* W)
{
	const AAerondelPlayerState* PS = Cast<AAerondelPlayerState>(UGameplayStatics::GetPlayerState(W, 0));
	return PS ? PS->Stats.Get() : nullptr;
}

/** Townsfolk (mob defs with a thieveTarget id) are pickpocketed on click while the "Pickpocket" click mode is on. */
static bool PickpocketMode(const AAerondelMob* Mob, const UPlayerStatsComponent* Stats)
{
	return Mob && Mob->Definition && !Mob->Definition->ThieveTarget.IsNone() && Stats && Stats->bPickpocketClicks && !Mob->IsEngaged() && !Mob->IsDead();
}

FText AAerondelMob::GetInteractLabel() const
{
	if (!Definition) return FText::GetEmpty();
	if (PickpocketMode(this, LocalStats(GetWorld())))
		return FText::Format(NSLOCTEXT("Aerondel", "Pickpocket", "Pickpocket {0} (level {1})"), Definition->DisplayName, Definition->CombatLevel);
	return FText::Format(NSLOCTEXT("Aerondel", "Attack", "Attack {0} (level {1})"), Definition->DisplayName, Definition->CombatLevel);
}

void AAerondelMob::Interact(AActor* InInstigator)
{
	const AAerondelPlayerState* PS = AAerondelPlayerState::FromActor(InInstigator);
	if (PS && PickpocketMode(this, PS->Stats))
	{
		if (FVector::Dist2D(InInstigator->GetActorLocation(), GetActorLocation()) > 260.f)
		{
			// Mobs are clicked from range (ranged attacks), so walk up to pickpocket distance first.
			if (AAerondelCharacter* Ch = Cast<AAerondelCharacter>(InInstigator)) Ch->MoveToWorld(GetActorLocation());
			if (UAerondelEvents* Ev = UAerondelEvents::Get(this)) Ev->Message(NSLOCTEXT("Aerondel", "PickCloser", "Get closer, then pickpocket again."));
			return;
		}
		AThieveTarget::Pickpocket(InInstigator, Definition->ThieveTarget, this);
		return;
	}
	if (UPlayerCombatComponent* C = InInstigator ? InInstigator->FindComponentByClass<UPlayerCombatComponent>() : nullptr) C->SetTarget(this);
}

void AAerondelMob::OnToolHit(AActor* InInstigator, EToolType, float Power) { ReceivePlayerHit(InInstigator, Power); }

float AAerondelMob::GetInteractRange() const
{
	// Let ranged / magic users click from their weapon range; the combat component walks into range itself.
	return 2000.f;
}

int32 AAerondelMob::GetHp() const { return Health ? Health->GetCurrent() : 0; }
int32 AAerondelMob::GetMaxHp() const { return Health ? Health->GetMax() : 1; }
FText AAerondelMob::GetDisplayName() const { return Definition ? Definition->DisplayName : FText::GetEmpty(); }

void AAerondelMob::ReceivePlayerHit(AActor* Attacker, float Power)
{
	if (State == EMobState::Dead || !Definition || !Attacker) return;
	if (UPlayerCombatComponent* C = Attacker->FindComponentByClass<UPlayerCombatComponent>()) C->PlayerAttack(this, FMath::Clamp(Power, 0.f, 1.f));
}

void AAerondelMob::TakePlayerDamage(int32 Damage, AActor* Attacker)
{
	if (State == EMobState::Dead) return;
	Damage = UVenturesFeature::HookPlayerHit(this, Damage, Attacker); // Ventures: Crestbreak, Overflare gain, Attunements
	AAerondelFloatText::ShowOn(this, Damage, false);
	Target = Attacker;
	if (State != EMobState::Attack) { SetState(EMobState::Chase); AttackCooldown = FMath::Min(AttackCooldown, UAerondelRules::TickSeconds); }
	if (bRigged && Damage > 0 && !UAerondelModelLibrary::IsBusy(GetMesh())) UAerondelModelLibrary::SetAnimState(GetMesh(), TEXT("hit"));
	Health->ApplyDamage(FMath::Clamp(Damage, 0, Health->GetCurrent()), Attacker);
}

bool AAerondelMob::ApplyVenom(int32 Damage)
{
	if (Damage <= 0 || VenomDamage >= Damage) return false;
	VenomDamage = Damage; VenomNext = UAerondelRules::PoisonEvery;
	return true;
}

void AAerondelMob::GameTick()
{
	if (StunTicks > 0) --StunTicks;
	if (WitherTicks > 0) --WitherTicks;
	if (TauntTicks > 0) --TauntTicks;
	if (VenomDamage > 0 && --VenomNext <= 0)
	{
		VenomNext = UAerondelRules::PoisonEvery;
		const int32 D = FMath::Min(VenomDamage, Health->GetCurrent());
		VenomDamage = FMath::Max(0, VenomDamage - 2);
		Health->ApplyDamage(D, Target.Get());
		if (D > 0) AAerondelFloatText::ShowOn(this, D, false);
	}
}

AActor* AAerondelMob::FindPlayerInAggro() const
{
	if (!Definition || !Definition->bAggressive) return nullptr;
	APawn* P = UGameplayStatics::GetPlayerPawn(this, 0);
	const AAerondelPlayerState* PS = AAerondelPlayerState::FromActor(P);
	if (PS && PS->Health && PS->Health->IsDead()) return nullptr;
	if (P && FVector::Dist(P->GetActorLocation(), GetActorLocation()) < Definition->AggroRadius && FVector::Dist(P->GetActorLocation(), Home) < Definition->LeashRadius) return P;
	return nullptr;
}

void AAerondelMob::SetState(EMobState S) { State = S; StateTime = 0.f; }

void AAerondelMob::Tick(float Dt)
{
	Super::Tick(Dt);
	StateTime += Dt; AttackCooldown -= Dt;
	if (State != EMobState::Dead) { TickAcc += Dt; while (TickAcc >= UAerondelRules::TickSeconds) { TickAcc -= UAerondelRules::TickSeconds; GameTick(); } }
	if (Nameplate && Nameplate->IsVisible())
		if (APlayerCameraManager* Cam = UGameplayStatics::GetPlayerCameraManager(this, 0))
		{
			FVector To = Cam->GetCameraLocation() - Nameplate->GetComponentLocation(); To.Z = 0.f;
			if (!To.IsNearlyZero()) Nameplate->SetWorldRotation(To.Rotation());
		}
	AAIController* C = AI();
	if (!C || !Definition) return;
	AActor* T = Target.Get();

	if (bRigged && State != EMobState::Dead && !UAerondelModelLibrary::IsBusy(GetMesh()))
	{
		const float V = GetVelocity().Size2D();
		UAerondelModelLibrary::SetAnimState(GetMesh(), V > 260.f ? FName(TEXT("run")) : V > 20.f ? FName(TEXT("walk")) : FName(TEXT("idle")));
	}

	switch (State)
	{
	case EMobState::Idle:
		if ((Target = FindPlayerInAggro()).IsValid()) { SetState(EMobState::Chase); break; }
		if (StateTime > FMath::FRandRange(3.f, 7.f))
		{
			FNavLocation Out;
			if (UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
				if (Nav->GetRandomReachablePointInRadius(Home, WanderRadius, Out)) C->MoveToLocation(Out.Location, 30.f);
			SetState(EMobState::Wander);
		}
		break;
	case EMobState::Wander:
		if ((Target = FindPlayerInAggro()).IsValid()) { SetState(EMobState::Chase); break; }
		if (C->GetMoveStatus() == EPathFollowingStatus::Idle || StateTime > 8.f) SetState(EMobState::Idle);
		break;
	case EMobState::Chase:
		if (!T || IsLeashed(T)) { Target = nullptr; SetState(EMobState::Return); MobSteerOrPath(this, C, Home, 30.f); break; }
		if (StunTicks > 0) { C->StopMovement(); break; }
		if (FVector::Dist2D(T->GetActorLocation(), GetActorLocation()) < Definition->AttackRange) { C->StopMovement(); SetState(EMobState::Attack); break; }
		if (MobHasNav(GetWorld())) C->MoveToActor(T, 120.f); else MobSteerOrPath(this, C, T->GetActorLocation(), 120.f);
		break;
	case EMobState::Attack:
		if (!T || IsLeashed(T)) { Target = nullptr; SetState(EMobState::Return); MobSteerOrPath(this, C, Home, 30.f); break; }
		if (FVector::Dist2D(T->GetActorLocation(), GetActorLocation()) > Definition->AttackRange + 50.f) { SetState(EMobState::Chase); break; }
		if (StunTicks > 0) break;
		{ FVector To = T->GetActorLocation() - GetActorLocation(); To.Z = 0; if (!To.IsNearlyZero()) SetActorRotation(To.Rotation()); }
		if (AttackCooldown <= 0.f) { TryAttack(); AttackCooldown = Definition->AttackSeconds; }
		break;
	case EMobState::Return:
		if (FVector::Dist2D(GetActorLocation(), Home) < 100.f || StateTime > 10.f)
		{
			if (!MobHasNav(GetWorld()) && FVector::Dist2D(GetActorLocation(), Home) >= 100.f) SetActorLocation(Home, false, nullptr, ETeleportType::TeleportPhysics);
			Health->Heal(Health->GetMax()); SetState(EMobState::Idle);
		}
		else MobSteerOrPath(this, C, Home, 30.f);
		break;
	case EMobState::Dead: break;
	}
}

void AAerondelMob::Challenge(int32 DelayTicks, int32 InTauntTicks)
{
	AttackCooldown = FMath::Max(AttackCooldown, 0.f) + DelayTicks * UAerondelRules::TickSeconds;
	TauntTicks = FMath::Max(TauntTicks, InTauntTicks);
}

bool AAerondelMob::IsLeashed(const AActor* T) const
{
	const AAerondelPlayerState* PS = AAerondelPlayerState::FromActor(T);
	if (PS && PS->Health && PS->Health->IsDead()) return true;
	if (TauntTicks > 0) return false; // a challenged foe will not break off
	// Web build: give up beyond 13 tiles from the player or 16 tiles from spawn.
	return FVector::Dist2D(T->GetActorLocation(), GetActorLocation()) > 13.f * UAerondelRules::TileCm
		|| FVector::Dist2D(GetActorLocation(), Home) > FMath::Max(16.f * UAerondelRules::TileCm, Definition ? Definition->LeashRadius : 0.f);
}

void AAerondelMob::TryAttack()
{
	AActor* T = Target.Get();
	AAerondelPlayerState* PS = AAerondelPlayerState::FromActor(T);
	if (!PS || !PS->Stats || !Definition || PS->Health->IsDead()) return;
	UPlayerStatsComponent* St = PS->Stats;
	UAerondelEvents* Ev = UAerondelEvents::Get(this);
	const int32 Raw = UAerondelRules::RollMonsterHit(Definition, PS);
	if (bRigged) UAerondelModelLibrary::SetAnimState(GetMesh(), TEXT("attack"));
	int32 Dmg = UAerondelRules::ReduceIncoming(PS, Raw, St->IsFortified(), St->IsRaging());
	if (Dmg > 0 && FMath::FRand() < UAerondelRules::Perk(PS, TEXT("defence"), TEXT("block")))
	{
		Dmg = 0;
		if (Ev) Ev->Message(NSLOCTEXT("Aerondel", "Parry", "Parry: you block the attack!"));
	}
	// Retribution: reflect some damage back.
	const int32 Refl = Dmg > 0 ? FMath::FloorToInt(Dmg * (UAerondelRules::Perk(PS, TEXT("defence"), TEXT("reflect")) + UAerondelRules::GearFx(PS, TEXT("reflect")))) : 0;
	if (Refl > 0) TakePlayerDamage(Refl, T);
	if (State == EMobState::Dead) return;
	UPlayerCombatComponent* PC = T->FindComponentByClass<UPlayerCombatComponent>();
	// Riposte: counter when a melee monster misses and you're fighting it up close.
	if (Raw == 0 && !Definition->bRanged && PC && PC->GetTarget() == this && !UAerondelRules::IsRanged(PS)
		&& FMath::FRand() < UAerondelRules::Perk(PS, TEXT("attack"), TEXT("counter")))
	{
		PC->BonusHit(this, NSLOCTEXT("Aerondel", "Riposte", "Riposte"));
		if (State == EMobState::Dead) return;
	}
	if (Dmg > 0 && Definition->PoisonChance > 0.f && FMath::FRand() < Definition->PoisonChance && St->ApplyPoison(Definition->PoisonDamage) && Ev)
		Ev->Message(FText::Format(NSLOCTEXT("Aerondel", "Poisoned", "You have been poisoned by the {0}!"), Definition->DisplayName));
	St->ApplyPlayerDamage(Dmg, this);
	if (PC && !PS->Health->IsDead()) PC->OnAttackedBy(this);
}

void AAerondelMob::HandleDied(AActor* Killer)
{
	SetState(EMobState::Dead);
	if (AAIController* C = AI()) C->StopMovement();
	if (Definition)
	{
		if (AAerondelPlayerState* PS = AAerondelPlayerState::FromActor(Killer))
		{
			if (UAerondelEvents* Ev = UAerondelEvents::Get(this)) Ev->Message(FText::Format(NSLOCTEXT("Aerondel", "Defeated", "You have defeated the {0}."), Definition->DisplayName));
			const float Kh = UAerondelRules::Perk(PS, TEXT("hitpoints"), TEXT("killHeal"));
			if (Kh > 0.f && !PS->Health->IsDead() && PS->Health->GetCurrent() < PS->Health->GetMax())
				PS->Health->Heal(FMath::Max(1, FMath::RoundToInt(PS->Health->GetMax() * Kh)));
			if (PS->Stats) PS->Stats->OnMobKilledForBounty(Definition);
		}
		for (const FDropEntry& D : Definition->Drops)
		{
			UItemDef* DropItem = D.OneOf.Num() > 0 ? D.OneOf[FMath::RandHelper(D.OneOf.Num())].Get() : D.Item.Get();
			if (DropItem && FMath::FRand() < D.Chance)
				AGroundItem::Spawn(GetWorld(), DropItem, FMath::RandRange(D.Min, D.Max), GetActorLocation() - FVector(0, 0, GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - 15.f) + FVector(FMath::FRandRange(-40.f, 40.f), FMath::FRandRange(-40.f, 40.f), 0));
		}
		if (UAerondelEvents* Ev = UAerondelEvents::Get(this)) Ev->OnMobKilled.Broadcast(Definition);
		UVenturesFeature::HookMobDied(this, Killer);
	}
	Target = nullptr;
	SetActorEnableCollision(false);
	if (bRigged) { UAerondelModelLibrary::SetAnimState(GetMesh(), TEXT("death")); GetWorldTimerManager().SetTimer(CorpseTimer, this, &AAerondelMob::HideCorpse, 1.6f, false); }
	else SetActorHiddenInGame(true);
	GetWorldTimerManager().SetTimer(RespawnTimer, this, &AAerondelMob::Respawn, FMath::Max(1.f, (Definition ? Definition->RespawnSeconds : 20.f) * UVenturesFeature::HookRespawnScale(this)), false);
}

void AAerondelMob::Respawn()
{
	StunTicks = 0; WitherTicks = 0; TauntTicks = 0; VenomDamage = 0; VenomNext = 0; AttackCooldown = 0.f;
	Target = nullptr;
	SetActorLocation(Home, false, nullptr, ETeleportType::TeleportPhysics);
	Health->SetMax(Definition ? Definition->Hitpoints : 5, true);
	GetWorldTimerManager().ClearTimer(CorpseTimer);
	SetActorHiddenInGame(false);
	SetActorEnableCollision(true);
	SetState(EMobState::Idle);
	if (bRigged) UAerondelModelLibrary::SetAnimState(GetMesh(), TEXT("idle"));
}

void AAerondelMob::HideCorpse() { if (State == EMobState::Dead) SetActorHiddenInGame(true); }
