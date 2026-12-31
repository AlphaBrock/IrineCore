#include "stdafx.h"
#include "DnAIBotController.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnWorld.h"
#include "DnWorldProp.h"
#include "DnWorldBrokenProp.h"
#include "DNGameRoom.h"
#include "DnGameTask.h"
#include "DNUserSession.h"
#include "navigationcell.h"
#include "navigationmesh.h"
#include "navigationpath.h"

#include <cmath>

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

// Following a player over ledges, blocks and gaps. The rules are pure functions in BotPartyTactics.cpp.
//
// The walk mesh only knows floors that can be reached on foot. In grid 26-2A (map table row 262) the
// way up leads over seven free-standing blocks above a field of spikes: the mesh has holes there, so
// a path to the player ends on the floor below. The bots therefore remember the solid spots the
// player stood on, and use only those: nothing ahead of the player, behind a door the player has not
// passed or in a trigger area the player has not entered can be among them.

using namespace Irine::Modules;

namespace
{
	const size_t TRAIL_MAX_POINTS = 64;
	const float TRAIL_SAMPLE_SEC = 0.1f;
	const float TRAIL_STEP = 60.f;
	const float FOLLOW_CHECK_SEC = 0.25f;
	const float FOLLOW_LOG_SEC = 6.f;
	const float FOLLOW_LEVEL_GAP = 80.f;
	const float FOLLOW_FOE_REACH = 900.f;
	const float MESH_HEIGHT_TOLERANCE = 70.f;
	const float MESH_EDGE_TOLERANCE = 60.f;
	const float TRAP_REACH = 175.f;
	const float TRAP_HEIGHT = 150.f;

	EtVector3 ToVector( const BotTrailPoint& p )
	{
		return EtVector3( p.x, p.y, p.z );
	}

	float FlatDist( const EtVector3& a, const EtVector3& b )
	{
		const float dx = a.x - b.x;
		const float dz = a.z - b.z;
		return sqrtf( dx * dx + dz * dz );
	}

	EtVector2 FlatDir( const EtVector3& vFrom, const EtVector3& vTo )
	{
		const float fDist = FlatDist( vFrom, vTo );
		if( fDist < 0.01f )
			return EtVector2( 0.f, 1.f );
		return EtVector2( ( vTo.x - vFrom.x ) / fDist, ( vTo.z - vFrom.z ) / fDist );
	}

	// Mesh cell under vPos at the height of vPos. A floor below or above does not count.
	NavigationCell* FindCellAtHeight( NavigationMesh* pMesh, const EtVector3& vPos, EtVector3& vOnMesh )
	{
		NavigationCell* pCell = pMesh->FindCell( vPos );
		for( int i = 0; i < 2; ++i )
		{
			if( pCell )
			{
				vOnMesh = pMesh->FittingPoint( pCell, vPos );
				if( fabsf( vOnMesh.y - vPos.y ) <= MESH_HEIGHT_TOLERANCE && FlatDist( vOnMesh, vPos ) <= MESH_EDGE_TOLERANCE )
					return pCell;
			}
			if( i == 0 )
				pCell = pMesh->FindClosestCell( vPos );
		}
		return NULL;
	}
}

bool CDnAIBotController::IsAboveTrap( float fFeetY, float fTrapY )
{
	return fFeetY - fTrapY > TRAP_HEIGHT;
}

void CDnAIBotController::ResetFollowState()
{
	m_vecTrail.clear();
	m_dwTrailPlayerUID = 0;
	m_vTrailLastGround = EtVector3( 0.f, 0.f, 0.f );
	m_bTrailHasGround = false;
	m_bTrailAirborne = false;
	m_fTrailSampleTimer = 0.f;
	m_FollowCtx = BotFollowContext();
	m_fFollowCheckTimer = 0.f;
	m_fFollowLogTimer = 0.f;
	m_bPerched = false;
	m_bHasFollowApproach = false;
	m_vFollowApproach = EtVector3( 0.f, 0.f, 0.f );
	m_nFollowSpot = -1;
	m_fRingCheckTimer = 0.f;
	m_bRingUsable = true;
	m_vRingFallback = EtVector3( 0.f, 0.f, 0.f );
	m_nTrailIndex = -1;
	m_fTrailStallTimer = 0.f;
	m_fTrailPauseTimer = 0.f;
	m_fTrailJumpTimer = 0.f;
	m_fFallCheckTimer = 0.f;
	m_vFallCheckPos = EtVector3( 0.f, 0.f, 0.f );
	ResetAreaGather();
	m_fGatherLogTimer = 0.f;
	ResetStageMechanic();
	m_szBuffReason = "";
}

