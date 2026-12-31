#include "stdafx.h"
#include "DnAIBotController.h"
#include "DnAIBotAreaUtil.h"
#include "BotStageMechanics.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnMonsterActor.h"
#include "DnTrigger.h"
#include "DnWorld.h"
#include "DnWorldProp.h"
#include "DnWorldBrokenProp.h"
#include "DNGameRoom.h"
#include "DnGameTask.h"
#include "DNUserSession.h"
#include "IDnSkillProcessor.h"
#include "EtTriggerObject.h"
#include "EtTriggerElement.h"
#include "EtWorldSector.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <memory>
#include <mutex>
#include <set>

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

// Stage mechanics the whole party has to solve during a fight. The rules are pure functions in
// BotStageMechanics.cpp.
//
//  - Push: a monster has to be knocked into an area, then the boss loses its protection (the hounds in
//    the last room of Professor K Nest). It must not die on the way: no new one comes until then.
//  - Platforms: every living member stands alone on a platform at the end of a countdown (Sea Dragon
//    Nest, Green Dragon Nest and the expedition room built from the former).
//  - Buff: every living member stands in one area for a buff (Green Dragon Nest). Before its last boss
//    a sealed pillar has to be broken within 20 seconds.
//  - Revive: a boss comes back a few seconds after its death while helpers around it live (the bishops of
//    Green Dragon Nest). The helpers are killed first, and bots do not finish the boss before that.
//
// Nothing is keyed on map or area IDs: the loaded stage triggers name the areas, and their variables
// tell what is running. Triggers that have fired are deleted, so only IDs and names are kept.

using namespace Irine::Modules;
using namespace BotAreaUtil;

namespace
{
	const DWORD SCAN_MS = 200;
	const DWORD PLATFORM_HOLD_MS = 2500; // The floor can burn for a moment after the check
	const DWORD BUFF_WAIT_MS = 20000;    // How long bots wait on a buff area for the player
	const DWORD PUSH_STALL_MS = 6000;
	const DWORD PUSH_SETTLE_MS = 2000;
	const DWORD ROOM_IDLE_MS = 5000;
	const DWORD ROOM_FORGET_MS = 120000;
	const float ETA_OVER = 99.f;
	const float LEVEL_GAP = 150.f;
	const float RUN_SPEED = 230.f;
	const float STUCK_ACTION_SEC = 2.f; // A normal action is over by then or may be cut short
	const float PUSH_PROBE = 280.f;
	// Bots only have to move the monster, so their hits hardly hurt it
	const float PUSH_DAMAGE_SCALE = 0.02f;
	const float PUSH_MIN_HP = 0.03f;
	const float REVIVE_MIN_HP = 0.15f; // Bots hardly hurt a boss below this while it would come back

	const char* MoveName( BotStageMove eMove )
	{
		switch( eMove )
		{
			case STAGE_MOVE_HOLD:  return "Hold";
			case STAGE_MOVE_WALK:  return "Walk";
			case STAGE_MOVE_WAIT:  return "Wait";
			case STAGE_MOVE_PLACE: return "Place";
		}
		return "?";
	}

	struct BuffChoice
	{
		int nArea;
		float fEta;
		std::string strTrigger;
	};
}

// One room. Written and read by the bots of that room only, which all run on its thread.
struct BotRoomMechanics
{
	std::atomic<DWORD> dwLastUse;
	DWORD dwLastScan;
	int nMapID;
	DWORD dwSectors;
	bool bIntro;
	bool bAny; // The stage has at least one such mechanic
	std::string strVars;

	bool bPush;
	std::string strPush;
	int nPushMonsterArea;
	int nPushGoalArea;
	DWORD dwPushStart;
	DWORD dwPushInside;
	DWORD dwPushProgress;
	float fPushBest;
	int nPushHits;
	int nPushHitsMark;
	float fPushBias;
	bool bPushWeak;
	std::vector<DWORD> vecPushUIDs; // Living monsters that are meant to be pushed

	bool bPlatforms;
	bool bPlatformCheck;
	std::string strPlatform;
	std::vector<BotStagePlatform> vecPlatforms;
	std::map<DWORD, int> mapClaims;
	float fPlatformEta;
	DWORD dwPlatformStart;
	DWORD dwPlatformHold;

	std::vector<int> vecBuffAll;
	std::vector<BuffChoice> vecBuffs;
	std::string strBuffs;
	DWORD dwBuffArmed;
	bool bBuffArmed;
	bool bBuffLate;

	std::vector<int> vecProps; // Props that have to be destroyed now
	std::string strProps;

	std::set<int> setReviveBosses; // Spawn areas seen with a boss in them
	std::map<int, int> mapHelperGroup;
	std::vector<DWORD> vecReviveUIDs; // Bosses that would come back now
	std::vector<DWORD> vecHelperUIDs; // Helpers to kill first
	std::string strRevive;

	BotRoomMechanics() : dwLastUse( 0 ) { Reset( -1 ); }

	void Reset( int nMap )
	{
		dwLastScan = 0;
		nMapID = nMap;
		dwSectors = 0;
		bIntro = bAny = false;
		strVars.clear();
		bPush = false;
		strPush.clear();
		nPushMonsterArea = nPushGoalArea = -1;
		dwPushStart = dwPushInside = dwPushProgress = 0;
		fPushBest = 0.f;
		nPushHits = nPushHitsMark = 0;
		fPushBias = 0.f;
		bPushWeak = false;
		vecPushUIDs.clear();
		bPlatforms = bPlatformCheck = false;
		strPlatform.clear();
		vecPlatforms.clear();
		mapClaims.clear();
		fPlatformEta = ETA_OVER;
		dwPlatformStart = dwPlatformHold = 0;
		vecBuffAll.clear();
		vecBuffs.clear();
		strBuffs.clear();
		dwBuffArmed = 0;
		bBuffArmed = bBuffLate = false;
		vecProps.clear();
		strProps.clear();
		setReviveBosses.clear();
		mapHelperGroup.clear();
		vecReviveUIDs.clear();
		vecHelperUIDs.clear();
		strRevive.clear();
	}
};

namespace
{
	std::mutex s_RoomLock;
	std::map<unsigned int, std::shared_ptr<BotRoomMechanics> > s_mapRooms;

	std::shared_ptr<BotRoomMechanics> FindRoom( unsigned int uiRoomID, bool bCreate )
	{
		const DWORD dwNow = timeGetTime();
		std::lock_guard<std::mutex> lock( s_RoomLock );
		std::map<unsigned int, std::shared_ptr<BotRoomMechanics> >::iterator it = s_mapRooms.find( uiRoomID );
		if( it != s_mapRooms.end() )
			return it->second;
		if( !bCreate )
			return std::shared_ptr<BotRoomMechanics>();

		for( it = s_mapRooms.begin(); it != s_mapRooms.end(); )
		{
			if( dwNow - it->second->dwLastUse.load() > ROOM_FORGET_MS )
				it = s_mapRooms.erase( it );
			else
				++it;
		}
		std::shared_ptr<BotRoomMechanics> spRoom = std::make_shared<BotRoomMechanics>();
		spRoom->dwLastUse = dwNow;
		s_mapRooms[uiRoomID] = spRoom;
		return spRoom;
	}

	// All scripts of a sector share one Lua state; the stage variables are its global table g_value
	int ReadStageValue( lua_State* pState, int nID )
	{
		if( !pState )
			return 0;
		int nValue = 0;
		lua_getglobal( pState, "g_value" );
		if( lua_istable( pState, -1 ) )
		{
			lua_pushnumber( pState, nID );
			lua_gettable( pState, -2 );
			if( lua_isnumber( pState, -1 ) )
				nValue = (int)lua_tonumber( pState, -1 );
			lua_pop( pState, 1 );
		}
		lua_pop( pState, 1 );
		return nValue;
	}

	bool GetParam( CEtTriggerElement* pElement, DWORD dwIndex, CEtTrigger::ParamTypeEnum eType, int& nOut )
	{
		if( dwIndex >= pElement->GetParameterCount() )
			return false;
		const CEtTriggerElement::ParamStruct* pParam = pElement->GetParameterStruct( dwIndex );
		if( !pParam || pParam->Type != eType )
			return false;
		nOut = pParam->nValue;
		return true;
	}

	BotStageScript GetScript( CEtTriggerElement* pElement )
	{
		if( !pElement || pElement->GetScriptType() != CEtTriggerElement::ScriptFile )
			return STAGE_SCRIPT_OTHER;
		return BotStageUtil::ClassifyScript( pElement->GetFileName() );
	}

	// What a running trigger has done and will do to the stage variables
	void ReadSteps( CEtTriggerObject* pObject, LOCAL_TIME LocalTime, std::vector<BotStageStep>& vecOut )
	{
		bool bFirst = true;
		for( DWORD a = 0; a < pObject->GetActionCount(); ++a )
		{
			CEtTriggerElement* pAction = pObject->GetActionFromIndex( a );
			if( !pAction || pAction->GetOperatorType() == CEtTriggerElement::Random )
				continue;
			BotStageStep Step;
			Step.done = !pAction->IsEnable();
			const BotStageScript eScript = GetScript( pAction );
			if( eScript == STAGE_SCRIPT_DELAY )
			{
				int nMs = 0;
				GetParam( pAction, 0, CEtTrigger::Integer, nMs );
				// The first pending action is the one the trigger waits in
				if( !Step.done && bFirst && pAction->GetLastExcuteTime() > 0 && LocalTime > pAction->GetLastExcuteTime() )
					nMs -= (int)( LocalTime - pAction->GetLastExcuteTime() );
				Step.delaySec = ( nMs > 0 ) ? nMs * 0.001f : 0.f;
			}
			if( !Step.done )
				bFirst = false;
			if( eScript == STAGE_SCRIPT_VALUE_SET &&
				( !GetParam( pAction, 0, CEtTrigger::Value, Step.id ) || !GetParam( pAction, 1, CEtTrigger::Integer, Step.value ) ) )
				Step.id = -1;
			if( eScript == STAGE_SCRIPT_DELAY || Step.id >= 0 )
				vecOut.push_back( Step );
		}
	}

	std::string DescribeArea( CDnWorld* pWorld, int nID )
	{
		char szText[96];
		CEtWorldEventArea* pArea = FindArea( pWorld, nID );
		if( !pArea )
			sprintf_s( szText, "%d(missing)", nID );
		else
			sprintf_s( szText, "%d(%.0f,%.0f,%.0fx%.0f)", nID, pArea->GetOBB()->Center.x, pArea->GetOBB()->Center.z,
				pArea->GetOBB()->Extent[0] * 2.f, pArea->GetOBB()->Extent[2] * 2.f );
		return szText;
	}
}

