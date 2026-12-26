
#include "stdafx.h"
#include "MAAiSkill.h"
#include "DnMonsterActor.h"
#include "DnSkill.h"
#include "DnBlow.h"
#include "MAAiChecker.h"
#include "MAAiScript.h"
#include "MAScanner.h"
#include "DnStateBlow.h"
#if defined( PRE_FIX_67719 )
#include "DNAggroSystem.h"
#endif


#if defined(PRE_ADD_64990)
void MonsterSkillAI::CheckSkillTable(lua_State* pLua, vector<string>& skillTableName)
{
	string tableName = "g_Lua_Skill";
	lua_tinker::table legacySkillTable = lua_tinker::get<lua_tinker::table>(pLua, tableName.c_str());
	if( legacySkillTable.m_obj->m_pointer )
		skillTableName.push_back(tableName);
	else
		skillTableName.push_back("");

	tableName = "g_Lua_Skill_PvE";
	lua_tinker::table SkillTable_PVE = lua_tinker::get<lua_tinker::table>(pLua, tableName.c_str());
	if( SkillTable_PVE.m_obj->m_pointer )
		skillTableName.push_back(tableName);
	else
		skillTableName.push_back("");


	tableName = "g_Lua_Skill_PvP";
	lua_tinker::table SkillTable_PVP = lua_tinker::get<lua_tinker::table>(pLua, tableName.c_str());
	if( SkillTable_PVP.m_obj->m_pointer )
		skillTableName.push_back(tableName);
	else
		skillTableName.push_back("");
}

bool MonsterSkillAI::LoadSkillTable(lua_State* pLua, OUT std::vector<MonsterSkillTable>&	_SkillTable, string& tableName)
{
	// If the skill table exists.
	lua_tinker::table SkillTable = lua_tinker::get<lua_tinker::table>(pLua, tableName.c_str());
	{
		bool bHave = false;
		lua_tinker::table t = SkillTable.get<lua_tinker::table>(1);
		int __nSkillIndex = t.get<int>("skill_index");

		if ( __nSkillIndex == 0 )
		{
			bHave = false;
		}
		else
		{
			bHave = true;
		}

		if ( bHave )
		{
			for ( int j = 1 ; j <= SkillTable.getSize() ; j++ )
			{
				lua_tinker::table LocalT = SkillTable.get<lua_tinker::table>(j);

				int nSkillIndex= LocalT.get<int>("skill_index");
				if ( nSkillIndex == 0 )
					return false;

				MonsterSkillTable _skilltable;

				_skilltable.nSkillIndex		= nSkillIndex;
				_skilltable.nSkillRandomIndex = LocalT.get<int>("skill_random_index");
				_skilltable.iLuaSkillIndex	= (j-1);
				_skilltable.nCooltime		= LocalT.get<int>("cooltime");
				_skilltable.nRangeMin		= LocalT.get<int>("rangemin");
				_skilltable.nRangeMax		= LocalT.get<int>("rangemax");
				_skilltable.nTargetType		= LocalT.get<int>("target");
				_skilltable.nCancelLook		= LocalT.get<int>("cancellook");
				_skilltable.iPriority		= LocalT.get<int>("priority");
#if defined( PRE_FIX_67719 )
				_skilltable.fRandomTarget	= LocalT.get<float>("randomtarget");
				const char* pszRandomTarget = LocalT.get<const char*>("randomtarget");
				if( pszRandomTarget )
				{
					std::string strString(pszRandomTarget);
					std::vector<std::string> vSplit;

					boost::algorithm::split( vSplit, strString, boost::algorithm::is_any_of(",") );

					if( 1 < vSplit.size() )
					{						
						_skilltable.fRandomTarget = (float)atof(vSplit[0].c_str());
						_skilltable.nIgnoreAggroTarget = atoi(vSplit[1].c_str());
					}
				}
#endif				
#if defined( PRE_FIX_68096 )
				if( LocalT.get<const char*>("globalcooltime") )
				{
					_skilltable.iGlobalCoolTimeIndex[0] = LocalT.get<int>("globalcooltime")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex[0] >= 0 );
				}
				else if( LocalT.get<const char*>("globalcooltime1") )
				{
					_skilltable.iGlobalCoolTimeIndex[0] = LocalT.get<int>("globalcooltime1")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex[0] >= 0 );
				}
				
				for( int i=1 ; i<ActionTableCommon::eCommon::MaxGlobalCoolTime ; ++i )
				{
					char szBuf[MAX_PATH];
					sprintf( szBuf, "globalcooltime%d", i+1 );
					_skilltable.iGlobalCoolTimeIndex[i] = LocalT.get<int>(szBuf)-1;					
					if(_skilltable.iGlobalCoolTimeIndex[i] == -1)
						break;						
				}
#else
				if( LocalT.get<const char*>("globalcooltime") )
				{
					_skilltable.iGlobalCoolTimeIndex = LocalT.get<int>("globalcooltime")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex >= 0 );
				}
				else if( LocalT.get<const char*>("globalcooltime1") )
				{
					_skilltable.iGlobalCoolTimeIndex = LocalT.get<int>("globalcooltime1")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex >= 0 );
				}