// Highest surface between fUp above and fDown below vPos: terrain, walk mesh or a solid prop
bool CDnAIBotController::FindSolidGround( const EtVector3& vPos, float fUp, float fDown, float& fOutY ) const
{
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( !pWorld )
		return false;

	bool bFound = false;
	const float fTop = vPos.y + fUp;
	const float fBottom = vPos.y - fDown;
	EtVector3 vCopy = vPos;
	const float fGround[2] = { pWorld->GetHeight( vCopy ), pWorld->GetHeightWithProp( vPos ) };
	for( int i = 0; i < 2; ++i )
	{
		if( fGround[i] >= fBottom && fGround[i] <= fTop && ( !bFound || fGround[i] > fOutY ) )
		{
			bFound = true;
			fOutY = fGround[i];
		}
	}

	DNVector(CEtWorldProp*) vecProps;
	pWorld->ScanProp( vCopy, 60.f, vecProps );
	SSegment Ray;
	Ray.vOrigin = EtVector3( vPos.x, fTop, vPos.z );
	Ray.vDirection = EtVector3( 0.f, -( fUp + fDown ), 0.f );
	for( size_t i = 0; i < vecProps.size(); ++i )
	{
		CDnWorldProp* pProp = static_cast<CDnWorldProp*>( vecProps[i] );
		if( !pProp || !pProp->IsShow() || pProp->GetPropType() == PTE_Trap )
			continue;
		if( pProp->IsBrokenType() && static_cast<CDnWorldBrokenProp*>( pProp )->IsBroken() )
			continue;
		EtAniObjectHandle hObj = pProp->GetObjectHandle();
		if( !hObj || !hObj->IsEnableCollision() || hObj->GetCollisionPrimitiveCount() <= 0 )
			continue;

		SCollisionResponse Hit;
		// A contact at the very start means the ray began inside the prop
		if( !hObj->FindSegmentCollision( Ray, Hit ) || Hit.fContactTime <= 0.001f || Hit.fContactTime > 1.f )
			continue;
		const float fHitY = fTop - ( fUp + fDown ) * Hit.fContactTime;
		if( !bFound || fHitY > fOutY )
		{
			bFound = true;
			fOutY = fHitY;
		}
	}
	return bFound;
}

// True when the walk mesh connects both spots at their own height. HasNavMeshConnectivity falls back
// to the closest cell, which for a player on a block is the floor below.
bool CDnAIBotController::IsWalkLinked( const EtVector3& vStart, const EtVector3& vEnd ) const
{
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( !pWorld || !pWorld->GetGrid() )
		return true;

	EtVector3 vS = vStart;
	EtVector3 vE = vEnd;
	NavigationMesh* pStartMesh = pWorld->GetGrid()->GetNavMesh( vS );
	NavigationMesh* pEndMesh = pWorld->GetGrid()->GetNavMesh( vE );
	if( !pStartMesh || !pEndMesh || pStartMesh->TotalCells() <= 0 || pEndMesh->TotalCells() <= 0 )
		return true;

	NavigationCell* pStartCell = FindCellAtHeight( pStartMesh, vStart, vS );
	NavigationCell* pEndCell = FindCellAtHeight( pEndMesh, vEnd, vE );
	if( !pStartCell || !pEndCell )
		return false;
	if( pStartMesh != pEndMesh || pStartCell == pEndCell || pStartMesh->LineOfSightTest( pStartCell, vS, pEndCell, vE ) )
		return true;

	NavigationPath Path;
	return pStartMesh->BuildNavigationPath( Path, pStartCell, vS, pEndCell, vE );
}