void CDnAIBotController::ResetStageMechanic()
{
	m_nMechanicArea = -1;
	m_vMechanicSpot = EtVector3( 0.f, 0.f, 0.f );
	m_bMechanicGround = false;
	m_nMechanicPlaced = 0;
	m_nMechanicMove = -1;
	m_fMechanicOutside = 0.f;
	m_fMechanicLogTimer = 0.f;
	m_bPushing = false;
	m_bPushHold = false;
	m_vPushDir = EtVector3( 0.f, 0.f, 1.f );
	m_fPushTurn = 0.f;
	m_fPushDirTimer = 0.f;
	m_fPushLogTimer = 0.f;
	m_szPushAttack = "-";
	m_nPillarSwings = 0;
	m_nPillarSkill = 0;
	m_dwPillarLog = 0;
	m_dwPillarSkillLog = 0;
	m_fNoActionSec = 0.f;
	m_strLastAction.clear();
	m_dwLostActionLog = 0;
	m_fBusySec = 0.f;
	m_fBusyActionSec = 0.f;
	m_fBusyFrame = 0.f;
	m_fBusyLogTimer = 0.f;
	m_vBusyPos = EtVector3( 0.f, 0.f, 0.f );
	m_strBusyAction.clear();
	m_dwPushSkipLog = 0;
	m_fMechanicBusySec = 0.f;
	m_bPushDuty = false;
	m_fPushTick = 0.f;
	m_fPushIdleSec = 0.f;
	m_fPushTraceSec = 0.f;
	m_mapPushTime.clear();
	m_bMechanicProp = false;
}

void CDnAIBotController::LogStageMechanic( const char* szKind, const char* szStep, const std::string& strDetail )
{
	CDNUserSession* pSess = m_pActor->GetUserSession();
	CDnGameTask* pTask = m_pActor->GetGameRoom()->GetGameTask();
	if( !pSess )
		return;
	g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
		L"[AIBot] Mechanic Kind=%S Step=%S Bot=%s Map=%d %S\n",
		szKind, szStep, m_pActor->GetName(), pTask ? pTask->GetMapTableID() : 0, strDetail.c_str() );
}

// Where every member stands: the answer to "why did the check fail"
std::string CDnAIBotController::DescribeStageMembers( const BotRoomMechanics& Room, const std::vector<int>& vecAreas )
{
	std::string strOut;
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	int nLive = 0, nInside = 0;
	for( DWORD i = 0; pWorld && i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pRoom->GetUserData( i );
		if( !pSess || !pSess->GetActorHandle() )
			continue;
		CDnPlayerActor* pMember = static_cast<CDnPlayerActor*>( pSess->GetActorHandle().GetPointer() );
		const EtVector3 vPos = *pMember->GetPosition();
		int nArea = -1;
		for( size_t k = 0; k < vecAreas.size() && nArea == -1; ++k )
		{
			CEtWorldEventArea* pArea = FindArea( pWorld, vecAreas[k] );
			EtVector3 vCheck = vPos;
			if( pArea && pArea->CheckArea( vCheck ) )
				nArea = vecAreas[k];
		}
		if( !pMember->IsDie() )
		{
			++nLive;
			nInside += ( nArea != -1 ) ? 1 : 0;
		}
		const std::map<DWORD, int>::const_iterator itClaim = Room.mapClaims.find( pMember->GetUniqueID() );
		char szText[160];
		sprintf_s( szText, " [%s slot=%d hp=%d%% at=(%.0f,%.0f,%.0f) area=%d claim=%d]", pMember->IsAIBotActor() ? "bot" : "player", (int)i,
			( pMember->GetMaxHP() > 0 ) ? (int)( pMember->GetHP() * 100 / pMember->GetMaxHP() ) : 0,
			vPos.x, vPos.y, vPos.z, nArea, ( itClaim != Room.mapClaims.end() ) ? itClaim->second : -1 );
		strOut += szText;
	}
	char szHead[48];
	sprintf_s( szHead, "Live=%d Inside=%d", nLive, nInside );
	return szHead + strOut;
}