#endif

				_skilltable.iNextLuaSkillIndex = -1;
				if( LocalT.get<const char*>("next_lua_skill_index") )
					_skilltable.iNextLuaSkillIndex = LocalT.get<int>("next_lua_skill_index");

#if defined (PRE_MOD_AIMULTITARGET)
				_skilltable.nMultipleTarget			= 0;
#else
				_skilltable.bMultipleTarget			= false;
#endif
				_skilltable.iMaxMultipleTargetCount	= 0;
				_skilltable.bIsExceptCannonPlayer	= false;

				const char* pAnyMultipleTarget = LocalT.get<const char*>("anymultipletarget");
				if( pAnyMultipleTarget )
					_skilltable.bIsAnyMultipleTarget = true;

				const char* pTemp = LocalT.get<const char*>( _skilltable.bIsAnyMultipleTarget ? "anymultipletarget" : "multipletarget" );
				if( pTemp )
				{
					std::string					strString( pTemp );
					std::vector<std::string>	vSplit;
					boost::algorithm::split( vSplit, strString, boost::algorithm::is_any_of(",") );

#if defined (PRE_MOD_AIMULTITARGET)
					_skilltable.nMultipleTarget = boost::lexical_cast<int>(vSplit[0]);

					if( vSplit.size() > 1 )
						_skilltable.iMaxMultipleTargetCount = boost::lexical_cast<int>(vSplit[1]);

					if( vSplit.size() > 2 )
					{
						if( stricmp( vSplit[2].c_str(), "exceptcannon" ) == 0 )
							_skilltable.bIsExceptCannonPlayer = true;
					}

					if (vSplit.size() > 3)
						_skilltable.nSummonerTarget = boost::lexical_cast<int>(vSplit[3]);	

#else // #if defined (PRE_MOD_AIMULTITARGET)
					_skilltable.bMultipleTarget = boost::lexical_cast<int>(vSplit[0]) ? true : false;

					if( vSplit.size() == 2 )
					{
						_skilltable.iMaxMultipleTargetCount = boost::lexical_cast<int>(vSplit[1]);
					}
					else if( vSplit.size() == 3 )
					{
						if( stricmp( vSplit[2].c_str(), "exceptcannon" ) == 0 )
							_skilltable.bIsExceptCannonPlayer = true;
					}
#endif // #if defined (PRE_MOD_AIMULTITARGET)
				}

				// LoadChekcer
				_skilltable.pMAAiCheckerManager = new CMAAiSkillCheckerManager();
				if( !_skilltable.pMAAiCheckerManager->bLoadChecker( LocalT ) )
				{
					delete _skilltable.pMAAiCheckerManager;
					return false;
				}

				_SkillTable.push_back(_skilltable);
			}
		}
	}

	return true;
}
#endif // PRE_ADD_64990