bool CDnAIBotController::IsInTrapReach( const EtVector3& vPos ) const
{
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( !pWorld )
		return false;

	EtVector3 vCenter = vPos;
	DNVector(CEtWorldProp*) vecProps;
	pWorld->ScanProp( vCenter, 400.f, vecProps );
	for( size_t i = 0; i < vecProps.size(); ++i )
	{
		CDnWorldProp* pProp = static_cast<CDnWorldProp*>( vecProps[i] );
		if( !pProp || !pProp->IsShow() || pProp->GetPropType() != PTE_Trap )
			continue;
		const EtVector3 vTrap = pProp->GetMatEx()->m_vPosition;
		if( FlatDist( vPos, vTrap ) < TRAP_REACH && !IsAboveTrap( vPos.y, vTrap.y ) )
			return true;
	}
	return false;
}

// For a bot standing on a block: is there still something to stand on in that direction?
bool CDnAIBotController::IsSolidAhead( const EtVector2& vDir2, float fDist ) const
{
	EtVector3 vPos = *m_pActor->GetPosition();
	for( float d = 50.f; ; d += 50.f )
	{
		if( d > fDist )
			d = fDist;
		EtVector3 vNext( m_pActor->GetPosition()->x + vDir2.x * d, vPos.y, m_pActor->GetPosition()->z + vDir2.y * d );
		if( !FindSolidGround( vNext, 45.f, 45.f, vPos.y ) )
			return false;
		if( d >= fDist )
			return true;
	}
}

void CDnAIBotController::StopTrailFor( float fSeconds )
{
	m_fTrailPauseTimer = fSeconds;
	m_fTrailStallTimer = 0.f;
	m_nTrailIndex = -1;
	m_fFollowCheckTimer = 0.f;
}

void CDnAIBotController::LogFollow( const char* szStep, const char* szReason, const EtVector3& vSpot )
{
	CDNUserSession* pSess = m_pActor->GetUserSession();
	CDnPlayerActor* pLeader = m_LastScan.hHumanLeader ? static_cast<CDnPlayerActor*>( m_LastScan.hHumanLeader.GetPointer() ) : NULL;
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( !pSess || !pLeader || !pWorld )
		return;

	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector3 vPlayer = *pLeader->GetPosition();
	CDnGameTask* pTask = m_pActor->GetGameRoom()->GetGameTask();
	g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
		L"[AIBot] FollowBlocked Bot=%s Map=%d Step=%S Reason=%S Sec=%.1f Bot=(%.0f,%.0f,%.0f) Player=(%.0f,%.0f,%.0f) Floor=%.0f Spot=(%.0f,%.0f,%.0f) Trail=%d Trap=%d Fight=%d %S\n",
		m_pActor->GetName(), pTask ? pTask->GetMapTableID() : 0, szStep, szReason, m_FollowCtx.blockedSec,
		vBot.x, vBot.y, vBot.z, vPlayer.x, vPlayer.y, vPlayer.z, pWorld->GetHeightWithProp( vPlayer ),
		vSpot.x, vSpot.y, vSpot.z, (int)m_vecTrail.size(), m_FollowCtx.inTrap ? 1 : 0, m_FollowCtx.fighting ? 1 : 0, DescribeAction().c_str() );
}