// Reads the stage triggers once for the whole room
void CDnAIBotController::RefreshStageMechanics( BotRoomMechanics& Room )
{
	const DWORD dwNow = timeGetTime();
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	CDnGameTask* pTask = m_pActor->GetGameRoom()->GetGameTask();
	CEtWorldGrid* pGrid = pWorld ? pWorld->GetGrid() : NULL;
	if( !pTask || !pGrid )
		return;

	const DWORD dwIdle = dwNow - Room.dwLastUse.load();
	Room.dwLastUse = dwNow;
	if( Room.nMapID != pTask->GetMapTableID() || dwIdle > ROOM_IDLE_MS )
		Room.Reset( pTask->GetMapTableID() );
	if( Room.bIntro && !Room.bAny && Room.dwSectors == pGrid->GetActiveSectorCount() )
		return;
	if( Room.bIntro && dwNow - Room.dwLastScan < SCAN_MS )
		return;
	Room.dwLastScan = dwNow;
	Room.dwSectors = pGrid->GetActiveSectorCount();

	struct Found
	{
		CEtTriggerObject* pObject;
		BotStageScript eKind;
		std::vector<int> vecAreas;
		int nTarget;
		std::vector<BotStageCheck> vecChecks;
	};

	const LOCAL_TIME LocalTime = pTask->GetLocalTime();
	std::map<int, int> mapShown;
	std::set<int> setPushAreas;
	int nPushRules = 0, nPlatformRules = 0, nBuffRules = 0, nPropRules = 0;
	bool bPush = false;
	std::string strPush;
	int nPushMonster = -1, nPushGoal = -1;
	float fPlatformEta = -1.f;
	std::string strPlatform;
	std::vector<int> vecPlatformAreas;
	std::vector<BuffChoice> vecBuffs;
	std::vector<int> vecProps;
	std::vector<BotSpawnTrigger> vecSpawns;
	Room.vecBuffAll.clear();

	for( DWORD s = 0; s < pGrid->GetActiveSectorCount(); ++s )
	{
		CEtWorldSector* pSector = pGrid->GetActiveSector( s );
		CEtTrigger* pTrigger = pSector ? pSector->GetTrigger() : NULL;
		if( !pTrigger )
			continue;
		lua_State* pState = static_cast<CDnTrigger*>( pTrigger )->GetLuaState();

		std::vector<Found> vecFound;
		std::vector<CEtTriggerObject*> vecRunning;
		std::map<int, int> mapValues;
		for( DWORD t = 0; t < pTrigger->GetTriggerCount(); ++t )
		{
			CEtTriggerObject* pObject = pTrigger->GetTriggerFromIndex( t );
			if( !pObject )
				continue;
			if( !pObject->IsEnable() && pTrigger->IsProcessActionQueue( pObject ) )
				vecRunning.push_back( pObject );

			Found F;
			F.pObject = pObject;
			F.eKind = STAGE_SCRIPT_OTHER;
			F.nTarget = -1;
			BotSpawnTrigger Spawn;
			for( DWORD c = 0; c < pObject->GetConditionCount(); ++c )
			{
				CEtTriggerElement* pCondition = pObject->GetConditionFromIndex( c );
				const BotStageScript eScript = GetScript( pCondition );
				if( eScript == STAGE_SCRIPT_VALUE_CHECK )
				{
					BotStageCheck Check;
					if( GetParam( pCondition, 0, CEtTrigger::Value, Check.id ) && GetParam( pCondition, 1, CEtTrigger::Integer, Check.value ) &&
						GetParam( pCondition, 2, CEtTrigger::Operator, Check.op ) )
						F.vecChecks.push_back( Check );
				}
				else if( eScript == STAGE_SCRIPT_ALL_DEAD || eScript == STAGE_SCRIPT_NOT_ALL_DEAD )
				{
					int nArea = -1;
					if( GetParam( pCondition, 0, CEtTrigger::EventArea, nArea ) )
					{
						( eScript == STAGE_SCRIPT_ALL_DEAD ? Spawn.dead : Spawn.alive ).push_back( nArea );
						if( eScript == STAGE_SCRIPT_NOT_ALL_DEAD )
							Spawn.group.push_back( pCondition->GetOperatorType() == CEtTriggerElement::Or ? pCondition->GetOperatorIndex() : -1 );
					}
				}
				else if( eScript == STAGE_SCRIPT_ONE_PER_AREA )
				{
					int nValue = 0, nCount = 0;
					for( DWORD p = 0; p < pCondition->GetParameterCount(); ++p )
					{
						if( GetParam( pCondition, p, CEtTrigger::EventArea, nValue ) )
							F.vecAreas.push_back( nValue );
						else
							GetParam( pCondition, p, CEtTrigger::Integer, nCount );
					}
					if( nCount == 1 && !F.vecAreas.empty() )
						F.eKind = eScript;
				}
				else if( eScript == STAGE_SCRIPT_WHOLE_PARTY )
				{
					int nArea = -1;
					if( GetParam( pCondition, 0, CEtTrigger::EventArea, nArea ) )
					{
						F.vecAreas.push_back( nArea );
						F.eKind = eScript;
					}
				}
				else if( eScript == STAGE_SCRIPT_MONSTER_INSIDE )
				{
					int nArea = -1;
					if( GetParam( pCondition, 0, CEtTrigger::EventArea, F.nTarget ) && GetParam( pCondition, 1, CEtTrigger::EventArea, nArea ) )
					{
						F.vecAreas.push_back( nArea );
						F.eKind = eScript;
					}
				}
				else if( eScript == STAGE_SCRIPT_PROP_DESTROYED )
				{
					if( GetParam( pCondition, 0, CEtTrigger::Prop, F.nTarget ) )
						F.eKind = eScript;
				}
			}
			if( !Spawn.alive.empty() )
			{
				for( DWORD a = 0; a < pObject->GetActionCount(); ++a )
				{
					CEtTriggerElement* pAction = pObject->GetActionFromIndex( a );
					int nArea = -1;
					if( GetScript( pAction ) == STAGE_SCRIPT_REBIRTH && GetParam( pAction, 0, CEtTrigger::EventArea, nArea ) )
						Spawn.reborn.push_back( nArea );
				}
				vecSpawns.push_back( Spawn );
			}
			if( F.eKind == STAGE_SCRIPT_OTHER || F.vecChecks.empty() )
				continue;

			if( F.eKind == STAGE_SCRIPT_WHOLE_PARTY )
			{
				// An exit or the start of the next fight, see DnAIBotAreaGather.cpp
				bool bProgress = false;
				for( DWORD a = 0; a < pObject->GetActionCount() && !bProgress; ++a )
				{
					const BotStageScript eAction = GetScript( pObject->GetActionFromIndex( a ) );
					bProgress = eAction == STAGE_SCRIPT_PROGRESS || eAction == STAGE_SCRIPT_REBIRTH;
				}
				if( bProgress )
					continue;
			}
			else if( F.eKind == STAGE_SCRIPT_MONSTER_INSIDE )
			{
				// The pushed monster becomes immune and another one loses its protection
				bool bSelf = false, bOther = false;
				for( DWORD a = 0; a < pObject->GetActionCount(); ++a )
				{
					CEtTriggerElement* pAction = pObject->GetActionFromIndex( a );
					int nArea = -1, nOn = -1;
					if( GetScript( pAction ) != STAGE_SCRIPT_NO_DAMAGE || !GetParam( pAction, 0, CEtTrigger::EventArea, nArea ) ||
						!GetParam( pAction, 1, CEtTrigger::Integer, nOn ) )
						continue;
					bSelf = bSelf || ( nArea == F.nTarget && nOn == 1 );
					bOther = bOther || ( nArea != F.nTarget && nOn == 0 );
				}
				if( !bSelf || !bOther )
					continue;
			}
			for( size_t k = 0; k < F.vecChecks.size(); ++k )
			{
				if( mapValues.find( F.vecChecks[k].id ) == mapValues.end() )
					mapValues[F.vecChecks[k].id] = ReadStageValue( pState, F.vecChecks[k].id );
			}
			vecFound.push_back( F );
		}

		std::vector<std::vector<BotStageStep> > vecSteps( vecRunning.size() );
		for( size_t r = 0; !vecFound.empty() && r < vecRunning.size(); ++r )
			ReadSteps( vecRunning[r], LocalTime, vecSteps[r] );

		for( size_t f = 0; f < vecFound.size(); ++f )
		{
			const Found& F = vecFound[f];
			const bool bEnabled = F.pObject->IsEnable();
			const bool bMet = BotStageUtil::AreChecksMet( F.vecChecks, mapValues );
			float fEta = -1.f;
			for( size_t r = 0; r < vecSteps.size(); ++r )
			{
				if( vecRunning[r] == F.pObject )
					continue;
				const float fSec = BotStageUtil::SecondsUntilMet( F.vecChecks, vecSteps[r], mapValues );
				if( fSec >= 0.f && ( fEta < 0.f || fSec < fEta ) )
					fEta = fSec;
			}

			switch( F.eKind )
			{
				case STAGE_SCRIPT_MONSTER_INSIDE:
					++nPushRules;
					setPushAreas.insert( F.nTarget );
					if( bEnabled && bMet )
					{
						bPush = true;
						strPush = F.pObject->GetTriggerName();
						nPushMonster = F.nTarget;
						nPushGoal = F.vecAreas[0];
					}
					break;

				case STAGE_SCRIPT_ONE_PER_AREA:
					++nPlatformRules;
					// A failed check leaves its variables as they are, so only the countdown counts
					if( fEta >= 0.f && ( fPlatformEta < 0.f || fEta < fPlatformEta ) )
					{
						fPlatformEta = fEta;
						strPlatform = F.pObject->GetTriggerName();
						vecPlatformAreas = F.vecAreas;
					}
					break;

				case STAGE_SCRIPT_WHOLE_PARTY:
				{
					++nBuffRules;
					Room.vecBuffAll.push_back( F.vecAreas[0] );
					// Once the buff was given the variable differs from what the countdown has set
					if( bEnabled && ( bMet || fEta > 0.f ) )
					{
						BuffChoice Choice;
						Choice.nArea = F.vecAreas[0];
						Choice.fEta = bMet ? 0.f : fEta;
						Choice.strTrigger = F.pObject->GetTriggerName();
						vecBuffs.push_back( Choice );
					}
					break;
				}

				case STAGE_SCRIPT_PROP_DESTROYED:
					++nPropRules;
					if( bEnabled && bMet )
						vecProps.push_back( F.nTarget );
					break;

				default:
					break;
			}
			if( F.eKind != STAGE_SCRIPT_PROP_DESTROYED )
			{
				for( size_t k = 0; k < F.vecChecks.size(); ++k )
					mapShown[F.vecChecks[k].id] = mapValues[F.vecChecks[k].id];
			}
		}
	}
	// Barricades and quest props are destroyed everywhere. Only the pillars in front of a buff matter.
	if( nBuffRules == 0 )
		vecProps.clear();

	char szText[512];
	const std::vector<BotReviveRule> vecRevive = BotStageUtil::FindReviveRules( vecSpawns );
	const bool bAny = nPushRules + nPlatformRules + nBuffRules + (int)vecRevive.size() > 0;
	if( !Room.bIntro || bAny != Room.bAny )
	{
		// Only triggers with a condition on a variable are counted, and fired ones are gone
		if( !Room.bIntro || bAny )
		{
			sprintf_s( szText, "Sectors=%d PushRules=%d PlatformRules=%d BuffRules=%d PropRules=%d ReviveRules=%d", (int)Room.dwSectors, nPushRules, nPlatformRules, nBuffRules, nPropRules,
				(int)vecRevive.size() );
			LogStageMechanic( "stage", "Scan", szText );
		}
		Room.bIntro = true;
		Room.bAny = Room.bAny || bAny;
	}
	if( !Room.bAny )
		return;

	std::string strVars;
	for( std::map<int, int>::const_iterator it = mapShown.begin(); it != mapShown.end() && strVars.size() < 400; ++it )
	{
		sprintf_s( szText, " %d=%d", it->first, it->second );
		strVars += szText;
	}
	if( strVars != Room.strVars )
	{
		Room.strVars = strVars;
		LogStageMechanic( "stage", "Vars", "Values:" + strVars );
	}

	// ---- Bosses that come back ----
	Room.vecReviveUIDs.clear();
	Room.vecHelperUIDs.clear();
	std::string strRevive, strReviveInfo;
	for( size_t r = 0; r < vecRevive.size(); ++r )
	{
		const BotReviveRule& Rule = vecRevive[r];
		DNVector(DnActorHandle) vecBoss;
		pTask->GetBirthAreaLiveActors( Rule.boss, vecBoss );
		for( size_t i = 0; i < vecBoss.size(); ++i )
		{
			if( vecBoss[i] && vecBoss[i]->IsMonsterActor() && static_cast<CDnMonsterActor*>( vecBoss[i].GetPointer() )->GetGrade() >= CDnMonsterState::Boss )
				Room.setReviveBosses.insert( Rule.boss );
		}
		// Ordinary monsters that keep coming while a boss lives look the same the other way round
		if( Room.setReviveBosses.find( Rule.boss ) == Room.setReviveBosses.end() )
			continue;

		std::vector<BotHelperGroup> vecGroups;
		std::map<int, std::vector<DWORD> > mapUIDs;
		std::string strGroups;
		bool bBossHelper = false;
		for( size_t h = 0; h < Rule.helpers.size(); ++h )
		{
			BotHelperGroup Group;
			Group.area = Rule.helpers[h];
			Group.group = Rule.group[h];
			Group.refreshed = std::find( Rule.refreshed.begin(), Rule.refreshed.end(), Group.area ) != Rule.refreshed.end();
			DNVector(DnActorHandle) vecLive;
			pTask->GetBirthAreaLiveActors( Group.area, vecLive );
			for( size_t i = 0; i < vecLive.size(); ++i )
			{
				if( !vecLive[i] || !vecLive[i]->IsMonsterActor() || vecLive[i]->IsDie() )
					continue;
				bBossHelper = bBossHelper || static_cast<CDnMonsterActor*>( vecLive[i].GetPointer() )->GetGrade() >= CDnMonsterState::Boss;
				++Group.alive;
				Group.hp += vecLive[i]->GetHP();
				mapUIDs[Group.area].push_back( vecLive[i]->GetUniqueID() );
			}
			sprintf_s( szText, " %d=%d/%lld%s", Group.area, Group.alive, (long long)Group.hp, Group.refreshed ? "(returns)" : "" );
			strGroups += szText;
			vecGroups.push_back( Group );
		}
		if( bBossHelper )
			continue;

		std::map<int, int>::const_iterator itOld = Room.mapHelperGroup.find( Rule.boss );
		const int nGroup = BotStageUtil::PickHelperGroup( vecGroups, itOld != Room.mapHelperGroup.end() ? itOld->second : -1 );
		Room.mapHelperGroup[Rule.boss] = nGroup;
		if( nGroup >= 0 )
		{
			for( size_t i = 0; i < vecBoss.size(); ++i )
			{
				if( vecBoss[i] )
					Room.vecReviveUIDs.push_back( vecBoss[i]->GetUniqueID() );
			}
			Room.vecHelperUIDs.insert( Room.vecHelperUIDs.end(), mapUIDs[nGroup].begin(), mapUIDs[nGroup].end() );
		}
		sprintf_s( szText, " %d:%d:%d", Rule.boss, vecBoss.empty() ? 0 : 1, nGroup );
		strRevive += szText;
		sprintf_s( szText, " [Boss=%d Alive=%d KillFirst=%d Groups:", Rule.boss, vecBoss.empty() ? 0 : 1, nGroup );
		strReviveInfo += szText + strGroups + "]";
	}
	if( strRevive != Room.strRevive )
	{
		// Alive going from 0 to 1 is a boss that came back
		Room.strRevive = strRevive;
		LogStageMechanic( "revive", "State", strReviveInfo );
	}

	// ---- Push ----
	Room.vecPushUIDs.clear();
	DnActorHandle hPushed;
	for( std::set<int>::const_iterator it = setPushAreas.begin(); it != setPushAreas.end(); ++it )
	{
		DNVector(DnActorHandle) vecLive;
		pTask->GetBirthAreaLiveActors( *it, vecLive );
		for( size_t i = 0; i < vecLive.size(); ++i )
		{
			Room.vecPushUIDs.push_back( vecLive[i]->GetUniqueID() );
			if( *it == nPushMonster && !hPushed )
				hPushed = vecLive[i];
		}
	}
	if( Room.bPush && ( !bPush || nPushMonster != Room.nPushMonsterArea || nPushGoal != Room.nPushGoalArea ) )
	{
		DNVector(DnActorHandle) vecLive;
		pTask->GetBirthAreaLiveActors( Room.nPushMonsterArea, vecLive );
		sprintf_s( szText, "Trigger=\"%s\" Sec=%.1f Swings=%d Monster=%s Vars:", Room.strPush.c_str(), ( dwNow - Room.dwPushStart ) * 0.001f, Room.nPushHits,
			vecLive.empty() ? "gone" : "alive" );
		LogStageMechanic( "push", "End", szText + strVars );
		Room.bPush = false;
	}
	if( bPush && !Room.bPush )
	{
		Room.bPush = true;
		Room.strPush = strPush;
		Room.nPushMonsterArea = nPushMonster;
		Room.nPushGoalArea = nPushGoal;
		Room.dwPushStart = Room.dwPushProgress = dwNow;
		Room.dwPushInside = 0;
		Room.fPushBest = 100000.f;
		Room.nPushHits = Room.nPushHitsMark = 0;
		Room.fPushBias = 0.f;
		Room.bPushWeak = false;
		std::string strDetail = "Trigger=\"" + strPush + "\" Goal=" + DescribeArea( pWorld, nPushGoal );
		if( hPushed )
		{
			const EtVector3 vMon = *hPushed->GetPosition();
			CDnMonsterActor* pMon = static_cast<CDnMonsterActor*>( hPushed.GetPointer() );
			sprintf_s( szText, " Monster=%d/%d(%.0f,%.0f,%.0f) HP=%lld/%lld Radius=%.0f Weight=%.2f", nPushMonster, pMon->GetMonsterClassID(), vMon.x, vMon.y, vMon.z,
				(long long)pMon->GetHP(), (long long)pMon->GetMaxHP(), GetActorEffectiveRadius( pMon ), pMon->GetWeight() );
			strDetail += szText;
		}
		else
		{
			// Nothing brings a dead one back: the round cannot be won any more
			sprintf_s( szText, " Monster=%d(NONE ALIVE)", nPushMonster );
			strDetail += szText;
		}
		LogStageMechanic( "push", "Start", strDetail + " Vars:" + strVars );
	}

	// ---- Platforms ----
	if( fPlatformEta >= 0.f )
	{
		if( !Room.bPlatforms || Room.strPlatform != strPlatform || ( Room.bPlatformCheck && fPlatformEta > 1.f ) )
		{
			Room.bPlatforms = true;
			Room.bPlatformCheck = false;
			Room.strPlatform = strPlatform;
			Room.dwPlatformStart = dwNow;
			Room.mapClaims.clear();
			Room.vecPlatforms.clear();
			sprintf_s( szText, "Trigger=\"%s\" Eta=%.1f Areas:", strPlatform.c_str(), fPlatformEta );
			std::string strDetail = szText;
			for( size_t i = 0; i < vecPlatformAreas.size(); ++i )
			{
				strDetail += " " + DescribeArea( pWorld, vecPlatformAreas[i] );
				CEtWorldEventArea* pArea = FindArea( pWorld, vecPlatformAreas[i] );
				if( !pArea )
					continue;
				BotStagePlatform Platform;
				Platform.id = vecPlatformAreas[i];
				Platform.x = pArea->GetOBB()->Center.x;
				Platform.z = pArea->GetOBB()->Center.z;
				Room.vecPlatforms.push_back( Platform );
			}
			LogStageMechanic( "platform", "Start", strDetail + " Vars:" + strVars );
		}
		Room.fPlatformEta = fPlatformEta;
		Room.dwPlatformHold = dwNow + PLATFORM_HOLD_MS;
	}
	else if( Room.bPlatforms )
		Room.fPlatformEta = ETA_OVER;

	std::vector<int> vecIDs;
	for( size_t i = 0; i < Room.vecPlatforms.size(); ++i )
		vecIDs.push_back( Room.vecPlatforms[i].id );
	if( Room.bPlatforms && fPlatformEta >= 0.f )
		AssignStagePlatforms( Room );
	if( Room.bPlatforms && !Room.bPlatformCheck && ( fPlatformEta < 0.f || fPlatformEta <= 0.25f ) )
	{
		Room.bPlatformCheck = true;
		LogStageMechanic( "platform", "Check", DescribeStageMembers( Room, vecIDs ) );
	}
	if( Room.bPlatforms && (int)( dwNow - Room.dwPlatformHold ) > 0 )
	{
		// The success variable shows in the Vars lines around this one
		LogStageMechanic( "platform", "End", DescribeStageMembers( Room, vecIDs ) + " Vars:" + strVars );
		Room.bPlatforms = false;
		Room.mapClaims.clear();
	}

	// ---- Buff areas ----
	Room.vecBuffs = vecBuffs;
	std::string strBuffs;
	bool bArmed = false;
	for( size_t i = 0; i < vecBuffs.size(); ++i )
	{
		strBuffs += " \"" + vecBuffs[i].strTrigger + "\"=" + DescribeArea( pWorld, vecBuffs[i].nArea ) + ( vecBuffs[i].fEta > 0.f ? " soon" : " now" );
		bArmed = bArmed || vecBuffs[i].fEta <= 0.f;
	}
	if( bArmed && !Room.bBuffArmed )
	{
		Room.dwBuffArmed = dwNow;
		Room.bBuffLate = false;
	}
	Room.bBuffArmed = bArmed;
	if( strBuffs != Room.strBuffs )
	{
		Room.strBuffs = strBuffs;
		sprintf_s( szText, "Eta=%.1f Open:", vecBuffs.empty() ? -1.f : vecBuffs[0].fEta );
		LogStageMechanic( "buff", strBuffs.empty() ? "End" : "Open", szText + strBuffs + " " + DescribeStageMembers( Room, Room.vecBuffAll ) + " Vars:" + strVars );
	}

	// ---- Pillars ----
	std::string strProps;
	for( size_t i = 0; i < vecProps.size(); ++i )
	{
		std::vector<CEtWorldProp*> vecFoundProps;
		pWorld->FindPropFromCreateUniqueID( vecProps[i], &vecFoundProps );
		if( vecFoundProps.empty() )
		{
			sprintf_s( szText, " %d(missing)", vecProps[i] );
		}
		else
		{
			CDnWorldProp* pProp = static_cast<CDnWorldProp*>( vecFoundProps[0] );
			const EtVector3 vProp = pProp->GetMatEx()->m_vPosition;
			CDnWorldBrokenProp* pBroken = pProp->IsBrokenType() ? static_cast<CDnWorldBrokenProp*>( pProp ) : NULL;
			sprintf_s( szText, " %d(%.0f,%.0f,%.0f show=%d hittable=%d)", vecProps[i], vProp.x, vProp.y, vProp.z, pProp->IsShow() ? 1 : 0,
				( pBroken && pBroken->IsHittable( NULL, m_pActor->GetLocalTime() ) ) ? 1 : 0 );
		}
		strProps += szText;
	}
	Room.vecProps = vecProps;
	if( strProps != Room.strProps )
	{
		Room.strProps = strProps;
		LogStageMechanic( "pillar", strProps.empty() ? "None" : "Open", "Props:" + strProps );
	}
}

