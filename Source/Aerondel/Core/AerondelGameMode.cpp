#include "Core/AerondelGameMode.h"
#include "World/AerondelScalability.h"
#include "World/AerondelEnvironment.h"
#include "World/AerondelHighDetail.h"
#include "Core/AerondelPlayerState.h"
#include "Core/PlatformModeSubsystem.h"
#include "Player/AerondelCharacter.h"
#include "Player/AerondelPlayerController.h"
#include "XR/AerondelVRPawn.h"
#include "UI/AerondelHUD.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "TimerManager.h"

AAerondelGameMode::AAerondelGameMode()
{
	PlayerStateClass = AAerondelPlayerState::StaticClass();
	PlayerControllerClass = AAerondelPlayerController::StaticClass();
	HUDClass = AAerondelHUD::StaticClass();
	DesktopPawnClass = AAerondelCharacter::StaticClass();
	VRPawnClass = AAerondelVRPawn::StaticClass();
	DefaultPawnClass = DesktopPawnClass;
}

UClass* AAerondelGameMode::GetDefaultPawnClassForController_Implementation(AController* InController)
{
	if (const UGameInstance* GI = GetGameInstance())
	{
		if (const UPlatformModeSubsystem* Mode = GI->GetSubsystem<UPlatformModeSubsystem>())
		{
			return Mode->IsVR() ? VRPawnClass.Get() : DesktopPawnClass.Get();
		}
	}
	return DesktopPawnClass.Get();
}

void AAerondelGameMode::BeginPlay()
{
	Super::BeginPlay();
	UAerondelScalability::ApplySavedTier(this);
	// Tier-driven sky / fog / post / clouds; follows Settings changes live.
	if (UWorld* W = GetWorld())
	{
		W->SpawnActor<AAerondelEnvironment>();
		W->SpawnActor<AAerondelHighDetail>();
		// After the possessed pawn is spawned, drop any leftover placed player bodies.
		FTimerHandle CullTimer;
		W->GetTimerManager().SetTimer(CullTimer, this, &AAerondelGameMode::CullLeftoverPlayerPawns, 0.01f, false);
	}
}

void AAerondelGameMode::CullLeftoverPlayerPawns()
{
	UWorld* W = GetWorld();
	if (!W) return;
	int32 Culled = 0;
	TArray<APawn*> Leftovers;
	for (TActorIterator<AAerondelCharacter> It(W); It; ++It)
	{
		if (*It && !(*It)->GetController()) Leftovers.Add(*It);
	}
	for (TActorIterator<AAerondelVRPawn> It(W); It; ++It)
	{
		if (*It && !(*It)->GetController()) Leftovers.Add(*It);
	}
	for (APawn* P : Leftovers)
	{
		if (!P || P->GetController()) continue;
		UE_LOG(LogTemp, Warning, TEXT("[Aerondel] Destroying leftover unpossessed player pawn %s (GameMode already spawned the possessed player)"), *P->GetName());
		P->Destroy();
		++Culled;
	}
	if (Culled > 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Aerondel] Culled %d leftover placed player pawn(s); only the possessed body remains"), Culled);
	}
}