void CDnAIBotController::UpdatePlayerTrail( float fDelta )
{
	for( size_t i = 0; i < m_vecTrail.size(); ++i )
		m_vecTrail[i].badSec = ( m_vecTrail[i].badSec > fDelta ) ? ( m_vecTrail[i].badSec - fDelta ) : 0.f;

	if( !m_LastScan.hHumanLeader || m_LastScan.hHumanLeader->IsDie() )
		return;
	CDnPlayerActor* pLeader = static_cast<CDnPlayerActor*>( m_LastScan.hHumanLeader.GetPointer() );
	if( m_dwTrailPlayerUID != pLeader->GetUniqueID() )
	{
		m_vecTrail.clear();
		m_dwTrailPlayerUID = pLeader->GetUniqueID();
		m_bTrailHasGround = false;
		m_bTrailAirborne = false;
		m_nTrailIndex = -1;
	}

	if( pLeader->IsAir() || pLeader->IsDown() )
	{
		// The take-off spot, so a bot jumps from the same place
		if( !m_bTrailAirborne && m_bTrailHasGround )
			BotStrategyUtil::RecordTrail( m_vecTrail, m_vTrailLastGround.x, m_vTrailLastGround.y, m_vTrailLastGround.z, false, 20.f, TRAIL_MAX_POINTS );
		m_bTrailAirborne = true;
		return;
	}

	m_fTrailSampleTimer = ( m_fTrailSampleTimer > fDelta ) ? ( m_fTrailSampleTimer - fDelta ) : 0.f;
	if( m_fTrailSampleTimer > 0.f )
		return;
	m_fTrailSampleTimer = TRAIL_SAMPLE_SEC;

	EtVector3 vPos = *pLeader->GetPosition();
	if( m_bTrailHasGround && !m_bTrailAirborne && FlatDist( vPos, m_vTrailLastGround ) < 15.f && fabsf( vPos.y - m_vTrailLastGround.y ) < 15.f )
		return;
	// Only what the server itself can put a bot on
	float fGroundY = 0.f;
	if( !FindSolidGround( vPos, 45.f, 35.f, fGroundY ) )
		return;
	vPos.y = fGroundY;
	BotStrategyUtil::RecordTrail( m_vecTrail, vPos.x, vPos.y, vPos.z, m_bTrailAirborne, m_bTrailAirborne ? 25.f : TRAIL_STEP, TRAIL_MAX_POINTS );
	m_vTrailLastGround = vPos;
	m_bTrailHasGround = true;
	m_bTrailAirborne = false;
}

int CDnAIBotController::FindTrailSpot( const EtVector3& vPlayerPos ) const
{
	const std::vector<int> vecOrder = BotStrategyUtil::OrderTrailSpots( m_vecTrail, vPlayerPos.x, vPlayerPos.y, vPlayerPos.z, m_nBotSlotIndex );
	int nTrapSpot = -1;
	for( size_t i = 0; i < vecOrder.size() && i < 8; ++i )
	{
		// A lift, a door or a broken floor may be gone by now
		const EtVector3 vSpot = ToVector( m_vecTrail[vecOrder[i]] );
		float fY = 0.f;
		if( !FindSolidGround( vSpot, 25.f, 25.f, fY ) )
			continue;
		if( !IsInTrapReach( vSpot ) )
			return vecOrder[i];
		if( nTrapSpot == -1 )
			nTrapSpot = vecOrder[i];
	}
	// Better next to the player in the traps than alone in the traps below
	return nTrapSpot;
}

void CDnAIBotController::RefreshFollowState( CDnPlayerActor* pLeader )
{
	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector3 vPlayer = *pLeader->GetPosition();

	// The last solid spot of the player, so a jump of the player changes nothing. A player who stands
	// where the server finds nothing solid still counts, but no bot can be placed there.
	EtVector3 vGoal = vPlayer;
	if( !m_vecTrail.empty() )
	{
		const EtVector3 vLast = ToVector( m_vecTrail.back() );
		if( pLeader->IsAir() || pLeader->IsDown() || ( FlatDist( vLast, vPlayer ) < 200.f && fabsf( vLast.y - vPlayer.y ) < 60.f ) )
			vGoal = vLast;
	}

	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	m_bPerched = !m_pActor->IsAir() && pWorld && vBot.y - pWorld->GetHeightWithProp( vBot ) > 60.f && !IsWalkLinked( vBot, vBot );

	m_FollowCtx.heightGap = fabsf( vGoal.y - vBot.y );
	m_FollowCtx.distance = FlatDist( vGoal, vBot );
	m_FollowCtx.linked = IsWalkLinked( vBot, vGoal );
	m_FollowCtx.stuck = m_fStuckAccumTime > 2.5f;
	m_FollowCtx.onTrail = false;
	m_FollowCtx.approachable = false;
	m_FollowCtx.spotKnown = false;
	m_FollowCtx.inTrap = false;
	m_bHasFollowApproach = false;
	m_nFollowSpot = -1;

	// Wait where the player left the walkable floor, not below the player
	if( !m_FollowCtx.linked && !m_bPerched )
	{
		int nPathChecks = 0;
		for( int i = (int)m_vecTrail.size() - 1; i >= 0 && nPathChecks < 6; --i )
		{
			const EtVector3 vPoint = ToVector( m_vecTrail[i] );
			if( FlatDist( vPoint, vPlayer ) > 1500.f )
				break;
			// A spot without a mesh cell needs no path search
			if( !IsWalkLinked( vPoint, vPoint ) )
				continue;
			++nPathChecks;
			if( IsWalkLinked( vBot, vPoint ) && !IsInTrapReach( vPoint ) )
			{
				m_bHasFollowApproach = true;
				m_vFollowApproach = vPoint;
				m_FollowCtx.approachable = true;
				break;
			}
		}
	}

	m_FollowCtx.fighting = m_hTargetActor && !m_hTargetActor->IsDie();
	m_FollowCtx.foeInReach = false;
	if( !BotStrategyUtil::IsFollowBlocked( m_FollowCtx ) )
		return;

	if( m_FollowCtx.fighting )
	{
		const EtVector3 vFoe = *m_hTargetActor->GetPosition();
		m_FollowCtx.foeInReach = FlatDist( vFoe, vBot ) < FOLLOW_FOE_REACH && fabsf( vFoe.y - vBot.y ) < TRAP_HEIGHT;
	}
	m_FollowCtx.inTrap = IsInTrapReach( vBot );
	m_FollowCtx.onTrail = m_fTrailPauseTimer <= 0.f && BotStrategyUtil::FindTrailPoint( m_vecTrail, vBot.x, vBot.y, vBot.z ) != -1;
	m_nFollowSpot = FindTrailSpot( vPlayer );
	m_FollowCtx.spotKnown = m_nFollowSpot != -1;
}