bool MonsterSkillAI::LoadSkillTable(lua_State* pLua, OUT std::vector<MonsterSkillTable>&	_SkillTable)
{
//	bool bHave = false;

	// If the skill table exists.
	lua_tinker::table SkillTable = lua_tinker::get<lua_tinker::table>(pLua, "g_Lua_Skill");
	{
		bool bHave = false;
		lua_tinker::table t = SkillTable.get<lua_tinker::table>(1);
		int __nSkillIndex = t.get<int>("skill_index");

		if ( __nSkillIndex == 0 )
		{
			bHave = false;
		}
		else
		{
			bHave = true;
		}

		if ( bHave )
		{
			for ( int j = 1 ; j <= SkillTable.getSize() ; j++ )
			{
				lua_tinker::table LocalT = SkillTable.get<lua_tinker::table>(j);

				int nSkillIndex= LocalT.get<int>("skill_index");
				if ( nSkillIndex == 0 )
					return false;

				MonsterSkillTable _skilltable;

				_skilltable.nSkillIndex		= nSkillIndex;
				_skilltable.nSkillRandomIndex = LocalT.get<int>("skill_random_index");
				_skilltable.iLuaSkillIndex	= (j-1);
				_skilltable.nCooltime		= LocalT.get<int>("cooltime");
				_skilltable.nRangeMin		= LocalT.get<int>("rangemin");
				_skilltable.nRangeMax		= LocalT.get<int>("rangemax");
				_skilltable.nTargetType		= LocalT.get<int>("target");
				_skilltable.nCancelLook		= LocalT.get<int>("cancellook");
				_skilltable.iPriority		= LocalT.get<int>("priority");
#if defined( PRE_FIX_67719 )
				_skilltable.fRandomTarget	= LocalT.get<float>("randomtarget");
				const char* pszRandomTarget = LocalT.get<const char*>("randomtarget");
				if( pszRandomTarget )
				{
					std::string strString(pszRandomTarget);
					std::vector<std::string> vSplit;

					boost::algorithm::split( vSplit, strString, boost::algorithm::is_any_of(",") );

					if( 1 < vSplit.size() )
					{
						_skilltable.fRandomTarget = (float)atof(vSplit[0].c_str());
						_skilltable.nIgnoreAggroTarget = atoi(vSplit[1].c_str());
					}
				}
#endif

#if defined( PRE_FIX_68096 )
				if( LocalT.get<const char*>("globalcooltime") )
				{
					_skilltable.iGlobalCoolTimeIndex[0] = LocalT.get<int>("globalcooltime")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex[0] >= 0 );
				}
				else if( LocalT.get<const char*>("globalcooltime1") )
				{
					_skilltable.iGlobalCoolTimeIndex[0] = LocalT.get<int>("globalcooltime1")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex[0] >= 0 );
				}

				for( int i=1 ; i<ActionTableCommon::eCommon::MaxGlobalCoolTime ; ++i )
				{
					char szBuf[MAX_PATH];
					sprintf( szBuf, "globalcooltime%d", i+1 );
					_skilltable.iGlobalCoolTimeIndex[i] = LocalT.get<int>(szBuf)-1;					
					if(_skilltable.iGlobalCoolTimeIndex[i] == -1)
						break;						
				}
#else
				if( LocalT.get<const char*>("globalcooltime") )
				{
					_skilltable.iGlobalCoolTimeIndex = LocalT.get<int>("globalcooltime")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex >= 0 );
				}
				else if( LocalT.get<const char*>("globalcooltime1") )
				{
					_skilltable.iGlobalCoolTimeIndex = LocalT.get<int>("globalcooltime1")-1;
					_ASSERT( _skilltable.iGlobalCoolTimeIndex >= 0 );
				}
#endif

				_skilltable.iNextLuaSkillIndex = -1;
				if( LocalT.get<const char*>("next_lua_skill_index") )
					_skilltable.iNextLuaSkillIndex = LocalT.get<int>("next_lua_skill_index");

#if defined (PRE_MOD_AIMULTITARGET)
				_skilltable.nMultipleTarget			= 0;
#else
				_skilltable.bMultipleTarget			= false;
#endif
				_skilltable.iMaxMultipleTargetCount	= 0;
				_skilltable.bIsExceptCannonPlayer	= false;

				const char* pAnyMultipleTarget = LocalT.get<const char*>("anymultipletarget");
				if( pAnyMultipleTarget )
					_skilltable.bIsAnyMultipleTarget = true;

				const char* pTemp = LocalT.get<const char*>( _skilltable.bIsAnyMultipleTarget ? "anymultipletarget" : "multipletarget" );
				if( pTemp )
				{
					std::string					strString( pTemp );
					std::vector<std::string>	vSplit;
					boost::algorithm::split( vSplit, strString, boost::algorithm::is_any_of(",") );

#if defined (PRE_MOD_AIMULTITARGET)
					_skilltable.nMultipleTarget = boost::lexical_cast<int>(vSplit[0]);

					if( vSplit.size() > 1 )
						_skilltable.iMaxMultipleTargetCount = boost::lexical_cast<int>(vSplit[1]);

					if( vSplit.size() > 2 )
					{
						if( stricmp( vSplit[2].c_str(), "exceptcannon" ) == 0 )
							_skilltable.bIsExceptCannonPlayer = true;
					}

					if (vSplit.size() > 3)
						_skilltable.nSummonerTarget = boost::lexical_cast<int>(vSplit[3]);	

#else // #if defined (PRE_MOD_AIMULTITARGET)
					_skilltable.bMultipleTarget = boost::lexical_cast<int>(vSplit[0]) ? true : false;

					if( vSplit.size() == 2 )
					{
						_skilltable.iMaxMultipleTargetCount = boost::lexical_cast<int>(vSplit[1]);
					}
					else if( vSplit.size() == 3 )
					{
						if( stricmp( vSplit[2].c_str(), "exceptcannon" ) == 0 )
							_skilltable.bIsExceptCannonPlayer = true;
					}
#endif // #if defined (PRE_MOD_AIMULTITARGET)
				}

				// LoadChekcer
				_skilltable.pMAAiCheckerManager = new CMAAiSkillCheckerManager();
				if( !_skilltable.pMAAiCheckerManager->bLoadChecker( LocalT ) )
				{
					delete _skilltable.pMAAiCheckerManager;
					return false;
				}

				_SkillTable.push_back(_skilltable);
			}
		}
	}

	return true;
}

