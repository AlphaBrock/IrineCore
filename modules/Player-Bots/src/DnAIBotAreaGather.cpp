#include "stdafx.h"
#include "DnAIBotController.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnWorld.h"
#include "DNGameRoom.h"
#include "DnGameTask.h"
#include "DNUserSession.h"
#include "EtTrigger.h"
#include "EtTriggerObject.h"
#include "EtTriggerElement.h"
#include "EtWorldEventArea.h"
#include "EtWorldSector.h"

#include <cmath>

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

// Joining a player in a trigger area that needs the whole party. The rules are pure functions in
// BotPartyTactics.cpp.
//
// Many Nest rooms are left through such an area. In Manticore Nest it is about 230 x 210, while bots
// follow 150 to 205 behind the player, so without this somebody nearly always stands outside.
//
// The areas are read from the loaded stage triggers. A trigger that has fired is deleted, so nothing
// but the area ID is kept between two ticks.

using namespace Irine::Modules;

namespace
{
	const float GATHER_STILL_SEC = 1.f;
	const float GATHER_STILL_RADIUS = 60.f;
	const float GATHER_DRIFT_RADIUS = 200.f;
	const float GATHER_SCAN_SEC = 0.4f;
	const float GATHER_PICK_RETRY_SEC = 2.f;
	const float GATHER_LOG_SEC = 6.f;
	const float GATHER_PAUSE_SEC = 20.f;
	// The trigger of an area can start another one that moves only those who are still inside
	const float GATHER_HOLD_SEC = 8.f;
	const float GATHER_RUNNING_SEC = 60.f;
	const float GATHER_LEVEL_GAP = 90.f;
	const float GATHER_STAY_RADIUS = 300.f;

	struct PartyArea
	{
		CEtWorldEventArea* pArea;
		int nID;
		bool bArmed;
	};

	float FlatDist( const EtVector3& a, const EtVector3& b )
	{
		const float dx = a.x - b.x;
		const float dz = a.z - b.z;
		return sqrtf( dx * dx + dz * dz );
	}

	// The same lookup as api_trigger_IsInsidePlayerToEventArea
	CEtWorldEventArea* FindArea( CDnWorld* pWorld, int nID )
	{
		std::vector<CEtWorldEventArea*> vecArea;
		pWorld->FindEventAreaFromCreateUniqueID( nID, &vecArea );
		return vecArea.empty() ? NULL : vecArea[0];
	}

	// Area a condition looks at, or -1
	int GetConditionArea( CEtTriggerElement* pCondition )
	{
		if( !pCondition || pCondition->GetScriptType() != CEtTriggerElement::ScriptFile || pCondition->GetParameterCount() < 1 )
			return -1;
		const CEtTriggerElement::ParamStruct* pParam = pCondition->GetParameterStruct( 0 );
		return ( pParam && pParam->Type == CEtTrigger::EventArea ) ? pParam->nValue : -1;
	}

	// "Everybody, or somebody, or a ghost is inside" is met by one player. The hole in Sea Dragon Nest 1A
	// works like that, and it leads into poison.
	bool IsOnePlayerEnough( CEtTriggerObject* pObject, int nAreaID )
	{
		for( DWORD c = 0; c < pObject->GetConditionCount(); ++c )
		{
			CEtTriggerElement* pCondition = pObject->GetConditionFromIndex( c );
			if( GetConditionArea( pCondition ) == nAreaID && pCondition->GetOperatorType() == CEtTriggerElement::Or &&
				BotStrategyUtil::IsAnyMemberAreaScript( pCondition->GetFileName() ) )
				return true;
		}
		return false;
	}

	bool IsInAll( const std::vector<CEtWorldEventArea*>& vecAreas, EtVector3 vPos )
	{
		for( size_t i = 0; i < vecAreas.size(); ++i )
		{
			if( !vecAreas[i]->CheckArea( vPos ) )
				return false;
		}
		return true;
	}