// Runs before the early returns of Process, so a bot that never gets out of an animation is also moved.
// Returns true when it took over the movement for this tick.
bool CDnAIBotController::ProcessFollowGap( float fDelta )
{
	m_fFollowCheckTimer = ( m_fFollowCheckTimer > fDelta ) ? ( m_fFollowCheckTimer - fDelta ) : 0.f;
	m_fFollowLogTimer = ( m_fFollowLogTimer > fDelta ) ? ( m_fFollowLogTimer - fDelta ) : 0.f;
	m_fRingCheckTimer = ( m_fRingCheckTimer > fDelta ) ? ( m_fRingCheckTimer - fDelta ) : 0.f;
	m_fTrailPauseTimer = ( m_fTrailPauseTimer > fDelta ) ? ( m_fTrailPauseTimer - fDelta ) : 0.f;

	if( m_fTrailJumpTimer > 0.f )
	{
		m_fTrailJumpTimer -= fDelta;
		// The jump goes on by itself. The first moment is still on the ground.
		if( m_fTrailJumpTimer > 0.f && ( m_pActor->IsAir() || m_fTrailJumpTimer > 1.2f ) && !m_pActor->IsHit() )
			return true;
		m_fTrailJumpTimer = 0.f;
		m_pActor->SetMovePushKeyFlag( 0 );
		m_eMoveState = MoveState_Stopped;
		m_fFallCheckTimer = 0.05f;
	}

	// Did the last jump or placement hold?
	if( m_fFallCheckTimer > 0.f )
	{
		m_fFallCheckTimer -= fDelta;
		if( m_fFallCheckTimer <= 0.f && m_pActor->GetPosition()->y < m_vFallCheckPos.y - 60.f )
		{
			for( size_t i = 0; i < m_vecTrail.size(); ++i )
			{
				if( FlatDist( ToVector( m_vecTrail[i] ), m_vFallCheckPos ) < 20.f && fabsf( m_vecTrail[i].y - m_vFallCheckPos.y ) < 60.f )
					m_vecTrail[i].badSec = 8.f;
			}
			LogFollow( "Fell", "did-not-hold", m_vFallCheckPos );
			StopTrailFor( 5.f );
		}
	}

	if( !HasNonCombatStrategy( NCS_FOLLOW ) || HasNonCombatStrategy( NCS_STAY ) || m_LastScan.bHumanInGate || m_LastScan.bHumanApproachingGate ||
		!m_LastScan.hHumanLeader || m_LastScan.hHumanLeader->IsDie() )
	{
		m_FollowCtx = BotFollowContext();
		m_bHasFollowApproach = false;
		m_nTrailIndex = -1;
		return false;
	}
	CDnPlayerActor* pLeader = static_cast<CDnPlayerActor*>( m_LastScan.hHumanLeader.GetPointer() );

	if( m_fFollowCheckTimer <= 0.f )
	{
		m_fFollowCheckTimer = FOLLOW_CHECK_SEC;
		RefreshFollowState( pLeader );
	}
	// On the way into the player's trigger area, waiting there, or breaking a pillar for the stage
	if( m_bGatherSpot || StaysAtPillar() )
	{
		m_FollowCtx.blockedSec = 0.f;
		m_nTrailIndex = -1;
		return false;
	}
	m_FollowCtx.busy = m_pActor->IsAir() || m_pActor->IsDown() || m_pActor->IsStun() || m_pActor->IsHit() || m_pActor->IsAttack() ||
		( m_pActor->IsProcessSkill() && !IsActiveWarriorDash() );
	const bool bBlocked = BotStrategyUtil::IsFollowBlocked( m_FollowCtx );
	// Coming within reach for a moment does not start the wait over
	m_FollowCtx.blockedSec = BotStrategyUtil::StepGateWait( m_FollowCtx.blockedSec, bBlocked, fDelta );

	const BotFollowStep eStep = BotStrategyUtil::DecideFollowStep( m_FollowCtx );
	if( eStep != FOLLOW_TRAIL )
		m_nTrailIndex = -1;
	if( eStep == FOLLOW_TRAIL )
		return WalkTrail( pLeader, fDelta );
	if( eStep == FOLLOW_PLACE )
		return PlaceOnTrail( BotStrategyUtil::DescribeFollowGap( m_FollowCtx ) );
	if( eStep == FOLLOW_WAIT && m_FollowCtx.blockedSec > 3.f && m_fFollowLogTimer <= 0.f )
	{
		m_fFollowLogTimer = FOLLOW_LOG_SEC;
		LogFollow( "Wait", BotStrategyUtil::DescribeFollowGap( m_FollowCtx ), m_vFollowApproach );
	}
	return false;
}