static bool LoadRandomSkillGroupFromTable( lua_tinker::table& groupTable, OUT MonsterRandomSkillGroup& outGroup )
{
	if( !groupTable.m_obj || !groupTable.m_obj->validate() )
		return true;

	const int nEntryCount = groupTable.getSize();
	for( int k = 1; k <= nEntryCount; ++k )
	{
		lua_tinker::table entryTable = groupTable.get<lua_tinker::table>( k );
		if( !entryTable.m_obj || !entryTable.m_obj->validate() )
			continue;

		int nSkillIndex = entryTable.get<int>( "skill_index" );
		if( nSkillIndex <= 0 )
			continue;

		MonsterRandomSkillEntry entry;
		entry.nSkillIndex = nSkillIndex;
		entry.nRate = entryTable.get<int>( "rate" );
		if( entry.nRate <= 0 )
			entry.nRate = 1;

		if( entryTable.get<const char*>( "next_lua_skill_index" ) )
			entry.iNextLuaSkillIndex = entryTable.get<int>( "next_lua_skill_index" );

		// Load optional per-entry condition checkers (td, notusedskill, usedskill, etc.).
		// Use CMAAiActionCheckerManager so 'rate' stays a selection weight rather than an independent coin flip.
		if( entryTable.get<const char*>( "td" ) ||
			entryTable.get<const char*>( "notusedskill" ) ||
			entryTable.get<const char*>( "usedskill" ) ||
			entryTable.get<const char*>( "selfhppercent" ) ||
			entryTable.get<const char*>( "selfhppercentrange" ) ||
			entryTable.get<const char*>( "hppercent" ) ||
			entryTable.get<const char*>( "custom_state1" ) ||
			entryTable.get<const char*>( "blowcheck" ) ||
			entryTable.get<const char*>( "noblowcheck" ) ||
			entryTable.get<const char*>( "globalcooltime" ) ||
			entryTable.get<const char*>( "globalcooltime1" ) )
		{
			entry.pMAAiCheckerManager = new CMAAiActionCheckerManager();
			if( !entry.pMAAiCheckerManager->bLoadChecker( entryTable ) )
			{
				delete entry.pMAAiCheckerManager;
				entry.pMAAiCheckerManager = NULL;
				return false;
			}
		}

		outGroup.push_back( entry );
	}

	return true;
}

bool MonsterSkillAI::LoadRandomSkillTable( lua_State* pLua, OUT std::vector<MonsterRandomSkillGroup>& RandomSkillTable )
{
	RandomSkillTable.clear();

	lua_tinker::table rootTable = lua_tinker::get<lua_tinker::table>( pLua, "g_Lua_RandomSkill" );
	if( !rootTable.m_obj || !rootTable.m_obj->validate() )
		return true;

	const int nRootSize = rootTable.getSize();
	if( nRootSize <= 0 )
		return true;

	lua_tinker::table first = rootTable.get<lua_tinker::table>( 1 );
	if( !first.m_obj || !first.m_obj->validate() )
		return true;

	// Shape 1: flat single group { { skill_index = ..., rate = ... }, ... }
	if( first.get<int>( "skill_index" ) > 0 )
	{
		MonsterRandomSkillGroup group;
		if( !LoadRandomSkillGroupFromTable( rootTable, group ) )
			return false;
		RandomSkillTable.push_back( group );
		return true;
	}

	// Distinguish 2-level { { { skill_index=... }, ... }, ... } vs standard 3-level { { { { skill_index=... }, ... }, ... } }
	lua_tinker::table second = first.get<lua_tinker::table>( 1 );
	bool bTwoLevel = ( second.m_obj && second.m_obj->validate() && second.get<int>( "skill_index" ) > 0 );

	lua_tinker::table groupContainer = bTwoLevel ? rootTable : first;
	if( !groupContainer.m_obj || !groupContainer.m_obj->validate() )
		return true;

	const int nGroupCount = groupContainer.getSize();
	for( int g = 1; g <= nGroupCount; ++g )
	{
		lua_tinker::table groupTable = groupContainer.get<lua_tinker::table>( g );
		MonsterRandomSkillGroup group;
		if( !LoadRandomSkillGroupFromTable( groupTable, group ) )
		{
			for( UINT r = 0; r < RandomSkillTable.size(); ++r )
			{
				for( UINT c = 0; c < RandomSkillTable[r].size(); ++c )
					SAFE_DELETE( RandomSkillTable[r][c].pMAAiCheckerManager );
			}
			for( UINT c = 0; c < group.size(); ++c )
				SAFE_DELETE( group[c].pMAAiCheckerManager );
			RandomSkillTable.clear();
			return false;
		}
		RandomSkillTable.push_back( group );
	}

	return true;
}

void MonsterSkillAI::Initialize(std::vector<MonsterSkillTable>* pSkilltable, DnActorHandle hActor, std::vector<MonsterRandomSkillGroup>* pRandomSkillTable)
{
	m_pSkillTable		= pSkilltable;
	m_pRandomSkillTable	= pRandomSkillTable;
	m_hActor			= hActor;
	if( m_hActor )
		m_pMonsterActor = static_cast<CDnMonsterActor*>(m_hActor.GetPointer());
	m_CoolTime.Clear();

	m_mSkillTable.clear();
	for( UINT i=0 ; i<m_pSkillTable->size() ; ++i )
	{
		MonsterSkillTable& table = m_pSkillTable->at(i);
		m_mSkillTable.insert( std::make_pair(table.nSkillIndex,i) );
	}

	DN_ASSERT( m_pMonsterActor != NULL, "m_pMonsterActor cannot be NULL!" );
}

void MonsterSkillAI::Process( LOCAL_TIME LocalTime, float fDelta )
{
}

