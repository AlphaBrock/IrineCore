#include "stdafx.h"
#include "DnAIBotController.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnMonsterActor.h"
#include "DnWorld.h"
#include "DnWorldGateStruct.h"
#include "DNGameRoom.h"
#include "DNUserSession.h"
#include "DnPartyTask.h"
#include "EtWorldEventArea.h"
#include "navigationcell.h"
#include "navigationmesh.h"

#include <cmath>

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

// Stage portals: gets a bot into the portal a player waits in and reports it as ready. The rules are
// pure functions in BotPartyTactics.cpp.
//
// Many portals cannot be walked into. In grid 22-3A (map table row 163) the portal stands on an
// altar that is a hole in the walk mesh, so the closest walkable spot is outside the portal.

using namespace Irine::Modules;

namespace
{
	const float GATE_FIGHT_RADIUS = 1200.f;
	const float GATE_CHASER_RADIUS = 600.f;
	const float GATE_FIGHT_CHECK_SEC = 0.4f;
	const float GATE_RETRY_SEC = 0.5f;
	const float GATE_LOG_AFTER_SEC = 3.f;
	const float GATE_LOG_REPEAT_SEC = 10.f;
	const float GATE_NEAR_RADIUS = 600.f;
	const float GATE_NEAR_LOG_AFTER_SEC = 8.f;
	const float GATE_NEAR_LOG_REPEAT_SEC = 30.f;
	const float GATE_RESEND_SEC = 3.f;

	float FlatDist( const EtVector3& a, const EtVector3& b )
	{
		const float dx = a.x - b.x;
		const float dz = a.z - b.z;
		return sqrtf( dx * dx + dz * dz );
	}
}

// The party server state decides, not the position: only a player the server accepted into a portal
// may bring the bots there.
CDnPlayerActor* CDnAIBotController::FindPlayerInGate( int& nOutGateIndex ) const
{
	nOutGateIndex = -1;
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	for( DWORD i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pRoom->GetUserData( i );
		CDNGameRoom::PartyStruct* pParty = pRoom->GetPartyData( i );
		if( !pSess || !pParty || pSess->bIsAIBot() || pSess->bIsGMTrace() || pParty->nEnteredGateIndex == -1 )
			continue;
		if( !pSess->GetActorHandle() || pSess->GetActorHandle()->IsDie() )
			continue;
		nOutGateIndex = pParty->nEnteredGateIndex;
		return static_cast<CDnPlayerActor*>( pSess->GetActorHandle().GetPointer() );
	}
	return NULL;
}

// Foes near the waiting player that attack the party, or a foe chasing this bot elsewhere
bool CDnAIBotController::IsGateFightRunning( CDnPlayerActor* pPlayer, LOCAL_TIME LocalTime ) const
{
	for( int nPass = 0; nPass < 2; ++nPass )
	{
		const bool bAroundPlayer = ( nPass == 0 );
		DNVector(DnActorHandle) vecActors;
		CDnActor::ScanActor( m_pActor->GetRoom(), bAroundPlayer ? *pPlayer->GetPosition() : *m_pActor->GetPosition(),
			bAroundPlayer ? GATE_FIGHT_RADIUS : GATE_CHASER_RADIUS, vecActors );
		for( size_t i = 0; i < vecActors.size(); ++i )
		{
			if( !vecActors[i] || !IsHittableEnemy( vecActors[i].GetPointer(), m_pActor->GetActorHandle(), m_pActor->GetTeam(), LocalTime ) )
				continue;
			DnActorHandle hAggro = static_cast<CDnMonsterActor*>( vecActors[i].GetPointer() )->GetAggroTarget();
			if( !hAggro || hAggro->IsDie() )
				continue;
			if( bAroundPlayer ? ( hAggro->GetTeam() == m_pActor->GetTeam() ) : ( hAggro->GetUniqueID() == m_pActor->GetUniqueID() ) )
				return true;
		}
	}
	return false;
}

// Called by the party task when a player enters a portal this bot already stands in
bool CDnAIBotController::CanJoinPlayerAtGate( CDnPlayerActor* pPlayer ) const
{
	return pPlayer && !IsGateFightRunning( pPlayer, m_GateLocalTime );
}

// The search over the walk mesh runs once per portal, not every tick
EtVector3 CDnAIBotController::GetGateStand( int nGateIndex, CEtWorldEventArea* pGateArea, bool& bWalkable )
{
	if( m_nGateStandIndex != nGateIndex )
	{
		m_nGateStandIndex = nGateIndex;
		m_vGateStand = ComputeGateStandPoint( pGateArea, &m_bGateStandWalkable );
	}
	bWalkable = m_bGateStandWalkable;
	return m_vGateStand;
}

