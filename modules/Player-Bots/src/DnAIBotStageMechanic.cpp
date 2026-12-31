#include "stdafx.h"
#include "DnAIBotController.h"
#include "DnAIBotAreaUtil.h"
#include "DnAIBotPartyDirector.h"
#include "BotStageMechanics.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnMonsterActor.h"
#include "DnTrigger.h"
#include "DnWorld.h"
#include "DnWorldProp.h"
#include "DnWorldBrokenProp.h"
#include "DnWorldOperationProp.h"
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
//  - Switches: several props have to be clicked within a countdown, some of them in a fixed order (the
//    stones of Sea Dragon Nest, the statues of Desert Dragon Nest).
//  - Together: monsters that are brought back unless all of them die within seconds (the three brothers of
//    Sea Dragon Nest). Bots get all of them low before they finish any.
//  - Shelter: a monster casts a skill that can only be survived inside the shield of another monster (the
//    statues of Desert Dragon Nest). These shield only while nobody hurts them, so bots kill one at a time.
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

	// The countdowns are 7 and 9 s. Whoever is not at the prop by then is placed, which takes over
	// at 1.2 s before the end of this, see DecideMove.
	const float SWITCH_WALK_SEC = 4.5f;
	const DWORD SWITCH_GIVE_UP_MS = 12000;
	const float SWITCH_REACH = 190.f;
	const DWORD SWITCH_CLICK_MS = 1000;

	const float SHELTER_WALK_SEC = 8.f;
	const DWORD SHIELD_FRESH_MS = 4000; // A shield is cast again and again, with short breaks
	const float SHIELD_DEFAULT_RANGE = 400.f;
	const float SHELTER_SCAN_RANGE = 6000.f;
	const float WIDE_HIT = 600.f;

	// Spots that are no event areas, for m_nMechanicArea
	const int SPOT_SWITCH = 0x20000000;
	const int SPOT_SHELTER = 0x40000000;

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

	// Fired triggers are deleted, so the first complete reading of a rule is kept
	struct KnownSwitchRule
	{
		CEtWorldSector* pSector;
		std::string strTrigger;
		BotSwitchRule Rule;
	};

	struct ShieldCaster
	{
		DnActorHandle hActor;
		DWORD dwSeen; // Last time its shield was up
		float fRange;
		std::set<int> setBlocked;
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

	std::vector<KnownSwitchRule> vecSwitchRules;
	std::string strSwitch; // Trigger of the running countdown, empty = none
	DWORD dwSwitchStart;
	bool bSwitchLate;
	std::vector<BotSwitchSpot> vecSwitchSpots; // Props that are still to be clicked
	std::map<DWORD, int> mapSwitchClaims;
	std::string strSwitchState;

	std::vector<DWORD> vecTogetherUIDs; // Must not be hurt now
	std::string strTogether;

	DWORD dwShelterScan;
	std::map<DWORD, ShieldCaster> mapShields;
	DWORD dwShieldFocus;
	std::vector<DWORD> vecHeldUIDs; // Untouched ones, to be left alone
	DWORD dwDangerUID;
	int nDangerSkill;
	DWORD dwDangerStart;
	float fDangerEta;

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
		vecSwitchRules.clear();
		strSwitch.clear();
		dwSwitchStart = 0;
		bSwitchLate = false;
		vecSwitchSpots.clear();
		mapSwitchClaims.clear();
		strSwitchState.clear();
		vecTogetherUIDs.clear();
		strTogether.clear();
		dwShelterScan = 0;
		mapShields.clear();
		dwShieldFocus = 0;
		vecHeldUIDs.clear();
		dwDangerUID = 0;
		nDangerSkill = 0;
		dwDangerStart = 0;
		fDangerEta = 0.f;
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

	// The parts of a trigger FindSwitchRules and FindTogetherRules look at
	BotRuleTrigger ReadRuleTrigger( CEtTriggerObject* pObject )
	{
		BotRuleTrigger Out;
		for( DWORD c = 0; c < pObject->GetConditionCount(); ++c )
		{
			CEtTriggerElement* pCondition = pObject->GetConditionFromIndex( c );
			const BotStageScript eScript = GetScript( pCondition );
			int nID = -1;
			BotStageCheck Check;
			if( !pCondition || pCondition->GetOperatorType() == CEtTriggerElement::Or )
				Out.other = true;
			else if( eScript == STAGE_SCRIPT_VALUE_CHECK && GetParam( pCondition, 0, CEtTrigger::Value, Check.id ) &&
				GetParam( pCondition, 1, CEtTrigger::Integer, Check.value ) && GetParam( pCondition, 2, CEtTrigger::Operator, Check.op ) )
				Out.checks.push_back( Check );
			else if( eScript == STAGE_SCRIPT_ALL_DEAD && GetParam( pCondition, 0, CEtTrigger::EventArea, nID ) )
				Out.dead.push_back( nID );
			else if( eScript == STAGE_SCRIPT_PROP_CLICKED && Out.prop < 0 && GetParam( pCondition, 0, CEtTrigger::Prop, nID ) )
				Out.prop = nID;
			else
				Out.other = true;
		}
		if( Out.other )
			return Out;
		for( DWORD a = 0; a < pObject->GetActionCount(); ++a )
		{
			CEtTriggerElement* pAction = pObject->GetActionFromIndex( a );
			if( !pAction || pAction->GetOperatorType() == CEtTriggerElement::Random )
				continue;
			const BotStageScript eScript = GetScript( pAction );
			int nID = -1;
			if( eScript == STAGE_SCRIPT_VALUE_SET )
			{
				BotStageStep Step;
				if( GetParam( pAction, 0, CEtTrigger::Value, Step.id ) && GetParam( pAction, 1, CEtTrigger::Integer, Step.value ) )
					Out.sets.push_back( Step );
			}
			else if( eScript == STAGE_SCRIPT_VALUE_ADD && GetParam( pAction, 0, CEtTrigger::Value, nID ) )
				Out.adds.push_back( nID );
			else if( eScript == STAGE_SCRIPT_REBIRTH && GetParam( pAction, 0, CEtTrigger::EventArea, nID ) )
				Out.reborn.push_back( nID );
			else if( eScript == STAGE_SCRIPT_END_COUNTDOWN )
				Out.endCountdown = true;
		}
		return Out;
	}

	CDnWorldOperationProp* FindSwitch( CDnWorld* pWorld, int nProp )
	{
		std::vector<CEtWorldProp*> vecFound;
		pWorld->FindPropFromCreateUniqueID( nProp, &vecFound );
		return vecFound.empty() ? NULL : dynamic_cast<CDnWorldOperationProp*>( vecFound[0] );
	}

	// The skills a monster keeps the party safe from with what it is casting now
	void ReadShield( CDnSkill* pSkill, std::set<int>& setOut )
	{
		// Friend and Self are monsters protecting themselves
		if( pSkill->GetTargetType() != CDnSkill::Enemy && pSkill->GetTargetType() != CDnSkill::All )
			return;
		for( DWORD i = 0; i < pSkill->GetStateEffectCount(); ++i )
		{
			CDnSkill::StateEffectStruct* pEffect = pSkill->GetStateEffectFromIndex( i );
			if( !pEffect || pEffect->nID != STATE_BLOW::BLOW_154 )
				continue;
			const std::vector<int> vecSkills = BotStageUtil::ParseSkillList( pEffect->szValue.c_str() );
			setOut.insert( vecSkills.begin(), vecSkills.end() );
		}
	}

	// Reach of the current action, and the time until it hits a wide area (-1 = not in this action)
	void ReadHits( CDnMonsterActor* pMon, float& fOutRange, float& fOutWideSec )
	{
		fOutRange = 0.f;
		fOutWideSec = -1.f;
		CDnActionBase::ActionElementStruct* pElem = pMon->GetCurrentActionIndex() >= 0 ? pMon->GetElement( pMon->GetCurrentActionIndex() ) : NULL;
		if( !pElem )
			return;
		std::map<int, std::vector<CEtActionSignal*> >::iterator itHit = pElem->MapSearch.find( STE_Hit );
		if( itHit == pElem->MapSearch.end() )
			return;
		const float fFPS = max( 1.f, pMon->CDnActionBase::GetFPS() );
		for( size_t i = 0; i < itHit->second.size(); ++i )
		{
			CEtActionSignal* pSignal = itHit->second[i];
			if( !pSignal || !pSignal->GetData() )
				continue;
			const float fReach = static_cast<HitStruct*>( pSignal->GetData() )->fDistanceMax;
			fOutRange = max( fOutRange, fReach );
			if( fReach < WIDE_HIT || (float)pSignal->GetEndFrame() < pMon->GetCurFrame() )
				continue;
			const float fSec = max( 0.f, ( (float)pSignal->GetStartFrame() - pMon->GetCurFrame() ) / fFPS );
			if( fOutWideSec < 0.f || fSec < fOutWideSec )
				fOutWideSec = fSec;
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
	m_dwSwitchClick = 0;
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
	int nTogetherRules = 0;
	std::string strSwitch, strTogether;
	std::vector<BotSwitchSpot> vecSwitchSpots;
	std::vector<DWORD> vecTogetherUIDs;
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
		std::vector<BotRuleTrigger> vecRules;
		std::vector<CEtTriggerObject*> vecRuleObjects;
		bool bClicks = false, bReborn = false;
		for( DWORD t = 0; t < pTrigger->GetTriggerCount(); ++t )
		{
			CEtTriggerObject* pObject = pTrigger->GetTriggerFromIndex( t );
			if( !pObject )
				continue;
			if( !pObject->IsEnable() && pTrigger->IsProcessActionQueue( pObject ) )
				vecRunning.push_back( pObject );

			const BotRuleTrigger RuleTrigger = ReadRuleTrigger( pObject );
			if( !RuleTrigger.other && ( RuleTrigger.prop >= 0 || RuleTrigger.endCountdown || !RuleTrigger.dead.empty() || !RuleTrigger.reborn.empty() ) )
			{
				bClicks = bClicks || RuleTrigger.prop >= 0;
				bReborn = bReborn || !RuleTrigger.reborn.empty();
				vecRules.push_back( RuleTrigger );
				vecRuleObjects.push_back( pObject );
			}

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

		// ---- Switches ----
		const std::vector<BotSwitchRule> vecSwitch = bClicks ? BotStageUtil::FindSwitchRules( vecRules ) : std::vector<BotSwitchRule>();
		for( size_t r = 0; r < vecSwitch.size(); ++r )
		{
			KnownSwitchRule Known;
			Known.pSector = pSector;
			Known.strTrigger = vecRuleObjects[vecSwitch[r].trigger]->GetTriggerName();
			Known.Rule = vecSwitch[r];
			size_t k = 0;
			while( k < Room.vecSwitchRules.size() && ( Room.vecSwitchRules[k].pSector != pSector || Room.vecSwitchRules[k].strTrigger != Known.strTrigger ) )
				++k;
			if( k == Room.vecSwitchRules.size() )
				Room.vecSwitchRules.push_back( Known );
			else if( Room.vecSwitchRules[k].Rule.clicks.size() < Known.Rule.clicks.size() )
				Room.vecSwitchRules[k] = Known;
		}
		for( size_t k = 0; k < Room.vecSwitchRules.size() && strSwitch.empty(); ++k )
		{
			const KnownSwitchRule& Known = Room.vecSwitchRules[k];
			if( Known.pSector != pSector )
				continue;
			// The trigger is gone or switched off once the countdown was won
			bool bOpen = false;
			for( size_t r = 0; r < vecRuleObjects.size() && !bOpen; ++r )
				bOpen = vecRules[r].endCountdown && vecRuleObjects[r]->IsEnable() && Known.strTrigger == vecRuleObjects[r]->GetTriggerName();
			if( !bOpen )
				continue;
			std::map<int, int> mapState;
			for( size_t c = 0; c < Known.Rule.gate.size(); ++c )
				mapState[Known.Rule.gate[c].id] = ReadStageValue( pState, Known.Rule.gate[c].id );
			if( !BotStageUtil::AreChecksMet( Known.Rule.gate, mapState ) )
				continue;
			for( size_t c = 0; c < Known.Rule.clicks.size(); ++c )
			{
				const BotSwitchClick& Click = Known.Rule.clicks[c];
				mapState[Click.done.id] = ReadStageValue( pState, Click.done.id );
				for( size_t v = 0; v < Click.checks.size(); ++v )
					mapState[Click.checks[v].id] = ReadStageValue( pState, Click.checks[v].id );
			}
			for( size_t c = 0; c < Known.Rule.clicks.size(); ++c )
			{
				const BotSwitchClick& Click = Known.Rule.clicks[c];
				CDnWorldOperationProp* pProp = FindSwitch( pWorld, Click.prop );
				if( !pProp || BotStageUtil::IsCheckMet( mapState[Click.done.id], Click.done ) )
					continue;
				size_t n = 0;
				while( n < vecSwitchSpots.size() && vecSwitchSpots[n].prop != Click.prop )
					++n;
				if( n == vecSwitchSpots.size() )
				{
					BotSwitchSpot Spot;
					Spot.prop = Click.prop;
					Spot.x = pProp->GetMatEx()->m_vPosition.x;
					Spot.z = pProp->GetMatEx()->m_vPosition.z;
					vecSwitchSpots.push_back( Spot );
				}
				vecSwitchSpots[n].ready = vecSwitchSpots[n].ready || BotStageUtil::AreChecksMet( Click.checks, mapState );
			}
			if( !vecSwitchSpots.empty() )
				strSwitch = Known.strTrigger;
		}

		// ---- Monsters that have to die together ----
		const std::vector<BotTogetherRule> vecTogether = bReborn ? BotStageUtil::FindTogetherRules( vecRules ) : std::vector<BotTogetherRule>();
		nTogetherRules += (int)vecTogether.size();
		for( size_t r = 0; r < vecTogether.size(); ++r )
		{
			std::vector<float> vecHP;
			std::vector<DWORD> vecUIDs;
			bool bDead = false;
			for( size_t m = 0; m < vecTogether[r].size(); ++m )
			{
				const BotTogetherMember& Member = vecTogether[r][m];
				bDead = bDead || ReadStageValue( pState, Member.id ) == Member.value;
				for( size_t a = 0; a < Member.areas.size(); ++a )
				{
					DNVector(DnActorHandle) vecLive;
					pTask->GetBirthAreaLiveActors( Member.areas[a], vecLive );
					for( size_t i = 0; i < vecLive.size(); ++i )
					{
						if( !vecLive[i] || vecLive[i]->IsDie() || vecLive[i]->GetMaxHP() <= 0 )
							continue;
						vecHP.push_back( (float)vecLive[i]->GetHP() / (float)vecLive[i]->GetMaxHP() );
						vecUIDs.push_back( vecLive[i]->GetUniqueID() );
					}
				}
			}
			if( vecHP.empty() )
				continue;
			// Seconds count once the first one is dead: everything into the others
			const std::vector<bool> vecSpared = bDead ? std::vector<bool>( vecHP.size(), false ) : BotStageUtil::PickSpared( vecHP );
			char szPart[64];
			sprintf_s( szPart, " [Living=%d OneDead=%d", (int)vecHP.size(), bDead ? 1 : 0 );
			strTogether += szPart;
			for( size_t i = 0; i < vecHP.size(); ++i )
			{
				if( vecSpared[i] )
					vecTogetherUIDs.push_back( vecUIDs[i] );
				// In steps of 5%, or every hit would be a line in the log
				sprintf_s( szPart, " %d%%%s", (int)( vecHP[i] * 20.f + 0.99f ) * 5, vecSpared[i] ? "(spared)" : "" );
				strTogether += szPart;
			}
			strTogether += "]";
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
	const int nSwitchRules = (int)Room.vecSwitchRules.size();
	const bool bAny = nPushRules + nPlatformRules + nBuffRules + (int)vecRevive.size() + nSwitchRules + nTogetherRules > 0;
	if( !Room.bIntro || bAny != Room.bAny )
	{
		// Only triggers with a condition on a variable are counted, and fired ones are gone
		if( !Room.bIntro || bAny )
		{
			sprintf_s( szText, "Sectors=%d PushRules=%d PlatformRules=%d BuffRules=%d PropRules=%d ReviveRules=%d SwitchRules=%d TogetherRules=%d", (int)Room.dwSectors, nPushRules, nPlatformRules, nBuffRules,
				nPropRules, (int)vecRevive.size(), nSwitchRules, nTogetherRules );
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

	// ---- Monsters that have to die together ----
	if( !vecTogetherUIDs.empty() && Room.vecTogetherUIDs.empty() )
		WarnHuman( NULL, CDnAIBotPartyDirector::Channel_Mechanic, "KillTogether", L"They must die together, leave the weak one!" );
	Room.vecTogetherUIDs = vecTogetherUIDs;
	if( strTogether != Room.strTogether )
	{
		Room.strTogether = strTogether;
		LogStageMechanic( "together", strTogether.empty() ? "End" : "State", strTogether );
	}

	// ---- Switches ----
	if( strSwitch != Room.strSwitch )
	{
		if( !Room.strSwitch.empty() )
		{
			sprintf_s( szText, "Trigger=\"%s\" Sec=%.1f", Room.strSwitch.c_str(), ( dwNow - Room.dwSwitchStart ) * 0.001f );
			LogStageMechanic( "switch", "End", szText );
		}
		Room.strSwitch = strSwitch;
		Room.dwSwitchStart = dwNow;
		Room.bSwitchLate = false;
		Room.mapSwitchClaims.clear();
		if( !strSwitch.empty() )
			WarnHuman( NULL, CDnAIBotPartyDirector::Channel_Mechanic, "Switches", L"We take the switches!" );
	}
	Room.vecSwitchSpots = vecSwitchSpots;
	if( !strSwitch.empty() )
	{
		if( !Room.bSwitchLate && dwNow - Room.dwSwitchStart > SWITCH_GIVE_UP_MS )
		{
			Room.bSwitchLate = true;
			LogStageMechanic( "switch", "GiveUp", DescribeStageMembers( Room, std::vector<int>() ) );
		}
		AssignStageSwitches( Room );
		std::string strState;
		for( size_t i = 0; i < vecSwitchSpots.size(); ++i )
		{
			CDnWorldOperationProp* pProp = FindSwitch( pWorld, vecSwitchSpots[i].prop );
			DWORD dwBot = 0;
			for( std::map<DWORD, int>::const_iterator it = Room.mapSwitchClaims.begin(); it != Room.mapSwitchClaims.end(); ++it )
			{
				if( it->second == vecSwitchSpots[i].prop )
					dwBot = it->first;
			}
			sprintf_s( szText, " %d(%.0f,%.0f ready=%d show=%d bot=%u)", vecSwitchSpots[i].prop, vecSwitchSpots[i].x, vecSwitchSpots[i].z, vecSwitchSpots[i].ready ? 1 : 0,
				( pProp && pProp->IsShow() ) ? 1 : 0, (unsigned int)dwBot );
			strState += szText;
		}
		if( strState != Room.strSwitchState )
		{
			Room.strSwitchState = strState;
			sprintf_s( szText, "Trigger=\"%s\" Sec=%.1f Left:", strSwitch.c_str(), ( dwNow - Room.dwSwitchStart ) * 0.001f );
			LogStageMechanic( "switch", "State", szText + strState );
		}
	}
	else
		Room.strSwitchState.clear();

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

void CDnAIBotController::AssignStageSwitches( BotRoomMechanics& Room )
{
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	std::vector<BotStageMember> vecMembers;
	for( DWORD i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pRoom->GetUserData( i );
		if( !pSess || !pSess->bIsAIBot() || !pSess->GetActorHandle() || pSess->GetActorHandle()->IsDie() )
			continue;
		CDnPlayerActor* pMate = static_cast<CDnPlayerActor*>( pSess->GetActorHandle().GetPointer() );
		const AIBot::RoleType eRole = AIBot::GetJobRole( (BYTE)pMate->GetJobClassID() );
		BotStageMember Member;
		Member.uid = pMate->GetUniqueID();
		Member.bot = true;
		Member.x = pMate->GetPosition()->x;
		Member.z = pMate->GetPosition()->z;
		Member.rank = ( eRole == AIBot::RoleType::Tank ) ? 2 : ( eRole == AIBot::RoleType::Healer ? 1 : 0 );
		const std::map<DWORD, int>::const_iterator itClaim = Room.mapSwitchClaims.find( Member.uid );
		if( itClaim != Room.mapSwitchClaims.end() )
			Member.claim = itClaim->second;
		vecMembers.push_back( Member );
	}
	const std::vector<int> vecProps = BotStageUtil::AssignSwitches( Room.vecSwitchSpots, vecMembers );
	Room.mapSwitchClaims.clear();
	for( size_t i = 0; i < vecMembers.size(); ++i )
	{
		if( vecProps[i] != -1 )
			Room.mapSwitchClaims[vecMembers[i].uid] = vecProps[i];
	}
}

// Goes to a switch and uses it as soon as the click counts
bool CDnAIBotController::ProcessStageSwitch( BotRoomMechanics& Room, LOCAL_TIME LocalTime, float fDelta )
{
	const std::map<DWORD, int>::const_iterator itClaim = Room.mapSwitchClaims.find( m_pActor->GetUniqueID() );
	if( Room.strSwitch.empty() || Room.bSwitchLate || itClaim == Room.mapSwitchClaims.end() )
		return false;
	const int nProp = itClaim->second;
	CDnWorld* pWorld = CDnWorld::GetInstancePtr( m_pActor->GetRoom() );
	CDnWorldOperationProp* pProp = pWorld ? FindSwitch( pWorld, nProp ) : NULL;
	if( !pProp )
		return false;
	bool bReady = false;
	EtVector3 vMiddle( 0.f, 0.f, 0.f );
	for( size_t i = 0; i < Room.vecSwitchSpots.size(); ++i )
	{
		bReady = bReady || ( Room.vecSwitchSpots[i].prop == nProp && Room.vecSwitchSpots[i].ready );
		vMiddle.x += Room.vecSwitchSpots[i].x / Room.vecSwitchSpots.size();
		vMiddle.z += Room.vecSwitchSpots[i].z / Room.vecSwitchSpots.size();
	}

	const EtVector3 vProp = pProp->GetMatEx()->m_vPosition;
	const EtVector3 vBot = *m_pActor->GetPosition();
	const float fRadius = GetPropRadius( pProp->GetMySmartPtr() );
	if( m_nMechanicArea != ( SPOT_SWITCH | nProp ) )
	{
		// In front of it, on the side the bot comes from
		const EtVector3 vFrom = FlatDist( vBot, vProp ) > 50.f ? vBot : vMiddle;
		const float fLen = FlatDist( vFrom, vProp );
		EtVector3 vSpot = vProp;
		if( fLen > 1.f )
			vSpot += EtVector3( vFrom.x - vProp.x, 0.f, vFrom.z - vProp.z ) * ( ( fRadius + 80.f ) / fLen );
		BeginStageSpot( SPOT_SWITCH | nProp, vSpot );
	}
	const bool bInside = FlatDist( vBot, vProp ) <= fRadius + SWITCH_REACH && fabsf( vBot.y - m_vMechanicSpot.y ) < LEVEL_GAP;
	const float fEta = max( 0.f, SWITCH_WALK_SEC - ( timeGetTime() - Room.dwSwitchStart ) * 0.001f );
	HoldStageSpot( "switch", bInside, true, false, fEta, LocalTime, fDelta );

	const bool bEnabled = pProp->IsShow() &&
		std::find( pProp->m_hVecDisableActor.begin(), pProp->m_hVecDisableActor.end(), m_pActor->GetActorHandle() ) == pProp->m_hVecDisableActor.end();
	if( !bInside || !bReady || !bEnabled || m_pActor->IsAir() || m_pActor->IsDown() || timeGetTime() - m_dwSwitchClick < SWITCH_CLICK_MS )
		return true;
	m_dwSwitchClick = timeGetTime();
	FacePosition( vProp );
	char szText[128];
	sprintf_s( szText, "Prop=%d Sec=%.1f Dist=%.0f", nProp, ( timeGetTime() - Room.dwSwitchStart ) * 0.001f, FlatDist( vBot, vProp ) );
	LogStageMechanic( "switch", "Click", szText );
	pProp->OnDispatchMessage( m_pActor->GetUserSession(), eProp::CS_CMDOPERATION, NULL );
	return true;
}

// Finds monsters that shield the party, and skills that only their shield stops
void CDnAIBotController::RefreshStageShelter( BotRoomMechanics& Room )
{
	const DWORD dwNow = timeGetTime();
	if( Room.dwShelterScan != 0 && dwNow - Room.dwShelterScan < SCAN_MS )
		return;
	Room.dwShelterScan = dwNow;
	if( !m_LastScan.bHasAnyEnemy && Room.mapShields.empty() && Room.dwDangerUID == 0 )
		return;

	EtVector3 vBot = *m_pActor->GetPosition();
	DNVector(DnActorHandle) vecActors;
	CDnActor::ScanActor( m_pActor->GetRoom(), vBot, SHELTER_SCAN_RANGE, vecActors );
	std::vector<DnActorHandle> vecCasting;
	char szText[256];
	for( size_t i = 0; i < vecActors.size(); ++i )
	{
		if( !vecActors[i] || !vecActors[i]->IsMonsterActor() || vecActors[i]->IsDie() || !vecActors[i]->IsProcessSkill() || vecActors[i]->GetTeam() == m_pActor->GetTeam() )
			continue;
		CDnMonsterActor* pMon = static_cast<CDnMonsterActor*>( vecActors[i].GetPointer() );
		DnSkillHandle hSkill = pMon->GetProcessSkill();
		if( !hSkill )
			continue;
		vecCasting.push_back( vecActors[i] );
		// What a boss gives everybody is no place to go to
		std::set<int> setBlocked;
		if( pMon->GetGrade() < CDnMonsterState::Boss )
			ReadShield( hSkill.GetPointer(), setBlocked );
		if( setBlocked.empty() )
			continue;
		const DWORD dwUID = pMon->GetUniqueID();
		const bool bNew = Room.mapShields.find( dwUID ) == Room.mapShields.end();
		float fRange = 0.f, fWide = 0.f;
		ReadHits( pMon, fRange, fWide );
		ShieldCaster& Shield = Room.mapShields[dwUID];
		Shield.hActor = vecActors[i];
		Shield.dwSeen = dwNow;
		Shield.fRange = ( fRange > 1.f ) ? fRange : ( bNew ? SHIELD_DEFAULT_RANGE : Shield.fRange );
		Shield.setBlocked.insert( setBlocked.begin(), setBlocked.end() );
		if( bNew )
		{
			const EtVector3 vMon = *pMon->GetPosition();
			sprintf_s( szText, "Monster=%d/%u(%.0f,%.0f) Skill=%d Range=%.0f Blocks=%d..(%d)", pMon->GetMonsterClassID(), (unsigned int)dwUID, vMon.x, vMon.z, hSkill->GetClassID(),
				Shield.fRange, *setBlocked.begin(), (int)setBlocked.size() );
			LogStageMechanic( "shelter", "Shield", szText );
		}
	}
	for( std::map<DWORD, ShieldCaster>::iterator it = Room.mapShields.begin(); it != Room.mapShields.end(); )
	{
		if( !it->second.hActor || it->second.hActor->IsDie() )
			it = Room.mapShields.erase( it );
		else
			++it;
	}

	// ---- Something only a shield stops ----
	DWORD dwDanger = 0;
	int nDanger = 0;
	float fWideSec = -1.f;
	for( size_t i = 0; i < vecCasting.size(); ++i )
	{
		const int nSkill = vecCasting[i]->GetProcessSkill()->GetClassID();
		for( std::map<DWORD, ShieldCaster>::const_iterator it = Room.mapShields.begin(); it != Room.mapShields.end(); ++it )
		{
			if( it->second.setBlocked.find( nSkill ) == it->second.setBlocked.end() )
				continue;
			float fRange = 0.f;
			dwDanger = vecCasting[i]->GetUniqueID();
			nDanger = nSkill;
			ReadHits( static_cast<CDnMonsterActor*>( vecCasting[i].GetPointer() ), fRange, fWideSec );
			break;
		}
		if( dwDanger == Room.dwDangerUID && dwDanger != 0 )
			break;
	}
	if( dwDanger != Room.dwDangerUID || nDanger != Room.nDangerSkill )
	{
		if( Room.dwDangerUID != 0 )
		{
			sprintf_s( szText, "Skill=%d Sec=%.1f ", Room.nDangerSkill, ( dwNow - Room.dwDangerStart ) * 0.001f );
			LogStageMechanic( "shelter", "End", szText + DescribeStageMembers( Room, std::vector<int>() ) );
		}
		Room.dwDangerUID = dwDanger;
		Room.nDangerSkill = nDanger;
		Room.dwDangerStart = dwNow;
		if( dwDanger != 0 )
		{
			std::string strShields;
			for( std::map<DWORD, ShieldCaster>::iterator it = Room.mapShields.begin(); it != Room.mapShields.end(); ++it )
			{
				const EtVector3 vMon = *it->second.hActor->GetPosition();
				sprintf_s( szText, " %u(%.0f,%.0f hp=%d%% range=%.0f up=%d)", (unsigned int)it->first, vMon.x, vMon.z, it->second.hActor->GetHPPercent(), it->second.fRange,
					( it->first != dwDanger && dwNow - it->second.dwSeen < SHIELD_FRESH_MS ) ? 1 : 0 );
				strShields += szText;
			}
			sprintf_s( szText, "Skill=%d Monster=%u Shields:", nDanger, (unsigned int)dwDanger );
			LogStageMechanic( "shelter", "Danger", szText + strShields );
			WarnHuman( NULL, CDnAIBotPartyDirector::Channel_Mechanic, "Shelter", L"Run to a statue nobody has hurt!" );
		}
	}
	Room.fDangerEta = max( 0.f, SHELTER_WALK_SEC - ( dwNow - Room.dwDangerStart ) * 0.001f );
	if( fWideSec >= 0.f )
		Room.fDangerEta = min( Room.fDangerEta, fWideSec );

	// ---- One at a time ----
	std::vector<BotShieldMonster> vecShields;
	std::vector<DWORD> vecUIDs;
	for( std::map<DWORD, ShieldCaster>::iterator it = Room.mapShields.begin(); it != Room.mapShields.end(); ++it )
	{
		// The one that is dying shields nobody and cannot be hurt any more
		if( it->first == Room.dwDangerUID || it->second.hActor->GetMaxHP() <= 0 )
			continue;
		BotShieldMonster Shield;
		Shield.hpRatio = (float)it->second.hActor->GetHP() / (float)it->second.hActor->GetMaxHP();
		Shield.current = it->first == Room.dwShieldFocus;
		Shield.wanted = m_LastScan.hHumanTarget && m_LastScan.hHumanTarget->GetUniqueID() == it->first;
		Shield.distance = FlatDist( *it->second.hActor->GetPosition(), m_LastScan.hHumanLeader ? *m_LastScan.hHumanLeader->GetPosition() : vBot );
		vecShields.push_back( Shield );
		vecUIDs.push_back( it->first );
	}
	const int nFocus = BotStageUtil::PickShieldFocus( vecShields );
	const DWORD dwFocus = nFocus >= 0 ? vecUIDs[nFocus] : 0;
	Room.vecHeldUIDs.clear();
	for( size_t i = 0; i < vecUIDs.size(); ++i )
	{
		if( vecUIDs[i] != dwFocus )
			Room.vecHeldUIDs.push_back( vecUIDs[i] );
	}
	if( dwFocus != Room.dwShieldFocus )
	{
		Room.dwShieldFocus = dwFocus;
		sprintf_s( szText, "Monster=%u HP=%d%% LeftAlone=%d", (unsigned int)dwFocus, nFocus >= 0 ? (int)( vecShields[nFocus].hpRatio * 100.f ) : 0, (int)Room.vecHeldUIDs.size() );
		LogStageMechanic( "shelter", "KillFirst", szText );
	}
}

// Runs into the shield of a monster while a skill is coming that nothing else stops
bool CDnAIBotController::ProcessStageShelter( BotRoomMechanics& Room, LOCAL_TIME LocalTime, float fDelta )
{
	if( Room.dwDangerUID == 0 )
		return false;
	const DWORD dwNow = timeGetTime();
	const EtVector3 vBot = *m_pActor->GetPosition();
	ShieldCaster* pBest = NULL;
	DWORD dwBest = 0;
	float fBest = FLT_MAX;
	for( std::map<DWORD, ShieldCaster>::iterator it = Room.mapShields.begin(); it != Room.mapShields.end(); ++it )
	{
		if( it->first == Room.dwDangerUID || !it->second.hActor || it->second.hActor->IsDie() || dwNow - it->second.dwSeen > SHIELD_FRESH_MS ||
			it->second.setBlocked.find( Room.nDangerSkill ) == it->second.setBlocked.end() )
			continue;
		// Two at the same distance: no running to and fro
		const float fDist = FlatDist( vBot, *it->second.hActor->GetPosition() ) - ( m_nMechanicArea == ( SPOT_SHELTER | (int)( it->first & 0xFFFFFF ) ) ? 300.f : 0.f );
		if( fDist < fBest )
		{
			fBest = fDist;
			pBest = &it->second;
			dwBest = it->first;
		}
	}
	if( !pBest )
		return false;

	const EtVector3 vShield = *pBest->hActor->GetPosition();
	const int nKey = SPOT_SHELTER | (int)( dwBest & 0xFFFFFF );
	if( m_nMechanicArea != nKey )
	{
		const float fLen = FlatDist( vBot, vShield );
		EtVector3 vDir = fLen > 1.f ? EtVector3( ( vBot.x - vShield.x ) / fLen, 0.f, ( vBot.z - vShield.z ) / fLen ) : EtVector3( 0.f, 0.f, 1.f );
		// Side by side instead of all in one spot
		const float fRad = EtToRadian( ( ( m_nBotSlotIndex % 5 ) - 2 ) * 18.f );
		vDir = EtVector3( vDir.x * cosf( fRad ) - vDir.z * sinf( fRad ), 0.f, vDir.x * sinf( fRad ) + vDir.z * cosf( fRad ) );
		const float fStand = max( 60.f, min( pBest->fRange - 150.f, GetActorEffectiveRadius( pBest->hActor.GetPointer() ) + 120.f ) );
		BeginStageSpot( nKey, vShield + vDir * fStand );
	}
	const bool bInside = FlatDist( vBot, vShield ) <= max( 80.f, pBest->fRange - 80.f ) && fabsf( vBot.y - m_vMechanicSpot.y ) < LEVEL_GAP;
	HoldStageSpot( "shelter", bInside, true, true, Room.fDangerEta, LocalTime, fDelta );
	return true;
}

// Statues that shield the party only while nobody has hurt them. The "attack" command goes first.
bool CDnAIBotController::IsStageHeldMonster( CDnMonsterActor* pMon )
{
	CDNGameRoom* pGameRoom = m_pActor->GetGameRoom();
	if( !pGameRoom || !pMon || !PlayerBotsModule::GetActiveConfig().stageMechanics )
		return false;
	const std::shared_ptr<BotRoomMechanics> spRoom = FindRoom( (unsigned int)pGameRoom->GetRoomID(), false );
	if( !spRoom || spRoom->vecHeldUIDs.empty() || timeGetTime() - spRoom->dwLastUse.load() > ROOM_IDLE_MS )
		return false;
	const DWORD dwUID = pMon->GetUniqueID();
	if( m_hForcedAssistTarget && m_hForcedAssistTarget->GetUniqueID() == dwUID )
		return false;
	return std::find( spRoom->vecHeldUIDs.begin(), spRoom->vecHeldUIDs.end(), dwUID ) != spRoom->vecHeldUIDs.end();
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
	if( nArea != m_nMechanicArea )
	{
		SOBB* pObb = pArea->GetOBB();
		EtVector3 vSpot = pObb->Center;
		if( !bAlone )
		{
			// Spread around the middle; the same spots as in DnAIBotAreaGather.cpp
			const std::vector<BotAreaSpot> vecSpots = BotStrategyUtil::OrderAreaSpots( pObb->Extent[0], pObb->Extent[2], 0.f, 0.f, m_nBotSlotIndex );
			if( !vecSpots.empty() )
				vSpot = pObb->Center + pObb->Axis[0] * vecSpots[0].x + pObb->Axis[2] * vecSpots[0].z;
		}
		BeginStageSpot( nArea, vSpot );
	}
	const EtVector3 vBot = *m_pActor->GetPosition();
	const bool bInside = IsWellInside( pArea, vBot ) && fabsf( vBot.y - m_vMechanicSpot.y ) < LEVEL_GAP;
	HoldStageSpot( bAlone ? "platform" : "buff", bInside, bAlone, !bAlone, fEta, LocalTime, fDelta );
}

void CDnAIBotController::BeginStageSpot( int nKey, const EtVector3& vSpot )
{
	ResetStageMechanic();
	m_nMechanicArea = nKey;
	m_vMechanicSpot = vSpot;
	// Areas have no height of their own
	m_vMechanicSpot.y = ( m_LastScan.hHumanLeader && !m_LastScan.hHumanLeader->IsDie() ) ? m_LastScan.hHumanLeader->GetPosition()->y : m_pActor->GetPosition()->y;
	float fY = 0.f;
	m_bMechanicGround = FindSolidGround( m_vMechanicSpot, 200.f, 300.f, fY );
	if( m_bMechanicGround )
		m_vMechanicSpot.y = fY;
	if( m_pActor->IsStay() || m_pActor->IsMove() )
		CancelSprintPassiveIfActive( false );
}

// bHard: the bot has to be there when fEta is over. bHeals: it may cast heals all the time once it is there.
void CDnAIBotController::HoldStageSpot( const char* szKind, bool bInside, bool bHard, bool bHeals, float fEta, LOCAL_TIME LocalTime, float fDelta )
{
	const EtVector3 vBot = *m_pActor->GetPosition();
	if( ( m_pActor->IsAir() || m_pActor->IsDown() ) && ( fEta > 0.6f || !bHard ) )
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
	ctx.inside = bInside;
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
		FreeStuckAction( szKind );
		return;
	}
	ctx.placed = m_nMechanicPlaced;
	ctx.distance = FlatDist( vBot, m_vMechanicSpot );
	ctx.outsideSec = m_fMechanicOutside;
	// A buff area stays open for a while, so there is time to walk
	ctx.etaSec = bHard ? fEta : max( fEta, 3.f - m_fMechanicOutside );
	const BotStageMove eMove = BotStageUtil::DecideMove( ctx );

	m_fMechanicLogTimer -= fDelta;
	if( (int)eMove != m_nMechanicMove || m_fMechanicLogTimer <= 0.f )
	{
		m_nMechanicMove = (int)eMove;
		m_fMechanicLogTimer = 1.f;
		char szText[512];
		sprintf_s( szText, "Area=%d Eta=%.1f Inside=%d Dist=%.0f Linked=%d Stuck=%d Busy=%d Placed=%d Ground=%d Bot=(%.0f,%.0f,%.0f) Spot=(%.0f,%.0f,%.0f) Action=%s",
			m_nMechanicArea & 0xFFFFFF, fEta, ctx.inside ? 1 : 0, ctx.distance, ctx.linked ? 1 : 0, ctx.stuck ? 1 : 0, ctx.busy ? 1 : 0, ctx.placed, m_bMechanicGround ? 1 : 0,
			vBot.x, vBot.y, vBot.z, m_vMechanicSpot.x, m_vMechanicSpot.y, m_vMechanicSpot.z,
			m_pActor->GetCurrentAction() ? m_pActor->GetCurrentAction() : "-" );
		LogStageMechanic( szKind, MoveName( eMove ), szText );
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
	if( eMove == STAGE_MOVE_HOLD && ( fEta > 2.5f || bHeals ) && m_fSkillDelayTimer <= 0.f && m_fDecisionTimer <= 0.f )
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
	RefreshStageShelter( *spRoom );
	const bool bOrdered = HasNonCombatStrategy( NCS_STAY ) || HasNonCombatStrategy( NCS_PASSIVE );
	if( !bOrdered && !spRoom->bPlatforms && ( ProcessStageShelter( *spRoom, LocalTime, fDelta ) || ProcessStageSwitch( *spRoom, LocalTime, fDelta ) ) )
	{
		m_bPushing = false;
		return true;
	}
	if( !spRoom->bAny )
	{
		m_nMechanicArea = -1;
		return false;
	}

	int nArea = -1;
	float fEta = ETA_OVER;
	bool bAlone = false;
	// "bot stay" and "bot passive" are orders of the player
	if( !bOrdered )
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
	if( !spRoom || timeGetTime() - spRoom->dwLastUse.load() > ROOM_IDLE_MS )
		return false;
	if( std::find( spRoom->vecTogetherUIDs.begin(), spRoom->vecTogetherUIDs.end(), pActor->GetUniqueID() ) != spRoom->vecTogetherUIDs.end() )
		return true;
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
	if( !spRoom || timeGetTime() - spRoom->dwLastUse.load() > ROOM_IDLE_MS )
		return 0;
	const DWORD dwUID = pMon->GetUniqueID();
	if( std::find( spRoom->vecTogetherUIDs.begin(), spRoom->vecTogetherUIDs.end(), dwUID ) != spRoom->vecTogetherUIDs.end() )
		return BOSS_PENALTY;
	if( spRoom->vecHelperUIDs.empty() )
		return 0;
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
