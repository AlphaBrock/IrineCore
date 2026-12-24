#pragma once

#include <vector>

class CDNUserSession;
class CDNGameRoom;

namespace Irine
{
	namespace Modules
	{
		struct PlayerBotsConfig;
	}
}

namespace AIBot
{
	enum class RoleType
	{
		Tank = 0,
		Healer,
		IceStacker,
		Support,
		Dps,
	};

	struct BotJobSpec
	{
		BYTE cSecondJob;
		BYTE cFirstJob;
		BYTE cBaseClass;
		RoleType Role;
		char cMainWeaponType;
		char cSubWeaponType;
		const WCHAR* pDefaultName;
	};

	struct HumanBuildProfile
	{
		int   nLevel;
		int   nEquippedNormalCount;
		int   nEquippedAccessoryCount;
		float fAvgRank;
		float fAvgItemLevel;
		float fAvgEnchant;
		bool  bHasPotentials;
		int   nCashCostumeCount;
		bool  bHasCashCostumes;
		int   nEnhGlyphCount;
		int   nSkillGlyphCount;
		bool  bHasSpecialGlyph;
		int   nCashGlyphCount;
		int   nDragonGlyphCount;
		int   nMaxGlyphRank;
		int   nTalismanCount;
		int   nMaxTalismanRank;
		float fSkillRankRatio;
		// Exact build, used when cfg.strictPlayerMatch is set
		unsigned int uOptionSlotMask;		// EQUIP_* slots whose item has an option / a potential
		unsigned int uPotentialSlotMask;
		unsigned int uCashSlotMask;			// CASHEQUIP_* slots in use
		int   nMaxCashRank;
		float fAvgGlyphRank;
		int   nGlyphOptionCount;

		HumanBuildProfile()
			: nLevel( 1 )
			, nEquippedNormalCount( 0 )
			, nEquippedAccessoryCount( 0 )
			, fAvgRank( 1.0f )
			, fAvgItemLevel( 1.0f )
			, fAvgEnchant( 0.0f )
			, bHasPotentials( false )
			, nCashCostumeCount( 0 )
			, bHasCashCostumes( false )
			, nEnhGlyphCount( 0 )
			, nSkillGlyphCount( 0 )
			, bHasSpecialGlyph( false )
			, nCashGlyphCount( 0 )
			, nDragonGlyphCount( 0 )
			, nMaxGlyphRank( 2 )
			, nTalismanCount( 0 )
			, nMaxTalismanRank( 2 )
			, fSkillRankRatio( 0.85f )
			, uOptionSlotMask( 0 )
			, uPotentialSlotMask( 0 )
			, uCashSlotMask( 0 )
			, nMaxCashRank( 0 )
			, fAvgGlyphRank( 0.f )
			, nGlyphOptionCount( 0 )
		{}
	};

	RoleType GetJobRole( BYTE cJobID );
	const BotJobSpec* FindJobSpec( BYTE cJobID );

	void AnalyzeHumanBuildProfile( CDNUserSession* pHuman, HumanBuildProfile& outProfile );
	void SelectSquadSpecs( const std::vector<BYTE>& vecHumanJobs, int nBotCount, int nTargetLevel, std::vector<const BotJobSpec*>& outSpecs );
	// PvP: random distinct classes, at most one healer per team and none in a 1v1
	void SelectPvPSpecs( int nBotsTeamA, int nBotsTeamB, int nPerTeam, int nJobTier, unsigned int uSeed, std::vector<const BotJobSpec*>& outTeamA, std::vector<const BotJobSpec*>& outTeamB );
	bool PopulateBotSession( CDNUserSession* pBotSession, const BotJobSpec* pSpec, int nBotSlotIndex, const HumanBuildProfile& humanProfile );
	bool PopulateBotSession( CDNUserSession* pBotSession, const BotJobSpec* pSpec, int nBotSlotIndex, const HumanBuildProfile& humanProfile, const Irine::Modules::PlayerBotsConfig& cfg );
	bool PopulateBotSession( CDNUserSession* pBotSession, const BotJobSpec* pSpec, int nBotSlotIndex, int nTargetLevel = 60 );
}