void CDnAIBotController::FillGateBotState( BotGateContext& ctx ) const
{
	ctx.stuck = m_fStuckAccumTime > 1.2f;
	ctx.inAir = m_pActor->IsAir();
	ctx.isDown = m_pActor->IsDown();
	ctx.staggered = m_pActor->IsStun() || m_pActor->IsHit();
	ctx.acting = m_pActor->IsAttack() || ( m_pActor->IsProcessSkill() && !IsActiveWarriorDash() );
}

// The leader is next to an open portal but the server has nobody registered in it. On foot the bots
// would circle around a platform forever, so they are placed inside and the stage starts as soon as
// the leader steps in. Returns true when the bot was teleported.
bool CDnAIBotController::ProcessGateApproach( float fDelta )
{
	m_fGateNearLogTimer -= fDelta;

	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	CDnPartyTask& PartyTask = CDnPartyTask::GetInstance( m_pActor->GetRoom() );
	CDNUserSession* pSess = m_pActor->GetUserSession();
	DnActorHandle hLeader = m_LastScan.hHumanLeader;
	const bool bMayGather = HasNonCombatStrategy( NCS_GATHER_GATE ) && !HasNonCombatStrategy( NCS_STAY ) && !HasNonCombatStrategy( NCS_PASSIVE );

	GateStruct* pNearGate = NULL;
	if( pWorld && bMayGather && hLeader && !hLeader->IsDie() )
	{
		float fBest = GATE_NEAR_RADIUS;
		for( DWORD g = 0; g < pWorld->GetGateCount(); ++g )
		{
			GateStruct* pGate = pWorld->GetGateStructFromIndex( g );
			if( !pGate || !pGate->pGateArea || !pGate->pGateArea->IsActive() || pGate->PermitFlag != EWorldEnum::PermitEnter )
				continue;
			const float fDist = pGate->pGateArea->CheckArea( *hLeader->GetPosition(), true )
				? 0.f : FlatDist( *hLeader->GetPosition(), pGate->pGateArea->GetOBB()->Center );
			if( fDist < fBest )
			{
				fBest = fDist;
				pNearGate = pGate;
			}
		}
	}

	if( pNearGate && (int)pNearGate->cGateIndex != m_nGateNearIndex )
	{
		m_nGateNearIndex = (int)pNearGate->cGateIndex;
		m_fGateNearTimer = 0.f;
		m_fGateInBoxTimer = 0.f;
	}
	m_fGateNearTimer = BotStrategyUtil::StepGateWait( m_fGateNearTimer, pNearGate != NULL, fDelta );
	if( !pNearGate )
	{
		m_fGateInBoxTimer = 0.f;
		return false;
	}

	const int nGateIndex = (int)pNearGate->cGateIndex;
	BotGateContext ctx;
	ctx.gateOpen = true;
	ctx.playerNear = true;
	ctx.playerInBox = pNearGate->pGateArea->CheckArea( *hLeader->GetPosition(), true );
	ctx.stageRequested = PartyTask.GetWaitGate();
	ctx.cancelled = PartyTask.IsGateCancelled();
	ctx.fightRunning = m_LastScan.bHasAnyEnemy;
	ctx.floorKnown = m_nGateFloorIndex == nGateIndex;
	ctx.waitSec = m_fGateNearTimer;
	FillGateBotState( ctx );

	// The client asks only once. After a refusal it can believe it is registered while the server has
	// dropped it, so send the current state and let it ask again.
	m_fGateInBoxTimer = ctx.playerInBox ? ( m_fGateInBoxTimer + fDelta ) : 0.f;
	if( m_fGateInBoxTimer >= GATE_RESEND_SEC )
	{
		m_fGateInBoxTimer = 0.f;
		PartyTask.ResendGateState();
	}

	EtVector3 vStand = *m_pActor->GetPosition();
	ctx.botInside = pNearGate->pGateArea->CheckArea( vStand, true );
	if( !ctx.botInside )
	{
		vStand = GetGateStand( nGateIndex, pNearGate->pGateArea, ctx.walkable );
		ctx.distance = FlatDist( *m_pActor->GetPosition(), vStand );
	}

	const bool bEnter = BotStrategyUtil::ShouldEnterGateAhead( ctx );
	// Fights next to an open portal are normal, unless the player already stands in it
	const bool bWorthLogging = ctx.playerInBox || ( !ctx.fightRunning && !ctx.botInside );
	if( m_fGateNearLogTimer <= 0.f && ( bEnter || ( bWorthLogging && m_fGateNearTimer >= GATE_NEAR_LOG_AFTER_SEC ) ) )
	{
		m_fGateNearLogTimer = GATE_NEAR_LOG_REPEAT_SEC;
		g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
			L"[AIBot] GateNear Bot=%s Gate=%d Reason=%S Near=%.1f PlayerDist=%.0f Dist=%.0f Walkable=%d State=0x%X WaitGate=%d EnterAhead=%d\n",
			m_pActor->GetName(), nGateIndex, BotStrategyUtil::DescribeGateWait( ctx ), ctx.waitSec,
			FlatDist( *hLeader->GetPosition(), pNearGate->pGateArea->GetOBB()->Center ), ctx.distance, ctx.walkable ? 1 : 0,
			(unsigned int)m_pActor->GetState(), ctx.stageRequested ? 1 : 0, bEnter ? 1 : 0 );
	}
	if( bEnter )
		PerformPortalTeleport( vStand, nGateIndex );
	return bEnter;
}