	// Whole-party areas around vPos whose trigger has not finished yet
	void CollectPartyAreas( CDnWorld* pWorld, EtVector3 vPos, std::vector<PartyArea>& vecOut )
	{
		CEtWorldGrid* pGrid = pWorld->GetGrid();
		if( !pGrid )
			return;
		for( DWORD s = 0; s < pGrid->GetActiveSectorCount(); ++s )
		{
			CEtWorldSector* pSector = pGrid->GetActiveSector( s );
			CEtTrigger* pTrigger = pSector ? pSector->GetTrigger() : NULL;
			if( !pTrigger )
				continue;
			for( DWORD t = 0; t < pTrigger->GetTriggerCount(); ++t )
			{
				CEtTriggerObject* pObject = pTrigger->GetTriggerFromIndex( t );
				if( !pObject )
					continue;
				for( DWORD c = 0; c < pObject->GetConditionCount(); ++c )
				{
					CEtTriggerElement* pCondition = pObject->GetConditionFromIndex( c );
					const int nAreaID = GetConditionArea( pCondition );
					if( nAreaID == -1 || !BotStrategyUtil::IsWholePartyAreaScript( pCondition->GetFileName() ) )
						continue;
					if( pCondition->GetOperatorType() == CEtTriggerElement::Or && IsOnePlayerEnough( pObject, nAreaID ) )
						continue;

					size_t i = 0;
					while( i < vecOut.size() && vecOut[i].nID != nAreaID )
						++i;
					if( i < vecOut.size() )
					{
						vecOut[i].bArmed = vecOut[i].bArmed || pObject->IsEnable();
						continue;
					}
					PartyArea Found;
					Found.nID = nAreaID;
					Found.pArea = FindArea( pWorld, Found.nID );
					Found.bArmed = pObject->IsEnable();
					if( Found.pArea && Found.pArea->CheckArea( vPos ) )
						vecOut.push_back( Found );
				}
			}
		}
	}

	float GetAreaSize( CEtWorldEventArea* pArea )
	{
		return pArea->GetOBB()->Extent[0] * pArea->GetOBB()->Extent[2];
	}

	// Inside by a step, so stopping there cannot end outside
	bool IsWellInside( CEtWorldEventArea* pArea, EtVector3 vPos )
	{
		if( !pArea->CheckArea( vPos ) )
			return false;
		SOBB* pObb = pArea->GetOBB();
		const EtVector3 vOffset = vPos - pObb->Center;
		for( int i = 0; i <= 2; i += 2 )
		{
			const float fMargin = BotStrategyUtil::ComputeAreaMargin( pObb->Extent[i] ) * 0.35f;
			if( fabsf( EtVec3Dot( &pObb->Axis[i], &vOffset ) ) > pObb->Extent[i] - fMargin )
				return false;
		}
		return true;
	}
}

void CDnAIBotController::ResetAreaGather()
{
	m_nGatherArea = -1;
	m_vecGatherOthers.clear();
	m_bGatherFired = false;
	m_bGatherSpot = false;
	m_vGatherSpot = EtVector3( 0.f, 0.f, 0.f );
	m_bGatherInside = false;
	m_bGatherLinked = true;
	m_nGatherPlaced = 0;
	m_vGatherAnchor = EtVector3( 0.f, 0.f, 0.f );
	m_fGatherStillSec = 0.f;
	m_fGatherOutsideSec = 0.f;
	m_fGatherFiredSec = 0.f;
	m_fGatherScanTimer = 0.f;
	m_fGatherPickTimer = 0.f;
}

void CDnAIBotController::LogAreaGather( const char* szStep, CEtWorldEventArea* pArea, const EtVector3& vPlayer )
{
	CDNUserSession* pSess = m_pActor->GetUserSession();
	if( !pSess || !pArea )
		return;
	const EtVector3 vBot = *m_pActor->GetPosition();
	CDnGameTask* pTask = m_pActor->GetGameRoom()->GetGameTask();
	g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
		L"[AIBot] AreaGather Bot=%s Map=%d Area=%d Size=%.0fx%.0f Step=%S Inside=%d Sec=%.1f Linked=%d Placed=%d Fired=%d Bot=(%.0f,%.0f,%.0f) Player=(%.0f,%.0f,%.0f) Spot=(%.0f,%.0f,%.0f)\n",
		m_pActor->GetName(), pTask ? pTask->GetMapTableID() : 0, pArea->GetCreateUniqueID(),
		pArea->GetOBB()->Extent[0] * 2.f, pArea->GetOBB()->Extent[2] * 2.f, szStep, m_bGatherInside ? 1 : 0, m_fGatherOutsideSec,
		m_bGatherLinked ? 1 : 0, m_nGatherPlaced, m_bGatherFired ? 1 : 0,
		vBot.x, vBot.y, vBot.z, vPlayer.x, vPlayer.y, vPlayer.z, m_vGatherSpot.x, m_vGatherSpot.y, m_vGatherSpot.z );
}