bool CDnAIBotController::WalkTrail( CDnPlayerActor* pLeader, float fDelta )
{
	const EtVector3 vBot = *m_pActor->GetPosition();
	const int nIndex = BotStrategyUtil::FindTrailPoint( m_vecTrail, vBot.x, vBot.y, vBot.z );
	if( nIndex == -1 )
		return false;
	if( !m_LastScan.bHasAnyEnemy && m_pActor->IsBattleMode() )
		ToggleBattleState( false );

	const int nNext = nIndex + 1;
	const bool bPlayerThere = nNext >= (int)m_vecTrail.size() ||
		( nNext == (int)m_vecTrail.size() - 1 && FlatDist( ToVector( m_vecTrail[nNext] ), *pLeader->GetPosition() ) < 70.f && m_FollowCtx.distance < 350.f );
	if( bPlayerThere )
	{
		// One spot behind the player is close enough; blocks are too small for everybody
		if( m_eMoveState == MoveState_Moving )
			SendStopPacket();
		return false;
	}

	m_fTrailStallTimer = ( nIndex == m_nTrailIndex ) ? ( m_fTrailStallTimer + fDelta ) : 0.f;
	m_nTrailIndex = nIndex;
	if( m_vecTrail[nNext].badSec > 0.f || m_fTrailStallTimer > 2.5f )
	{
		StopTrailFor( 3.f );
		return false;
	}

	if( !m_vecTrail[nNext].jumped )
	{
		WalkStraight( ToVector( m_vecTrail[nNext] ) );
		return true;
	}

	const EtVector3 vTakeOff = ToVector( m_vecTrail[nIndex] );
	if( FlatDist( vBot, vTakeOff ) > 25.f && m_fTrailStallTimer < 1.2f )
	{
		WalkStraight( vTakeOff );
		return true;
	}
	if( TryTrailJump( ToVector( m_vecTrail[nNext] ) ) )
		return true;
	StopTrailFor( 3.f );
	return false;
}