void CDnAIBotController::AssignStagePlatforms( BotRoomMechanics& Room )
{
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	std::vector<BotStageMember> vecMembers;
	for( DWORD i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pRoom->GetUserData( i );
		if( !pSess || !pSess->GetActorHandle() || pSess->GetActorHandle()->IsDie() )
			continue;
		CDnPlayerActor* pMember = static_cast<CDnPlayerActor*>( pSess->GetActorHandle().GetPointer() );
		BotStageMember Member;
		Member.uid = pMember->GetUniqueID();
		Member.bot = pMember->IsAIBotActor();
		Member.x = pMember->GetPosition()->x;
		Member.z = pMember->GetPosition()->z;
		for( size_t k = 0; k < Room.vecPlatforms.size() && Member.inside == -1; ++k )
		{
			CEtWorldEventArea* pArea = FindArea( pWorld, Room.vecPlatforms[k].id );
			EtVector3 vPos = *pMember->GetPosition();
			if( pArea && pArea->CheckArea( vPos ) )
				Member.inside = Room.vecPlatforms[k].id;
		}
		const std::map<DWORD, int>::const_iterator itClaim = Room.mapClaims.find( Member.uid );
		if( itClaim != Room.mapClaims.end() )
			Member.claim = itClaim->second;
		vecMembers.push_back( Member );
	}

	const std::vector<int> vecAreas = BotStageUtil::AssignPlatforms( Room.vecPlatforms, vecMembers );
	std::map<DWORD, int> mapClaims;
	bool bMissing = false;
	for( size_t i = 0; i < vecMembers.size(); ++i )
	{
		if( !vecMembers[i].bot )
			continue;
		mapClaims[vecMembers[i].uid] = vecAreas[i];
		bMissing = bMissing || vecAreas[i] == -1;
	}
	if( mapClaims == Room.mapClaims )
		return;
	Room.mapClaims = mapClaims;
	std::vector<int> vecIDs;
	for( size_t i = 0; i < Room.vecPlatforms.size(); ++i )
		vecIDs.push_back( Room.vecPlatforms[i].id );
	char szText[48];
	sprintf_s( szText, "Eta=%.1f ", Room.fPlatformEta );
	LogStageMechanic( "platform", bMissing ? "TooFewPlatforms" : "Assign", szText + DescribeStageMembers( Room, vecIDs ) );
}

// Area to stand in for a buff, or -1 to go on fighting. Every change of the reason is logged.
int CDnAIBotController::PickStageBuffArea( BotRoomMechanics& Room, float& fOutEta )
{
	const char* szReason = "";
	const int nArea = FindStageBuffArea( Room, fOutEta, szReason );
	if( strcmp( szReason, m_szBuffReason ) != 0 )
	{
		m_szBuffReason = szReason;
		if( *szReason )
		{
			const EtVector3 vBot = *m_pActor->GetPosition();
			char szText[128];
			sprintf_s( szText, "Area=%d Eta=%.1f Enemies=%d Bot=(%.0f,%.0f,%.0f)", nArea, Room.vecBuffs.empty() ? -1.f : Room.vecBuffs[0].fEta,
				m_LastScan.nAliveEnemyCount, vBot.x, vBot.y, vBot.z );
			LogStageMechanic( "buff", szReason, szText );
		}
	}
	return nArea;
}