// Solid floor on the player's level, outside traps, and not behind a door or a wall: an area can lie
// across both. Sets the height of vSpot.
bool CDnAIBotController::IsUsableAreaSpot( const EtVector3& vPlayer, EtVector3& vSpot ) const
{
	float fY = 0.f;
	vSpot.y = vPlayer.y;
	if( !FindSolidGround( vSpot, GATHER_LEVEL_GAP, GATHER_LEVEL_GAP, fY ) )
		return false;
	vSpot.y = fY;
	if( IsInTrapReach( vSpot ) )
		return false;

	PathObstacle Obstacle;
	if( CheckSegmentObstacle( vPlayer, vSpot, 18.f, false, m_pActor->GetLocalTime(), Obstacle ) )
		return false;

	if( !IsWalkLinked( vPlayer, vSpot ) )
	{
		// Warp platforms, as in Manticore and Gigantes Nest, are holes in the walk mesh. There the floor
		// itself has to reach from the player to the spot.
		const int nSteps = 1 + (int)( FlatDist( vPlayer, vSpot ) / 50.f );
		float fStepY = vPlayer.y;
		for( int i = 1; i <= nSteps; ++i )
		{
			EtVector3 vStep = vPlayer + ( vSpot - vPlayer ) * ( (float)i / (float)nSteps );
			vStep.y = fStepY;
			if( !FindSolidGround( vStep, 45.f, 45.f, fStepY ) )
				return false;
		}
		if( fabsf( fStepY - vSpot.y ) > 45.f )
			return false;
	}
	return true;
}

bool CDnAIBotController::PickAreaSpot( CDnPlayerActor* pLeader, CEtWorldEventArea* pArea )
{
	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector3 vPlayer = *pLeader->GetPosition();

	std::vector<CEtWorldEventArea*> vecOthers;
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	for( size_t i = 0; pWorld && i < m_vecGatherOthers.size(); ++i )
	{
		CEtWorldEventArea* pOther = FindArea( pWorld, m_vecGatherOthers[i] );
		if( pOther && pOther->CheckArea( *pLeader->GetPosition() ) )
			vecOthers.push_back( pOther );
	}

	// Inside already and near the player: stay, unless this is the floor below the player or a trap. Most
	// areas are as large as a room, there a bot far behind still has to catch up.
	if( FlatDist( vBot, vPlayer ) < GATHER_STAY_RADIUS && IsInAll( vecOthers, vBot ) && IsWellInside( pArea, vBot ) && !IsInTrapReach( vBot ) && !m_pActor->IsAir() &&
		( fabsf( vBot.y - vPlayer.y ) < GATHER_LEVEL_GAP || IsWalkLinked( vBot, vPlayer ) ) )
	{
		m_vGatherSpot = vBot;
		return true;
	}

	SOBB* pObb = pArea->GetOBB();
	const EtVector3 vOffset = vPlayer - pObb->Center;
	// After a spot that did not hold, start with another one
	const std::vector<BotAreaSpot> vecSpots = BotStrategyUtil::OrderAreaSpots( pObb->Extent[0], pObb->Extent[2],
		EtVec3Dot( &pObb->Axis[0], &vOffset ), EtVec3Dot( &pObb->Axis[2], &vOffset ), m_nBotSlotIndex + m_nGatherPlaced );
	// First the part that lies in all of the areas, then the rest
	for( size_t n = 0; n < vecSpots.size() * 2; ++n )
	{
		const size_t i = n % vecSpots.size();
		EtVector3 vSpot = pObb->Center + pObb->Axis[0] * vecSpots[i].x + pObb->Axis[2] * vecSpots[i].z;
		vSpot.y = vPlayer.y;
		if( IsInAll( vecOthers, vSpot ) != ( n < vecSpots.size() ) )
			continue;
		if( IsUsableAreaSpot( vPlayer, vSpot ) && pArea->CheckArea( vSpot ) )
		{
			m_vGatherSpot = vSpot;
			return true;
		}
	}

	// The player's own route into the area; the spot the player stands on comes last
	const std::vector<int> vecTrail = BotStrategyUtil::OrderTrailSpots( m_vecTrail, vPlayer.x, vPlayer.y, vPlayer.z, m_nBotSlotIndex );
	for( size_t i = 0; i < vecTrail.size(); ++i )
	{
		const BotTrailPoint& Point = m_vecTrail[vecTrail[i]];
		EtVector3 vSpot( Point.x, Point.y, Point.z );
		float fY = 0.f;
		if( fabsf( vSpot.y - vPlayer.y ) < GATHER_LEVEL_GAP && IsWellInside( pArea, vSpot ) &&
			FindSolidGround( vSpot, 25.f, 25.f, fY ) && !IsInTrapReach( vSpot ) )
		{
			m_vGatherSpot = vSpot;
			return true;
		}
	}
	return false;
}