bool MonsterSkillAI::ScanActor(float fMinDist, float fMaxDist, int nTargetType, OUT DNVector(DnActorHandle)& ActorList)
{
	switch( nTargetType )
	{
		case MonsterSkillTable::SAMETEAM:			// Same team
		{
			GetMAScanner().Scan( MAScanner::eType::MonsterSkillSameTeam, m_hActor, fMinDist, fMaxDist, ActorList );
			break;
		}
		case MonsterSkillTable::OPPONENTTEAM:		// Opposing team
		{
			GetMAScanner().Scan( MAScanner::eType::MonsterSkillOpponentTeam, m_hActor, fMinDist, fMaxDist, ActorList );
			break;
		}
		case MonsterSkillTable::SAMETEAM_EXPECTME:   // Same team excluding self
		{
			GetMAScanner().Scan( MAScanner::eType::MonsterSkillSameTeamExpectMe, m_hActor, fMinDist, fMaxDist, ActorList );
			break;
		}
		default:
		{
			_DANGER_POINT();
			break;
		}
	}

	return !ActorList.empty();
}

void MonsterSkillAI::AddWaitOrderCount( DnActorHandle hActor, int iSkillID )
{
	if( !hActor || !hActor->IsMonsterActor() )
		return;
	CDnMonsterActor* pMonster = static_cast<CDnMonsterActor*>(hActor.GetPointer());
	pMonster->AddWaitOrderCount( iSkillID );
}

void MonsterSkillAI::DelWaitOrderCount( DnActorHandle hActor, int iSkillID )
{
	if( !hActor || !hActor->IsMonsterActor() )
		return;
	CDnMonsterActor* pMonster = static_cast<CDnMonsterActor*>(hActor.GetPointer());
	pMonster->DelWaitOrderCount( iSkillID );
}