// Returns true when the bot was teleported and has nothing else to do in this tick
bool CDnAIBotController::ProcessGateGathering( LOCAL_TIME LocalTime, float fDelta )
{
	m_GateLocalTime = LocalTime;
	if( !CDnPartyTask::IsActive( m_pActor->GetRoom() ) )
		return false;
	CDnPartyTask& PartyTask = CDnPartyTask::GetInstance( m_pActor->GetRoom() );
	CDNUserSession* pSess = m_pActor->GetUserSession();
	CDNGameRoom::PartyStruct* pParty = m_pActor->GetGameRoom()->GetPartyData( pSess );
	if( !pParty )
		return false;

	int nGateIndex = -1;
	CDnPlayerActor* pPlayer = FindPlayerInGate( nGateIndex );

	if( pPlayer && nGateIndex != m_nGateWaitIndex )
	{
		m_nGateWaitIndex = nGateIndex;
		m_fGateWaitTimer = 0.f;
		m_fGateRetryTimer = 0.f;
		m_fGateLogTimer = 0.f;
		m_bGateRefused = false;
	}
	m_fGateWaitTimer = BotStrategyUtil::StepGateWait( m_fGateWaitTimer, pPlayer != NULL, fDelta );
	m_fGateFightTimer -= fDelta;
	m_fGateRetryTimer -= fDelta;
	m_fGateLogTimer -= fDelta;

	if( !pPlayer )
	{
		m_bGateFight = false;
		m_fGateFightTimer = 0.f;
		m_bGateRefused = false;
		if( pParty->nEnteredGateIndex != -1 )
			PartyTask.SyncAIBotGateReady( pSess, -1 );
		m_nSyncedGateIndex = pParty->nEnteredGateIndex;
		return ProcessGateApproach( fDelta );
	}
	m_fGateInBoxTimer = 0.f;
	if( m_nGateFloorIndex != nGateIndex || !pPlayer->IsAir() )
	{
		m_nGateFloorIndex = nGateIndex;
		m_fGateFloorY = pPlayer->GetPosition()->y;
	}

	if( m_fGateFightTimer <= 0.f )
	{
		m_fGateFightTimer = GATE_FIGHT_CHECK_SEC;
		m_bGateFight = IsGateFightRunning( pPlayer, LocalTime );
	}

	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	GateStruct* pGate = pWorld ? pWorld->GetGateStruct( (char)nGateIndex ) : NULL;

	BotGateContext ctx;
	ctx.playerWaiting = true;
	ctx.gateOpen = pGate && pGate->pGateArea && pGate->pGateArea->IsActive() && pGate->PermitFlag == EWorldEnum::PermitEnter;
	ctx.stageRequested = PartyTask.GetWaitGate();
	ctx.cancelled = PartyTask.IsGateCancelled();
	ctx.fightRunning = m_bGateFight;
	ctx.botReady = pParty->nEnteredGateIndex == nGateIndex;
	FillGateBotState( ctx );
	ctx.refused = m_bGateRefused;
	ctx.waitSec = m_fGateWaitTimer;

	EtVector3 vStand = *m_pActor->GetPosition();
	if( ctx.gateOpen && !ctx.botReady )
	{
		ctx.botInside = pGate->pGateArea->CheckArea( *m_pActor->GetPosition(), true );
		if( !ctx.botInside )
		{
			vStand = GetGateStand( nGateIndex, pGate->pGateArea, ctx.walkable );
			ctx.distance = FlatDist( *m_pActor->GetPosition(), vStand );
		}
	}

	const BotGateStep eStep = BotStrategyUtil::DecideGateStep( ctx );
	bool bTeleported = false;
	if( eStep == GATE_TELEPORT )
	{
		PerformPortalTeleport( vStand, nGateIndex );
		bTeleported = true;
		ctx.botInside = true;
		m_fGateRetryTimer = 0.f;
	}
	if( ( eStep == GATE_TELEPORT || eStep == GATE_MARK_READY ) && m_fGateRetryTimer <= 0.f )
	{
		m_fGateRetryTimer = GATE_RETRY_SEC;
		m_bGateRefused = !PartyTask.SyncAIBotGateReady( pSess, nGateIndex );
		ctx.refused = m_bGateRefused;
		ctx.botReady = pParty->nEnteredGateIndex == nGateIndex;
	}
	m_nSyncedGateIndex = pParty->nEnteredGateIndex;

	if( !ctx.botReady && ctx.waitSec >= GATE_LOG_AFTER_SEC && m_fGateLogTimer <= 0.f )
	{
		m_fGateLogTimer = GATE_LOG_REPEAT_SEC;
		g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
			L"[AIBot] GateWait Bot=%s Gate=%d Reason=%S Wait=%.1f Dist=%.0f HeightDiff=%.0f Walkable=%d State=0x%X BotGate=%d WaitGate=%d\n",
			m_pActor->GetName(), nGateIndex, BotStrategyUtil::DescribeGateWait( ctx ), ctx.waitSec, ctx.distance,
			pPlayer->GetPosition()->y - m_pActor->GetPosition()->y, ctx.walkable ? 1 : 0, (unsigned int)m_pActor->GetState(),
			pParty->nEnteredGateIndex, ctx.stageRequested ? 1 : 0 );
	}
	return bTeleported;
}