// Decides which area counts. Returns false when there is nothing to gather for.
bool CDnAIBotController::RefreshAreaGather( CDnPlayerActor* pLeader )
{
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( !pWorld )
		return false;

	EtVector3 vPlayer = *pLeader->GetPosition();
	std::vector<PartyArea> vecAreas;
	CollectPartyAreas( pWorld, vPlayer, vecAreas );

	const PartyArea* pCurrent = NULL;
	const PartyArea* pBest = NULL;
	for( size_t i = 0; i < vecAreas.size(); ++i )
	{
		if( vecAreas[i].nID == m_nGatherArea )
			pCurrent = &vecAreas[i];
		// Areas lie inside each other. The smallest one is the hardest to fill by chance.
		if( vecAreas[i].bArmed && ( !pBest || GetAreaSize( vecAreas[i].pArea ) < GetAreaSize( pBest->pArea ) ) )
			pBest = &vecAreas[i];
	}

	if( m_nGatherArea != -1 )
	{
		CEtWorldEventArea* pArea = FindArea( pWorld, m_nGatherArea );
		m_bGatherFired = !pCurrent || !pCurrent->bArmed;
		m_fGatherFiredSec = m_bGatherFired ? ( m_fGatherFiredSec + GATHER_SCAN_SEC ) : 0.f;
		if( !pArea || !pArea->CheckArea( vPlayer ) || m_fGatherFiredSec > ( pCurrent ? GATHER_RUNNING_SEC : GATHER_HOLD_SEC ) )
		{
			m_nGatherArea = -1;
			m_bGatherFired = false;
			m_bGatherSpot = false;
		}
	}
	if( m_nGatherArea == -1 && !pBest )
		return false;
	if( IsGateFightRunning( pLeader, m_pActor->GetLocalTime() ) )
		return false;

	if( pBest && pBest->nID != m_nGatherArea && !m_bGatherFired )
	{
		m_nGatherArea = pBest->nID;
		m_vecGatherOthers.clear();
		for( size_t i = 0; i < vecAreas.size(); ++i )
		{
			if( vecAreas[i].bArmed && vecAreas[i].nID != m_nGatherArea )
				m_vecGatherOthers.push_back( vecAreas[i].nID );
		}
		m_bGatherSpot = false;
		m_bGatherInside = false;
		m_nGatherPlaced = 0;
		m_fGatherOutsideSec = 0.f;
		m_fGatherFiredSec = 0.f;
		m_fGatherPickTimer = 0.f;
	}
	if( m_bGatherSpot )
		m_bGatherLinked = IsWalkLinked( *m_pActor->GetPosition(), m_vGatherSpot );
	return true;
}