// A real jump, the same action a player uses. It only starts when the landing spot is solid.
bool CDnAIBotController::TryTrailJump( const EtVector3& vTarget )
{
	const char* szJump = m_pActor->IsBattleMode() ? "Jump" : "Normal_Jump";
	CDnActionBase::ActionElementStruct* pElem = m_pActor->GetElement( szJump );
	if( !pElem )
	{
		szJump = "Jump";
		pElem = m_pActor->GetElement( szJump );
	}
	if( !pElem || m_pActor->GetCantMoveSEReferenceCount() > 0 || m_pActor->GetCantXZMoveSEReferenceCount() > 0 )
		return false;

	const JumpStruct* pJump = NULL;
	for( size_t i = 0; i < pElem->pVecSignalList.size(); ++i )
	{
		CEtActionSignal* pSignal = pElem->pVecSignalList[i];
		if( pSignal && pSignal->GetSignalIndex() == STE_Jump && pSignal->GetData() )
		{
			pJump = static_cast<const JumpStruct*>( pSignal->GetData() );
			break;
		}
	}
	if( !pJump || pJump->bIgnoreJumpDir )
		return false;

	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector2 vDir2 = FlatDir( vBot, vTarget );
	const float fReach = BotStrategyUtil::ComputeJumpReach( pJump->fJumpVelocity, -pJump->fJumpResistance, (float)m_pActor->GetMoveSpeed(), vTarget.y - vBot.y );
	if( fReach < 0.f )
		return false;
	for( int i = -1; i <= 1; ++i )
	{
		const float fAlong = fReach + 25.f * (float)i;
		EtVector3 vLand( vBot.x + vDir2.x * fAlong, vTarget.y, vBot.z + vDir2.y * fAlong );
		float fY = 0.f;
		if( !FindSolidGround( vLand, 30.f, 30.f, fY ) || IsInTrapReach( vLand ) )
			return false;
	}
	// Something in the way at body height
	const float fHighY = ( ( vTarget.y > vBot.y ) ? vTarget.y : vBot.y ) + 20.f;
	const EtVector3 vFrom( vBot.x, fHighY, vBot.z );
	const EtVector3 vTo( vTarget.x, fHighY, vTarget.z );
	PathObstacle Obstacle;
	if( CheckSegmentObstacle( vFrom, vTo, 24.f, false, m_pActor->GetLocalTime(), Obstacle ) )
		return false;

	if( m_eMoveState == MoveState_Moving )
		SendStopPacket();
	EtVector3 vXVec;
	EtVec3Cross( &vXVec, &EtVector3( 0.f, 1.f, 0.f ), &EtVec2toVec3( vDir2 ) );
	m_pActor->ResetMove();
	m_pActor->SetMoveVectorX( vXVec );
	m_pActor->SetMoveVectorZ( EtVec2toVec3( vDir2 ) );
	m_pActor->Look( vDir2, true );
	m_vLastLookDir = vDir2;
	m_pActor->SetMovePushKeyFlag( 0x04 );
	m_pActor->CmdAction( szJump, 0, 2.f );
	SendActionPacket( szJump, 0, 2.f, false, 0x04 );
	m_fTrailJumpTimer = 1.5f;
	m_vFallCheckPos = vTarget;
	m_fFallCheckTimer = 0.f;
	return true;
}

bool CDnAIBotController::PlaceOnTrail( const char* szReason )
{
	if( !m_LastScan.hHumanLeader )
		return false;
	const EtVector3 vPlayer = *m_LastScan.hHumanLeader->GetPosition();
	const int nSpot = FindTrailSpot( vPlayer );
	if( nSpot == -1 )
		return false;

	const EtVector3 vDest = ToVector( m_vecTrail[nSpot] );
	LogFollow( "Place", szReason, vDest );
	m_fFollowLogTimer = FOLLOW_LOG_SEC;
	PlaceBotAt( vDest, vPlayer );
	return true;
}