// Prefers a spot inside the portal that is also on the walk mesh. Without one the caller learns that
// walking cannot work, and gets a spot around the portal centre.
EtVector3 CDnAIBotController::ComputeGateStandPoint( CEtWorldEventArea* pGateArea, bool* pbWalkable ) const
{
	if( pbWalkable )
		*pbWalkable = true;
	if( !pGateArea )
		return *m_pActor->GetPosition();

	SOBB* pObb = pGateArea->GetOBB();
	const EtVector3 vCenter = pObb->Center;

	float fExtX = pObb->Extent[0] * 0.45f;
	float fExtZ = pObb->Extent[2] * 0.45f;
	if( fExtX > 65.f ) fExtX = 65.f;
	if( fExtZ > 65.f ) fExtZ = 65.f;

	const float fAngle = EtToRadian( (float)( ( m_nBotSlotIndex * 73 ) % 360 ) );
	EtVector3 vPt = vCenter
		+ pObb->Axis[0] * ( cosf( fAngle ) * fExtX )
		+ pObb->Axis[2] * ( sinf( fAngle ) * fExtZ );
	if( !pGateArea->CheckArea( vPt, true ) )
		vPt = vCenter;

	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( !pWorld )
		return vPt;

	EtVector3 vMeshPos = vCenter;
	NavigationMesh* pNavMesh = pWorld->GetGrid() ? pWorld->GetGrid()->GetNavMesh( vMeshPos ) : NULL;
	if( pNavMesh && pNavMesh->TotalCells() > 0 && !pNavMesh->FindCell( vPt ) )
	{
		// Closest sample to the centre, so the bot ends up well inside the portal
		bool bFound = false;
		float fBestDist = 0.f;
		for( int x = -4; x <= 4; ++x )
		{
			for( int z = -4; z <= 4; ++z )
			{
				const EtVector3 vSample = vCenter
					+ pObb->Axis[0] * ( pObb->Extent[0] * 0.225f * (float)x )
					+ pObb->Axis[2] * ( pObb->Extent[2] * 0.225f * (float)z );
				const float fDist = FlatDist( vSample, vCenter );
				if( ( bFound && fDist >= fBestDist ) || !pNavMesh->FindCell( vSample ) )
					continue;
				bFound = true;
				fBestDist = fDist;
				vPt = vSample;
			}
		}
		if( !bFound && pbWalkable )
			*pbWalkable = false;
	}

	vPt.y = pWorld->GetHeightWithProp( vPt );
	return vPt;
}

void CDnAIBotController::PerformPortalTeleport( const EtVector3& vGatePos, int nGateIndex )
{
	EtVector3 vDest = vGatePos;
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( pWorld )
		vDest.y = pWorld->GetHeightWithProp( vDest );
	// The height map does not know altars and platforms, but a player stood on this one
	if( nGateIndex == m_nGateFloorIndex && m_fGateFloorY > vDest.y )
		vDest.y = m_fGateFloorY;

	m_pActor->SetVelocityY( 0.f );
	m_pActor->SetPosition( vDest );
	m_pActor->SetStaticPosition( vDest );
	m_vecWaypoints.clear();
	m_fStuckAccumTime = 0.f;
	m_bBlockedByObstacle = false;
	m_hPathBlockingBreakable.Identity();
	m_vStuckCheckPos = vDest;
	// Also ends a jump that never got its landing event
	SendStopPacket( true );
}