// Sets the spot UpdateMovementAndPositioning walks to. Returns true when the bot was placed on it.
bool CDnAIBotController::ProcessAreaGather( float fDelta )
{
	m_fGatherScanTimer = ( m_fGatherScanTimer > fDelta ) ? ( m_fGatherScanTimer - fDelta ) : 0.f;
	m_fGatherPickTimer = ( m_fGatherPickTimer > fDelta ) ? ( m_fGatherPickTimer - fDelta ) : 0.f;
	m_fGatherLogTimer = ( m_fGatherLogTimer > fDelta ) ? ( m_fGatherLogTimer - fDelta ) : 0.f;

	// Stage portals and fights come first
	if( !PlayerBotsModule::GetActiveConfig().gatherInPartyAreas || !HasNonCombatStrategy( NCS_FOLLOW ) || HasNonCombatStrategy( NCS_STAY ) ||
		HasNonCombatStrategy( NCS_PASSIVE ) || m_LastScan.bHumanInGate || m_LastScan.bHumanApproachingGate ||
		!m_LastScan.hHumanLeader || m_LastScan.hHumanLeader->IsDie() || ( m_hTargetActor && !m_hTargetActor->IsDie() ) )
	{
		ResetAreaGather();
		return false;
	}
	CDnPlayerActor* pLeader = static_cast<CDnPlayerActor*>( m_LastScan.hHumanLeader.GetPointer() );
	const EtVector3 vPlayer = *pLeader->GetPosition();

	if( FlatDist( vPlayer, m_vGatherAnchor ) > ( m_nGatherArea == -1 ? GATHER_STILL_RADIUS : GATHER_DRIFT_RADIUS ) )
	{
		if( !m_bGatherFired )
		{
			// Walking on: follow as usual, and wait for the next stop
			ResetAreaGather();
			m_vGatherAnchor = vPlayer;
			return false;
		}
		m_vGatherAnchor = vPlayer;
		m_bGatherSpot = false;
		m_fGatherScanTimer = 0.f;
		m_fGatherPickTimer = 0.f;
	}
	m_fGatherStillSec += fDelta;
	if( m_fGatherStillSec < GATHER_STILL_SEC )
		return false;

	if( m_fGatherScanTimer <= 0.f )
	{
		m_fGatherScanTimer = GATHER_SCAN_SEC;
		if( !RefreshAreaGather( pLeader ) )
		{
			m_nGatherArea = -1;
			m_bGatherFired = false;
			m_bGatherSpot = false;
		}
	}
	if( m_nGatherArea == -1 )
		return false;
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	CEtWorldEventArea* pArea = pWorld ? FindArea( pWorld, m_nGatherArea ) : NULL;
	if( !pArea )
		return false;

	if( !m_bGatherSpot )
	{
		if( m_fGatherPickTimer > 0.f || pLeader->IsAir() || pLeader->IsDown() )
			return false;
		m_fGatherPickTimer = GATHER_PICK_RETRY_SEC;
		m_bGatherSpot = PickAreaSpot( pLeader, pArea );
		if( m_bGatherSpot )
			m_bGatherLinked = IsWalkLinked( *m_pActor->GetPosition(), m_vGatherSpot );
		// Nothing to report about a bot that stays where it is
		if( m_fGatherLogTimer <= 0.f && ( !m_bGatherSpot || FlatDist( *m_pActor->GetPosition(), m_vGatherSpot ) > 1.f ) )
		{
			m_fGatherLogTimer = GATHER_LOG_SEC;
			LogAreaGather( m_bGatherSpot ? "Start" : "NoSpot", pArea, vPlayer );
		}
		if( !m_bGatherSpot )
			return false;
	}

	const EtVector3 vBot = *m_pActor->GetPosition();
	m_bGatherInside = IsWellInside( pArea, vBot ) && fabsf( vBot.y - m_vGatherSpot.y ) < GATHER_LEVEL_GAP;
	m_fGatherOutsideSec = m_bGatherInside ? 0.f : ( m_fGatherOutsideSec + fDelta );

	BotAreaContext ctx;
	ctx.inside = m_bGatherInside;
	ctx.linked = m_bGatherLinked;
	ctx.stuck = m_fStuckAccumTime > 1.2f;
	ctx.busy = m_pActor->IsAir() || m_pActor->IsDown() || m_pActor->IsStun() || m_pActor->IsHit() || m_pActor->IsAttack() ||
		( m_pActor->IsProcessSkill() && !IsActiveWarriorDash() );
	ctx.placed = m_nGatherPlaced;
	ctx.distance = FlatDist( vBot, m_vGatherSpot );
	ctx.outsideSec = m_fGatherOutsideSec;

	const BotAreaStep eStep = BotStrategyUtil::DecideAreaStep( ctx );
	if( eStep == AREA_GIVE_UP )
	{
		LogAreaGather( "GiveUp", pArea, vPlayer );
		ResetAreaGather();
		m_vGatherAnchor = vPlayer;
		m_fGatherStillSec = -GATHER_PAUSE_SEC;
		return false;
	}
	if( eStep != AREA_PLACE )
		return false;

	// The floor may have changed while the bot was on its way
	++m_nGatherPlaced;
	if( !PickAreaSpot( pLeader, pArea ) )
	{
		m_bGatherSpot = false;
		return false;
	}
	LogAreaGather( "Place", pArea, vPlayer );
	m_fGatherLogTimer = GATHER_LOG_SEC;
	m_fGatherOutsideSec = 0.f;
	PlaceBotAt( m_vGatherSpot, vPlayer );
	m_bGatherLinked = true;
	return true;
}