int CDnAIBotController::FindStageBuffArea( BotRoomMechanics& Room, float& fOutEta, const char*& szOutReason )
{
	if( Room.vecBuffs.empty() )
		return -1;
	szOutReason = "NoFight";
	if( !m_LastScan.bHasAnyEnemy && !m_LastScan.hPriorityBoss )
		return -1;
	szOutReason = "NoLivingPlayer";
	if( !m_LastScan.hHumanLeader || m_LastScan.hHumanLeader->IsDie() )
		return -1;
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( !pWorld )
		return -1;

	const BuffChoice* pChosen = NULL;
	bool bPlayerInside = false, bSeveral = false;
	for( size_t i = 0; i < Room.vecBuffs.size(); ++i )
	{
		const BuffChoice& Choice = Room.vecBuffs[i];
		bSeveral = bSeveral || Choice.nArea != Room.vecBuffs[0].nArea;
		CEtWorldEventArea* pArea = FindArea( pWorld, Choice.nArea );
		EtVector3 vLeader = *m_LastScan.hHumanLeader->GetPosition();
		if( pArea && pArea->CheckArea( vLeader ) && ( !bPlayerInside || Choice.fEta < pChosen->fEta ) )
		{
			pChosen = &Choice;
			bPlayerInside = true;
		}
	}
	// Several platforms give different effects, one of them takes all mana: the player chooses
	szOutReason = "PlayerHasToChoose";
	if( !pChosen && bSeveral )
		return -1;
	if( !pChosen )
	{
		pChosen = &Room.vecBuffs[0];
		szOutReason = "PlayerTooLate";
		if( pChosen->fEta <= 0.f && timeGetTime() - Room.dwBuffArmed > BUFF_WAIT_MS )
		{
			if( !Room.bBuffLate )
			{
				Room.bBuffLate = true;
				LogStageMechanic( "buff", "PlayerNotThere", DescribeStageMembers( Room, Room.vecBuffAll ) );
			}
			return -1;
		}
	}
	CEtWorldEventArea* pArea = FindArea( pWorld, pChosen->nArea );
	szOutReason = "AreaMissing";
	if( !pArea )
		return -1;
	szOutReason = "TooEarly";
	if( pChosen->fEta > FlatDist( *m_pActor->GetPosition(), pArea->GetOBB()->Center ) / RUN_SPEED + 2.5f )
		return -1;
	szOutReason = "Go";
	fOutEta = pChosen->fEta;
	return pChosen->nArea;
}

// Goes to an area and stays there. The bot does nothing else meanwhile, except healing in place.
void CDnAIBotController::HoldStageArea( int nArea, bool bAlone, float fEta, LOCAL_TIME LocalTime, float fDelta )
{
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	CEtWorldEventArea* pArea = pWorld ? FindArea( pWorld, nArea ) : NULL;
	if( !pArea )
		return;
	const EtVector3 vBot = *m_pActor->GetPosition();
	if( nArea != m_nMechanicArea )
	{
		ResetStageMechanic();
		m_nMechanicArea = nArea;
		SOBB* pObb = pArea->GetOBB();
		m_vMechanicSpot = pObb->Center;
		if( !bAlone )
		{
			// Spread around the middle; the same spots as in DnAIBotAreaGather.cpp
			const std::vector<BotAreaSpot> vecSpots = BotStrategyUtil::OrderAreaSpots( pObb->Extent[0], pObb->Extent[2], 0.f, 0.f, m_nBotSlotIndex );
			if( !vecSpots.empty() )
				m_vMechanicSpot = pObb->Center + pObb->Axis[0] * vecSpots[0].x + pObb->Axis[2] * vecSpots[0].z;
		}
		// Areas have no height of their own
		m_vMechanicSpot.y = ( m_LastScan.hHumanLeader && !m_LastScan.hHumanLeader->IsDie() ) ? m_LastScan.hHumanLeader->GetPosition()->y : vBot.y;
		float fY = 0.f;
		m_bMechanicGround = FindSolidGround( m_vMechanicSpot, 200.f, 300.f, fY );
		if( m_bMechanicGround )
			m_vMechanicSpot.y = fY;
		if( m_pActor->IsStay() || m_pActor->IsMove() )
			CancelSprintPassiveIfActive( false );
	}

	if( ( m_pActor->IsAir() || m_pActor->IsDown() ) && ( fEta > 0.6f || !bAlone ) )
	{
		CancelSprintPassiveIfActive( false );
		if( m_fRecoveryCooldown <= 0.f && TryHandleHitRecovery() )
			m_fRecoveryCooldown = 0.65f;
		return;
	}
	if( m_fScanTimer <= 0.f )
	{
		ScanArenaAndParty( LocalTime );
		m_fScanTimer = 0.15f;
	}

	BotStageMoveContext ctx;
	ctx.inside = IsWellInside( pArea, vBot ) && fabsf( vBot.y - m_vMechanicSpot.y ) < LEVEL_GAP;
	m_fMechanicOutside = ctx.inside ? 0.f : ( m_fMechanicOutside + fDelta );
	ctx.linked = ctx.inside || IsWalkLinked( vBot, m_vMechanicSpot );
	ctx.stuck = m_fStuckAccumTime > 1.2f;
	ctx.busy = m_pActor->IsAir() || m_pActor->IsDown() || m_pActor->IsStun() || m_pActor->IsHit() || m_pActor->IsAttack() ||
		( m_pActor->IsProcessSkill() && !IsActiveWarriorDash() );
	// Nothing releases a charge skill here
	const bool bInAnimation = !ctx.inside && ( m_pActor->IsAttack() || ( m_pActor->IsProcessSkill() && !IsActiveWarriorDash() ) );
	m_fMechanicBusySec = bInAnimation ? ( m_fMechanicBusySec + fDelta ) : 0.f;
	if( m_fMechanicBusySec > STUCK_ACTION_SEC || ( bInAnimation && IsHoldingCharge() ) )
	{
		m_fMechanicBusySec = 0.f;
		FreeStuckAction( bAlone ? "platform" : "buff" );
		return;
	}
	ctx.placed = m_nMechanicPlaced;
	ctx.distance = FlatDist( vBot, m_vMechanicSpot );
	ctx.outsideSec = m_fMechanicOutside;
	// A buff area stays open for a while, so there is time to walk
	ctx.etaSec = bAlone ? fEta : max( fEta, 3.f - m_fMechanicOutside );
	const BotStageMove eMove = BotStageUtil::DecideMove( ctx );

	m_fMechanicLogTimer -= fDelta;
	if( (int)eMove != m_nMechanicMove || m_fMechanicLogTimer <= 0.f )
	{
		m_nMechanicMove = (int)eMove;
		m_fMechanicLogTimer = 1.f;
		char szText[512];
		sprintf_s( szText, "Area=%d Eta=%.1f Inside=%d Dist=%.0f Linked=%d Stuck=%d Busy=%d Placed=%d Ground=%d Bot=(%.0f,%.0f,%.0f) Spot=(%.0f,%.0f,%.0f) Action=%s",
			nArea, fEta, ctx.inside ? 1 : 0, ctx.distance, ctx.linked ? 1 : 0, ctx.stuck ? 1 : 0, ctx.busy ? 1 : 0, ctx.placed, m_bMechanicGround ? 1 : 0,
			vBot.x, vBot.y, vBot.z, m_vMechanicSpot.x, m_vMechanicSpot.y, m_vMechanicSpot.z,
			m_pActor->GetCurrentAction() ? m_pActor->GetCurrentAction() : "-" );
		LogStageMechanic( bAlone ? "platform" : "buff", MoveName( eMove ), szText );
	}

	if( eMove == STAGE_MOVE_PLACE )
	{
		++m_nMechanicPlaced;
		m_fMechanicOutside = 0.f;
		PlaceBotAt( m_vMechanicSpot, m_LastScan.hPriorityBoss ? *m_LastScan.hPriorityBoss->GetPosition() : vBot );
		return;
	}
	if( ctx.busy )
		return;
	if( eMove == STAGE_MOVE_WALK )
	{
		bool bWantsToMove = false;
		SteerToward( m_vMechanicSpot, 25.f, fDelta, bWantsToMove, false, NULL, true );
		UpdateStuckDetection( bWantsToMove, fDelta );
		return;
	}
	if( m_eMoveState == MoveState_Moving )
		SendStopPacket();
	m_fStuckAccumTime = 0.f;

	// Shortly before the check a cast could carry the bot away or keep it from being placed
	if( eMove == STAGE_MOVE_HOLD && ( fEta > 2.5f || !bAlone ) && m_fSkillDelayTimer <= 0.f && m_fDecisionTimer <= 0.f )
	{
		m_fDecisionTimer = 0.2f;
		const bool bNeedHeal = m_LastScan.hLowestHpAlly && !m_LastScan.hLowestHpAlly->IsDie() &&
			( m_LastScan.fLowestHpRatio < GetHealThreshold() || m_LastScan.bSelfInCriticalHp );
		const bool bNeedCure = m_LastScan.hDebuffedAlly && !m_LastScan.hDebuffedAlly->IsDie();
		if( bNeedHeal || bNeedCure )
			TryCastSupportOrHeal( bNeedHeal, bNeedCure, false,
				bNeedHeal ? FlatDist( vBot, *m_LastScan.hLowestHpAlly->GetPosition() ) : 0.f );
	}
}

// Returns true while the bot has to stand somewhere. Pushing and pillars go through the normal loop.
bool CDnAIBotController::ProcessStageMechanic( LOCAL_TIME LocalTime, float fDelta )
{
	if( !PlayerBotsModule::GetActiveConfig().stageMechanics )
		return false;
	const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)m_pActor->GetGameRoom()->GetRoomID(), true );
	RefreshStageMechanics( *spRoom );
	if( !spRoom->bAny )
		return false;

	int nArea = -1;
	float fEta = ETA_OVER;
	bool bAlone = false;
	// "bot stay" and "bot passive" are orders of the player
	if( !HasNonCombatStrategy( NCS_STAY ) && !HasNonCombatStrategy( NCS_PASSIVE ) )
	{
		if( spRoom->bPlatforms )
		{
			const std::map<DWORD, int>::const_iterator itClaim = spRoom->mapClaims.find( m_pActor->GetUniqueID() );
			nArea = ( itClaim != spRoom->mapClaims.end() ) ? itClaim->second : -1;
			fEta = spRoom->fPlatformEta;
			bAlone = true;
		}
		else
			nArea = PickStageBuffArea( *spRoom, fEta );
	}
	if( nArea == -1 )
	{
		m_nMechanicArea = -1;
		return false;
	}
	m_bPushing = false;
	HoldStageArea( nArea, bAlone, fEta, LocalTime, fDelta );
	return true;
}