bool MonsterSkillAI::UseSkill( int iArrayIndex/*=-1*/ )
{
	m_iNextLuaSkillIndex = -1;

	///////////////////////////////////////////////////////////////////////////////////////////////////////////
	// Please apply an additional effect to monsters on top of the current skill effect that disables MP-consuming skills.

	// Effect applied to monsters
	// Restrict actions whose STATE is Attack in ActionTool during this time.
	// When using a skill, this is called instead of CDnMonsterActor::CmdAction(), and inside the skill 
	// Since actions are set via SetActionQueue(), both CDnMonsterActor::CmdAction() and here must be blocked.
	// Re-adding the routine. :( -Hanki.
	if( m_hActor && m_hActor->GetStateBlow() )
	{
		if( m_hActor->GetStateBlow()->IsApplied( STATE_BLOW::BLOW_078 ) )
			return false;
	}
	///////////////////////////////////////////////////////////////////////////////////////////////////////////

	DWORD dwTime = timeGetTime();

	DNVector(_UsableSkill) UsableSkill;

	for ( int i = 0 ; i < (int)m_pSkillTable->size() ; i++ )
	{
		if( iArrayIndex >= 0 )
		{
			if( i != iArrayIndex )
				continue;
		}

		MonsterSkillTable& table = m_pSkillTable->at(i);

		bool bUseRandomGroup = ( table.nSkillRandomIndex > 0 &&
								 m_pRandomSkillTable != NULL &&
								 table.nSkillRandomIndex <= (int)m_pRandomSkillTable->size() &&
								 !m_pRandomSkillTable->at( table.nSkillRandomIndex - 1 ).empty() );

		if( bUseRandomGroup )
		{
			// Cooldown is tracked on the parent g_Lua_Skill row's skill_index
			if( m_CoolTime.Update( table.nSkillIndex, dwTime ) )
				continue;

			bool bIgnoreRate	= false;
			bool bAnnounceSkill = table.pMAAiCheckerManager->bIsAnnounceSkill();
			if( iArrayIndex >= 0 || bAnnounceSkill == true )
				bIgnoreRate = true;
			table.pMAAiCheckerManager->IgnoreRateChecker( bIgnoreRate );

			if( !_bIsActorChecker(table) )
				continue;

			// Pre-filter random candidates before TargetCheck so we do not mutate aggro when none are usable
			const MonsterRandomSkillGroup& group = m_pRandomSkillTable->at( table.nSkillRandomIndex - 1 );
			std::vector<const MonsterRandomSkillEntry*> vActorEligible;
			vActorEligible.reserve( group.size() );
			for( UINT c = 0; c < group.size(); ++c )
			{
				const MonsterRandomSkillEntry& cand = group[c];
				DnSkillHandle hCandSkill = m_hActor->FindSkill( cand.nSkillIndex );
				if( !hCandSkill )
					continue;
				if( hCandSkill->GetCoolTime() > 0.0f )
					continue;
				if( m_hActor->IsLimitAction( hCandSkill ) )
					continue;
				if( cand.pMAAiCheckerManager && !cand.pMAAiCheckerManager->bIsActorChecker( m_hActor, table.iLuaSkillIndex ) )
					continue;
				vActorEligible.push_back( &cand );
			}

			if( vActorEligible.empty() )
				continue;

			DnActorHandle hTargetActor;
			if( TargetCheck( i, DnSkillHandle(), hTargetActor ) == false )
				continue;

			std::vector<const MonsterRandomSkillEntry*> vFinalEligible;
			vFinalEligible.reserve( vActorEligible.size() );
			int nTotalRate = 0;
			for( UINT c = 0; c < vActorEligible.size(); ++c )
			{
				const MonsterRandomSkillEntry* pCand = vActorEligible[c];
				if( pCand->pMAAiCheckerManager && !pCand->pMAAiCheckerManager->bIsTargetActorChecker( m_hActor, hTargetActor ) )
					continue;
				vFinalEligible.push_back( pCand );
				nTotalRate += ( pCand->nRate > 0 ? pCand->nRate : 1 );
			}

			if( vFinalEligible.empty() || nTotalRate <= 0 )
				continue;

			int nRoll = _rand( m_hActor->GetRoom() ) % nTotalRate;
			const MonsterRandomSkillEntry* pChosen = vFinalEligible.back();
			int nAccum = 0;
			for( UINT c = 0; c < vFinalEligible.size(); ++c )
			{
				nAccum += ( vFinalEligible[c]->nRate > 0 ? vFinalEligible[c]->nRate : 1 );
				if( nRoll < nAccum )
				{
					pChosen = vFinalEligible[c];
					break;
				}
			}

			_UsableSkill _us;
			_us.nTableIdx			= i;
			_us.nSkillID			= pChosen->nSkillIndex;
			_us.iNextLuaSkillIndex	= ( pChosen->iNextLuaSkillIndex >= 0 ) ? pChosen->iNextLuaSkillIndex : table.iNextLuaSkillIndex;
			_us.hTargetActor		= hTargetActor;
			UsableSkill.push_back( _us );

			if( bAnnounceSkill )
				break;
		}
		else
		{
			// Check if skill exists
			DnSkillHandle hSkill =  m_hActor->FindSkill(table.nSkillIndex);
			if ( !hSkill )
				continue;

			// Whether the skill is usable.
			if ( hSkill->GetCoolTime() > 0.0f )
				continue;

			// If cooldown still remains 
			if( m_CoolTime.Update( table.nSkillIndex, dwTime ) )
			{
				//g_Log.LogA( "SKILL:%d is on cooldown.\r\n", table.nSkillIndex );
				continue;
			}

			/*
Skills with an assigned ArrayIndex do not perform rate check.
			*/
			bool bIgnoreRate	= false;
			bool bAnnounceSkill = table.pMAAiCheckerManager->bIsAnnounceSkill();
			if( iArrayIndex >= 0 || bAnnounceSkill == true )
				bIgnoreRate = true;
			table.pMAAiCheckerManager->IgnoreRateChecker( bIgnoreRate );

			if( !_bIsActorChecker(table) )
				continue;

			if( m_hActor->IsLimitAction( hSkill ) )
				continue;

			DnActorHandle hTargetActor; 
			if ( TargetCheck(i, hSkill, hTargetActor) == false )
			{
				continue;
			}
			else
			{
				_UsableSkill _us;
				_us.nTableIdx			= i ;
				_us.nSkillID			= table.nSkillIndex;
				_us.iNextLuaSkillIndex	= table.iNextLuaSkillIndex;
				_us.hTargetActor		= hTargetActor;
				UsableSkill.push_back(_us);

				if( bAnnounceSkill )
					break;
			}
		}
	}

	if ( UsableSkill.empty() )
	{
		return false;
	}
	else
	{
		int iPriorityIdx = -1;
		int iPriorityVal = 0;
		for( UINT i=0 ; i<UsableSkill.size() ; ++i )
		{
			const MonsterSkillTable& table = m_pSkillTable->at(UsableSkill[i].nTableIdx);
			if( table.iPriority > 0 && iPriorityVal < table.iPriority )
			{
				iPriorityIdx = i;
				iPriorityVal = table.iPriority;
			}
		}

		_UsableSkill us;
		if( iPriorityIdx >= 0 )
		{
			us = UsableSkill[iPriorityIdx];
		}
		else
		{
			us = UsableSkill[_rand(m_hActor->GetRoom())%UsableSkill.size()];
		}

		MonsterSkillTable& table = m_pSkillTable->at(us.nTableIdx);
		if ( table.nCancelLook == 1 )
		{
			//if ( m_hActor->GetLookTarget() )
			{
				m_hActor->ResetMove();
				m_hActor->ResetLook();
				m_hActor->CmdLook(CDnActor::Identity(), false);

			}
		}
		else
		{
			if( m_pMonsterActor->GetAggroTarget() != us.hTargetActor 
#ifdef PRE_ADD_AURA_FOR_MONSTER
				&& table.nTargetType != MonsterSkillTable::_TargetType::SAMETEAM // Skills used on allies do not change aggro. Ex> Aura-type skills.
#endif
				) 
			{
				m_pMonsterActor->GetAIBase()->ChangeTarget( us.hTargetActor );
			}

			/*
			if ( m_hActor->GetLookTarget() != us.hTargetActor )
			{
				m_hActor->CmdLook(us.hTargetActor);
				
				// Set target if it is a skill used on an ally.
				if( m_hActor->GetTeam() == us.hTargetActor->GetTeam() )
				{
					CDnMonsterActor* pMonster = static_cast<CDnMonsterActor*>(m_hActor.GetPointer());
					pMonster->GetAIBase()->ChangeTarget( us.hTargetActor );
				}
			}
			*/
		}

#if defined(PRE_FIX_64312)
		if (table.pMAAiCheckerManager)
		{
			std::vector<CMAAiActorChecker*>& checkerList = table.pMAAiCheckerManager->GetActorCheckerList();

			std::vector<CMAAiActorChecker*>::iterator iter = checkerList.begin();
			std::vector<CMAAiActorChecker*>::iterator endIter = checkerList.end();

			int nMasterSkillID = -1;

			for (; iter != endIter; ++iter)
			{
				CMAAiActorChecker* pChecker = *iter;
				if (pChecker)
				{
					CMAAiActorSkillToggleChecker* pSkillToggleChecker = dynamic_cast<CMAAiActorSkillToggleChecker*>(pChecker);
					if (pSkillToggleChecker)
					{
						nMasterSkillID = pSkillToggleChecker->GetSkillID();
					}
					else
					{
						CMAAiActorPassiveSkillChecker* pPassiveSkillChecker = dynamic_cast<CMAAiActorPassiveSkillChecker*>(pChecker);
						if (pPassiveSkillChecker)
						{
							nMasterSkillID = pPassiveSkillChecker->GetSkillID();
						}
					}
					
				}
			}

			if (nMasterSkillID != -1)
			{
				DnSkillHandle hMonsterSkill = m_hActor->FindSkill(us.nSkillID);
				DnSkillHandle hMasterBaseSkill;
				DnSkillHandle hMonsterExSkill;

				DnActorHandle hMasterActor = m_pMonsterActor->GetSummonerPlayerActor();
				if (hMasterActor)
					hMasterBaseSkill = hMasterActor->FindSkill(nMasterSkillID);
				
				if (hMasterBaseSkill)
					hMonsterExSkill = hMasterBaseSkill->GetSummonMonsterEnchangeSkill();

				if (hMonsterSkill && hMonsterExSkill)
				{
					//Send packet to client to apply skill.
					m_pMonsterActor->SendApplySummonMonsterExSkill(hMonsterSkill->GetClassID(), hMonsterSkill->GetLevel(), hMonsterSkill->GetSelectedLevelDataType(), 
																	hMasterActor->GetUniqueID(), hMasterBaseSkill->GetClassID());
					hMonsterSkill->ApplySummonMonsterEnchantSkill(hMonsterExSkill);
				}
			}
		}
#endif // PRE_FIX_64312

		CDnSkill::UsingResult eResult = m_hActor->UseSkill(us.nSkillID,true,false,m_pSkillTable->at(us.nTableIdx).iLuaSkillIndex );
		if ( CDnSkill::UsingResult::Success == eResult )
		{
			DelWaitOrderCount( m_hActor, us.nSkillID );
			if( us.nSkillID != table.nSkillIndex )
				DelWaitOrderCount( m_hActor, table.nSkillIndex );
			m_CoolTime.AddCoolTime( table.nSkillIndex, dwTime+table.nCooltime );
#if defined( PRE_FIX_68096 )
			for( int i=0 ; i<ActionTableCommon::eCommon::MaxGlobalCoolTime ; ++i )
			{
				if( table.iGlobalCoolTimeIndex[i] >= 0 )
				{
					if( table.iGlobalCoolTimeIndex[i] < static_cast<int>(static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase())->GetScriptData().m_AIGlobalCoolTime.size()) )
						static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase())->m_GlobalCoolTime.AddCoolTime( table.iGlobalCoolTimeIndex[i], dwTime+static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase())->GetScriptData().m_AIGlobalCoolTime[table.iGlobalCoolTimeIndex[i]].dwCoolTime );
					else
						_ASSERT(0);
				}
			}