void CDnAIBotController::PlaceBotAt( const EtVector3& vSpot, const EtVector3& vLookAt )
{
	EtVector3 vDest = vSpot;
	const EtVector2 vLook = FlatDir( vDest, vLookAt );
	// Slightly above: the server finds the floor of a block only while an actor falls onto it.
	// CmdWarp also moves the bot on the clients at once; a stop packet makes them walk it there.
	vDest.y += 6.f;
	m_pActor->SetMovePushKeyFlag( 0 );
	m_pActor->ResetMove();
	m_pActor->SetVelocityY( 0.f );
	m_pActor->CmdWarp( vDest, vLook );
	m_pActor->SetStaticPosition( vDest );
	SendStopPacket( true );

	m_vLastLookDir = vLook;
	m_vecWaypoints.clear();
	m_fStuckAccumTime = 0.f;
	m_bBlockedByObstacle = false;
	m_hPathBlockingBreakable.Identity();
	m_vStuckCheckPos = vDest;
	m_FollowCtx.blockedSec = 0.f;
	m_fFollowCheckTimer = 0.f;
	m_fTrailPauseTimer = 0.f;
	m_nTrailIndex = -1;
	m_vFallCheckPos = vDest;
	m_fFallCheckTimer = 0.7f;
}

// No path search and no obstacle probes: used where the walk mesh knows nothing
void CDnAIBotController::WalkStraight( const EtVector3& vDest )
{
	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector2 vDir2 = FlatDir( vBot, vDest );
	EtVector3 vDir3 = EtVec2toVec3( vDir2 );
	EtVector3 vXVec;
	EtVec3Cross( &vXVec, &EtVector3( 0.f, 1.f, 0.f ), &vDir3 );
	m_pActor->SetMoveVectorX( vXVec );
	m_pActor->SetMoveVectorZ( vDir3 );
	m_pActor->Look( vDir2, false );

	if( m_eMoveState == MoveState_Moving && m_fMoveSyncTimer > 0.f && m_pActor->IsMove() && EtVec3Dot( &m_vLastMoveDir, &vDir3 ) > 0.965f )
		return;
	EtVector3 vFar = vBot + vDir3 * 100000.f;
	m_pActor->CmdMove( vFar, "Move_Front", -1, 8.f );
	SendMovePacket( vDir2 );
	m_vLastMoveDir = vDir3;
	m_vLastLookDir = vDir2;
	m_cLastMoveFlag = 0x04;
	m_strLastMoveAction = "Move_Front";
	m_fMoveSyncTimer = 0.15f;
	m_eMoveState = MoveState_Moving;
}

// Where to stand while following: the usual place behind the player, unless that is another level,
// inside a trap or out of reach.
EtVector3 CDnAIBotController::GetFollowSpot( const EtVector3& vRingPos, const EtVector3& vLeaderPos )
{
	if( m_bPerched )
		return vRingPos;
	if( !m_FollowCtx.linked )
	{
		if( m_bHasFollowApproach )
			return m_vFollowApproach;
		// The closest mesh cell to an unreachable player may be the bottom of the pit next to it
		if( m_FollowCtx.spotKnown || !BotStrategyUtil::IsFollowBlocked( m_FollowCtx ) )
			return *m_pActor->GetPosition();
		return vRingPos;
	}

	EtVector3 vRing = vRingPos;
	vRing.y = vLeaderPos.y;
	if( m_fRingCheckTimer > 0.f )
		return m_bRingUsable ? vRing : m_vRingFallback;
	m_fRingCheckTimer = 0.2f;
	m_bRingUsable = true;
	float fY = 0.f;
	if( FindSolidGround( vRing, 90.f, 90.f, fY ) )
	{
		if( !IsInTrapReach( EtVector3( vRing.x, fY, vRing.z ) ) )
			return vRing;
	}
	const std::vector<int> vecOrder = BotStrategyUtil::OrderTrailSpots( m_vecTrail, vLeaderPos.x, vLeaderPos.y, vLeaderPos.z, m_nBotSlotIndex );
	for( size_t i = 0; i < vecOrder.size() && i < 6; ++i )
	{
		const EtVector3 vSpot = ToVector( m_vecTrail[vecOrder[i]] );
		if( fabsf( vSpot.y - vLeaderPos.y ) < FOLLOW_LEVEL_GAP && !IsInTrapReach( vSpot ) )
		{
			m_bRingUsable = false;
			m_vRingFallback = vSpot;
			return vSpot;
		}
	}
	return vRing;
}