// Monsters that have to be moved, not killed. Kept out of the normal target choice.
bool CDnAIBotController::IsStagePushMonster( CDNGameRoom* pGameRoom, CDnActor* pActor )
{
	if( !pGameRoom || !pActor || !PlayerBotsModule::GetActiveConfig().stageMechanics )
		return false;
	const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)pGameRoom->GetRoomID(), false );
	if( !spRoom || spRoom->vecPushUIDs.empty() || timeGetTime() - spRoom->dwLastUse.load() > ROOM_IDLE_MS )
		return false;
	const DWORD dwUID = pActor->GetUniqueID();
	for( size_t i = 0; i < spRoom->vecPushUIDs.size(); ++i )
	{
		if( spRoom->vecPushUIDs[i] == dwUID )
			return true;
	}
	return false;
}

// Skills with a wide area hit the boss together with its helpers
bool CDnAIBotController::SparesRevivingBoss( CDNGameRoom* pGameRoom, CDnActor* pActor )
{
	if( !pGameRoom || !pActor || !PlayerBotsModule::GetActiveConfig().stageMechanics )
		return false;
	const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)pGameRoom->GetRoomID(), false );
	if( !spRoom || spRoom->vecReviveUIDs.empty() || timeGetTime() - spRoom->dwLastUse.load() > ROOM_IDLE_MS )
		return false;
	if( std::find( spRoom->vecReviveUIDs.begin(), spRoom->vecReviveUIDs.end(), pActor->GetUniqueID() ) == spRoom->vecReviveUIDs.end() )
		return false;
	return pActor->GetMaxHP() > 0 && (float)pActor->GetHP() / (float)pActor->GetMaxHP() < REVIVE_MIN_HP;
}

// Killing a boss that comes back again and again gets the party nowhere. Tanks may hold it meanwhile.
int CDnAIBotController::ScoreReviveOrder( CDnMonsterActor* pMon )
{
	const int HELPER_BONUS = 500;
	const int BOSS_PENALTY = -1500;
	CDNGameRoom* pGameRoom = m_pActor->GetGameRoom();
	if( !pGameRoom || !pMon || !PlayerBotsModule::GetActiveConfig().stageMechanics )
		return 0;
	const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)pGameRoom->GetRoomID(), false );
	if( !spRoom || spRoom->vecHelperUIDs.empty() || timeGetTime() - spRoom->dwLastUse.load() > ROOM_IDLE_MS )
		return 0;
	const DWORD dwUID = pMon->GetUniqueID();
	if( std::find( spRoom->vecHelperUIDs.begin(), spRoom->vecHelperUIDs.end(), dwUID ) != spRoom->vecHelperUIDs.end() )
		return HELPER_BONUS;
	// The "attack" command of a player goes first
	if( m_Role == AIBot::RoleType::Tank || HasCombatStrategy( CS_TANK ) || ( m_hForcedAssistTarget && m_hForcedAssistTarget->GetUniqueID() == dwUID ) )
		return 0;
	return std::find( spRoom->vecReviveUIDs.begin(), spRoom->vecReviveUIDs.end(), dwUID ) != spRoom->vecReviveUIDs.end() ? BOSS_PENALTY : 0;
}

float CDnAIBotController::GetStagePushDamageScale()
{
	return PUSH_DAMAGE_SCALE;
}

// With two other bots at work the healer keeps healing
bool CDnAIBotController::StaysOutOfPush() const
{
	if( m_Role != AIBot::RoleType::Healer )
		return false;
	int nOthers = 0;
	CDNGameRoom* pGameRoom = m_pActor->GetGameRoom();
	for( DWORD i = 0; i < pGameRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pGameRoom->GetUserData( i );
		if( !pSess || !pSess->bIsAIBot() || !pSess->GetActorHandle() || pSess->GetActorHandle()->IsDie() )
			continue;
		CDnPlayerActor* pMate = static_cast<CDnPlayerActor*>( pSess->GetActorHandle().GetPointer() );
		if( AIBot::GetJobRole( (BYTE)pMate->GetJobClassID() ) != AIBot::RoleType::Healer )
			++nOthers;
	}
	return nOthers >= 2;
}

// Called first in every tick. Writes once a second where the time of a pushing bot went, whatever
// keeps it busy, and ends an animation that keeps it from pushing.
void CDnAIBotController::BeginPushTrace( float fDelta )
{
	const std::shared_ptr<BotRoomMechanics> spRoom = PlayerBotsModule::GetActiveConfig().stageMechanics ?
		FindRoom( (unsigned int)m_pActor->GetGameRoom()->GetRoomID(), false ) : std::shared_ptr<BotRoomMechanics>();
	const bool bDuty = spRoom && spRoom->bPush && !HasNonCombatStrategy( NCS_PASSIVE ) && !HasNonCombatStrategy( NCS_STAY ) && !StaysOutOfPush();
	m_fPushTick = fDelta;
	if( !bDuty || !m_bPushDuty )
	{
		m_bPushDuty = bDuty;
		m_fPushIdleSec = 0.f;
		m_fPushTraceSec = 0.f;
		m_mapPushTime.clear();
		return;
	}

	const bool bKnocked = m_pActor->IsAir() || m_pActor->IsDown() || m_pActor->IsStun() || m_pActor->IsHit();
	m_fPushIdleSec = bKnocked ? 0.f : ( m_fPushIdleSec + fDelta );
	m_fPushTraceSec += fDelta;
	if( m_fPushTraceSec >= 1.f )
	{
		std::string strTime;
		for( std::map<std::string, float>::const_iterator it = m_mapPushTime.begin(); it != m_mapPushTime.end(); ++it )
		{
			char szPart[64];
			sprintf_s( szPart, "%s%s:%.2f", strTime.empty() ? "" : ",", it->first.c_str(), it->second );
			strTime += szPart;
		}
		DnSkillHandle hSkill = m_pActor->GetProcessSkill();
		const EtVector3 vBot = *m_pActor->GetPosition();
		char szText[512];
		sprintf_s( szText, "Sec=%.2f Time=%s Idle=%.1f Skill=%d Action=%s Frame=%.0f Stay=%d Move=%d Atk=%d CantMove=%d CantAct=%d SkillDelay=%.2f Danger=%d Pushing=%d Target=%d Bot=(%.0f,%.0f,%.0f)",
			m_fPushTraceSec, strTime.empty() ? "-" : strTime.substr( 0, 200 ).c_str(), m_fPushIdleSec, hSkill ? hSkill->GetClassID() : 0,
			m_pActor->GetCurrentAction() ? m_pActor->GetCurrentAction() : "-", m_pActor->GetCurFrame(), m_pActor->IsStay() ? 1 : 0, m_pActor->IsMove() ? 1 : 0,
			m_pActor->IsAttack() ? 1 : 0, m_pActor->GetCantMoveSEReferenceCount(), m_pActor->GetCantActionSEReferenceCount(), m_fSkillDelayTimer,
			(int)m_LastScan.BossThreat.eKind, m_bPushing ? 1 : 0, m_hTargetActor ? (int)m_hTargetActor->GetUniqueID() : -1, vBot.x, vBot.y, vBot.z );
		LogStageMechanic( "push", "Trace", szText );
		m_fPushTraceSec = 0.f;
		m_mapPushTime.clear();
	}

	if( m_fPushIdleSec > STUCK_ACTION_SEC && ( m_pActor->IsAttack() || m_pActor->IsProcessSkill() || ( !m_pActor->IsStay() && !m_pActor->IsMove() ) ) )
	{
		m_fPushIdleSec = 0.f;
		FreeStuckAction( "push" );
	}
}

void CDnAIBotController::NotePush( const char* szWhat )
{
	if( !m_bPushDuty )
		return;
	m_mapPushTime[szWhat] += m_fPushTick;
	if( strcmp( szWhat, "Move" ) == 0 )
		m_fPushIdleSec = 0.f;
}

// A charge skill (Fireball) repeats its first action until the key is released. Stances (Siege Stance,
// Stand of Faith) look the same, so this is only for a bot that has to leave its place.
bool CDnAIBotController::IsHoldingCharge()
{
	DnSkillHandle hSkill = m_pActor->GetProcessSkill();
	// The queued action counts: at a landing the old one is still set for a moment
	const char* szAction = m_pActor->GetCurrentAction();
	CDnActionBase::ActionElementStruct* pElem = ( szAction && szAction[0] ) ? m_pActor->GetElement( szAction ) : NULL;
	// Channelled skills repeat an action too, but end by time
	return hSkill && pElem && m_pActor->IsProcessSkill() && !IsActiveWarriorDash() && !hSkill->GetProcessor( IDnSkillProcessor::PARTIAL_PLAY_ANI ) &&
		pElem->szName == pElem->szNextActionName && pElem->MapSearch.find( STE_Input ) != pElem->MapSearch.end();
}

// No player holds or releases a key for a bot, so some actions never end by themselves
void CDnAIBotController::FreeStuckAction( const char* szKind )
{
	DnSkillHandle hSkill = m_pActor->GetProcessSkill();
	char szText[256];
	sprintf_s( szText, "Skill=%d Action=%s Frame=%.0f Attack=%d", hSkill ? hSkill->GetClassID() : 0,
		m_pActor->GetCurrentAction() ? m_pActor->GetCurrentAction() : "-", m_pActor->GetCurFrame(), m_pActor->IsAttack() ? 1 : 0 );
	LogStageMechanic( szKind, "Unstuck", szText );
	m_pActor->CancelUsingSkill();
	m_pActor->CmdAction( "Stand", 0, 3.f );
	SendActionPacket( "Stand", 0, 3.f, false );
	m_eMoveState = MoveState_Stopped;
	m_fSkillDelayTimer = 0.f;
}