#else
			if( table.iGlobalCoolTimeIndex >= 0 )
			{
				if( table.iGlobalCoolTimeIndex < static_cast<int>(static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase())->GetScriptData().m_AIGlobalCoolTime.size()) )
					static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase())->m_GlobalCoolTime.AddCoolTime( table.iGlobalCoolTimeIndex, dwTime+static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase())->GetScriptData().m_AIGlobalCoolTime[table.iGlobalCoolTimeIndex].dwCoolTime );
				else
					_ASSERT(0);
			}
#endif

			//g_Log.LogA( "SKILL:%d used!!!\r\n", table.nSkillIndex );

			MAAiScript* pMAAiScript = static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase());
			
			DN_ASSERT( pMAAiScript != NULL, "pMAAiScript == NULL" );
			DN_ASSERT( m_pSkillTable->size() > static_cast<size_t>(us.nTableIdx), "m_pSkillTable.size() > us.nTableIdx" );

			pMAAiScript->m_cMultipleTarget.SetMultipleTargetSkill( &m_pSkillTable->at(us.nTableIdx) );
			// Remember the next skill index to execute (random skill entry overrides parent row when specified)
			m_iNextLuaSkillIndex = us.iNextLuaSkillIndex;

#if defined( PRE_ADD_ACADEMIC )
			DnSkillHandle hSkill =  m_hActor->FindSkill(us.nSkillID);
			// Consume player MP
			if( hSkill && hSkill->GetSummonerDecreaseSP() && m_hActor->IsMonsterActor() )
			{
				CDnMonsterActor* pMonster = static_cast<CDnMonsterActor*>(m_hActor.GetPointer());
				DnActorHandle hSummoner = pMonster->GetSummonerPlayerActor();
				if( hSummoner )
				{
					int iSP = hSummoner->GetSP()-hSkill->GetSummonerDecreaseSP();
					if( iSP < 0 )
						iSP = 0;
					hSummoner->CmdRefreshHPSP( hSummoner->GetHP(), iSP );
				}
			}