// Some skill actions (Tow Shot of archers) have no next action. The skill ends by itself then, but the bot
// is neither standing nor moving, so it decides nothing until it has to walk or something hits it.
void CDnAIBotController::RecoverLostAction( float fDelta )
{
	const char* szAction = m_pActor->GetCurrentAction();
	if( szAction && szAction[0] )
	{
		m_fNoActionSec = 0.f;
		if( m_strLastAction != szAction )
			m_strLastAction = szAction;
		return;
	}
	m_fNoActionSec += fDelta;
	if( m_fNoActionSec < 0.1f )
		return;
	m_fNoActionSec = 0.f;
	DnSkillHandle hSkill = m_pActor->GetProcessSkill();
	CDNUserSession* pSess = m_pActor->GetUserSession();
	if( pSess && timeGetTime() - m_dwLostActionLog >= 1000 )
	{
		m_dwLostActionLog = timeGetTime();
		g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
			L"[AIBot] LostAction Bot=%s After=%S Skill=%d ProcessSkill=%d Attack=%d Stay=%d Move=%d Hit=%d Air=%d\n", m_pActor->GetName(), m_strLastAction.c_str(),
			hSkill ? hSkill->GetClassID() : 0, m_pActor->IsProcessSkill() ? 1 : 0, m_pActor->IsAttack() ? 1 : 0, m_pActor->IsStay() ? 1 : 0, m_pActor->IsMove() ? 1 : 0,
			m_pActor->IsHit() ? 1 : 0, m_pActor->IsAir() ? 1 : 0 );
	}
	m_pActor->CmdAction( "Stand", 0, 3.f );
	SendActionPacket( "Stand", 0, 3.f, false );
	m_eMoveState = MoveState_Stopped;
}

std::string CDnAIBotController::DescribeAction()
{
	const char* szAction = m_pActor->GetCurrentAction();
	CDnActionBase::ActionElementStruct* pElem = ( szAction && szAction[0] ) ? m_pActor->GetElement( szAction ) : NULL;
	DnSkillHandle hSkill = m_pActor->GetProcessSkill();
	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector3* pVelocity = m_pActor->GetVelocity();
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	std::string strState;
	if( m_pActor->IsStay() ) strState += "Stay,";
	if( m_pActor->IsMove() ) strState += "Move,";
	if( m_pActor->IsAttack() ) strState += "Attack,";
	if( m_pActor->IsHit() ) strState += "Hit,";
	if( m_pActor->IsAir() ) strState += "Air,";
	if( m_pActor->IsDown() ) strState += "Down,";
	if( m_pActor->IsStun() ) strState += "Stun,";
	if( m_pActor->IsProcessSkill() ) strState += "Skill,";
	char szText[320];
	sprintf_s( szText, "Action=%s Next=%s Frame=%.0f Skill=%d State=%s VelY=%.2f Above=%.0f CantAct=%d CantMove=%d",
		szAction && szAction[0] ? szAction : "-", pElem && !pElem->szNextActionName.empty() ? pElem->szNextActionName.c_str() : "-",
		m_pActor->GetCurFrame(), hSkill ? hSkill->GetClassID() : 0, strState.empty() ? "-" : strState.c_str(), pVelocity ? pVelocity->y : 0.f,
		pWorld ? vBot.y - pWorld->GetHeightWithProp( vBot ) : 0.f, m_pActor->GetCantActionSEReferenceCount(), m_pActor->GetCantMoveSEReferenceCount() );
	return szText;
}

// Some actions end only by an input, a landing or a hit. If that never comes the bot is busy for good: it
// neither fights nor walks, and is only carried along when the player gets too far away.
void CDnAIBotController::RecoverStuckBusy( float fDelta )
{
	const char* szCurrent = m_pActor->GetCurrentAction();
	const std::string strAction = szCurrent ? szCurrent : "";
	const EtVector3 vBot = *m_pActor->GetPosition();
	const bool bBusy = m_pActor->IsAir() || m_pActor->IsDown() || m_pActor->IsStun() || m_pActor->IsHit() || m_pActor->IsAttack() ||
		( m_pActor->IsProcessSkill() && !IsActiveWarriorDash() );
	if( !bBusy || m_pActor->IsDie() || FlatDist( vBot, m_vBusyPos ) > 60.f )
	{
		m_fBusySec = 0.f;
		m_fBusyActionSec = 0.f;
		m_fBusyLogTimer = 0.f;
		m_fBusyFrame = m_pActor->GetCurFrame();
		m_vBusyPos = vBot;
		m_strBusyAction = strAction;
		return;
	}
	if( strAction != m_strBusyAction )
	{
		m_fBusyActionSec = 0.f;
		m_fBusyFrame = m_pActor->GetCurFrame();
		m_strBusyAction = strAction;
	}
	m_fBusySec += fDelta;
	m_fBusyActionSec += fDelta;
	m_fBusyLogTimer -= fDelta;

	CDnActionBase::ActionElementStruct* pElem = strAction.empty() ? NULL : m_pActor->GetElement( strAction.c_str() );
	DnSkillHandle hSkill = m_pActor->GetProcessSkill();
	Irine::Modules::BotBusyContext ctx;
	ctx.actionSec = m_fBusyActionSec;
	ctx.busySec = m_fBusySec;
	ctx.selfLoop = pElem && pElem->szName == pElem->szNextActionName;
	ctx.timed = hSkill && hSkill->GetProcessor( IDnSkillProcessor::PARTIAL_PLAY_ANI );
	ctx.stance = hSkill && hSkill->GetDurationType() == CDnSkill::StanceChange;
	ctx.fighting = m_LastScan.bHasAnyEnemy;
	ctx.controlled = m_pActor->GetCantActionSEReferenceCount() > 0 || m_pActor->GetCantMoveSEReferenceCount() > 0;
	const bool bStuck = BotStageUtil::IsStuckBusy( ctx );
	if( !bStuck && !( ctx.controlled && m_fBusySec > 10.f ) )
		return;

	if( m_fBusyLogTimer <= 0.f )
	{
		m_fBusyLogTimer = 5.f;
		char szText[512];
		sprintf_s( szText, "ActionSec=%.1f BusySec=%.1f FirstFrame=%.0f Loop=%d Timed=%d Fight=%d Bot=(%.0f,%.0f,%.0f) %s",
			m_fBusyActionSec, m_fBusySec, m_fBusyFrame, ctx.selfLoop ? 1 : 0, ctx.timed ? 1 : 0, ctx.fighting ? 1 : 0, vBot.x, vBot.y, vBot.z, DescribeAction().c_str() );
		LogStageMechanic( "busy", bStuck ? "Stuck" : "Held", szText );
	}
	if( !bStuck )
		return;

	FreeStuckAction( "busy" );
	// Without any speed the server never checks for the ground
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	if( pWorld && vBot.y - pWorld->GetHeightWithProp( vBot ) > 5.f && m_pActor->GetVelocity() && m_pActor->GetVelocity()->y == 0.f )
	{
		m_pActor->SetVelocityY( -3.f );
		m_pActor->SetResistanceY( -18.f );
	}
	m_fBusySec = 0.f;
	m_fBusyActionSec = 0.f;
}

// A pillar stands for seconds only: following a player who was thrown or walked away from it has to wait
bool CDnAIBotController::StaysAtPillar()
{
	if( !m_bMechanicProp || !HasCombatStrategy( Irine::Modules::CS_BREAK_PROPS ) || !m_LastScan.hBreakableProp || !m_LastScan.hBreakableProp->IsShow() )
		return false;
	if( !m_LastScan.hHumanLeader )
		return true;
	const EtVector3 vProp = m_LastScan.hBreakableProp->GetMatEx()->m_vPosition;
	return FlatDist( *m_pActor->GetPosition(), vProp ) <= FlatDist( *m_LastScan.hHumanLeader->GetPosition(), vProp );
}