#endif // #if defined( PRE_ADD_ACADEMIC )

			return true;
		}
	}

	return false;
}

bool MonsterSkillAI::_bIsActorChecker( const MonsterSkillTable& table )
{
	return table.pMAAiCheckerManager->bIsActorChecker( m_hActor, table.iLuaSkillIndex );
}

void MonsterSkillAI::_bIsTargetActorChecker( MonsterSkillTable& table, DNVector(DnActorHandle)& SelectedList )
{
	for( DNVector(DnActorHandle)::iterator itor=SelectedList.begin() ; itor!=SelectedList.end() ; )
	{
		bool bErase = true;
		if( table.pMAAiCheckerManager->bIsTargetActorChecker( m_hActor, *itor ) )
			bErase = false;
	
		if( bErase == true )
			itor = SelectedList.erase( itor );
		else
			++itor;
	}
}

bool MonsterSkillAI::TargetCheck(int nSkillTableID, DnSkillHandle hSkill, OUT DnActorHandle& hTargetActor)
{
	if ( !m_pSkillTable || nSkillTableID >= (int)m_pSkillTable->size() )
		return false;

	hTargetActor = CDnActor::Identity();
	MonsterSkillTable& table = m_pSkillTable->at(nSkillTableID);

	DNVector(DnActorHandle)	ScanList;

	// SelfPercent
	switch(table.nTargetType)
	{
		case MonsterSkillTable::SELF:
		{
			hTargetActor = m_hActor;
			return true;
		}
		case MonsterSkillTable::OPPONENTTEAM:
		{
			hTargetActor =  m_pMonsterActor->GetAggroTarget();
			if( !hTargetActor )
				return false;
#if defined( PRE_FIX_67719 )
			if( table.fRandomTarget > 0.f )
			{				
				if( !_SelectRandomTarget( table ) && table.nIgnoreAggroTarget == 1 )
					return false;
				else
					hTargetActor =  m_pMonsterActor->GetAggroTarget();
				if( !hTargetActor )
					return false;
			}			
#endif			
			// Distance check
			if( !MAAiScript::bIsTargetDistance( m_hActor, hTargetActor, table.nRangeMin, table.nRangeMax ) )
				return false;

			ScanList.push_back( hTargetActor );
			break;
		}
		case MonsterSkillTable::SAMETEAM:
		{
			ScanActor((float)table.nRangeMin, (float)table.nRangeMax, table.nTargetType, ScanList );
			break;
		}
		case MonsterSkillTable::SAMETEAM_EXPECTME:
		{
			ScanActor((float)table.nRangeMin, (float)table.nRangeMax, table.nTargetType, ScanList );
			break;
		}
	}

	// Check TargetActor
	_bIsTargetActorChecker( table, ScanList );

	if( !ScanList.empty() )
	{
		hTargetActor = ScanList[_rand(m_hActor->GetRoom())%ScanList.size()];
		return true;
	}

	return false;
}

#if defined( PRE_FIX_67719 )
bool MonsterSkillAI::_SelectRandomTarget( MonsterSkillTable& table )
{
	if( table.fRandomTarget == 0.f )
		return false;

	if(!m_pMonsterActor)
		return false;

	DNVector(DnActorHandle) vTarget;
	MAAiScript* pMAAiScript = static_cast<MAAiScript*>(m_pMonsterActor->GetAIBase());	
	
	if(!pMAAiScript)
		return false;

	pMAAiScript->GetTargetDistance( table.nRangeMin, table.nRangeMax, vTarget );
	if( vTarget.empty() )
		return false;

	DnActorHandle hPrevTarget = pMAAiScript->GetTarget();

	size_t uiRand = _rand(m_hActor->GetRoom())%vTarget.size();

	if( !table.pMAAiCheckerManager->bIsTargetActorChecker( m_hActor, vTarget[uiRand] ) )
		return false;

	pMAAiScript->ChangeTarget( vTarget[uiRand] );

	if( table.fRandomTarget > 0.f )
	{
		CDNAggroSystem* pAggroSystem = m_hActor->GetAggroSystem();
		CDNAggroSystem::AggroStruct* pPrevStruct = pAggroSystem->GetAggroStruct( hPrevTarget );
		if( pPrevStruct )
		{
			CDNAggroSystem::AggroStruct* pStruct = pAggroSystem->GetAggroStruct( vTarget[uiRand] );
			if( pStruct )
			{
				pStruct->iAggro = static_cast<int>(pPrevStruct->iAggro * table.fRandomTarget);
				return true;
			}
		}
	}
	return false;
}
#endif