// Runs at the end of a scan: makes the monster to be pushed the target, or a pillar the prop to break
void CDnAIBotController::ApplyStageMechanicTarget( ArenaScanResult& res )
{
	m_bPushing = false;
	m_bPushHold = false;
	m_bMechanicProp = false;
	if( !PlayerBotsModule::GetActiveConfig().stageMechanics || HasNonCombatStrategy( NCS_PASSIVE ) || HasNonCombatStrategy( NCS_STAY ) )
		return;
	const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)m_pActor->GetGameRoom()->GetRoomID(), false );
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	CDnGameTask* pTask = m_pActor->GetGameRoom()->GetGameTask();
	if( !spRoom || !pWorld || !pTask )
		return;
	BotRoomMechanics& Room = *spRoom;

	const bool bBossProtected = res.bBossInvulnerable || res.hProtectedBoss;
	if( bBossProtected )
	{
		float fBest = FLT_MAX;
		for( size_t i = 0; i < Room.vecProps.size(); ++i )
		{
			std::vector<CEtWorldProp*> vecFound;
			pWorld->FindPropFromCreateUniqueID( Room.vecProps[i], &vecFound );
			CDnWorldProp* pProp = vecFound.empty() ? NULL : static_cast<CDnWorldProp*>( vecFound[0] );
			if( !pProp || !pProp->IsShow() || !pProp->IsBrokenType() )
				continue;
			CDnWorldBrokenProp* pBroken = static_cast<CDnWorldBrokenProp*>( pProp );
			const float fDist = FlatDist( *m_pActor->GetPosition(), pProp->GetMatEx()->m_vPosition );
			// Without a hitter: for the one who hit it last, a prop is not hittable for a moment after each hit
			if( pBroken->IsBroken() || pBroken->GetDurability() <= 0 || !pBroken->IsHittable( NULL, m_pActor->GetLocalTime() ) || fDist >= fBest )
				continue;
			fBest = fDist;
			res.hBreakableProp = pProp->GetMySmartPtr();
			m_bMechanicProp = true;
			res.bHasAnyEnemy = true; // Keeps the weapon drawn
		}
	}
	if( !Room.vecProps.empty() && timeGetTime() - m_dwPillarLog >= 1000 )
	{
		m_dwPillarLog = timeGetTime();
		const EtVector3 vBot = *m_pActor->GetPosition();
		CDnWorldBrokenProp* pBroken = m_bMechanicProp ? static_cast<CDnWorldBrokenProp*>( res.hBreakableProp.GetPointer() ) : NULL;
		char szText[512];
		sprintf_s( szText, "Prop=%d BossProtected=%d BreakProps=%d Dist=%.0f Radius=%.0f Durability=%d Swings=%d Skill=%d Danger=%d Bot=(%.0f,%.0f,%.0f) Action=%s",
			pBroken ? (int)pBroken->GetCreateUniqueID() : -1, bBossProtected ? 1 : 0, HasCombatStrategy( CS_BREAK_PROPS ) ? 1 : 0,
			pBroken ? FlatDist( vBot, pBroken->GetMatEx()->m_vPosition ) : -1.f, pBroken ? GetPropRadius( res.hBreakableProp ) : 0.f,
			pBroken ? (int)pBroken->GetDurability() : -1, m_nPillarSwings, m_nPillarSkill, res.BossThreat.bBotCurrentlyInDanger ? 1 : 0, vBot.x, vBot.y, vBot.z,
			m_pActor->GetCurrentAction() ? m_pActor->GetCurrentAction() : "-" );
		LogStageMechanic( "pillar", "Bot", szText );
	}

	if( !Room.bPush )
		return;
	const bool bLogNow = timeGetTime() - m_dwPushSkipLog >= 2000;
	if( StaysOutOfPush() )
	{
		if( bLogNow )
		{
			m_dwPushSkipLog = timeGetTime();
			LogStageMechanic( "push", "HealerStaysOut", "" );
		}
		return;
	}

	DNVector(DnActorHandle) vecLive;
	pTask->GetBirthAreaLiveActors( Room.nPushMonsterArea, vecLive );
	CEtWorldEventArea* pGoal = FindArea( pWorld, Room.nPushGoalArea );
	if( vecLive.empty() || !pGoal )
	{
		if( bLogNow )
		{
			m_dwPushSkipLog = timeGetTime();
			LogStageMechanic( "push", pGoal ? "NoMonster" : "NoGoalArea", "" );
		}
		return;
	}
	const DWORD dwNow = timeGetTime();
	DnActorHandle hMonster = vecLive[0];
	if( hMonster->GetMaxHP() > 0 && (float)hMonster->GetHP() / (float)hMonster->GetMaxHP() < PUSH_MIN_HP )
	{
		if( !Room.bPushWeak )
		{
			Room.bPushWeak = true;
			LogStageMechanic( "push", "AlmostDead", "Bots stop hitting it" );
		}
		return;
	}

	const EtVector3 vMon = *hMonster->GetPosition();
	EtVector3 vGoal = pGoal->GetOBB()->Center;
	vGoal.y = vMon.y;
	const float fGoalDist = FlatDist( vMon, vGoal );
	if( pTask->CheckMonsterIsInsideArea( Room.nPushMonsterArea, Room.nPushGoalArea ) )
	{
		if( Room.dwPushInside == 0 )
		{
			Room.dwPushInside = dwNow;
			char szText[128];
			sprintf_s( szText, "Monster=(%.0f,%.0f) Sec=%.1f Swings=%d", vMon.x, vMon.z, ( dwNow - Room.dwPushStart ) * 0.001f, Room.nPushHits );
			LogStageMechanic( "push", "Inside", szText );
		}
		// The trigger looks once a second. Another hit could move the monster out again.
		m_bPushHold = dwNow - Room.dwPushInside < PUSH_SETTLE_MS;
	}
	else
		Room.dwPushInside = 0;

	if( fGoalDist < Room.fPushBest - 30.f )
	{
		Room.fPushBest = fGoalDist;
		Room.dwPushProgress = dwNow;
		Room.nPushHitsMark = Room.nPushHits;
	}
	else if( dwNow - Room.dwPushProgress > PUSH_STALL_MS && Room.nPushHits - Room.nPushHitsMark >= 5 )
	{
		// Something the prop check does not see is in the way: try another angle
		Room.fPushBias = ( Room.fPushBias == 0.f ) ? 45.f : ( Room.fPushBias > 0.f ? -45.f : 0.f );
		Room.dwPushProgress = dwNow;
		Room.nPushHitsMark = Room.nPushHits;
		Room.fPushBest = fGoalDist;
		char szText[160];
		sprintf_s( szText, "Monster=(%.0f,%.0f) GoalDist=%.0f Swings=%d Bias=%.0f", vMon.x, vMon.z, fGoalDist, Room.nPushHits, Room.fPushBias );
		LogStageMechanic( "push", "Stalled", szText );
	}

	if( m_fPushDirTimer <= 0.f )
	{
		m_fPushDirTimer = 0.2f;
		const EtVector2 vTo = EtVec3toVec2( vGoal - vMon );
		const float fLen = sqrtf( vTo.x * vTo.x + vTo.y * vTo.y );
		const float fDirX = ( fLen > 1.f ) ? vTo.x / fLen : 0.f;
		const float fDirZ = ( fLen > 1.f ) ? vTo.y / fLen : 1.f;
		// Pillars and the boss may stand on the straight line. Prefer the side taken before.
		const float fSide = ( m_fPushTurn < 0.f ) ? -1.f : 1.f;
		const float fTurns[] = { Room.fPushBias, 25.f * fSide, -25.f * fSide, 50.f * fSide, -50.f * fSide, 75.f * fSide, -75.f * fSide };
		m_fPushTurn = Room.fPushBias;
		for( size_t i = 0; i < sizeof( fTurns ) / sizeof( fTurns[0] ); ++i )
		{
			const float fRad = EtToRadian( fTurns[i] );
			const EtVector3 vDir( fDirX * cosf( fRad ) - fDirZ * sinf( fRad ), 0.f, fDirX * sinf( fRad ) + fDirZ * cosf( fRad ) );
			const EtVector3 vProbe = vMon + vDir * min( PUSH_PROBE, max( fLen, 60.f ) );
			PathObstacle Obstacle;
			// Traps do not stop a monster, and the goal can be one. Raised pillars let projectiles through, a monster not.
			bool bBlocked = CheckSegmentObstacle( vMon, vProbe, 40.f, false, m_pActor->GetLocalTime(), Obstacle, true );
			DnActorHandle hBoss = res.hProtectedBoss ? res.hProtectedBoss : res.hPriorityBoss;
			if( !bBlocked && hBoss && !hBoss->IsDie() && hBoss != hMonster )
			{
				const EtVector3 vBoss = *hBoss->GetPosition() - vMon;
				const float fAlong = vBoss.x * vDir.x + vBoss.z * vDir.z;
				const float fAside = fabsf( vBoss.x * vDir.z - vBoss.z * vDir.x );
				bBlocked = fAlong > 0.f && fAlong < PUSH_PROBE && fAside < GetActorEffectiveRadius( hBoss.GetPointer() ) + 40.f;
			}
			if( i == 0 || !bBlocked )
			{
				m_fPushTurn = fTurns[i];
				m_vPushDir = vDir;
			}
			if( !bBlocked )
				break;
		}
	}

	m_bPushing = true;
	res.hBestEnemy = hMonster;
	res.bHasAnyEnemy = true;
	res.bTargetHasLOS = true;
	res.nEnemiesNearTarget = 1;
	res.hBlockingBreakableProp = CDnWorldProp::Identity();
}

BotPushStance CDnAIBotController::GetPushStance()
{
	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector3 vMon = *m_hTargetActor->GetPosition();
	const float fRadius = GetActorEffectiveRadius( m_hTargetActor.GetPointer() );
	const float fStand = fRadius + ( HasRangedBasicAttack() ? 190.f + ( m_nBotSlotIndex % 2 ) * 50.f : 60.f );
	// Bots stand side by side; the hits of both sides cancel out
	static const float kSide[] = { 0.f, 16.f, -16.f, 28.f, -28.f, 8.f, -8.f };
	return BotStageUtil::ComputePushStance( vBot.x, vBot.z, vMon.x, vMon.z, m_vPushDir.x, m_vPushDir.z, fStand,
		kSide[abs( m_nBotSlotIndex ) % ( sizeof( kSide ) / sizeof( kSide[0] ) )] );
}

bool CDnAIBotController::MoveToPushStance( float fDelta, bool& bOutWantsToMove )
{
	if( !m_bPushing || !m_hTargetActor || m_hTargetActor->IsDie() )
		return false;
	const EtVector3 vMon = *m_hTargetActor->GetPosition();
	const BotPushStance Stance = GetPushStance();
	EtVector3 vSpot( Stance.x, vMon.y, Stance.z );
	SteerToward( vSpot, 22.f, fDelta, bOutWantsToMove, false, &vMon );

	m_fPushLogTimer -= fDelta;
	if( m_fPushLogTimer <= 0.f )
	{
		m_fPushLogTimer = 1.f;
		const EtVector3 vBot = *m_pActor->GetPosition();
		const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)m_pActor->GetGameRoom()->GetRoomID(), false );
		CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
		CEtWorldEventArea* pGoal = ( spRoom && pWorld ) ? FindArea( pWorld, spRoom->nPushGoalArea ) : NULL;
		char szText[512];
		sprintf_s( szText, "Monster=(%.0f,%.0f,%.0f) HP=%d%% GoalDist=%.0f Swings=%d Bot=(%.0f,%.0f,%.0f) Dist=%.0f Angle=%.0f MayHit=%d Around=%d Turn=%.0f Settling=%d Move=%d Attack=%s Action=%s MonsterAction=%s",
			vMon.x, vMon.y, vMon.z, ( m_hTargetActor->GetMaxHP() > 0 ) ? (int)( m_hTargetActor->GetHP() * 100 / m_hTargetActor->GetMaxHP() ) : 0,
			pGoal ? FlatDist( vMon, pGoal->GetOBB()->Center ) : -1.f, spRoom ? spRoom->nPushHits : 0,
			vBot.x, vBot.y, vBot.z, FlatDist( vBot, vMon ), Stance.angle, Stance.mayHit ? 1 : 0, Stance.around ? 1 : 0, m_fPushTurn, m_bPushHold ? 1 : 0,
			bOutWantsToMove ? 1 : 0, m_szPushAttack, m_pActor->GetCurrentAction() ? m_pActor->GetCurrentAction() : "-", m_hTargetActor->GetCurrentAction() ? m_hTargetActor->GetCurrentAction() : "-" );
		LogStageMechanic( "push", "Bot", szText );
		m_szPushAttack = "-";
	}
	return true;
}

// Only basic attacks: a skill does far more damage, and many throw or pull their target somewhere else
void CDnAIBotController::TryPushAttack()
{
	m_szPushAttack = "Settling";
	if( m_bPushHold || !m_hTargetActor || m_hTargetActor->IsDie() )
		return;
	m_szPushAttack = "WrongSide";
	if( !GetPushStance().mayHit )
		return;
	m_szPushAttack = "Refused"; // Out of reach, no basic attack or not able to act
	const EtVector3 vBot = *m_pActor->GetPosition();
	const EtVector3 vMon = *m_hTargetActor->GetPosition();
	const float fBox = max( 0.f, FlatDist( vBot, vMon ) - GetActorEffectiveRadius( m_hTargetActor.GetPointer() ) );
	if( !TryBasicComboAttack( fBox, fabsf( vMon.y - vBot.y ) ) )
		return;
	m_szPushAttack = "Swing";
	m_fPushIdleSec = 0.f;
	const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)m_pActor->GetGameRoom()->GetRoomID(), false );
	if( spRoom )
		++spRoom->nPushHits;
}
