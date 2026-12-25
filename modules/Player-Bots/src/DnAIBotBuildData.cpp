#include "stdafx.h"
#include "DnAIBotBuildData.h"
#include "PlayerBotsModule.h"
#include "DNUserSession.h"
#include "DNGameRoom.h"
#include "DNPvPGameRoom.h"
#include "DNUserItem.h"
#include "DNGameDataManager.h"
#include "DnTableDB.h"
#include "DnParts.h"
#include "DnWeapon.h"
#include "DnGlyph.h"
#include "DnSkill.h"
#include "DnWorld.h"
#include "TaskManager.h"
#include "DnGameTask.h"
#include "DnActor.h"
#include "DnPlayerActor.h"
#include "Log.h"

#include <map>
#include <functional>
#include <set>
#include <algorithm>
#include <cmath>

extern CDNGameDataManager* g_pDataManager;

namespace AIBot
{
	using Irine::Modules::PlayerBotsConfig;
	using Irine::Modules::PlayerBotsModule;
	namespace BotUtil = Irine::Modules::BotStrategyUtil;

	static const BotJobSpec g_BotJobSpecs[] =
	{
		// Core Tank
		{ 41, 20, 4, RoleType::Tank,       CDnWeapon::Flail,     CDnWeapon::Shield,   L"Bot_Guardian"  },
		{ 26, 12, 1, RoleType::Tank,       CDnWeapon::Hammer,    CDnWeapon::Gauntlet, L"Bot_Destroyer" },
		// Core Healer / Cure
		{ 43, 22, 4, RoleType::Healer,     CDnWeapon::Wand,      CDnWeapon::Shield,   L"Bot_Saint"     },
		{ 51, 49, 5, RoleType::Healer,     CDnWeapon::BubbleGun, CDnWeapon::Glove,    L"Bot_Physician" },
		// Core Ice Stacker
		{ 36, 17, 3, RoleType::IceStacker, CDnWeapon::Staff,     CDnWeapon::Orb,      L"Bot_Elestra"   },
		// Core Buffers / Support
		{ 32, 15, 2, RoleType::Support,    CDnWeapon::SmallBow,  CDnWeapon::Arrow,    L"Bot_Windwlkr"  },
		{ 59, 57, 6, RoleType::Support,    CDnWeapon::Chakram,   CDnWeapon::Charm,    L"Bot_SpirDncr"  },
		{ 37, 18, 3, RoleType::Support,    CDnWeapon::Staff,     CDnWeapon::Book,     L"Bot_Smasher"   },
		{ 38, 18, 3, RoleType::Support,    CDnWeapon::Staff,     CDnWeapon::Puppet,   L"Bot_Majesty"   },
		{ 56, 54, 6, RoleType::Support,    CDnWeapon::Fan,       CDnWeapon::Charm,    L"Bot_SoulEater" },
		// Core DPS
		{ 48, 46, 5, RoleType::Dps,        CDnWeapon::Cannon,    CDnWeapon::Glove,    L"Bot_GearMstr"  },
		{ 44, 22, 4, RoleType::Dps,        CDnWeapon::Wand,      CDnWeapon::Shield,   L"Bot_Inquis"    },
		{ 24, 11, 1, RoleType::Dps,        CDnWeapon::Sword,     CDnWeapon::Gauntlet, L"Bot_Moonlord"  },
		{ 29, 14, 2, RoleType::Dps,        CDnWeapon::BigBow,    CDnWeapon::Arrow,    L"Bot_Sniper"    },
		{ 35, 17, 3, RoleType::Dps,        CDnWeapon::Staff,     CDnWeapon::Orb,      L"Bot_Saleana"   },
		{ 47, 46, 5, RoleType::Dps,        CDnWeapon::Cannon,    CDnWeapon::Glove,    L"Bot_ShootStr"  },
		{ 23, 11, 1, RoleType::Dps,        CDnWeapon::Sword,     CDnWeapon::Gauntlet, L"Bot_Gladiator" },
		{ 25, 12, 1, RoleType::Dps,        CDnWeapon::Axe,       CDnWeapon::Gauntlet, L"Bot_Barbarian" },
		{ 42, 20, 4, RoleType::Dps,        CDnWeapon::Mace,      CDnWeapon::Shield,   L"Bot_Crusader"  },
		{ 30, 14, 2, RoleType::Dps,        CDnWeapon::CrossBow,  CDnWeapon::Arrow,    L"Bot_Artillery" },
		{ 31, 15, 2, RoleType::Dps,        CDnWeapon::SmallBow,  CDnWeapon::Arrow,    L"Bot_Tempest"   },
		{ 50, 49, 5, RoleType::Dps,        CDnWeapon::BubbleGun, CDnWeapon::Glove,    L"Bot_Adept"     },
		{ 55, 54, 6, RoleType::Dps,        CDnWeapon::Fan,       CDnWeapon::Charm,    L"Bot_DarkSumnr" },
		{ 58, 57, 6, RoleType::Dps,        CDnWeapon::Chakram,   CDnWeapon::Charm,    L"Bot_BladeDncr" },
	};

	const BotJobSpec* FindJobSpec(BYTE cJobID)
	{
		for (size_t i = 0; i < _countof(g_BotJobSpecs); ++i)
		{
			if (g_BotJobSpecs[i].cSecondJob == cJobID || g_BotJobSpecs[i].cFirstJob == cJobID)
				return &g_BotJobSpecs[i];
		}
		for (size_t i = 0; i < _countof(g_BotJobSpecs); ++i)
		{
			if (g_BotJobSpecs[i].cBaseClass == cJobID)
				return &g_BotJobSpecs[i];
		}
		return NULL;
	}

	RoleType GetJobRole(BYTE cJobID)
	{
		// Base classes (Lv 1-14) map cleanly to natural party roles
		switch (cJobID)
		{
		case 4: return RoleType::Healer;     // Base Cleric (Heal + Shield Tanking)
		case 1: return RoleType::Tank;       // Base Warrior (Frontline Bruiser/Tank)
		case 3: return RoleType::IceStacker; // Base Sorceress (Control / AoE)
		case 2: return RoleType::Dps;        // Base Archer (Ranged DPS)
		case 5: return RoleType::Support;    // Base Academic (Summon/Support)
		case 6: return RoleType::Support;    // Base Kali (Support/DPS)
		default: break;
		}
		const BotJobSpec* pSpec = FindJobSpec(cJobID);
		return pSpec ? pSpec->Role : RoleType::Dps;
	}

	void AnalyzeHumanBuildProfile(CDNUserSession* pHuman, HumanBuildProfile& outProfile)
	{
		outProfile = HumanBuildProfile();
		if (!pHuman || !g_pDataManager)
			return;

		int nLv = (int)pHuman->GetLevel();
		if (nLv < 1) nLv = 1;
		if (nLv > IRINE_LEVEL_CAP) nLv = IRINE_LEVEL_CAP;
		outProfile.nLevel = nLv;

		CDNUserItem* pUserItem = pHuman->GetItem();
		if (pUserItem)
		{
			static const int kInspectSlots[] = {
				EQUIP_HELMET, EQUIP_BODY, EQUIP_LEG, EQUIP_HAND, EQUIP_FOOT,
				EQUIP_NECKLACE, EQUIP_EARRING, EQUIP_RING1, EQUIP_RING2,
				EQUIP_WEAPON1, EQUIP_WEAPON2
			};

			double dRankSum = 0.0;
			double dItemLvSum = 0.0;
			double dEnchantSum = 0.0;
			double dWeightSum = 0.0;

			for (size_t i = 0; i < _countof(kInspectSlots); ++i)
			{
				int nSlot = kInspectSlots[i];
				const TItem* pEquip = pUserItem->GetEquip(nSlot);
				if (!pEquip || pEquip->nItemID <= 0)
					continue;

				const TItemData* pItemData = g_pDataManager->GetItemData(pEquip->nItemID);
				if (!pItemData)
					continue;

				// Weight weapons slightly higher than accessories just like real GearScore evaluation
				double dWeight = (nSlot == EQUIP_WEAPON1 || nSlot == EQUIP_WEAPON2) ? 1.8 : 1.0;
				int nRank = (int)pItemData->cRank;
				if (nRank < ITEMRANK_D) nRank = ITEMRANK_D;
				if (nRank > ITEMRANK_SS) nRank = ITEMRANK_SS;

				dRankSum += (double)nRank * dWeight;
				dItemLvSum += (double)pItemData->cLevelLimit * dWeight;
				dEnchantSum += (double)pEquip->cLevel * dWeight;
				dWeightSum += dWeight;
				++outProfile.nEquippedNormalCount;

				if (nSlot >= EQUIP_NECKLACE && nSlot <= EQUIP_RING2)
					++outProfile.nEquippedAccessoryCount;
				if (pEquip->cOption > 0 || pEquip->cPotential > 0)
					outProfile.bHasPotentials = true;
				if (pEquip->cOption > 0)
					outProfile.uOptionSlotMask |= 1U << nSlot;
				if (pEquip->cPotential > 0)
					outProfile.uPotentialSlotMask |= 1U << nSlot;
			}

			if (dWeightSum > 0.0)
			{
				outProfile.fAvgRank = (float)(dRankSum / dWeightSum);
				outProfile.fAvgItemLevel = (float)(dItemLvSum / dWeightSum);
				outProfile.fAvgEnchant = (float)(dEnchantSum / dWeightSum);
			}
			else
			{
				outProfile.fAvgRank = (float)BotUtil::ComputeBaselineGearRankForLevel(nLv);
				outProfile.fAvgItemLevel = (float)nLv;
				outProfile.fAvgEnchant = 0.0f;
			}

			// Inspect Cash Costumes & Cash Accessories
			for (int s = 0; s < CASHEQUIPMAX; ++s)
			{
				const TItem* pCash = pUserItem->GetCashEquip(s);
				if (pCash && pCash->nItemID > 0)
				{
					++outProfile.nCashCostumeCount;
					outProfile.uCashSlotMask |= 1U << s;
					const TItemData* pCashData = g_pDataManager->GetItemData(pCash->nItemID);
					if (pCashData && pCashData->cRank > outProfile.nMaxCashRank)
						outProfile.nMaxCashRank = pCashData->cRank;
				}
			}
			outProfile.bHasCashCostumes = (outProfile.nCashCostumeCount >= 2);

			// Inspect Heraldries (Glyphs)
			int nMaxGlyphRank = ITEMRANK_D;
			int nGlyphCount = 0;
			int nGlyphRankSum = 0;
			for (int g = 0; g < GLYPHMAX; ++g)
			{
				const TItem* pGlyph = pUserItem->GetGlyph(g);
				if (!pGlyph || pGlyph->nItemID <= 0)
					continue;
				const TItemData* pGData = g_pDataManager->GetItemData(pGlyph->nItemID);
				if (pGData && pGData->cRank > nMaxGlyphRank)
					nMaxGlyphRank = pGData->cRank;
				if (pGData)
				{
					++nGlyphCount;
					nGlyphRankSum += pGData->cRank;
				}
				if (pGlyph->cOption > 0 || pGlyph->cPotential > 0)
					++outProfile.nGlyphOptionCount;

				if (g >= GLYPH_ENCHANT1 && g <= GLYPH_ENCHANT8)
					++outProfile.nEnhGlyphCount;
				else if (g >= GLYPH_SKILL1 && g <= GLYPH_SKILL4)
					++outProfile.nSkillGlyphCount;
				else if (g == GLYPH_SPECIALSKILL)
					outProfile.bHasSpecialGlyph = true;
				else if (g >= GLYPH_CASH1 && g <= GLYPH_CASH3)
					++outProfile.nCashGlyphCount;
#if defined(PRE_ADD_DRAGON_FELLOWSHIP_GLYPH)
				else if (g >= GLYPH_DRAGON1 && g <= GLYPH_DRAGON4)
					++outProfile.nDragonGlyphCount;
#endif
			}
			outProfile.nMaxGlyphRank = nMaxGlyphRank;
			outProfile.fAvgGlyphRank = (nGlyphCount > 0) ? (float)nGlyphRankSum / (float)nGlyphCount : 0.f;

#if defined(PRE_ADD_TALISMAN_SYSTEM) && IRINE_FEATURE_TALISMAN_GAMEPLAY
			int nMaxTaliRank = ITEMRANK_D;
			for (int t = 0; t < TALISMAN_MAX; ++t)
			{
				const TItem* pTali = pUserItem->GetTalisman(t);
				if (!pTali || pTali->nItemID <= 0)
					continue;
				++outProfile.nTalismanCount;
				const TItemData* pTData = g_pDataManager->GetItemData(pTali->nItemID);
				if (pTData && pTData->cRank > nMaxTaliRank)
					nMaxTaliRank = pTData->cRank;
			}
			outProfile.nMaxTalismanRank = nMaxTaliRank;
#endif
		}

		// Inspect Human Skill Investment Ratio so bot skills match player progression cleanly
		const TSkillGroup* pHumanSkills = pHuman->GetSkillData();
		if (pHumanSkills)
		{
			double dRatioSum = 0.0;
			int nRatioCount = 0;
			for (int i = 0; i < SKILLMAX; ++i)
			{
				const TSkill& sk = pHumanSkills->SkillList[i];
				if (sk.nSkillID <= 0 || sk.cSkillLevel == 0)
					continue;
				TSkillData* pSkData = g_pDataManager->GetSkillData(sk.nSkillID);
				if (!pSkData || pSkData->nMaxLevel <= 0)
					continue;

				int nMaxAtLv = 1;
				for (size_t l = 0; l < pSkData->vLevelDataList.size(); ++l)
				{
					const TSkillLevelData& lvData = pSkData->vLevelDataList[l];
					if (lvData.cLevelLimit <= nLv && lvData.cSkillLevel <= pSkData->nMaxLevel && lvData.cSkillLevel > nMaxAtLv)
						nMaxAtLv = lvData.cSkillLevel;
				}
				if (nMaxAtLv > 1)
				{
					double r = (double)sk.cSkillLevel / (double)nMaxAtLv;
					if (r > 1.0) r = 1.0;
					dRatioSum += r;
					++nRatioCount;
				}
			}
			if (nRatioCount >= 2)
			{
				float fAvg = (float)(dRatioSum / (double)nRatioCount);
				if (fAvg < 0.45f) fAvg = 0.45f;
				if (fAvg > 1.0f)  fAvg = 1.0f;
				outProfile.fSkillRankRatio = fAvg;
			}
		}
	}

	void SelectSquadSpecs(const std::vector<BYTE>& vecHumanJobs, int nBotCount, int nTargetLevel, std::vector<const BotJobSpec*>& outSpecs)
	{
		outSpecs.clear();
		if (nBotCount <= 0)
			return;

		const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
		const int nJobTier = BotUtil::ResolveUnlockedJobTier(nTargetLevel, cfg.unlockJobByLevel);

		std::set<BYTE> usedKeys;
		auto getJobKey = [nJobTier](const BotJobSpec* pSpec) -> BYTE {
			if (!pSpec) return 0;
			if (nJobTier == 0) return pSpec->cBaseClass;
			if (nJobTier == 1) return pSpec->cFirstJob;
			return pSpec->cSecondJob;
		};

		bool bHasTank = false, bHasHealer = false, bHasIceStacker = false;
		for (size_t h = 0; h < vecHumanJobs.size(); ++h)
		{
			const RoleType humanRole = GetJobRole(vecHumanJobs[h]);
			bHasTank = bHasTank || humanRole == RoleType::Tank;
			bHasHealer = bHasHealer || humanRole == RoleType::Healer;
			bHasIceStacker = bHasIceStacker || humanRole == RoleType::IceStacker;
			if (const BotJobSpec* pHumanSpec = FindJobSpec(vecHumanJobs[h]))
				usedKeys.insert(getJobKey(pHumanSpec));
		}

		auto tryAddJob = [&](BYTE cSecondJob, bool bStrictDistinctKey) -> bool {
			if ((int)outSpecs.size() >= nBotCount)
				return false;
			for (size_t i = 0; i < _countof(g_BotJobSpecs); ++i)
			{
				if (g_BotJobSpecs[i].cSecondJob == cSecondJob)
				{
					BYTE key = getJobKey(&g_BotJobSpecs[i]);
					if (bStrictDistinctKey && usedKeys.count(key))
						return false;
					usedKeys.insert(key);
					outSpecs.push_back(&g_BotJobSpecs[i]);
					return true;
				}
			}
			return false;
		};

		// Balanced party core:
		// 1) Tank (Guardian/Paladin or Destroyer/Mercenary)
		// 2) Healer (Saint/Priest or Physician/Alchemist)
		// 3) Control/IceStacker (Elestra/Elemental Lord)
		// 4) Support/Buff + DPS mix
		if (nJobTier == 0)
		{
			// Low-level Base Class party (Lv 1-14): pick distinct iconic base classes!
			// Cleric (43 -> Heal+Shield), Sorceress (36 -> AoE/Freeze), Archer (29 -> Ranged), Warrior (26 -> Tank), Academic (51 -> Support), Kali (59 -> Support)
			static const BYTE kBaseClassPriority[] = { 43, 36, 29, 26, 51, 59 };
			for (size_t i = 0; i < _countof(kBaseClassPriority) && (int)outSpecs.size() < nBotCount; ++i)
				tryAddJob(kBaseClassPriority[i], true);
		}
		else
		{
			if (!bHasTank)
			{
				if (!tryAddJob(41, true)) // Guardian / Paladin
					tryAddJob(26, true);  // Destroyer / Mercenary
			}
			if (!bHasHealer)
			{
				if (!tryAddJob(43, true)) // Saint / Priest
					tryAddJob(51, true);  // Physician / Alchemist
			}
			if (!bHasIceStacker)
			{
				tryAddJob(36, true); // Elestra / Elemental Lord
			}
		}

		static const BYTE kMetaPriority[] = {
			51, // Physician
			32, // Windwalker
			59, // Spirit Dancer
			48, // GearMaster
			37, // Smasher
			44, // Inquisitor
			24, // Moonlord
			29, // Sniper
			35, // Saleana
			26, // Destroyer
			47, // Shooting Star
			55, // Dark Summoner
			23, // Gladiator
			25, // Barbarian
			42, // Crusader
			30, // Artillery
			31, // Tempest
			50, // Adept
			56, // Soul Eater
			38, // Majesty
			58, // Blade Dancer
			41, // Guardian
			43, // Saint
			36, // Elestra
		};

		for (size_t i = 0; i < _countof(kMetaPriority) && (int)outSpecs.size() < nBotCount; ++i)
			tryAddJob(kMetaPriority[i], true);

		// Relax distinct-key constraint only if party size exceeds distinct base classes (e.g. 7 bots at Lv < 15)
		for (size_t i = 0; i < _countof(kMetaPriority) && (int)outSpecs.size() < nBotCount; ++i)
			tryAddJob(kMetaPriority[i], false);

		while ((int)outSpecs.size() < nBotCount)
			outSpecs.push_back(&g_BotJobSpecs[(int)outSpecs.size() % _countof(g_BotJobSpecs)]);
	}

	void SelectPvPSpecs(int nBotsTeamA, int nBotsTeamB, int nPerTeam, int nJobTier, unsigned int uSeed, std::vector<const BotJobSpec*>& outTeamA, std::vector<const BotJobSpec*>& outTeamB)
	{
		outTeamA.clear();
		outTeamB.clear();

		std::vector<const BotJobSpec*> pool;
		auto refillPool = [&]() {
			pool.clear();
			for (size_t i = 0; i < _countof(g_BotJobSpecs); ++i)
				pool.push_back(&g_BotJobSpecs[i]);
			for (size_t i = pool.size(); i > 1; --i)
			{
				uSeed = uSeed * 1664525U + 1013904223U;
				std::swap(pool[i - 1], pool[(uSeed >> 16) % i]);
			}
		};
		refillPool();

		const int nMaxHealersPerTeam = (nPerTeam <= 1) ? 0 : max(1, nPerTeam / 5);
		std::set<BYTE> usedKeys;
		auto pick = [&](std::vector<const BotJobSpec*>& team) -> bool {
			int nHealers = 0;
			for (size_t i = 0; i < team.size(); ++i)
			{
				if (team[i]->Role == RoleType::Healer)
					++nHealers;
			}

			for (int attempt = 0; attempt < 2; ++attempt)
			{
				if (pool.empty())
				{
					usedKeys.clear();
					refillPool();
				}
				// The second pass allows a repeated class (only six exist before the first job change)
				for (int pass = 0; pass < 2; ++pass)
				{
					for (size_t i = 0; i < pool.size(); ++i)
					{
						const BotJobSpec* pSpec = pool[i];
						const BYTE key = (nJobTier == 0) ? pSpec->cBaseClass : ((nJobTier == 1) ? pSpec->cFirstJob : pSpec->cSecondJob);
						if (pass == 0 && usedKeys.count(key))
							continue;
						if (pSpec->Role == RoleType::Healer && nHealers >= nMaxHealersPerTeam)
							continue;
						usedKeys.insert(key);
						team.push_back(pSpec);
						pool.erase(pool.begin() + i);
						return true;
					}
				}
				// Remaining pool entries were all healers; refill once so 32-player Guild War never stops early
				pool.clear();
			}
			return false;
		};

		while ((int)outTeamA.size() < nBotsTeamA || (int)outTeamB.size() < nBotsTeamB)
		{
			bool bPicked = false;
			if ((int)outTeamA.size() < nBotsTeamA)
				bPicked = pick(outTeamA) || bPicked;
			if ((int)outTeamB.size() < nBotsTeamB)
				bPicked = pick(outTeamB) || bPicked;
			if (!bPicked)
				break;
		}
	}

	namespace
	{
		bool ParseJobListMatchForTier(const TItemData* pItem, const BotJobSpec* pSpec, int nJobTier)
		{
			if (!pItem || !pSpec)
				return false;
			if (pItem->nNeedJobClassList.empty())
				return true;
			for (size_t i = 0; i < pItem->nNeedJobClassList.size(); ++i)
			{
				int j = pItem->nNeedJobClassList[i];
				if (j == 0 || j == pSpec->cBaseClass)
					return true;
				if (nJobTier >= 1 && j == pSpec->cFirstJob)
					return true;
				if (nJobTier >= 2 && j == pSpec->cSecondJob)
					return true;
			}
			return false;
		}

		int MapPartsEnumToEquipSlot(int nParts)
		{
			switch (nParts)
			{
			case CDnParts::Helmet:   return EQUIP_HELMET;
			case CDnParts::Body:     return EQUIP_BODY;
			case CDnParts::Leg:      return EQUIP_LEG;
			case CDnParts::Hand:     return EQUIP_HAND;
			case CDnParts::Foot:     return EQUIP_FOOT;
			case CDnParts::Necklace: return EQUIP_NECKLACE;
			case CDnParts::Earring:  return EQUIP_EARRING;
			case CDnParts::Ring:     return EQUIP_RING1;
			case CDnParts::Ring2:    return EQUIP_RING2;
			default:                 return -1;
			}
		}

		int MapPartsEnumToCashSlot(int nParts)
		{
			switch (nParts)
			{
			case CDnParts::CashHelmet:   return CASHEQUIP_HELMET;
			case CDnParts::CashBody:     return CASHEQUIP_BODY;
			case CDnParts::CashLeg:      return CASHEQUIP_LEG;
			case CDnParts::CashHand:     return CASHEQUIP_HAND;
			case CDnParts::CashFoot:     return CASHEQUIP_FOOT;
			case CDnParts::CashNecklace: return CASHEQUIP_NECKLACE;
			case CDnParts::CashEarring:  return CASHEQUIP_EARRING;
			case CDnParts::CashRing:     return CASHEQUIP_RING1;
			case CDnParts::CashRing2:    return CASHEQUIP_RING2;
			case CDnParts::CashWing:     return CASHEQUIP_WING;
			case CDnParts::CashTail:     return CASHEQUIP_TAIL;
			case CDnParts::CashFaceDeco: return CASHEQUIP_FACEDECO;
			case CDnParts::CashFairy:    return CASHEQUIP_FAIRY;
			default:                     return -1;
			}
		}

		bool DoesCashSlotRequireBodySkin(int nCashSlot)
		{
			switch (nCashSlot)
			{
			case CASHEQUIP_HELMET:
			case CASHEQUIP_BODY:
			case CASHEQUIP_LEG:
			case CASHEQUIP_HAND:
			case CASHEQUIP_FOOT:
			case CASHEQUIP_WING:
			case CASHEQUIP_TAIL:
				return true;
			default:
				return false;
			}
		}

		DWORD PackColorR10G10B10(DWORD dwSource, float fIntensity)
		{
			int nR = (int)(fIntensity * LOBYTE(HIWORD(dwSource)));
			int nG = (int)(fIntensity * HIBYTE(LOWORD(dwSource)));
			int nB = (int)(fIntensity * LOBYTE(LOWORD(dwSource)));
			if (nR < 0) nR = 0; else if (nR > 1023) nR = 1023;
			if (nG < 0) nG = 0; else if (nG > 1023) nG = 1023;
			if (nB < 0) nB = 0; else if (nB > 1023) nB = 1023;
			return (DWORD)((nR << 20) | (nG << 10) | nB);
		}

		struct ClassAppearancePool
		{
			int nDefaultBody;
			int nDefaultLeg;
			int nDefaultHand;
			int nDefaultFoot;
			std::vector<int> vecFaces;
			std::vector<int> vecHairs;
			std::vector<DWORD> vecHairColors;
			std::vector<DWORD> vecEyeColors;
			std::vector<DWORD> vecSkinColors;

			ClassAppearancePool()
				: nDefaultBody(0), nDefaultLeg(0), nDefaultHand(0), nDefaultFoot(0)
			{}
		};

		struct EquipCandidate
		{
			int nItemID;
			int nRank;
			int nSetItemID;
			int nLevelLimit;
		};

		struct CashCandidate
		{
			int nItemID;
			char cEquipType;
			int nSetItemID;
		};

		class CBotCatalog
		{
		public:
			static CBotCatalog& GetInstance()
			{
				static CBotCatalog s_Instance;
				s_Instance.EnsureInitialized();
				return s_Instance;
			}

			const ClassAppearancePool* GetAppearancePool(BYTE cBaseClass) const
			{
				if (cBaseClass < 1 || cBaseClass > 10)
					return NULL;
				return &m_AppearancePool[cBaseClass];
			}

			// Balanced level- and rank-synced equipment picker (covers Lv 1..60, ITEMRANK_D..ITEMRANK_SS)
			int PickBalancedGear(
				const BotJobSpec* pSpec,
				int nJobTier,
				int nEquipSlot,
				char cPreferredWeaponType,
				int nTargetLevel,
				int nTargetRank,
				int nMinRank,
				int nMaxRank,
				bool bRandomTieBreak,
				int nExcludeItemID = 0) const
			{
				if (!pSpec || nEquipSlot < 0 || nEquipSlot >= EQUIPMAX)
					return 0;

				const int nSearchSlot = (nEquipSlot == EQUIP_RING2) ? EQUIP_RING1 : nEquipSlot;
				const std::vector<EquipCandidate>& pool = m_GearPool[nSearchSlot];

				int nBestScore = -9999999;
				std::vector<int> bestIDs;

				for (size_t i = 0; i < pool.size(); ++i)
				{
					const EquipCandidate& cand = pool[i];
					if (nExcludeItemID > 0 && cand.nItemID == nExcludeItemID)
						continue;
					if (cand.nLevelLimit > nTargetLevel)
						continue;
					if (cand.nRank < nMinRank || cand.nRank > nMaxRank)
						continue;

					const TItemData* pItem = g_pDataManager->GetItemData(cand.nItemID);
					if (!ParseJobListMatchForTier(pItem, pSpec, nJobTier))
						continue;

					if (nSearchSlot == EQUIP_WEAPON1 || nSearchSlot == EQUIP_WEAPON2)
					{
						TWeaponData* pWeap = g_pDataManager->GetWeaponData(cand.nItemID);
						if (!pWeap)
							continue;
					}

					// Score by closeness to target level (prefer highest level <= nTargetLevel)
					// AND closeness to target rank (penalize over-tiering more than matching!)
					int nLevelGap = nTargetLevel - cand.nLevelLimit;
					int nRankDiff = abs(cand.nRank - nTargetRank);

					int nScore = 50000 - (nLevelGap * 420) - (nRankDiff * 3400);
					if (cand.nRank > nTargetRank)
						nScore -= (cand.nRank - nTargetRank) * 1800; // Never silently out-tier the human player

					// Prefer set items gently when available at same tier/level
					if (cand.nSetItemID > 0 && nTargetRank >= ITEMRANK_B)
						nScore += 180;

					if (nSearchSlot == EQUIP_WEAPON1 || nSearchSlot == EQUIP_WEAPON2)
					{
						TWeaponData* pWeap = g_pDataManager->GetWeaponData(cand.nItemID);
						if (pWeap && cPreferredWeaponType >= 0 && pWeap->cEquipType == cPreferredWeaponType)
							nScore += 2200;
					}

					if (nScore > nBestScore)
					{
						nBestScore = nScore;
						bestIDs.clear();
						bestIDs.push_back(cand.nItemID);
					}
					else if (nScore == nBestScore)
					{
						bestIDs.push_back(cand.nItemID);
					}
				}

				if (bestIDs.empty())
				{
					if (nExcludeItemID > 0)
						return PickBalancedGear(pSpec, nJobTier, nEquipSlot, cPreferredWeaponType, nTargetLevel, nTargetRank, nMinRank, nMaxRank, bRandomTieBreak, 0);
					// Relax rank bounds if no item exists at that exact rank for this low level bracket
					if (nMinRank > ITEMRANK_D || nMaxRank < ITEMRANK_SS)
						return PickBalancedGear(pSpec, nJobTier, nEquipSlot, cPreferredWeaponType, nTargetLevel, nTargetRank, ITEMRANK_D, ITEMRANK_SS, bRandomTieBreak, 0);
					return 0;
				}
				return bestIDs[bRandomTieBreak ? (rand() % (int)bestIDs.size()) : 0];
			}

			int PickRandomCashSetID(const BotJobSpec* pSpec) const
			{
				if (!pSpec || pSpec->cBaseClass < 1 || pSpec->cBaseClass > 10)
					return 0;
				const std::vector<int>& sets = m_CompleteCashSets[pSpec->cBaseClass];
				if (sets.empty())
					return 0;
				return sets[rand() % (int)sets.size()];
			}

			int PickRandomCashPart(const BotJobSpec* pSpec, int nJobTier, int nCashSlot, int nPreferredSetID = 0, int nExcludeItemID = 0) const
			{
				if (!pSpec || pSpec->cBaseClass < 1 || pSpec->cBaseClass > 10)
					return 0;
				const int nSearchSlot = (nCashSlot == CASHEQUIP_RING2) ? CASHEQUIP_RING1 : nCashSlot;
				const std::vector<CashCandidate>& pool = m_CashPartsPool[pSpec->cBaseClass][nSearchSlot];
				if (pool.empty())
					return 0;

				std::vector<int> setMatches;
				std::vector<int> anyMatches;
				for (size_t i = 0; i < pool.size(); ++i)
				{
					if (nExcludeItemID > 0 && pool[i].nItemID == nExcludeItemID)
						continue;
					const TItemData* pItem = g_pDataManager->GetItemData(pool[i].nItemID);
					if (!ParseJobListMatchForTier(pItem, pSpec, nJobTier))
						continue;
					anyMatches.push_back(pool[i].nItemID);
					if (nPreferredSetID > 0 && pool[i].nSetItemID == nPreferredSetID)
						setMatches.push_back(pool[i].nItemID);
				}
				if (!setMatches.empty())
					return setMatches[rand() % (int)setMatches.size()];
				if (!anyMatches.empty())
					return anyMatches[rand() % (int)anyMatches.size()];
				if (nExcludeItemID > 0)
					return PickRandomCashPart(pSpec, nJobTier, nCashSlot, nPreferredSetID, 0);
				return 0;
			}

			int PickRandomCashWeapon(const BotJobSpec* pSpec, int nJobTier, char cWeaponType, int nPreferredSetID = 0) const
			{
				if (!pSpec || cWeaponType < 0 || cWeaponType >= 32)
					return 0;
				const std::vector<CashCandidate>& pool = m_CashWeaponByType[(int)cWeaponType];
				if (pool.empty())
					return 0;

				std::vector<int> setMatches;
				std::vector<int> setBackedMatches;
				std::vector<int> jobMatches;
				std::vector<int> fallbackMatches;
				for (size_t i = 0; i < pool.size(); ++i)
				{
					const TItemData* pItem = g_pDataManager->GetItemData(pool[i].nItemID);
					if (!pItem)
						continue;
					fallbackMatches.push_back(pool[i].nItemID);
					if (ParseJobListMatchForTier(pItem, pSpec, nJobTier))
					{
						jobMatches.push_back(pool[i].nItemID);
						if (pool[i].nSetItemID > 0)
							setBackedMatches.push_back(pool[i].nItemID);
						if (nPreferredSetID > 0 && pool[i].nSetItemID == nPreferredSetID)
							setMatches.push_back(pool[i].nItemID);
					}
				}
				if (!setMatches.empty())
					return setMatches[rand() % (int)setMatches.size()];
				if (!setBackedMatches.empty())
					return setBackedMatches[rand() % (int)setBackedMatches.size()];
				if (!jobMatches.empty())
					return jobMatches[rand() % (int)jobMatches.size()];
				if (!fallbackMatches.empty())
					return fallbackMatches[rand() % (int)fallbackMatches.size()];
				return 0;
			}

			int PickRandomCashEffect() const
			{
				if (m_CashEffectPool.empty())
					return 0;
				return m_CashEffectPool[rand() % (int)m_CashEffectPool.size()];
			}

#if IRINE_FEATURE_WELLSPRING
			int PickBestWellspring(const BotJobSpec* pSpec, int nJobTier, int nTargetLevel, int nMaxRank) const
			{
				if (m_WellspringPool.empty())
					return 0;

				int nBestScore = -9999999;
				std::vector<int> bestIDs;
				for (size_t i = 0; i < m_WellspringPool.size(); ++i)
				{
					int nItemID = m_WellspringPool[i];
					const TItemData* pItem = g_pDataManager->GetItemData(nItemID);
					if (!pItem || pItem->nSkillID <= 0)
						continue;
					if (pItem->cLevelLimit > nTargetLevel || pItem->cRank > nMaxRank)
						continue;
					if (pSpec && !ParseJobListMatchForTier(pItem, pSpec, nJobTier))
						continue;

					int nScore = (int)pItem->cLevelLimit * 1000 + (int)pItem->cRank * 400 + (int)pItem->cSkillLevel * 25;
					if (nScore > nBestScore)
					{
						nBestScore = nScore;
						bestIDs.clear();
						bestIDs.push_back(nItemID);
					}
					else if (nScore == nBestScore)
					{
						bestIDs.push_back(nItemID);
					}
				}
				if (bestIDs.empty())
				{
					if (nTargetLevel < IRINE_LEVEL_CAP || nMaxRank < ITEMRANK_SS)
						return PickBestWellspring(pSpec, nJobTier, IRINE_LEVEL_CAP, ITEMRANK_SS);
					return m_WellspringPool[rand() % (int)m_WellspringPool.size()];
				}
				return bestIDs[rand() % (int)bestIDs.size()];
			}
#endif

			const std::vector<int>& GetStatGlyphPool() const { return m_StatGlyphPool; }
			const std::vector<int>& GetSkillGlyphPool() const { return m_SkillGlyphPool; }
			const std::vector<int>& GetSpecialGlyphPool() const { return m_SpecialGlyphPool; }
			const std::vector<int>& GetDragonGlyphPool() const { return m_DragonGlyphPool; }
#if defined(PRE_ADD_TALISMAN_SYSTEM) && IRINE_FEATURE_TALISMAN_GAMEPLAY
			const std::vector<int>& GetTalismanPool() const { return m_TalismanPool; }
#endif

		private:
			CBotCatalog() : m_bInitialized(false) {}

			void EnsureInitialized()
			{
				if (m_bInitialized || !g_pDataManager)
					return;

				LoadAppearanceTable();

				DNTableFileFormat* pPartsSox = GetDNTable(CDnTableDB::TPARTS);
				DNTableFileFormat* pWeaponSox = GetDNTable(CDnTableDB::TWEAPON);
				DNTableFileFormat* pFileSox = GetDNTable(CDnTableDB::TFILE);
				if (!pPartsSox || !pWeaponSox)
					return;

				const std::map<int, TItemData*>& itemMap = g_pDataManager->GetItemDataMap();
				for (std::map<int, TItemData*>::const_iterator it = itemMap.begin(); it != itemMap.end(); ++it)
				{
					const TItemData* pItem = it->second;
					if (!pItem)
						continue;

					if (pItem->nType == ITEMTYPE_VEHICLEEFFECT)
					{
						m_CashEffectPool.push_back(pItem->nItemID);
						continue;
					}

#if IRINE_FEATURE_WELLSPRING
					if (pItem->nType == ITEMTYPE_SOURCE)
					{
						if (pItem->cLevelLimit <= IRINE_LEVEL_CAP && pItem->nSkillID > 0)
							m_WellspringPool.push_back(pItem->nItemID);
						continue;
					}
#endif

					if (pItem->IsCash)
					{
						IndexCashItem(pItem, pPartsSox, pWeaponSox, pFileSox);
						continue;
					}

					if (pItem->nType == ITEMTYPE_GLYPH)
					{
						IndexGlyphItem(pItem);
						continue;
					}

#if defined(PRE_ADD_TALISMAN_SYSTEM) && IRINE_FEATURE_TALISMAN_GAMEPLAY
					if (pItem->nType == ITEMTYPE_TALISMAN)
					{
						if (pItem->cLevelLimit <= IRINE_LEVEL_CAP && pItem->cRank >= ITEMRANK_D && pItem->cRank <= ITEMRANK_SS)
							m_TalismanPool.push_back(pItem->nItemID);
						continue;
					}
#endif

					// Index ALL progression tiers (Lv 1..IRINE_LEVEL_CAP, Normal..Heroic) so bots match any player level & gear!
					if (pItem->cLevelLimit >= 1 && pItem->cLevelLimit <= IRINE_LEVEL_CAP && pItem->cRank >= ITEMRANK_D && pItem->cRank <= ITEMRANK_SS)
					{
						IndexNormalEquipItem(pItem, pPartsSox, pWeaponSox);
					}
				}

				BuildCompleteCashSetIndex();
				m_bInitialized = true;
			}

			void LoadAppearanceTable()
			{
				DNTableFileFormat* pSox = GetDNTable(CDnTableDB::TDEFAULTCREATE);
				if (!pSox)
					return;

				char szLabel[64] = { 0 };
				for (int i = 0; i < pSox->GetItemCount(); ++i)
				{
					int nRowID = pSox->GetItemID(i);
					DNTableCell* pClassCell = pSox->GetFieldFromLablePtr(nRowID, "_ClassID");
					if (!pClassCell)
						continue;
					int nClassID = pClassCell->GetInteger();
					if (nClassID < 1 || nClassID > 10)
						continue;

					ClassAppearancePool& pool = m_AppearancePool[nClassID];
					DNTableCell* pBody = pSox->GetFieldFromLablePtr(nRowID, "_DefaultBody");
					DNTableCell* pLeg  = pSox->GetFieldFromLablePtr(nRowID, "_DefaultLeg");
					DNTableCell* pHand = pSox->GetFieldFromLablePtr(nRowID, "_DefaultHand");
					DNTableCell* pFoot = pSox->GetFieldFromLablePtr(nRowID, "_DefaultFoot");
					if (pBody) pool.nDefaultBody = pBody->GetInteger();
					if (pLeg)  pool.nDefaultLeg  = pLeg->GetInteger();
					if (pHand) pool.nDefaultHand = pHand->GetInteger();
					if (pFoot) pool.nDefaultFoot = pFoot->GetInteger();

					for (int j = 0; j < DEFAULTPARTSMAX; ++j)
					{
						sprintf_s(szLabel, "_Face%d", j + 1);
						DNTableCell* pF = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						if (pF && pF->GetInteger() > 0)
							pool.vecFaces.push_back(pF->GetInteger());

						sprintf_s(szLabel, "_Hair%d", j + 1);
						DNTableCell* pH = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						if (pH && pH->GetInteger() > 0)
							pool.vecHairs.push_back(pH->GetInteger());
					}

					for (int j = 0; j < DEFAULTHAIRCOLORMAX; ++j)
					{
						sprintf_s(szLabel, "_HairColor%dR", j + 1);
						DNTableCell* pR = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						sprintf_s(szLabel, "_HairColor%dG", j + 1);
						DNTableCell* pG = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						sprintf_s(szLabel, "_HairColor%dB", j + 1);
						DNTableCell* pB = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						if (pR && pG && pB)
						{
							int r = pR->GetInteger(), g = pG->GetInteger(), b = pB->GetInteger();
							if (r > 0 || g > 0 || b > 0)
							{
								DWORD dwARGB = ((255U << 24) | (((DWORD)r & 0xff) << 16) | (((DWORD)g & 0xff) << 8) | ((DWORD)b & 0xff));
								pool.vecHairColors.push_back(PackColorR10G10B10(dwARGB, 1.1f));
							}
						}
					}

					for (int j = 0; j < DEFAULTSKINCOLORMAX; ++j)
					{
						sprintf_s(szLabel, "_SkinColor%dA", j + 1);
						DNTableCell* pA = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						sprintf_s(szLabel, "_SkinColor%dR", j + 1);
						DNTableCell* pR = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						sprintf_s(szLabel, "_SkinColor%dG", j + 1);
						DNTableCell* pG = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						sprintf_s(szLabel, "_SkinColor%dB", j + 1);
						DNTableCell* pB = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						if (pA && pR && pG && pB)
						{
							int a = (int)(pA->GetFloat() * 255.f);
							int r = (int)(pR->GetFloat() * 255.f);
							int g = (int)(pG->GetFloat() * 255.f);
							int b = (int)(pB->GetFloat() * 255.f);
							if (a > 0)
							{
								DWORD dwSkin = ((((DWORD)a & 0xff) << 24) | (((DWORD)r & 0xff) << 16) | (((DWORD)g & 0xff) << 8) | ((DWORD)b & 0xff));
								pool.vecSkinColors.push_back(dwSkin);
							}
						}
					}

					for (int j = 0; j < DEFAULTEYECOLORMAX; ++j)
					{
						sprintf_s(szLabel, "_EyeColor%dR", j + 1);
						DNTableCell* pR = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						sprintf_s(szLabel, "_EyeColor%dG", j + 1);
						DNTableCell* pG = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						sprintf_s(szLabel, "_EyeColor%dB", j + 1);
						DNTableCell* pB = pSox->GetFieldFromLablePtr(nRowID, szLabel);
						if (pR && pG && pB)
						{
							int r = pR->GetInteger(), g = pG->GetInteger(), b = pB->GetInteger();
							if (r > 0 || g > 0 || b > 0)
							{
								DWORD dwARGB = ((255U << 24) | (((DWORD)r & 0xff) << 16) | (((DWORD)g & 0xff) << 8) | ((DWORD)b & 0xff));
								pool.vecEyeColors.push_back(PackColorR10G10B10(dwARGB, 1.0f));
							}
						}
					}
				}
			}

			void BuildCompleteCashSetIndex()
			{
				std::set<int> weaponSetIDs;
				for (int eq = 0; eq < 32; ++eq)
				{
					for (size_t i = 0; i < m_CashWeaponByType[eq].size(); ++i)
					{
						if (m_CashWeaponByType[eq][i].nSetItemID > 0)
							weaponSetIDs.insert(m_CashWeaponByType[eq][i].nSetItemID);
					}
				}

				for (int cls = 1; cls <= 6; ++cls)
				{
					std::map<int, int> setSlotMask;
					static const int kCoreSlots[5] = { CASHEQUIP_HELMET, CASHEQUIP_BODY, CASHEQUIP_LEG, CASHEQUIP_HAND, CASHEQUIP_FOOT };
					for (int s = 0; s < 5; ++s)
					{
						const std::vector<CashCandidate>& pool = m_CashPartsPool[cls][kCoreSlots[s]];
						for (size_t i = 0; i < pool.size(); ++i)
						{
							if (pool[i].nSetItemID > 0)
								setSlotMask[pool[i].nSetItemID] |= (1 << s);
						}
					}
					std::vector<int> withWeapons;
					std::vector<int> allComplete;
					for (std::map<int, int>::const_iterator it = setSlotMask.begin(); it != setSlotMask.end(); ++it)
					{
						if (it->second == 0x1F)
						{
							allComplete.push_back(it->first);
							if (weaponSetIDs.count(it->first))
								withWeapons.push_back(it->first);
						}
					}
					m_CompleteCashSets[cls] = !withWeapons.empty() ? withWeapons : allComplete;
				}
			}

			void IndexNormalEquipItem(const TItemData* pItem, DNTableFileFormat* pPartsSox, DNTableFileFormat* pWeaponSox)
			{
				if (pItem->nType == ITEMTYPE_PARTS)
				{
					TPartData* pPart = g_pDataManager->GetPartData(pItem->nItemID);
					if (!pPart)
						return;
					int nSlot = MapPartsEnumToEquipSlot(pPart->nParts);
					if (nSlot < 0 || nSlot >= EQUIPMAX)
						return;
					int nSetID = pPartsSox->IsExistItem(pItem->nItemID) ? pPartsSox->GetFieldFromLablePtr(pItem->nItemID, "_SetItemID")->GetInteger() : 0;
					EquipCandidate cand = { pItem->nItemID, pItem->cRank, nSetID, pItem->cLevelLimit };
					m_GearPool[nSlot].push_back(cand);
				}
				else if (pItem->nType == ITEMTYPE_WEAPON)
				{
					TWeaponData* pWeap = g_pDataManager->GetWeaponData(pItem->nItemID);
					if (!pWeap)
						return;
					int nSetID = pWeaponSox->IsExistItem(pItem->nItemID) ? pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, "_SetItemID")->GetInteger() : 0;
					EquipCandidate cand = { pItem->nItemID, pItem->cRank, nSetID, pItem->cLevelLimit };
					bool bIsMain = IsMainWeaponEquipType(pWeap->cEquipType);
					m_GearPool[bIsMain ? EQUIP_WEAPON1 : EQUIP_WEAPON2].push_back(cand);
				}
			}

			static bool HasSkinCellValue(DNTableCell* pCell)
			{
				if (!pCell)
					return false;
				return (pCell->GetInteger() > 0);
			}

			static bool IsValidCashWeaponSkinCell(DNTableFileFormat* pFileSox, DNTableCell* pCell)
			{
				if (!pCell)
					return false;
#ifdef PRE_FIX_MEMOPT_EXT
				int nFileID = pCell->GetInteger();
				if (nFileID <= 0)
					return false;
				if (!pFileSox || !pFileSox->IsExistItem(nFileID))
					return true;
				DNTableCell* pNameCell = pFileSox->GetFieldFromLablePtr(nFileID, "_FileName");
				const char* pszFile = pNameCell ? pNameCell->GetString() : NULL;
#else
				const char* pszFile = pCell->GetString();
#endif
				if (!pszFile || !pszFile[0])
					return false;
				size_t len = strlen(pszFile);
				// Reject malformed trailing/leading whitespace filenames (e.g. "Ac_Cannon_Guild01.skn ")
				if (pszFile[0] == ' ' || pszFile[len - 1] == ' ' || pszFile[len - 1] == '\t' || pszFile[len - 1] == '\r' || pszFile[len - 1] == '\n')
					return false;
				// Reject "Ar_Quiver.skn" which does not exist in Cap 60 client PAKs and causes CreateObject failure
				if (_stricmp(pszFile, "Ar_Quiver.skn") == 0)
					return false;
				return true;
			}

			void IndexCashItem(const TItemData* pItem, DNTableFileFormat* pPartsSox, DNTableFileFormat* pWeaponSox, DNTableFileFormat* pFileSox)
			{
				if (pItem->nType == ITEMTYPE_PARTS)
				{
					TPartData* pPart = g_pDataManager->GetPartData(pItem->nItemID);
					if (!pPart || !pPart->nSubPartsList.empty())
						return;
					int nCashSlot = MapPartsEnumToCashSlot(pPart->nParts);
					if (nCashSlot < 0 || nCashSlot >= CASHEQUIPMAX)
						return;
					if (!pPartsSox->IsExistItem(pItem->nItemID))
						return;

					int nSetID = 0;
					DNTableCell* pSetCell = pPartsSox->GetFieldFromLablePtr(pItem->nItemID, "_SetItemID");
					if (pSetCell)
						nSetID = pSetCell->GetInteger();

					bool bHasSkinID = false;
					DNTableCell* pSkinIdCell = pPartsSox->GetFieldFromLablePtr(pItem->nItemID, "_SkinID");
					if (pSkinIdCell && pSkinIdCell->GetInteger() > 0)
						bHasSkinID = true;

					bool bRequireBodySkin = DoesCashSlotRequireBodySkin(nCashSlot);
					int nTargetSlot = (nCashSlot == CASHEQUIP_RING2) ? CASHEQUIP_RING1 : nCashSlot;

					char szLabel[32];
					for (int cls = 1; cls <= 6; ++cls)
					{
						sprintf_s(szLabel, "_Player%d_SkinName", cls);
						bool bHasClassSkin = HasSkinCellValue(pPartsSox->GetFieldFromLablePtr(pItem->nItemID, szLabel));
						if (bRequireBodySkin && !bHasClassSkin && !bHasSkinID)
							continue;

						if (!bRequireBodySkin && !pItem->nNeedJobClassList.empty())
						{
							bool bClassOk = false;
							for (size_t j = 0; j < pItem->nNeedJobClassList.size(); ++j)
							{
								int nJob = pItem->nNeedJobClassList[j];
								if (nJob == 0 || nJob == cls)
								{
									bClassOk = true;
									break;
								}
								int nBase = g_pDataManager->GetBaseClass(nJob);
								if (nBase >= 0 && (nBase + 1) == cls)
								{
									bClassOk = true;
									break;
								}
							}
							if (!bClassOk)
								continue;
						}

						CashCandidate cand = { pItem->nItemID, 0, nSetID };
						m_CashPartsPool[cls][nTargetSlot].push_back(cand);
					}
				}
				else if (pItem->nType == ITEMTYPE_WEAPON)
				{
					TWeaponData* pWeap = g_pDataManager->GetWeaponData(pItem->nItemID);
					if (!pWeap || !pWeaponSox->IsExistItem(pItem->nItemID))
						return;
					if (pWeap->cEquipType < 0 || pWeap->cEquipType >= 32)
						return;
					// Skip guild-reversion weapons (require guild membership and include broken skins)
					if (pItem->cReversion == ITEMREVERSION_GUILD)
						return;

					int nSetID = 0;
					DNTableCell* pSetCell = pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, "_SetItemID");
					if (pSetCell)
						nSetID = pSetCell->GetInteger();

					// Archer cash quivers (CDnWeapon::Arrow): Cap 60 cash quivers with _SkinName==0 initialize
					// cleanly on the client, whereas legacy rows pointing to missing "Ar_Quiver.skn" fail CreateObject.
					if (pWeap->cEquipType == CDnWeapon::Arrow)
					{
						bool bNoSkin = !HasSkinCellValue(pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, "_SkinName"));
						if (bNoSkin && nSetID > 0)
						{
							CashCandidate cand = { pItem->nItemID, pWeap->cEquipType, nSetID };
							m_CashWeaponByType[(int)pWeap->cEquipType].push_back(cand);
						}
						return;
					}

					// Require valid primary skin (CreateObject loads _SkinName first) and a valid action table
					if (!IsValidCashWeaponSkinCell(pFileSox, pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, "_SkinName")))
						return;
					if (!HasSkinCellValue(pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, "_ActName")))
						return;
					// Academic cash gloves reuse Academic.ani; skip entries with empty _AniName so client animations stay intact
					if (pWeap->cEquipType == CDnWeapon::Glove
						&& !HasSkinCellValue(pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, "_AniName")))
						return;

					CashCandidate cand = { pItem->nItemID, pWeap->cEquipType, nSetID };
					m_CashWeaponByType[(int)pWeap->cEquipType].push_back(cand);

					// Multi-weapon cash costumes (_OneType == 0) also cover _EquipTypeSub1 and _EquipTypeSub2
					// (e.g. Axe -> Sword/Hammer, Mace -> Flail/Wand, CrossBow -> SmallBow/BigBow, Orb -> Book/Puppet,
					// Cannon -> BubbleGun, Fan -> Chakram). Index every valid sub-type so bots match their class weapons!
					if (!pWeap->bOneType)
					{
						static const char* kSubTypeCols[2] = { "_EquipTypeSub1", "_EquipTypeSub2" };
						static const char* kSubSkinCols[2] = { "_SkinNameSub1",  "_SkinNameSub2"  };
						for (int s = 0; s < 2; ++s)
						{
							DNTableCell* pSubTypeCell = pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, kSubTypeCols[s]);
							if (!pSubTypeCell)
								continue;
							int nSubType = pSubTypeCell->GetInteger();
							if (nSubType < 0 || nSubType >= 32 || nSubType == (int)pWeap->cEquipType)
								continue;
							if (!IsValidCashWeaponSkinCell(pFileSox, pWeaponSox->GetFieldFromLablePtr(pItem->nItemID, kSubSkinCols[s])))
								continue;
							CashCandidate subCand = { pItem->nItemID, (char)nSubType, nSetID };
							m_CashWeaponByType[nSubType].push_back(subCand);
						}
					}
				}
			}

			void IndexGlyphItem(const TItemData* pItem)
			{
				int nGlyphType = g_pDataManager->GetGlyphType(pItem->nItemID);
				if (pItem->cLevelLimit > IRINE_LEVEL_CAP || pItem->cRank < ITEMRANK_D || pItem->cRank > ITEMRANK_SS)
					return;

				if (nGlyphType == CDnGlyph::Enchant)
					m_StatGlyphPool.push_back(pItem->nItemID);
				else if (nGlyphType == CDnGlyph::PassiveSkill)
					m_SkillGlyphPool.push_back(pItem->nItemID);
				else if (nGlyphType == CDnGlyph::ActiveSkill)
					m_SpecialGlyphPool.push_back(pItem->nItemID);
#if defined(PRE_ADD_DRAGON_FELLOWSHIP_GLYPH) && IRINE_FEATURE_DRAGON_FELLOWSHIP_GLYPH
				else if (nGlyphType == CDnGlyph::DragonFellowship)
					m_DragonGlyphPool.push_back(pItem->nItemID);
#endif
			}

			static bool IsMainWeaponEquipType(char cEquipType)
			{
				switch (cEquipType)
				{
				case CDnWeapon::Sword:
				case CDnWeapon::Axe:
				case CDnWeapon::Hammer:
				case CDnWeapon::SmallBow:
				case CDnWeapon::BigBow:
				case CDnWeapon::CrossBow:
				case CDnWeapon::Staff:
				case CDnWeapon::Mace:
				case CDnWeapon::Flail:
				case CDnWeapon::Wand:
				case CDnWeapon::Cannon:
				case CDnWeapon::BubbleGun:
				case CDnWeapon::Fan:
				case CDnWeapon::Chakram:
					return true;
				default:
					return false;
				}
			}

			bool m_bInitialized;
			ClassAppearancePool m_AppearancePool[11];
			std::vector<EquipCandidate> m_GearPool[EQUIPMAX];
			std::vector<CashCandidate> m_CashPartsPool[11][CASHEQUIPMAX];
			std::vector<int> m_CompleteCashSets[11];
			std::vector<CashCandidate> m_CashWeaponByType[32];
			std::vector<int> m_CashEffectPool;
#if IRINE_FEATURE_WELLSPRING
			std::vector<int> m_WellspringPool;
#endif
			std::vector<int> m_StatGlyphPool;
			std::vector<int> m_SkillGlyphPool;
			std::vector<int> m_SpecialGlyphPool;
			std::vector<int> m_DragonGlyphPool;
#if defined(PRE_ADD_TALISMAN_SYSTEM) && IRINE_FEATURE_TALISMAN_GAMEPLAY
			std::vector<int> m_TalismanPool;
#endif
		};

		char PickBestEnchantLevel(int nEnchantID, int nDesiredLevel)
		{
			if (nEnchantID <= 0 || nDesiredLevel <= 0)
				return 0;
			int nMaxLv = g_pDataManager->GetEnchantMaxLevel(nEnchantID);
			int nLv = min(nDesiredLevel, nMaxLv);
			while (nLv > 0)
			{
				if (g_pDataManager->GetEnchantLevelData(nEnchantID, (char)nLv) != NULL)
					return (char)nLv;
				--nLv;
			}
			return 0;
		}

		bool IsMagicClassSpec(const BotJobSpec* pSpec)
		{
			if (!pSpec)
				return false;
			// Sorceress (3), Cleric (4, except Guardian/Paladin physical tank), Moonlord (24), Artillery (30),
			// Alchemist/Adept/Physician (49/50/51), Screamer/DarkSummoner/SoulEater (6/54/55/56)
			if (pSpec->cSecondJob == 41) // Guardian (Physical Paladin Tank)
				return false;
			if (pSpec->cBaseClass == 3 || pSpec->cBaseClass == 4)
				return true;
			if (pSpec->cSecondJob == 24 || pSpec->cSecondJob == 30 ||
				pSpec->cSecondJob == 50 || pSpec->cSecondJob == 51 ||
				pSpec->cSecondJob == 55 || pSpec->cSecondJob == 56)
				return true;
			return false;
		}

		bool IsAgiPrimarySpec(const BotJobSpec* pSpec)
		{
			if (!pSpec)
				return false;
			// Archer (2: Bowmaster/Acrobat/Sniper/Tempest/Windwalker) and Academic Engineer (5/46/47/48)
			if (pSpec->cBaseClass == 2 && pSpec->cSecondJob != 30)
				return true;
			if (pSpec->cBaseClass == 5 && pSpec->cSecondJob != 50 && pSpec->cSecondJob != 51)
				return true;
			return false;
		}

		// Returns class- and role-tailored priority score for a Dragon Nest state ID (0..104)
		int ScoreStatForClassSpec(int nStateType, const BotJobSpec* pSpec)
		{
			if (!pSpec || nStateType < 0)
				return 0;

			// Normalize percentage/ratio state IDs (50..79) to their base state ID (0..29)
			int nBaseState = (nStateType >= 50 && nStateType < 80) ? (nStateType - 50) : nStateType;

			const bool bMagic = IsMagicClassSpec(pSpec);
			const bool bAgi = IsAgiPrimarySpec(pSpec);
			const bool bHybridStrInt = (pSpec->cSecondJob == 24 || pSpec->cSecondJob == 42); // Moonlord / Crusader
			const bool bHybridAgiInt = (pSpec->cSecondJob == 30);                            // Artillery

			if (pSpec->Role == RoleType::Tank)
			{
				switch (nBaseState)
				{
				case 3:  return 1000; // VIT (Health)
				case 25: return 960;  // Max HP (Life)
				case 4:
				case 5:  return bMagic ? 680 : 910;  // Physical Attack (Destruction)
				case 0:  return 880;                 // STR (Bear)
				case 8:  return 840;                 // Physical Defense (Iron Wall)
				case 9:  return 810;                 // Magical Defense (Tent)
				case 12: return 760;                 // Critical (Fatal)
				case 29:
				case 30: return 730;                 // Final Damage (Ultimate)
				case 1:  return 670;                 // AGI (Wind)
				case 6:
				case 7:  return bMagic ? 890 : -400; // Magical Attack
				case 2:  return bMagic ? 850 : 520;  // INT (Wise - MDef)
				case 13: return 620;                 // Critical Resist
				case 10: return 590;                 // Paralyze
				case 11: return 570;                 // Paralyze Resist
				case 14: return 550;                 // Stun
				case 15: return 530;                 // Stun Resist
				case 26: return 500;                 // Max MP
				case 27:
				case 28: return 480;                 // MP Recovery
				default: return 100;
				}
			}

			if (pSpec->Role == RoleType::Healer)
			{
				switch (nBaseState)
				{
				case 6:
				case 7:  return 1000; // Magical Attack (scales Healing power!)
				case 2:  return 950;  // INT (Wise)
				case 3:  return 910;  // VIT (Health)
				case 25: return 880;  // Max HP (Life)
				case 8:  return 810;  // Physical Defense (Iron Wall)
				case 9:  return 780;  // Magical Defense (Tent)
				case 12: return 740;  // Critical (Fatal)
				case 26: return 700;  // Max MP
				case 27:
				case 28: return 680;  // MP Recovery
				case 29:
				case 30: return 650;  // Final Damage
				case 1:  return 620;  // AGI
				case 13: return 590;  // Crit Resist
				case 4:
				case 5:  return -500; // Avoid pure Physical Attack on Healers
				default: return 100;
				}
			}

			// DPS / IceStacker / Support specializations
			if (bMagic)
			{
				switch (nBaseState)
				{
				case 6:
				case 7:  return 1000; // Magical Attack (Magician)
				case 2:  return 950;  // INT (Wise)
				case 29:
				case 30: return 890;  // Final Damage (Ultimate)
				case 12: return 860;  // Critical (Fatal)
				case 16: return 840;  // Element Attack
				case 0:  return bHybridStrInt ? 820 : 540; // STR (high for Moonlord/Crusader)
				case 1:  return bHybridAgiInt ? 820 : 750; // AGI (Crit & Artillery scaling)
				case 3:  return 720;  // VIT (Health)
				case 25: return 690;  // Max HP (Life)
				case 8:  return 600;  // Physical Defense (Iron Wall)
				case 9:  return 580;  // Magical Defense (Tent)
				case 26: return 550;  // Max MP
				case 27:
				case 28: return 530;  // MP Recovery
				case 10: return 510;  // Paralyze
				case 4:
				case 5:  return bHybridStrInt ? 680 : -500; // Avoid pure PAtk on pure Magic classes
				default: return 100;
				}
			}
			else
			{
				switch (nBaseState)
				{
				case 4:
				case 5:  return 1000; // Physical Attack (Destruction)
				case 1:  return bAgi ? 950 : 810; // AGI (Wind - #1 for Archer/Engineer, #2 for Warrior/Dancer)
				case 0:  return bAgi ? 770 : 950; // STR (Bear - #1 for Warrior/Dancer, #2 for Archer/Engineer)
				case 29:
				case 30: return 890;  // Final Damage (Ultimate)
				case 12: return 865;  // Critical (Fatal)
				case 16: return 830;  // Element Attack
				case 3:  return 730;  // VIT (Health)
				case 25: return 700;  // Max HP (Life)
				case 8:  return 610;  // Physical Defense (Iron Wall)
				case 9:  return 585;  // Magical Defense (Tent)
				case 10: return 550;  // Paralyze
				case 14: return 525;  // Stun
				case 26: return 490;  // Max MP
				case 6:
				case 7:  return -500; // Avoid pure MAtk on Physical classes
				case 2:  return 450;  // INT (MDef only)
				default: return 100;
				}
			}
		}

		char PickBestPotentialIndex(int nPotentialID, const BotJobSpec* pSpec)
		{
			if (nPotentialID <= 0 || !pSpec)
				return 0;
			TPotentialData* pPotential = g_pDataManager->GetPotentialData(nPotentialID);
			if (!pPotential || pPotential->pVecItemData.empty())
				return 0;

			DNTableFileFormat* pPotentialSox = GetDNTable(CDnTableDB::TPOTENTIAL);
			if (!pPotentialSox)
				return 1;

			int nBestIdx = 1;
			double fBestScore = -1e9;

			for (size_t i = 0; i < pPotential->pVecItemData.size(); ++i)
			{
				int nRowID = pPotential->pVecItemData[i]->nItemID;
				if (!pPotentialSox->IsExistItem(nRowID))
					continue;
				double fScore = 0.0;
				char szLabel[32];
				for (int s = 0; s < 16; ++s)
				{
					sprintf_s(szLabel, "_State%d", s + 1);
					int nStateType = pPotentialSox->GetFieldFromLablePtr(nRowID, szLabel)->GetInteger();
					if (nStateType == -1)
						break;
					sprintf_s(szLabel, "_State%dValue", s + 1);
					double fVal = atof(pPotentialSox->GetFieldFromLablePtr(nRowID, szLabel)->GetString());
					int nStatWeight = ScoreStatForClassSpec(nStateType, pSpec);
					fScore += (double)nStatWeight * 10.0 + fVal * 0.25;
				}
				if (fScore > fBestScore)
				{
					fBestScore = fScore;
					nBestIdx = (int)i + 1;
				}
			}
			return (char)nBestIdx;
		}

		// Same odds as an item a player receives
		char PickRandomPotentialIndex(int nPotentialID)
		{
			TPotentialData* pPotential = (nPotentialID > 0) ? g_pDataManager->GetPotentialData(nPotentialID) : NULL;
			if (!pPotential || pPotential->pVecItemData.empty())
				return 0;
			double dTotal = 0.0;
			for (size_t i = 0; i < pPotential->pVecItemData.size(); ++i)
				dTotal += max(0, pPotential->pVecItemData[i]->nProb);
			if (dTotal <= 0.0)
				return (char)(rand() % (int)pPotential->pVecItemData.size() + 1);
			double dRoll = (double)rand() / ((double)RAND_MAX + 1.0) * dTotal;
			for (size_t i = 0; i < pPotential->pVecItemData.size(); ++i)
			{
				dRoll -= max(0, pPotential->pVecItemData[i]->nProb);
				if (dRoll < 0.0)
					return (char)(i + 1);
			}
			return (char)pPotential->pVecItemData.size();
		}

		enum ItemRoll
		{
			ItemRoll_None = 0,
			ItemRoll_Best = 1,				// Best option and potential for the class
			ItemRoll_RandomOption = 2,
			ItemRoll_RandomPotential = 4,
		};

		void BuildBotItem(int nItemID, INT64 nSerial, const BotJobSpec* pSpec, int nEnchantTarget, int nRoll, TItem& outItem)
		{
			memset(&outItem, 0, sizeof(TItem));
			const TItemData* pItemData = g_pDataManager->GetItemData(nItemID);
			if (!pItemData)
				return;

			outItem.nItemID = nItemID;
			outItem.nSerial = nSerial;
			outItem.wCount = 1;
			outItem.nLifespan = LIFESPANMAX;
			outItem.bEternity = true;
			outItem.nRandomSeed = (rand() << 16) ^ rand();
			if (outItem.nRandomSeed == 0)
				outItem.nRandomSeed = 1337;

			if (pItemData->nType == ITEMTYPE_WEAPON)
			{
				TWeaponData* pWep = g_pDataManager->GetWeaponData(nItemID);
				if (pWep)
					outItem.wDur = (USHORT)pWep->nDurability;
			}
			else if (pItemData->nType == ITEMTYPE_PARTS)
			{
				TPartData* pPart = g_pDataManager->GetPartData(nItemID);
				if (pPart)
					outItem.wDur = (USHORT)pPart->nDurability;
			}

			if (!pItemData->IsCash)
			{
				outItem.cLevel = PickBestEnchantLevel(pItemData->nEnchantID, nEnchantTarget);
				if (nRoll & ItemRoll_RandomOption)
					outItem.cOption = PickRandomPotentialIndex(pItemData->nTypeParam[0]);
				if (nRoll & ItemRoll_RandomPotential)
					outItem.cPotential = PickRandomPotentialIndex(pItemData->nTypeParam[1]);
				if (nRoll & ItemRoll_Best)
				{
					outItem.cOption = PickBestPotentialIndex(pItemData->nTypeParam[0], pSpec);
					outItem.cPotential = PickBestPotentialIndex(pItemData->nTypeParam[1], pSpec);
				}
			}
		}

		void PopulateBotAppearance(CDNUserSession* pBotSession, const BotJobSpec* pSpec, int nBotSlotIndex, INT64& serialSeq)
		{
			const CBotCatalog& catalog = CBotCatalog::GetInstance();
			const ClassAppearancePool* pApp = catalog.GetAppearancePool(pSpec->cBaseClass);
			if (!pApp)
				return;

			TCharacterStatus* pStatus = pBotSession->GetStatusData();
			pStatus->nDefaultBody = pApp->nDefaultBody;
			pStatus->nDefaultLeg  = pApp->nDefaultLeg;
			pStatus->nDefaultHand = pApp->nDefaultHand;
			pStatus->nDefaultFoot = pApp->nDefaultFoot;

			DWORD dwSeed = GetTickCount() ^ ((DWORD)(nBotSlotIndex + 1) * 2654435761U) ^ (DWORD)rand();

			pStatus->dwHairColor = !pApp->vecHairColors.empty()
				? pApp->vecHairColors[(dwSeed + 3) % pApp->vecHairColors.size()]
				: PackColorR10G10B10(0xFF403020, 1.1f);
			pStatus->dwEyeColor = !pApp->vecEyeColors.empty()
				? pApp->vecEyeColors[(dwSeed + 7) % pApp->vecEyeColors.size()]
				: PackColorR10G10B10(0xFF305080, 1.0f);
			pStatus->dwSkinColor = !pApp->vecSkinColors.empty()
				? pApp->vecSkinColors[(dwSeed + 11) % pApp->vecSkinColors.size()]
				: 0xFF7F7F7F;

			TItem item;
			if (!pApp->vecFaces.empty())
			{
				int nFaceID = pApp->vecFaces[(dwSeed + 1) % pApp->vecFaces.size()];
				BuildBotItem(nFaceID, --serialSeq, pSpec, 0, ItemRoll_None, item);
				pBotSession->GetItem()->SetDirectEquip(EQUIP_FACE, item);
			}
			if (!pApp->vecHairs.empty())
			{
				int nHairID = pApp->vecHairs[(dwSeed + 5) % pApp->vecHairs.size()];
				BuildBotItem(nHairID, --serialSeq, pSpec, 0, ItemRoll_None, item);
				pBotSession->GetItem()->SetDirectEquip(EQUIP_HAIR, item);
			}
		}

		void PopulateBotEquipment(
			CDNUserSession* pBotSession,
			const BotJobSpec* pSpec,
			int nBotLevel,
			int nJobTier,
			const HumanBuildProfile& human,
			const PlayerBotsConfig& cfg,
			INT64& serialSeq,
			char& outMainWeaponType,
			char& outSubWeaponType,
			int& outTargetRank,
			int& outTargetEnchant)
		{
			const CBotCatalog& catalog = CBotCatalog::GetInstance();
			TItem item;

			int nTargetRank = BotUtil::ComputeSyncedGearRank(nBotLevel, human.nEquippedNormalCount, human.fAvgRank, cfg);
			int nTargetEnchant = BotUtil::ComputeSyncedEnchantLevel(nBotLevel, nTargetRank, human.nEquippedNormalCount, human.fAvgEnchant, cfg);
			int nGearLevel = (cfg.gearSyncMode == Irine::Modules::GEAR_SYNC_FIXED_ENDGAME) ? IRINE_LEVEL_CAP : nBotLevel;
			bool bRollPotentials = (cfg.gearSyncMode == Irine::Modules::GEAR_SYNC_FIXED_ENDGAME)
				|| cfg.fullBotGear
				|| (!cfg.matchPlayerPotentials && nBotLevel >= 24)
				|| human.bHasPotentials;
			// A strict match only rolls the slots the player has rolled
			auto rollForSlot = [&](int nSlot) -> int {
				if (!cfg.strictPlayerMatch)
					return bRollPotentials ? ItemRoll_Best : ItemRoll_None;
				return ((human.uOptionSlotMask >> nSlot) & 1U ? ItemRoll_RandomOption : 0)
					| ((human.uPotentialSlotMask >> nSlot) & 1U ? ItemRoll_RandomPotential : 0);
			};

			outTargetRank = nTargetRank;
			outTargetEnchant = nTargetEnchant;

			// Equip armor slots (HELMET, BODY, LEG, HAND, FOOT)
			static const int kArmorSlots[] = {
				EQUIP_HELMET, EQUIP_BODY, EQUIP_LEG, EQUIP_HAND, EQUIP_FOOT
			};
			for (size_t i = 0; i < _countof(kArmorSlots); ++i)
			{
				int nSlot = kArmorSlots[i];
				int nItemID = catalog.PickBalancedGear(
					pSpec, nJobTier, nSlot, -1, nGearLevel, nTargetRank,
					cfg.minGearRank, cfg.maxGearRank, false, 0);
				if (nItemID > 0)
				{
					BuildBotItem(nItemID, --serialSeq, pSpec, nTargetEnchant, rollForSlot(nSlot), item);
					pBotSession->GetItem()->SetDirectEquip(nSlot, item);
				}
			}

			// Equip all 4 regular accessories when FullBotGear=1 (default), or when matched to human / Lv 16+
			bool bEquipAccessories = cfg.fullBotGear
				|| (cfg.gearSyncMode == Irine::Modules::GEAR_SYNC_FIXED_ENDGAME)
				|| (human.nEquippedAccessoryCount > 0)
				|| (nBotLevel >= 16);
			if (cfg.strictPlayerMatch)
				bEquipAccessories = human.nEquippedAccessoryCount > 0;
			if (bEquipAccessories)
			{
				static const int kAccSlots[] = {
					EQUIP_NECKLACE, EQUIP_EARRING, EQUIP_RING1, EQUIP_RING2
				};
				int nMaxAcc = (!cfg.fullBotGear && cfg.gearSyncMode == Irine::Modules::GEAR_SYNC_MATCH_PLAYER && human.nEquippedNormalCount >= 3)
					? human.nEquippedAccessoryCount
					: 4;
				if (cfg.strictPlayerMatch)
					nMaxAcc = human.nEquippedAccessoryCount;
				int nNormalRing1ID = 0;
				int nAccEquipped = 0;
				for (size_t i = 0; i < _countof(kAccSlots) && nAccEquipped < nMaxAcc; ++i)
				{
					int nSlot = kAccSlots[i];
					int nExclude = (nSlot == EQUIP_RING2) ? nNormalRing1ID : 0;
					int nItemID = catalog.PickBalancedGear(
						pSpec, nJobTier, nSlot, -1, nGearLevel, nTargetRank,
						cfg.minGearRank, cfg.maxGearRank, true, nExclude);
					if (nItemID <= 0 && cfg.fullBotGear)
					{
						// Guarantee slot fills even at Lv 1 if no low-level accessory exists for this bracket
						nItemID = catalog.PickBalancedGear(
							pSpec, nJobTier, nSlot, -1, IRINE_LEVEL_CAP, nTargetRank,
							ITEMRANK_D, ITEMRANK_SS, true, nExclude);
					}
					if (nItemID > 0)
					{
						if (nSlot == EQUIP_RING1) nNormalRing1ID = nItemID;
						BuildBotItem(nItemID, --serialSeq, pSpec, 0, rollForSlot(nSlot), item);
						pBotSession->GetItem()->SetDirectEquip(nSlot, item);
						++nAccEquipped;
					}
				}
			}

			char cEquippedMainType = pSpec->cMainWeaponType;
			char cEquippedSubType = pSpec->cSubWeaponType;

			int nMainWeapID = catalog.PickBalancedGear(
				pSpec, nJobTier, EQUIP_WEAPON1, cEquippedMainType, nGearLevel, nTargetRank,
				cfg.minGearRank, cfg.maxGearRank, false, 0);
			if (nMainWeapID > 0)
			{
				BuildBotItem(nMainWeapID, --serialSeq, pSpec, nTargetEnchant, rollForSlot(EQUIP_WEAPON1), item);
				pBotSession->GetItem()->SetDirectEquip(EQUIP_WEAPON1, item);
				if (TWeaponData* pW = g_pDataManager->GetWeaponData(nMainWeapID))
					cEquippedMainType = pW->cEquipType;
			}

			int nSubWeapID = catalog.PickBalancedGear(
				pSpec, nJobTier, EQUIP_WEAPON2, cEquippedSubType, nGearLevel, nTargetRank,
				cfg.minGearRank, cfg.maxGearRank, false, 0);
			if (nSubWeapID > 0)
			{
				BuildBotItem(nSubWeapID, --serialSeq, pSpec, nTargetEnchant, rollForSlot(EQUIP_WEAPON2), item);
				pBotSession->GetItem()->SetDirectEquip(EQUIP_WEAPON2, item);
				if (TWeaponData* pW = g_pDataManager->GetWeaponData(nSubWeapID))
					cEquippedSubType = pW->cEquipType;
			}

			outMainWeaponType = cEquippedMainType;
			outSubWeaponType = cEquippedSubType;

			// Cash Costumes, Cash Accessories, Cash Weapons & Cash Effect (all 16/16 CASHEQUIP slots)
			bool bEquipCash = cfg.fullBotCostume
				|| (cfg.gearSyncMode == Irine::Modules::GEAR_SYNC_FIXED_ENDGAME)
				|| !cfg.matchPlayerCashCostumes
				|| human.bHasCashCostumes;
			if (cfg.strictPlayerMatch)
				bEquipCash = human.uCashSlotMask != 0;
			// A strict match fills the slots the player fills, with nothing of a higher grade
			auto wantCash = [&](int nSlot) -> bool {
				return !cfg.strictPlayerMatch || ((human.uCashSlotMask >> nSlot) & 1U);
			};
			auto pickCash = [&](int nSlot, int nSetID, const std::function<int(int)>& pick) -> int {
				if (!wantCash(nSlot))
					return 0;
				if (!cfg.strictPlayerMatch)
					return pick(nSetID);
				for (int nTry = 0; nTry < 24; ++nTry)
				{
					const int nID = pick(nTry < 4 ? nSetID : 0);
					const TItemData* pCashData = (nID > 0) ? g_pDataManager->GetItemData(nID) : NULL;
					if (pCashData && pCashData->cRank <= human.nMaxCashRank)
						return nID;
				}
				return 0;
			};
			if (bEquipCash)
			{
				int nPreferredSetID = catalog.PickRandomCashSetID(pSpec);
				static const int kCashSlots[] = {
					CASHEQUIP_HELMET, CASHEQUIP_BODY, CASHEQUIP_LEG, CASHEQUIP_HAND, CASHEQUIP_FOOT,
					CASHEQUIP_NECKLACE, CASHEQUIP_EARRING, CASHEQUIP_RING1, CASHEQUIP_RING2,
					CASHEQUIP_WING, CASHEQUIP_TAIL, CASHEQUIP_FACEDECO, CASHEQUIP_FAIRY
				};
				int nCashRing1ID = 0;
				for (size_t i = 0; i < _countof(kCashSlots); ++i)
				{
					int nSlot = kCashSlots[i];
					int nExclude = (nSlot == CASHEQUIP_RING2) ? nCashRing1ID : 0;
					int nCashID = pickCash(nSlot, nPreferredSetID, [&](int nSetID) {
						return catalog.PickRandomCashPart(pSpec, nJobTier, nSlot, nSetID, nExclude);
					});
					if (nCashID > 0)
					{
						if (nSlot == CASHEQUIP_RING1) nCashRing1ID = nCashID;
						BuildBotItem(nCashID, --serialSeq, pSpec, 0, ItemRoll_None, item);
						pBotSession->GetItem()->SetDirectCashEquip(nSlot, item);
						pBotSession->SetViewCashEquipBitmap(nSlot, true);
					}
				}

				auto pickCashWeapon = [&](int nSlot, char cEquippedType, char cSpecType) -> int {
					int nID = pickCash(nSlot, nPreferredSetID, [&](int nSetID) {
						return catalog.PickRandomCashWeapon(pSpec, nJobTier, cEquippedType, nSetID);
					});
					if (nID <= 0 && cEquippedType != cSpecType)
						nID = pickCash(nSlot, nPreferredSetID, [&](int nSetID) {
							return catalog.PickRandomCashWeapon(pSpec, nJobTier, cSpecType, nSetID);
						});
					return nID;
				};
				int nCashWep1 = pickCashWeapon(CASHEQUIP_WEAPON1, cEquippedMainType, pSpec->cMainWeaponType);
				if (nCashWep1 > 0)
				{
					BuildBotItem(nCashWep1, --serialSeq, pSpec, 0, ItemRoll_None, item);
					pBotSession->GetItem()->SetDirectCashEquip(CASHEQUIP_WEAPON1, item);
					pBotSession->SetViewCashEquipBitmap(CASHEQUIP_WEAPON1, true);
				}
				int nCashWep2 = pickCashWeapon(CASHEQUIP_WEAPON2, cEquippedSubType, pSpec->cSubWeaponType);
				if (nCashWep2 > 0)
				{
					BuildBotItem(nCashWep2, --serialSeq, pSpec, 0, ItemRoll_None, item);
					pBotSession->GetItem()->SetDirectCashEquip(CASHEQUIP_WEAPON2, item);
					pBotSession->SetViewCashEquipBitmap(CASHEQUIP_WEAPON2, true);
				}

				// Slot 15 (CASHEQUIP_EFFECT): Cash Aura / Effect Costume
				int nCashEffect = pickCash(CASHEQUIP_EFFECT, 0, [&](int) { return catalog.PickRandomCashEffect(); });
				if (nCashEffect > 0)
				{
					BuildBotItem(nCashEffect, --serialSeq, pSpec, 0, ItemRoll_None, item);
					pBotSession->GetItem()->SetDirectCashEquip(CASHEQUIP_EFFECT, item);
					pBotSession->SetViewCashEquipBitmap(CASHEQUIP_EFFECT, true);
				}
			}

			pBotSession->SetViewCashEquipBitmap(HIDEHELMET_BITINDEX, false);
		}

		void PopulateBotSkillsGlyphsAndTalismans(
			CDNUserSession* pBotSession,
			const BotJobSpec* pSpec,
			int nBotLevel,
			int nJobTier,
			char cEquippedMainType,
			char cEquippedSubType,
			const HumanBuildProfile& human,
			const PlayerBotsConfig& cfg,
			INT64& serialSeq,
			int& outSkillCount,
			int& outGlyphCount,
			int& outTalismanCount,
			int& outWellspringItemID)
		{
			outSkillCount = 0;
			outGlyphCount = 0;
			outTalismanCount = 0;
			outWellspringItemID = 0;

			TSkillGroup* pSkillGroup = pBotSession->GetSkillData();
			memset(pSkillGroup, 0, sizeof(TSkillGroup));

			int nSkillLevelCap = cfg.syncSkillsToLevel ? nBotLevel : IRINE_LEVEL_CAP;
			float fSkillScale = 1.0f;
			if (cfg.skillPowerPercent > 0)
				fSkillScale = (float)cfg.skillPowerPercent / 100.0f;
			else if (!cfg.learnAllClassSkills)
				fSkillScale = human.fSkillRankRatio;
			if (fSkillScale < 0.35f) fSkillScale = 0.35f;
			if (fSkillScale > 1.0f)  fSkillScale = 1.0f;

			// Build list of unlocked job IDs in priority order (highest unlocked specialization first)
			std::vector<int> unlockedJobs;
			if (nJobTier >= 2) unlockedJobs.push_back(pSpec->cSecondJob);
			if (nJobTier >= 1) unlockedJobs.push_back(pSpec->cFirstJob);
			unlockedJobs.push_back(pSpec->cBaseClass);

			std::map<int, BYTE> mapCandidateLevel;
			std::set<int> usedExclusiveIDs;

			auto computeLearnableLevel = [&](TSkillData* pSkill) -> int {
				if (!pSkill) return 0;
				int nMaxLearnLv = 0;
				for (size_t l = 0; l < pSkill->vLevelDataList.size(); ++l)
				{
					const TSkillLevelData& lvData = pSkill->vLevelDataList[l];
					if (lvData.cLevelLimit <= nSkillLevelCap && lvData.cSkillLevel <= pSkill->nMaxLevel)
					{
						if (lvData.cSkillLevel > nMaxLearnLv)
							nMaxLearnLv = lvData.cSkillLevel;
					}
				}
				if (nMaxLearnLv <= 0)
					return 0;
				int nScaledLv = nMaxLearnLv;
				if (cfg.syncSkillsToLevel && nMaxLearnLv > 1 && fSkillScale < 0.999f)
				{
					nScaledLv = (int)floor((double)nMaxLearnLv * (double)fSkillScale + 0.5);
					if (nScaledLv < 1) nScaledLv = 1;
					if (nScaledLv > nMaxLearnLv) nScaledLv = nMaxLearnLv;
				}
				return nScaledLv;
			};

			// Include all default class creation starter skills (Tumble, Aerial Evasion, base class defaults)
			if (const TDefaultCreateData* pDefCreate = g_pDataManager->GetDefaultCreateData(pSpec->cBaseClass))
			{
				for (int k = 0; k < DEFAULTSKILLMAX; ++k)
				{
					int nDefSkillID = pDefCreate->nDefaultSkillID[k];
					if (nDefSkillID <= 0)
						continue;
					TSkillData* pDefSkill = g_pDataManager->GetSkillData(nDefSkillID);
					if (!pDefSkill)
						continue;
					int nDefLv = computeLearnableLevel(pDefSkill);
					if (nDefLv > 0)
						mapCandidateLevel[nDefSkillID] = (BYTE)nDefLv;
				}
			}

			for (size_t pass = 0; pass < unlockedJobs.size(); ++pass)
			{
				int nJobFilter = unlockedJobs[pass];
				int nTreeCount = g_pDataManager->GetNumSkillTreeData();
				for (int idx = 0; idx < nTreeCount; ++idx)
				{
					TSkillTreeData* pTree = g_pDataManager->GetSkillTreeDataByIndex(idx);
					if (!pTree || pTree->nSkillID <= 0)
						continue;
					TSkillData* pSkill = g_pDataManager->GetSkillData(pTree->nSkillID);
					if (!pSkill || pSkill->nNeedJobID != nJobFilter)
						continue;

					// Verify compatibility against bot's ACTUAL equipped weapons
					bool bWeaponMatch = (pSkill->cNeedWeaponType[0] == -1 && pSkill->cNeedWeaponType[1] == -1)
						|| (pSkill->cNeedWeaponType[0] == cEquippedMainType || pSkill->cNeedWeaponType[0] == cEquippedSubType)
						|| (pSkill->cNeedWeaponType[1] == cEquippedMainType || pSkill->cNeedWeaponType[1] == cEquippedSubType);
					if (!bWeaponMatch)
						continue;

					// When LearnAllClassSkills is enabled, learn ALL class branches (including both Lv40 Ultimates)
					if (!cfg.learnAllClassSkills && pSkill->nExclusiveID > 0 && usedExclusiveIDs.count(pSkill->nExclusiveID))
						continue;

					int nScaledLv = computeLearnableLevel(pSkill);
					if (nScaledLv <= 0)
						continue;

					if (pSkill->nExclusiveID > 0)
						usedExclusiveIDs.insert(pSkill->nExclusiveID);

					mapCandidateLevel[pSkill->nSkillID] = (BYTE)nScaledLv;
				}
			}

			// Guarantee Warrior's Level 10 Dash sprint passive (SkillID 18) is always learned at Lv 10+
			if (pSpec->cBaseClass == 1 && nSkillLevelCap >= 10)
			{
				TSkillData* pDashSkill = g_pDataManager->GetSkillData(18);
				if (pDashSkill)
				{
					int nDashLv = 1;
					for (size_t l = 0; l < pDashSkill->vLevelDataList.size(); ++l)
					{
						const TSkillLevelData& lvData = pDashSkill->vLevelDataList[l];
						if (lvData.cLevelLimit <= nSkillLevelCap && lvData.cSkillLevel <= pDashSkill->nMaxLevel && lvData.cSkillLevel > nDashLv)
							nDashLv = lvData.cSkillLevel;
					}
					mapCandidateLevel[18] = (BYTE)nDashLv;
				}
			}

			// Enforce skill tree parent prerequisites when not in LearnAllClassSkills mode
			if (!cfg.learnAllClassSkills && cfg.respectSkillPrerequisites)
			{
				bool bChanged = true;
				for (int iter = 0; iter < 8 && bChanged; ++iter)
				{
					bChanged = false;
					for (std::map<int, BYTE>::iterator it = mapCandidateLevel.begin(); it != mapCandidateLevel.end(); )
					{
						TSkillTreeData* pTree = g_pDataManager->GetSkillTreeData(it->first);
						bool bPrereqOk = true;
						if (pTree)
						{
							for (int p = 0; p < 3; ++p)
							{
								int nParentID = pTree->nParentSkillID[p];
								int nNeedLv = pTree->nNeedParentSkillLevel[p];
								if (nParentID <= 0 || nNeedLv <= 0)
									continue;
								std::map<int, BYTE>::iterator pit = mapCandidateLevel.find(nParentID);
								if (pit == mapCandidateLevel.end())
								{
									bPrereqOk = false;
									break;
								}
								if (pit->second < (BYTE)nNeedLv)
								{
									// Check if parent CAN reach nNeedLv at nSkillLevelCap
									TSkillData* pParentSk = g_pDataManager->GetSkillData(nParentID);
									int nParentMaxAtLv = 0;
									if (pParentSk)
									{
										for (size_t l = 0; l < pParentSk->vLevelDataList.size(); ++l)
										{
											const TSkillLevelData& lvD = pParentSk->vLevelDataList[l];
											if (lvD.cLevelLimit <= nSkillLevelCap && lvD.cSkillLevel <= pParentSk->nMaxLevel && lvD.cSkillLevel > nParentMaxAtLv)
												nParentMaxAtLv = lvD.cSkillLevel;
										}
									}
									if (nParentMaxAtLv >= nNeedLv)
									{
										pit->second = (BYTE)nNeedLv;
									}
									else
									{
										bPrereqOk = false;
										break;
									}
								}
							}
						}
						if (!bPrereqOk)
						{
							it = mapCandidateLevel.erase(it);
							bChanged = true;
						}
						else
						{
							++it;
						}
					}
				}
			}

			// Write learned skills chronologically (base -> 1st -> 2nd job), then any remaining starter skills
			std::set<int> learnedIDs;
			int nWriteIdx = 0;
			for (int pass = (int)unlockedJobs.size() - 1; pass >= 0 && nWriteIdx < SKILLMAX; --pass)
			{
				int nJobFilter = unlockedJobs[pass];
				for (std::map<int, BYTE>::const_iterator it = mapCandidateLevel.begin(); it != mapCandidateLevel.end() && nWriteIdx < SKILLMAX; ++it)
				{
					TSkillData* pSkill = g_pDataManager->GetSkillData(it->first);
					if (!pSkill || pSkill->nNeedJobID != nJobFilter)
						continue;
					if (learnedIDs.count(pSkill->nSkillID))
						continue;
					learnedIDs.insert(pSkill->nSkillID);

					pSkillGroup->SkillList[nWriteIdx].nSkillID = pSkill->nSkillID;
					pSkillGroup->SkillList[nWriteIdx].cSkillLevel = it->second;
					pSkillGroup->SkillList[nWriteIdx].nCoolTime = 0;
					pSkillGroup->SkillList[nWriteIdx].bLock = false;
					++nWriteIdx;
				}
			}
			for (std::map<int, BYTE>::const_iterator it = mapCandidateLevel.begin(); it != mapCandidateLevel.end() && nWriteIdx < SKILLMAX; ++it)
			{
				if (learnedIDs.count(it->first))
					continue;
				learnedIDs.insert(it->first);
				pSkillGroup->SkillList[nWriteIdx].nSkillID = it->first;
				pSkillGroup->SkillList[nWriteIdx].cSkillLevel = it->second;
				pSkillGroup->SkillList[nWriteIdx].nCoolTime = 0;
				pSkillGroup->SkillList[nWriteIdx].bLock = false;
				++nWriteIdx;
			}
			outSkillCount = nWriteIdx;

			// =========================================================================
			// Heraldries (Glyphs), Wellsprings (Cap 60), & Talismans (Cap 70+)
			// =========================================================================
			const bool bEndgameMode = (cfg.gearSyncMode == Irine::Modules::GEAR_SYNC_FIXED_ENDGAME);
			const bool bFullCrests = cfg.fullBotCrests;
			const bool bUnlockedHeraldry = bFullCrests || bEndgameMode || (nBotLevel >= 10);
			const int nBaselineGearRank = BotUtil::ComputeSyncedGearRank(nBotLevel, human.nEquippedNormalCount, human.fAvgRank, cfg);

			int nTargetEnhGlyphs = 0;
			int nTargetSkillGlyphs = 0;
			bool bWantSpecialGlyph = false;
			int nTargetCashGlyphs = 0;
			int nTargetDragonGlyphs = 0;

			if (bFullCrests)
			{
				// Equip ALL 20/20 crest slots: 8 Enhancement + 4 Skill + 1 Special + 3 Cash + 4 Dragon Expedition
				nTargetEnhGlyphs = 8;
				nTargetSkillGlyphs = 4;
				bWantSpecialGlyph = true;
				nTargetCashGlyphs = 3;
				nTargetDragonGlyphs = 4;
			}
			else if (bUnlockedHeraldry && !cfg.strictPlayerMatch)
			{
				nTargetEnhGlyphs = 8;
				nTargetSkillGlyphs = 4;
				bWantSpecialGlyph = (nBotLevel >= 16 || human.bHasSpecialGlyph);
				nTargetCashGlyphs = bEndgameMode ? 3 : human.nCashGlyphCount;
				nTargetDragonGlyphs = (bEndgameMode || nBotLevel >= IRINE_LEVEL_CAP) ? max(4, human.nDragonGlyphCount) : human.nDragonGlyphCount;
			}
			else if (cfg.matchPlayerGlyphs)
			{
				nTargetEnhGlyphs = human.nEnhGlyphCount;
				nTargetSkillGlyphs = human.nSkillGlyphCount;
				bWantSpecialGlyph = human.bHasSpecialGlyph;
				nTargetCashGlyphs = human.nCashGlyphCount;
				nTargetDragonGlyphs = human.nDragonGlyphCount;
			}

			int nGlyphRankCap = (bEndgameMode || bFullCrests)
				? cfg.maxGearRank
				: min(max(max(nBaselineGearRank, (int)ITEMRANK_C), human.nMaxGlyphRank + max(0, cfg.gearQualityOffset)), cfg.maxGearRank);
			if (cfg.strictPlayerMatch)
				nGlyphRankCap = min((int)(human.fAvgGlyphRank + 0.5f), cfg.maxGearRank);
			int nGlyphLevelCap = bEndgameMode ? IRINE_LEVEL_CAP : max(nBotLevel, 10);
			bool bRollExtraOptions = bEndgameMode || bFullCrests || human.bHasPotentials || (nBotLevel >= 10);
			int nGlyphOptionsLeft = human.nGlyphOptionCount;
			auto rollForGlyph = [&]() -> int {
				if (!cfg.strictPlayerMatch)
					return bRollExtraOptions ? ItemRoll_Best : ItemRoll_None;
				return (nGlyphOptionsLeft-- > 0) ? (ItemRoll_RandomOption | ItemRoll_RandomPotential) : ItemRoll_None;
			};

			const CBotCatalog& catalog = CBotCatalog::GetInstance();
			DNTableFileFormat* pItemSox = GetDNTable(CDnTableDB::TITEM);

			std::set<int> usedGlyphTypeParams;
			std::vector<std::pair<int, int>> rankedStatGlyphs;
			if (nTargetEnhGlyphs > 0 || nTargetCashGlyphs > 0)
			{
				const std::vector<int>& statGlyphs = catalog.GetStatGlyphPool();
				auto collectStatGlyphs = [&](int nMaxLv, int nMaxRk) {
					rankedStatGlyphs.clear();
					for (size_t i = 0; i < statGlyphs.size(); ++i)
					{
						int nGlyphID = statGlyphs[i];
						const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
						if (!pItemData || !pItemSox || !pItemSox->IsExistItem(nGlyphID))
							continue;
						if (pItemData->cLevelLimit > nMaxLv || pItemData->cRank > nMaxRk)
							continue;

						int nState1 = pItemSox->GetFieldFromLablePtr(nGlyphID, "_State1")->GetInteger();
						int nClassWeight = ScoreStatForClassSpec(nState1, pSpec);
						if (nClassWeight < 0)
							continue; // Never equip wrong attack type (e.g. MAtk on Warrior or PAtk on Sorceress)

						double fStateMin = atof(pItemSox->GetFieldFromLablePtr(nGlyphID, "_State1_Min")->GetString());
						// Score by class stat priority first, then highest usable level & rank, then stat magnitude
						int nScore = nClassWeight * 10000
							+ (int)pItemData->cLevelLimit * 250
							+ (int)pItemData->cRank * 1200
							+ (int)(fStateMin * 2.0);
						rankedStatGlyphs.push_back(std::make_pair(nScore, nGlyphID));
					}
					std::sort(rankedStatGlyphs.begin(), rankedStatGlyphs.end(), [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
						return a.first > b.first;
					});
				};
				collectStatGlyphs(nGlyphLevelCap, nGlyphRankCap);
				if (bFullCrests && (int)rankedStatGlyphs.size() < 12)
					collectStatGlyphs(IRINE_LEVEL_CAP, ITEMRANK_SS);

				int nEnhSlot = GLYPH_ENCHANT1;
				for (size_t i = 0; i < rankedStatGlyphs.size() && (nEnhSlot - GLYPH_ENCHANT1) < nTargetEnhGlyphs && nEnhSlot <= GLYPH_ENCHANT8; ++i)
				{
					int nGlyphID = rankedStatGlyphs[i].second;
					const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
					if (!pItemData) continue;
					int nFamily = pItemData->nTypeParam[1];
					if (nFamily > 0 && usedGlyphTypeParams.count(nFamily))
						continue;
					if (nFamily > 0) usedGlyphTypeParams.insert(nFamily);
					TItem glyphItem;
					BuildBotItem(nGlyphID, --serialSeq, pSpec, 0, rollForGlyph(), glyphItem);
					pBotSession->GetItem()->SetDirectGlyph(nEnhSlot++, glyphItem);
					++outGlyphCount;
				}
			}

			std::vector<std::pair<int, int>> rankedSkillGlyphs;
			std::set<int> usedSkillCrests;
			size_t nSkillCursor = 0;
			if (nTargetSkillGlyphs > 0 || nTargetCashGlyphs > 0)
			{
				const std::vector<int>& skillGlyphs = catalog.GetSkillGlyphPool();
				auto collectSkillGlyphs = [&](int nMaxLv, int nMaxRk, bool bRequireLearned) {
					rankedSkillGlyphs.clear();
					for (size_t i = 0; i < skillGlyphs.size(); ++i)
					{
						int nGlyphID = skillGlyphs[i];
						TGlyphSkillData* pGlyphData = g_pDataManager->GetGlyphSkillData(nGlyphID);
						const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
						if (!pGlyphData || !pItemData)
							continue;
						if (bRequireLearned && !learnedIDs.count(pGlyphData->nSkillID))
							continue;
						if (pItemData->cLevelLimit > nMaxLv || pItemData->cRank > nMaxRk)
							continue;
						TSkillData* pSkData = g_pDataManager->GetSkillData(pGlyphData->nSkillID);
						if (!pSkData)
							continue;
						if (!bRequireLearned)
						{
							bool bClassSkill = (pSkData->nNeedJobID == pSpec->cBaseClass || pSkData->nNeedJobID == pSpec->cFirstJob || pSkData->nNeedJobID == pSpec->cSecondJob);
							if (!bClassSkill)
								continue;
						}

						// Prioritize signature 2nd Job & 1st Job active skills and core class abilities
						int nJobTierBonus = 100;
						if (pSkData->nNeedJobID == pSpec->cSecondJob) nJobTierBonus = 900;
						else if (pSkData->nNeedJobID == pSpec->cFirstJob) nJobTierBonus = 500;
						if (learnedIDs.count(pGlyphData->nSkillID))
							nJobTierBonus += 300;

						int nSkillLvReq = !pSkData->vLevelDataList.empty() ? (int)pSkData->vLevelDataList[0].cLevelLimit : 1;
						int nScore = nJobTierBonus * 1000
							+ (int)pItemData->cRank * 4000
							+ nSkillLvReq * 60
							+ (int)pItemData->cLevelLimit * 100;
						rankedSkillGlyphs.push_back(std::make_pair(nScore, nGlyphID));
					}
					std::sort(rankedSkillGlyphs.begin(), rankedSkillGlyphs.end(), [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
						return a.first > b.first;
					});
				};
				collectSkillGlyphs(nGlyphLevelCap, nGlyphRankCap, true);
				if (bFullCrests && (int)rankedSkillGlyphs.size() < 4)
					collectSkillGlyphs(IRINE_LEVEL_CAP, ITEMRANK_SS, true);
				if (bFullCrests && (int)rankedSkillGlyphs.size() < 4)
					collectSkillGlyphs(IRINE_LEVEL_CAP, ITEMRANK_SS, false);

				int nSkillSlot = GLYPH_SKILL1;
				for (; nSkillCursor < rankedSkillGlyphs.size() && (nSkillSlot - GLYPH_SKILL1) < nTargetSkillGlyphs && nSkillSlot <= GLYPH_SKILL4; ++nSkillCursor)
				{
					int nGlyphID = rankedSkillGlyphs[nSkillCursor].second;
					TGlyphSkillData* pGlyphData = g_pDataManager->GetGlyphSkillData(nGlyphID);
					const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
					if (!pGlyphData || !pItemData || usedSkillCrests.count(pGlyphData->nSkillID))
						continue;
					if (pItemData->nTypeParam[1] > 0 && usedGlyphTypeParams.count(pItemData->nTypeParam[1]))
						continue;
					usedSkillCrests.insert(pGlyphData->nSkillID);
					if (pItemData->nTypeParam[1] > 0) usedGlyphTypeParams.insert(pItemData->nTypeParam[1]);
					TItem glyphItem;
					BuildBotItem(nGlyphID, --serialSeq, pSpec, 0, ItemRoll_None, glyphItem);
					pBotSession->GetItem()->SetDirectGlyph(nSkillSlot++, glyphItem);
					++outGlyphCount;
				}
			}

			if (bWantSpecialGlyph)
			{
				const std::vector<int>& specialGlyphs = catalog.GetSpecialGlyphPool();
				auto pickSpecialGlyph = [&](int nMaxLv, int nMaxRk) -> int {
					int nBestID = 0;
					int nBestScore = -1;
					for (size_t i = 0; i < specialGlyphs.size(); ++i)
					{
						int nGlyphID = specialGlyphs[i];
						const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
						if (!pItemData || pItemData->cLevelLimit > nMaxLv || pItemData->cRank > nMaxRk)
							continue;
						if (!ParseJobListMatchForTier(pItemData, pSpec, nJobTier))
							continue;
						int nScore = pItemData->cLevelLimit * 100 + pItemData->cRank * 50 + (rand() % 25);
						if (nScore > nBestScore)
						{
							nBestScore = nScore;
							nBestID = nGlyphID;
						}
					}
					return nBestID;
				};
				int nBestSpecialID = pickSpecialGlyph(nGlyphLevelCap, nGlyphRankCap);
				if (nBestSpecialID <= 0 && bFullCrests)
					nBestSpecialID = pickSpecialGlyph(IRINE_LEVEL_CAP, ITEMRANK_SS);
				if (nBestSpecialID > 0)
				{
					const TItemData* pSpecItem = g_pDataManager->GetItemData(nBestSpecialID);
					if (pSpecItem && pSpecItem->nTypeParam[1] > 0) usedGlyphTypeParams.insert(pSpecItem->nTypeParam[1]);
					TItem glyphItem;
					BuildBotItem(nBestSpecialID, --serialSeq, pSpec, 0, ItemRoll_None, glyphItem);
					pBotSession->GetItem()->SetDirectGlyph(GLYPH_SPECIALSKILL, glyphItem);
					++outGlyphCount;
				}
			}

			if (nTargetCashGlyphs > 0)
			{
				TCashGlyphData* pCashGlyphExpire = pBotSession->GetItem()->GetGlyphExpireDate();
				if (pCashGlyphExpire)
				{
					__time64_t tFuture = _time64(NULL) + 86400LL * 365LL;
					for (int c = 0; c < nTargetCashGlyphs && c < 3; ++c)
					{
						pCashGlyphExpire[c].cActiveGlyph = (BYTE)(c + 1);
						pCashGlyphExpire[c].tGlyphExpireDate = tFuture;
					}
				}
				int nCashGlyphSlot = GLYPH_CASH1;
				for (; nSkillCursor < rankedSkillGlyphs.size() && (nCashGlyphSlot - GLYPH_CASH1) < nTargetCashGlyphs && nCashGlyphSlot <= GLYPH_CASH3; ++nSkillCursor)
				{
					int nGlyphID = rankedSkillGlyphs[nSkillCursor].second;
					TGlyphSkillData* pGlyphData = g_pDataManager->GetGlyphSkillData(nGlyphID);
					const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
					if (!pGlyphData || !pItemData || usedSkillCrests.count(pGlyphData->nSkillID))
						continue;
					if (pItemData->nTypeParam[1] > 0 && usedGlyphTypeParams.count(pItemData->nTypeParam[1]))
						continue;
					usedSkillCrests.insert(pGlyphData->nSkillID);
					if (pItemData->nTypeParam[1] > 0) usedGlyphTypeParams.insert(pItemData->nTypeParam[1]);
					TItem glyphItem;
					BuildBotItem(nGlyphID, --serialSeq, pSpec, 0, ItemRoll_None, glyphItem);
					pBotSession->GetItem()->SetDirectGlyph(nCashGlyphSlot++, glyphItem);
					++outGlyphCount;
				}
				for (size_t i = 0; i < rankedStatGlyphs.size() && (nCashGlyphSlot - GLYPH_CASH1) < nTargetCashGlyphs && nCashGlyphSlot <= GLYPH_CASH3; ++i)
				{
					int nGlyphID = rankedStatGlyphs[i].second;
					const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
					if (!pItemData) continue;
					if (pItemData->nTypeParam[1] > 0 && usedGlyphTypeParams.count(pItemData->nTypeParam[1]))
						continue;
					if (pItemData->nTypeParam[1] > 0) usedGlyphTypeParams.insert(pItemData->nTypeParam[1]);
					TItem glyphItem;
					BuildBotItem(nGlyphID, --serialSeq, pSpec, 0, rollForGlyph(), glyphItem);
					pBotSession->GetItem()->SetDirectGlyph(nCashGlyphSlot++, glyphItem);
					++outGlyphCount;
				}
			}

#if defined(PRE_ADD_DRAGON_FELLOWSHIP_GLYPH) && IRINE_FEATURE_DRAGON_FELLOWSHIP_GLYPH
			if (nTargetDragonGlyphs > 0)
			{
				const std::vector<int>& dragonGlyphs = catalog.GetDragonGlyphPool();
				std::vector<std::pair<int, int>> rankedDragonGlyphs;
				auto collectDragonGlyphs = [&](int nMaxLv, int nMaxRk) {
					rankedDragonGlyphs.clear();
					for (size_t i = 0; i < dragonGlyphs.size(); ++i)
					{
						int nGlyphID = dragonGlyphs[i];
						const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
						if (!pItemData || pItemData->cLevelLimit > nMaxLv || pItemData->cRank > nMaxRk)
							continue;
						if (!ParseJobListMatchForTier(pItemData, pSpec, nJobTier))
							continue;
						int nClassWeight = 200;
						if (pItemSox && pItemSox->IsExistItem(nGlyphID))
						{
							int nState1 = pItemSox->GetFieldFromLablePtr(nGlyphID, "_State1")->GetInteger();
							nClassWeight = ScoreStatForClassSpec(nState1, pSpec);
						}
						int nScore = nClassWeight * 1000 + (int)pItemData->cLevelLimit * 100 + (int)pItemData->cRank * 300;
						rankedDragonGlyphs.push_back(std::make_pair(nScore, nGlyphID));
					}
					std::sort(rankedDragonGlyphs.begin(), rankedDragonGlyphs.end(), [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
						return a.first > b.first;
					});
				};
				collectDragonGlyphs(nGlyphLevelCap, nGlyphRankCap);
				if (bFullCrests && (int)rankedDragonGlyphs.size() < 4)
					collectDragonGlyphs(IRINE_LEVEL_CAP, ITEMRANK_SS);

				int nDragonSlot = GLYPH_DRAGON1;
				for (size_t i = 0; i < rankedDragonGlyphs.size() && (nDragonSlot - GLYPH_DRAGON1) < nTargetDragonGlyphs && nDragonSlot <= GLYPH_DRAGON4; ++i)
				{
					int nGlyphID = rankedDragonGlyphs[i].second;
					const TItemData* pItemData = g_pDataManager->GetItemData(nGlyphID);
					if (!pItemData) continue;
					if (pItemData->nTypeParam[1] > 0 && usedGlyphTypeParams.count(pItemData->nTypeParam[1]))
						continue;
					if (pItemData->nTypeParam[1] > 0) usedGlyphTypeParams.insert(pItemData->nTypeParam[1]);
					TItem glyphItem;
					BuildBotItem(nGlyphID, --serialSeq, pSpec, 0, rollForGlyph(), glyphItem);
					pBotSession->GetItem()->SetDirectGlyph(nDragonSlot++, glyphItem);
					++outGlyphCount;
				}
			}
#endif

#if IRINE_FEATURE_WELLSPRING
			// Cap 60 Wellsprings (ITEMTYPE_SOURCE = 90 from itemtable_source.dnt)
			if (cfg.equipBotWellsprings)
			{
				int nWellspringID = catalog.PickBestWellspring(pSpec, nJobTier, nGlyphLevelCap, nGlyphRankCap);
				if (nWellspringID > 0)
				{
					const TItemData* pSrcItem = g_pDataManager->GetItemData(nWellspringID);
					if (pSrcItem && pSrcItem->nSkillID > 0)
					{
						__time64_t tFuture = _time64(NULL) + 86400LL * 30LL;
#if defined(PRE_ADD_NAMEDITEM_SYSTEM)
						pBotSession->GetItem()->AddEffectSkillItem(--serialSeq, nWellspringID, pSrcItem->nSkillID, pSrcItem->cSkillLevel, tFuture, true);
#else
						pBotSession->GetItem()->SetSource(--serialSeq, nWellspringID, (time_t)tFuture);
#endif
						outWellspringItemID = nWellspringID;
					}
				}
			}
#endif

#if defined(PRE_ADD_TALISMAN_SYSTEM) && IRINE_FEATURE_TALISMAN_GAMEPLAY
			// Cap 70+ Talisman system (compiled out under CAP_60)
			int nTargetTalismans = (cfg.matchPlayerTalismans && human.nTalismanCount > 0)
				? human.nTalismanCount
				: 0;
			if (nTargetTalismans > 0)
			{
				int nTaliRankCap = bEndgameMode
					? cfg.maxGearRank
					: min(max(max(nBaselineGearRank, (int)ITEMRANK_C), human.nMaxTalismanRank + max(0, cfg.gearQualityOffset)), cfg.maxGearRank);

				const std::vector<int>& taliPool = catalog.GetTalismanPool();
				std::vector<std::pair<int, int>> rankedTalismans;
				for (size_t i = 0; i < taliPool.size(); ++i)
				{
					int nTaliID = taliPool[i];
					const TItemData* pItemData = g_pDataManager->GetItemData(nTaliID);
					TTalismanData* pTaliData = g_pDataManager->GetTalismanData(nTaliID);
					if (!pItemData || !pTaliData || !pItemSox || !pItemSox->IsExistItem(nTaliID))
						continue;
					// Only equip Normal stat talismans (_Type == 0) in combat slots, capped to target grade
					if (pTaliData->cType != 0 || pItemData->cRank > nTaliRankCap)
						continue;

					int nState1 = pItemSox->GetFieldFromLablePtr(nTaliID, "_State1")->GetInteger();
					int nClassWeight = ScoreStatForClassSpec(nState1, pSpec);
					if (nClassWeight < 0)
						continue; // Never equip wrong attack type for this class

					double fStateMin = atof(pItemSox->GetFieldFromLablePtr(nTaliID, "_State1_Min")->GetString());
					// Score by class stat priority first (so #1 stat goes to 200% slot, #2 to 200%, #3/#4 to 175%, etc.),
					// then rank closeness to nTaliRankCap, then highest stat tier within that family!
					int nScore = nClassWeight * 10000
						+ (int)pItemData->cRank * 1500
						+ (int)(fStateMin * 1.5);
					rankedTalismans.push_back(std::make_pair(nScore, nTaliID));
				}
				std::sort(rankedTalismans.begin(), rankedTalismans.end(), [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
					return a.first > b.first;
				});

				// Order open basic talisman slots by DESCENDING efficiency:
				// Slots 4 & 8 (200%) -> Slots 5 & 9 (175%) -> Slots 6 & 10 (125%) -> Slots 7 & 11 (100%)
				std::vector<std::pair<float, int>> openBasicSlots;
				for (int slot = TALISMAN_BASIC_START; slot <= TALISMAN_BASIC_END; ++slot)
				{
					if (!g_pDataManager->IsTalismanSlotService(slot) || !g_pDataManager->IsTalismanSlotLevel(slot, nBotLevel))
						continue;
					openBasicSlots.push_back(std::make_pair(g_pDataManager->GetTalismanSlotEfficiency(slot), slot));
				}
				std::stable_sort(openBasicSlots.begin(), openBasicSlots.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
					return a.first > b.first;
				});

				// Deduplicate by Talisman family (_TypeParam2 / nTypeParam[1]) just like CDNUserItem::_FromInvenToTalisman
				std::set<int> usedTaliFamilies;
				size_t nTaliCursor = 0;
				for (size_t s = 0; s < openBasicSlots.size() && outTalismanCount < nTargetTalismans; ++s)
				{
					int nSlot = openBasicSlots[s].second;
					while (nTaliCursor < rankedTalismans.size())
					{
						int nTaliID = rankedTalismans[nTaliCursor++].second;
						const TItemData* pTD = g_pDataManager->GetItemData(nTaliID);
						if (!pTD)
							continue;
						int nFamily = pTD->nTypeParam[1];
						if (nFamily > 0 && usedTaliFamilies.count(nFamily))
							continue;
						if (nFamily > 0)
							usedTaliFamilies.insert(nFamily);

						TItem taliItem;
						BuildBotItem(nTaliID, --serialSeq, pSpec, 0, rollForGlyph(), taliItem);
						pBotSession->GetItem()->SetDirectTalisman(nSlot, taliItem);
						++outTalismanCount;
						break;
					}
				}
			}
#endif
		}

		bool IsBotNameUsedInRoom(CDNGameRoom* pRoom, const WCHAR* wszCandidate)
		{
			if (!pRoom || !wszCandidate)
				return false;
			for (UINT i = 0; i < pRoom->GetUserCount(); ++i)
			{
				CDNUserSession* pSess = pRoom->GetUserData(i);
				if (pSess && pSess->GetCharacterName() && _wcsicmp(pSess->GetCharacterName(), wszCandidate) == 0)
					return true;
			}
			return false;
		}

		void GenerateRandomBotName(const BotJobSpec* pSpec, CDNGameRoom* pRoom, int nBotSlotIndex, WCHAR* wszOut, size_t cchOut)
		{
			static const WCHAR* kMaleNames[] = {
				L"Liam", L"Marcus", L"Kael", L"Ren", L"Dante", L"Noah", L"Leon", L"Zane",
				L"Lucas", L"Cole", L"Kai", L"Evan", L"Owen", L"Dylan", L"Asher", L"Jude",
				L"Soren", L"Caleb", L"Axel", L"Ryan", L"Theo", L"Vance", L"Nolan", L"Milo",
				L"Gavin", L"Ezra", L"Riven", L"Jayce", L"Aiden", L"Troy", L"Sora", L"Kenji",
				L"Kuro", L"Luka", L"Vex", L"Ryu", L"Jace", L"Cain", L"Finn", L"Rowan"
			};
			static const WCHAR* kFemaleNames[] = {
				L"Jane", L"Aria", L"Luna", L"Chloe", L"Maya", L"Elena", L"Yuki", L"Hana",
				L"Iris", L"Nora", L"Freya", L"Mina", L"Zoe", L"Kira", L"Claire", L"Vera",
				L"Sera", L"Lina", L"Rina", L"Faye", L"Yuna", L"Emi", L"Tessa", L"Naomi",
				L"Alice", L"Ruby", L"Vivi", L"Aoi", L"Mei", L"Rhea", L"Kanna", L"Miyu",
				L"Saya", L"Nadia", L"Celine", L"Ivy", L"Gwen", L"Nana", L"Hazel", L"Sora"
			};

			bool bMaleClass = (pSpec && (pSpec->cBaseClass == 1 || pSpec->cBaseClass == 4));
			const WCHAR** pPool = bMaleClass ? kMaleNames : kFemaleNames;
			size_t nPoolCount = bMaleClass ? _countof(kMaleNames) : _countof(kFemaleNames);

			static LONG s_NameCounter = 0;
			DWORD dwSeed = GetTickCount()
				^ (DWORD)(InterlockedIncrement(&s_NameCounter) * 2654435761U)
				^ (pRoom ? (pRoom->GetRoomID() * 2246822519U) : 0U)
				^ ((DWORD)(nBotSlotIndex + 1) * 3266489917U);
			dwSeed ^= (dwSeed >> 16);
			dwSeed *= 0x7feb352dU;
			dwSeed ^= (dwSeed >> 15);
			dwSeed *= 0x846ca68bU;
			dwSeed ^= (dwSeed >> 16);

			size_t nStart = (size_t)(dwSeed % nPoolCount);
			for (size_t attempt = 0; attempt < nPoolCount; ++attempt)
			{
				const WCHAR* pPicked = pPool[(nStart + attempt) % nPoolCount];
				swprintf_s(wszOut, cchOut, L"[BOT]%s", pPicked);
				if (!IsBotNameUsedInRoom(pRoom, wszOut))
					return;
			}

			swprintf_s(wszOut, cchOut, L"[BOT]%s%d", pPool[nStart], nBotSlotIndex + 1);
		}
	}

	bool PopulateBotSession(CDNUserSession* pBotSession, const BotJobSpec* pSpec, int nBotSlotIndex, const HumanBuildProfile& humanProfile)
	{
		return PopulateBotSession(pBotSession, pSpec, nBotSlotIndex, humanProfile, PlayerBotsModule::GetActiveConfig());
	}

	bool PopulateBotSession(CDNUserSession* pBotSession, const BotJobSpec* pSpec, int nBotSlotIndex, const HumanBuildProfile& humanProfile, const PlayerBotsConfig& cfg)
	{
		if (!pBotSession || !pSpec || !g_pDataManager)
			return false;

		const int nBotLevel = BotUtil::ComputeSyncedBotLevel(humanProfile.nLevel, cfg);
		const int nJobTier = BotUtil::ResolveUnlockedJobTier(nBotLevel, cfg.unlockJobByLevel);

		pBotSession->SetAIBot(true);
		WCHAR wszBotName[NAMELENMAX] = { 0 };
		GenerateRandomBotName(pSpec, pBotSession->GetGameRoom(), nBotSlotIndex, wszBotName, _countof(wszBotName));
		pBotSession->SetCharacterName(wszBotName);

		TCharacterStatus* pStatus = pBotSession->GetStatusData();
		pStatus->cClass = (char)pSpec->cBaseClass;
		pStatus->cLevel = (BYTE)nBotLevel;
		pStatus->nExp = g_pDataManager->GetExp(pSpec->cBaseClass, (BYTE)nBotLevel);

		memset(pStatus->cJobArray, 0, sizeof(pStatus->cJobArray));
		pStatus->cJobArray[0] = pSpec->cBaseClass;
		if (nJobTier == 0)
		{
			pStatus->cJob = pSpec->cBaseClass;
		}
		else if (nJobTier == 1)
		{
			pStatus->cJob = pSpec->cFirstJob;
			pStatus->cJobArray[1] = pSpec->cFirstJob;
		}
		else
		{
			pStatus->cJob = pSpec->cSecondJob;
			pStatus->cJobArray[1] = pSpec->cFirstJob;
			pStatus->cJobArray[2] = pSpec->cSecondJob;
		}

		pStatus->wFatigue = 0;
		pStatus->cRebirthCoin = 0;

		static LONG s_BotItemSerialCounter = 0;
		INT64 serialSeq = -1000000LL * (nBotSlotIndex + 1) - (INT64)InterlockedIncrement(&s_BotItemSerialCounter) * 100LL;

		char cEquippedMainType = pSpec->cMainWeaponType;
		char cEquippedSubType = pSpec->cSubWeaponType;
		int nTargetRank = 0;
		int nTargetEnchant = 0;
		int nSkillCount = 0;
		int nGlyphCount = 0;
		int nTalismanCount = 0;
		int nWellspringID = 0;

		PopulateBotAppearance(pBotSession, pSpec, nBotSlotIndex, serialSeq);
		PopulateBotEquipment(
			pBotSession, pSpec, nBotLevel, nJobTier, humanProfile, cfg, serialSeq,
			cEquippedMainType, cEquippedSubType, nTargetRank, nTargetEnchant);
		PopulateBotSkillsGlyphsAndTalismans(
			pBotSession, pSpec, nBotLevel, nJobTier, cEquippedMainType, cEquippedSubType,
			humanProfile, cfg, serialSeq, nSkillCount, nGlyphCount, nTalismanCount, nWellspringID);

		int nCashCount = 0;
		for (int cs = 0; cs < CASHEQUIPMAX; ++cs)
		{
			const TItem* pC = pBotSession->GetItem()->GetCashEquip(cs);
			if (pC && pC->nItemID > 0)
				++nCashCount;
		}
		const TItem* pCashW1 = pBotSession->GetItem()->GetCashEquip(CASHEQUIP_WEAPON1);
		const TItem* pCashW2 = pBotSession->GetItem()->GetCashEquip(CASHEQUIP_WEAPON2);
		const TItem* pCashFx = pBotSession->GetItem()->GetCashEquip(CASHEQUIP_EFFECT);
		g_Log.Log(LogType::_NORMAL,
			L"[AIBot] Built Bot=%s Lv=%d(Human=%d) Job=%d(Tier=%d) GearRank=%d +%d Cash=%d/%d(W1=%d,W2=%d,Fx=%d) Skills=%d Glyphs=%d/%d Wellspring=%d Talismans=%d\n",
			wszBotName, nBotLevel, humanProfile.nLevel, (int)pStatus->cJob, nJobTier,
			nTargetRank, nTargetEnchant, nCashCount, (int)CASHEQUIPMAX,
			pCashW1 ? pCashW1->nItemID : 0, pCashW2 ? pCashW2->nItemID : 0, pCashFx ? pCashFx->nItemID : 0,
			nSkillCount, nGlyphCount, (int)GLYPHMAX, nWellspringID, nTalismanCount);

		pBotSession->SetLoadingComplete(true);
		pBotSession->SetSessionState(SESSION_STATE_READY_TO_SYNC);
		return true;
	}

	bool PopulateBotSession(CDNUserSession* pBotSession, const BotJobSpec* pSpec, int nBotSlotIndex, int nTargetLevel)
	{
		HumanBuildProfile fallback;
		fallback.nLevel = nTargetLevel;
		return PopulateBotSession(pBotSession, pSpec, nBotSlotIndex, fallback);
	}
}

bool CDNGameRoom::HasAIBots()
{
	for( int i = 0; i < (int)m_VecMember.size(); ++i )
	{
		if( m_VecMember[i].pSession && m_VecMember[i].pSession->bIsAIBot() )
			return true;
	}
	return false;
}

int CDNGameRoom::ResolveTargetMapIndex( int nMapIdx, int nGateIdx, int nGateSelect, bool bDirectConnect )
{
	if( bDirectConnect || nMapIdx <= 0 || nGateIdx < 1 || nGateIdx > DNWORLD_GATE_COUNT )
		return nMapIdx;

	DNTableFileFormat* pSox = GetDNTable( CDnTableDB::TMAP );
	if( !pSox || !pSox->IsExistItem( nMapIdx ) )
		return nMapIdx;

	char szLabel[64];
	sprintf_s( szLabel, "_Gate%d_MapIndex_txt", nGateIdx );
	DNTableCell* pCell = pSox->GetFieldFromLablePtr( nMapIdx, szLabel );
	if( !pCell )
		return nMapIdx;

	char* pszGateMapIndexs = pCell->GetString();
	if( !pszGateMapIndexs || !pszGateMapIndexs[0] )
		return nMapIdx;

	std::vector<std::string> vGateMapIndexs;
	TokenizeA( pszGateMapIndexs, vGateMapIndexs, ";" );
	if( nGateSelect >= 0 && nGateSelect < (int)vGateMapIndexs.size() )
	{
		int nResolved = atoi( vGateMapIndexs[nGateSelect].c_str() );
		if( nResolved > 0 )
			return nResolved;
	}
	return nMapIdx;
}

int CDNGameRoom::GetTargetMapAIBotCount( int nTargetMapIdx, bool bContinueStage, int nCurrentBots, TDUNGEONDIFFICULTY StageDifficulty )
{
	const Irine::Modules::PlayerBotsConfig& cfg = Irine::Modules::PlayerBotsModule::GetActiveConfig();
	if( !cfg.enabled || cfg.maxBotsPerParty <= 0 )
		return 0;

	if( bIsPvPRoom() || bIsFarmRoom() || nTargetMapIdx <= 0 )
		return 0;

	DNTableFileFormat* pSox = GetDNTable( CDnTableDB::TMAP );
	if( !pSox || !pSox->IsExistItem( nTargetMapIdx ) )
		return 0;

	EWorldEnum::MapTypeEnum MapType = (EWorldEnum::MapTypeEnum)pSox->GetFieldFromLablePtr( nTargetMapIdx, "_MapType" )->GetInteger();
	if( MapType != EWorldEnum::MapTypeDungeon )
		return 0;

	EWorldEnum::MapSubTypeEnum MapSubType = (EWorldEnum::MapSubTypeEnum)pSox->GetFieldFromLablePtr( nTargetMapIdx, "_MapSubType" )->GetInteger();
	if( MapSubType == EWorldEnum::MapSubTypePvPVillage || MapSubType == EWorldEnum::MapSubTypePvPLobby )
		return 0;

	bool bIsNest = ( MapSubType == EWorldEnum::MapSubTypeNest || MapSubType == EWorldEnum::MapSubTypeNestNormal );
	if( bIsNest && !cfg.autoSummonInNests )
		return 0;
	if( !bIsNest && !cfg.autoSummonInDungeons )
		return 0;

	// Exclude Easy (0) and Normal (1) regular stages when configured
	if( cfg.excludeEasyAndNormal && MapSubType == EWorldEnum::MapSubTypeNone &&
		( StageDifficulty == Dungeon::Difficulty::Easy || StageDifficulty == Dungeon::Difficulty::Normal ) )
		return 0;

	int nEnterTableID = pSox->GetFieldFromLablePtr( nTargetMapIdx, "_EnterConditionTableID" )->GetInteger();
	if( nEnterTableID <= 0 )
	{
		if( bContinueStage && nCurrentBots > 0 )
			return min( nCurrentBots, cfg.maxBotsPerParty );
		return 0;
	}

	DNTableFileFormat* pDungeonSOX = GetDNTable( CDnTableDB::TDUNGEONENTER );
	if( !pDungeonSOX || !pDungeonSOX->IsExistItem( nEnterTableID ) )
		return ( bContinueStage && nCurrentBots > 0 ) ? min( nCurrentBots, cfg.maxBotsPerParty ) : 0;

	int nMaxParty = pDungeonSOX->GetFieldFromLablePtr( nEnterTableID, "_PartyOneNumMax" )->GetInteger();
	if( nMaxParty == 1 || nMaxParty == 0 )
		return 0;
	if( nMaxParty < 0 )
		nMaxParty = 4;
	if( nMaxParty > PARTYCOUNTMAX )
		nMaxParty = PARTYCOUNTMAX;

	int nTargetParty = nMaxParty;
	if( cfg.useRecommendedPartySize )
	{
		const char* szRecommendLabel = "_RecommendNightmarePartyCount";
		switch( StageDifficulty )
		{
			case Dungeon::Difficulty::Easy:   szRecommendLabel = "_RecommendEasyPartyCount";      break;
			case Dungeon::Difficulty::Normal: szRecommendLabel = "_RecommendNormalPartyCount";    break;
			case Dungeon::Difficulty::Hard:   szRecommendLabel = "_RecommendHardPartyCount";      break;
			case Dungeon::Difficulty::Master: szRecommendLabel = "_RecommendVeryHardPartyCount";  break;
			case Dungeon::Difficulty::Abyss:  szRecommendLabel = "_RecommendNightmarePartyCount"; break;
			default:                          szRecommendLabel = "_RecommendNightmarePartyCount"; break;
		}

		int nRecommendParty = 0;
		if( DNTableCell* pRecCell = pDungeonSOX->GetFieldFromLablePtr( nEnterTableID, szRecommendLabel ) )
			nRecommendParty = pRecCell->GetInteger();

		if( nRecommendParty <= 0 )
		{
			if( DNTableCell* pNestRecCell = pDungeonSOX->GetFieldFromLablePtr( nEnterTableID, "_RecommendNightmarePartyCount" ) )
				nRecommendParty = pNestRecCell->GetInteger();
		}

		if( nRecommendParty > 0 )
			nTargetParty = nRecommendParty;
	}

	if( nTargetParty > nMaxParty )
		nTargetParty = nMaxParty;
	if( nTargetParty > PARTYCOUNTMAX )
		nTargetParty = PARTYCOUNTMAX;
	if( nTargetParty <= 1 )
		return 0;

	int nBots = nTargetParty - 1;
	if( nBots > cfg.maxBotsPerParty )
		nBots = cfg.maxBotsPerParty;
	return nBots;
}

// Bots for 2-4 real players in the Nest entered through nEnterMapIdx, 0 when the original party size rule applies.
// The difficulty is unknown at the gate, so the recommended party size is not used here.
int CDNGameRoom::GetRaidFillAIBotCount( int nEnterMapIdx )
{
	const Irine::Modules::PlayerBotsConfig& cfg = Irine::Modules::PlayerBotsModule::GetActiveConfig();
	if( !cfg.enabled || !cfg.autoSummonInNests || bIsPvPRoom() || bIsFarmRoom() || nEnterMapIdx <= 0 )
		return 0;

	DNTableFileFormat* pSox = GetDNTable( CDnTableDB::TMAP );
	DNTableFileFormat* pDungeonSOX = GetDNTable( CDnTableDB::TDUNGEONENTER );
	if( !pSox || !pDungeonSOX || !pSox->IsExistItem( nEnterMapIdx ) )
		return 0;
	if( pSox->GetFieldFromLablePtr( nEnterMapIdx, "_MapType" )->GetInteger() != EWorldEnum::MapTypeDungeon )
		return 0;
	const int nMapSubType = pSox->GetFieldFromLablePtr( nEnterMapIdx, "_MapSubType" )->GetInteger();
	if( nMapSubType != EWorldEnum::MapSubTypeNest && nMapSubType != EWorldEnum::MapSubTypeNestNormal )
		return 0;
	const int nEnterTableID = pSox->GetFieldFromLablePtr( nEnterMapIdx, "_EnterConditionTableID" )->GetInteger();
	if( nEnterTableID <= 0 || !pDungeonSOX->IsExistItem( nEnterTableID ) )
		return 0;

	return Irine::Modules::BotStrategyUtil::ComputeRaidFillBots( (int)GetRealUserCountWithoutGM(),
		pDungeonSOX->GetFieldFromLablePtr( nEnterTableID, "_PartyOneNumMin" )->GetInteger(),
		pDungeonSOX->GetFieldFromLablePtr( nEnterTableID, "_PartyOneNumMax" )->GetInteger(), cfg );
}

// Later areas of a Nest have no entry rule of their own
static bool IsLaterDungeonArea( int nMapIdx )
{
	DNTableFileFormat* pSox = GetDNTable( CDnTableDB::TMAP );
	return pSox && pSox->IsExistItem( nMapIdx ) &&
		pSox->GetFieldFromLablePtr( nMapIdx, "_MapType" )->GetInteger() == EWorldEnum::MapTypeDungeon &&
		pSox->GetFieldFromLablePtr( nMapIdx, "_EnterConditionTableID" )->GetInteger() <= 0;
}

void CDNGameRoom::DespawnAndRemoveAIBots( bool bNotifyClients )
{
	if( !HasAIBots() )
		return;

	for( int i = (int)m_VecMember.size() - 1; i >= 0; --i )
	{
		CDNUserSession* pBot = m_VecMember[i].pSession;
		if( !pBot || !pBot->bIsAIBot() )
			continue;

		if( bNotifyClients )
		{
			SCPartyOut OutPkt;
			memset( &OutPkt, 0, sizeof(OutPkt) );
			OutPkt.nSessionID = pBot->GetSessionID();
			OutPkt.nRetCode = ERROR_NONE;
			OutPkt.cKickKind = -1;
			for( DWORD m = 0; m < m_VecMember.size(); ++m )
			{
				if( m_VecMember[m].pSession && !m_VecMember[m].pSession->bIsAIBot() )
					m_VecMember[m].pSession->SendPacket( SC_PARTY, eParty::SC_PARTYOUT, reinterpret_cast<char*>(&OutPkt), sizeof(OutPkt), _RELIABLE );
			}
		}

		DnActorHandle hActor = pBot->GetActorHandle();
		if( hActor )
		{
			hActor->RemoveOctreeNode();
			SAFE_RELEASE_SPTR( hActor );
			pBot->SetActorHandle( CDnActor::Identity() );
		}

		m_VecMember[i].ReleaseEquipInventory();
		CheckCurrentItemLooterIdx( &m_VecMember[i] );

		int nBotMemberIdx = pBot->GetPartyMemberIndex();
		if( nBotMemberIdx >= 0 && nBotMemberIdx < PARTYMAX && m_nPartyMemberIndex[nBotMemberIdx] == pBot->GetSessionID() )
			m_nPartyMemberIndex[nBotMemberIdx] = 0;
		pBot->SetPartyMemberIndex( -1 );

		m_UserList.remove( pBot );
		m_mCharDBIDMember.erase( pBot->GetCharacterDBID() );
		m_VecMember.erase( m_VecMember.begin() + i );

		if( m_bFinalizeRoom )
			delete pBot;
		else
			m_vDeleteSession.push_back( pBot );
	}

	m_iPartMemberCnt = (int)m_VecMember.size();

	// Bot-party global buffs apply ONLY while in a party with AI bots; remove them immediately when bots despawn.
	for( DWORD m = 0; m < (DWORD)m_VecMember.size(); ++m )
	{
		CDNUserSession* pMember = m_VecMember[m].pSession;
		if( pMember && !pMember->bIsAIBot() && pMember->GetPlayerActor() )
			pMember->GetPlayerActor()->RemoveBotPartyGlobalBuffs();
	}
}

bool CDNGameRoom::FillPvPRoomWithAIBots( int nMapIdx )
{
	const Irine::Modules::PlayerBotsConfig& activeCfg = Irine::Modules::PlayerBotsModule::GetActiveConfig();
	if( !activeCfg.enabled || !activeCfg.enablePvPBots || !bIsPvPBotRoom() || HasAIBots() )
		return false;

	CDNPvPGameRoom* pPvPRoom = static_cast<CDNPvPGameRoom*>( this );
	const UINT uiMode = pPvPRoom->GetPvPGameModeCode();
	if( !Irine::Modules::BotStrategyUtil::IsPvPBotModeEnabled( (int)uiMode, activeCfg ) )
		return false;
	const bool bFillByTotal = Irine::Modules::BotStrategyUtil::IsPvPTotalFillMode( (int)uiMode );

	const bool bGuildWar = ( uiMode == PvPCommon::GameMode::PvP_GuildWar );
	const bool bRacing = ( uiMode == PvPCommon::GameMode::PvP_Racing );

	int nReal[2] = { 0, 0 };
	bool usedMemberIdx[PARTYMAX] = { false };
	bool teamHasCaptain[2] = { false, false };
	CDNUserSession* pLeader = NULL;
	for( DWORD i = 0; i < (DWORD)m_VecMember.size(); ++i )
	{
		CDNUserSession* pSession = m_VecMember[i].pSession;
		if( !pSession || pSession->bIsGMTrace() )
			continue;
		if( pSession->GetTeam() == PvPCommon::Team::A )
		{
			++nReal[0];
			if( pSession->GetPvPUserState() & PvPCommon::UserState::GuildWarCaptain )
				teamHasCaptain[0] = true;
		}
		else if( pSession->GetTeam() == PvPCommon::Team::B )
		{
			++nReal[1];
			if( pSession->GetPvPUserState() & PvPCommon::UserState::GuildWarCaptain )
				teamHasCaptain[1] = true;
		}
		else
			continue;	// Observer

		const int nExistingIdx = pSession->GetPartyMemberIndex();
		if( nExistingIdx >= 0 && nExistingIdx < PARTYMAX )
			usedMemberIdx[nExistingIdx] = true;

		if( !pLeader || pSession->GetCharacterDBID() == pPvPRoom->GetRoomMasterCharacterDBID() )
			pLeader = pSession;
	}
	if( !pLeader )
		return false;

	const int nMaxUser = GetPvPMaxUser();
	int nWanted[2] = { 0, 0 };
	Irine::Modules::BotStrategyUtil::ComputePvPFillCounts( nMaxUser, nReal[0], nReal[1], bFillByTotal, nWanted[0], nWanted[1] );
	if( nWanted[0] + nWanted[1] <= 0 )
		return false;

	// Racing places every non-observer participant on Team A (pvp_racemode only has a Team A start area).
	if( bRacing )
	{
		nWanted[0] += nWanted[1];
		nWanted[1] = 0;
	}

	const Irine::Modules::PlayerBotsConfig buildCfg = Irine::Modules::BotStrategyUtil::MakePvPBuildConfig( activeCfg );
	AIBot::HumanBuildProfile profile;
	AIBot::AnalyzeHumanBuildProfile( pLeader, profile );
	const int nBotLevel = Irine::Modules::BotStrategyUtil::ComputeSyncedBotLevel( profile.nLevel, buildCfg );
	const int nJobTier = Irine::Modules::BotStrategyUtil::ResolveUnlockedJobTier( nBotLevel, buildCfg.unlockJobByLevel );

	std::vector<const AIBot::BotJobSpec*> vecSpecs[2];
	// Without fixed teams there is nobody to heal, just like 1v1
	AIBot::SelectPvPSpecs( nWanted[0], nWanted[1], bFillByTotal ? 1 : nMaxUser / 2, nJobTier, timeGetTime() ^ ( GetRoomID() * 2654435761U ), vecSpecs[0], vecSpecs[1] );

	auto allocFreeSlot = [&]( int nLo, int nHi, int nFallback ) -> int {
		for( int idx = nLo; idx < nHi && idx < PARTYMAX; ++idx )
		{
			if( !usedMemberIdx[idx] )
			{
				usedMemberIdx[idx] = true;
				return idx;
			}
		}
		return nFallback;
	};

	// Stride 5 keeps nBotSID + 1 (vehicle actor ID) and nBotSID + 2 (unride destroy ID) strictly disjoint
	// across up to 51 bots per room, covering 32-player Guild War and Racing mounts without ID collisions.
	const int nHalfMax = ( nMaxUser > 0 ) ? ( nMaxUser / 2 ) : 16;
	int k = 0;
	for( int nTeam = 0; nTeam < 2; ++nTeam )
	{
		for( size_t s = 0; s < vecSpecs[nTeam].size(); ++s, ++k )
		{
			const UINT nBotSID = 0x70000001U + ( ( GetRoomID() & 0x3FFFFU ) << 8 ) + (UINT)k * 5U;
			const INT64 biBotCID = (INT64)nBotSID;
			CDNUserSession* pBotSession = new IBoostPoolDNGameSession( nBotSID, m_pGameServer, this );
			if( !pBotSession )
				continue;

			pBotSession->SetAIBot( true );
			pBotSession->PreInitializeUser( L"AIBot", nBotSID, nBotSID, biBotCID,
				( nTeam == 0 ) ? PvPCommon::Team::A : PvPCommon::Team::B,
				pLeader->GetWorldSetID(), pLeader->GetVillageID(), false, true, 0, NULL );
			AIBot::PopulateBotSession( pBotSession, vecSpecs[nTeam][s], k, profile, buildCfg );
			pBotSession->SetMapIndex( nMapIdx );
			pBotSession->SetSessionState( SESSION_STATE_READY_TO_SYNC );
			pBotSession->SetLoadingComplete( true );

			if( bGuildWar )
			{
				// Client Guild War squad HUD maps Team A to [0..15] and Team B to [16..31].
				const int nLo = ( nTeam == 0 ) ? 0 : nHalfMax;
				const int nHi = ( nTeam == 0 ) ? nHalfMax : min( nMaxUser, (int)PARTYMAX );
				pBotSession->SetPartyMemberIndex( allocFreeSlot( nLo, nHi, nLo + (int)s ) );

				// Assign a bot GuildWarCaptain if this team has no real-player captain.
				if( !teamHasCaptain[nTeam] )
				{
					pBotSession->SetPvPUserState( PvPCommon::UserState::GuildWarCaptain );
					teamHasCaptain[nTeam] = true;
				}
			}
			else if( bRacing )
			{
				pBotSession->SetPartyMemberIndex( allocFreeSlot( 0, min( nMaxUser, (int)PARTYMAX ), nReal[0] + (int)s ) );
			}
			else
			{
				// Same rule as real players: Round / Respawn rooms keep a per-team seat number on the session
				// and leave the room-wide party slot table alone.
				pBotSession->SetPartyMemberIndex( nReal[nTeam] + (int)s );
			}

			PartyStruct Struct;
			Struct.pSession = pBotSession;
			m_VecMember.push_back( Struct );
			m_UserList.push_back( pBotSession );
			m_mCharDBIDMember.insert( std::make_pair( biBotCID, pBotSession ) );
		}
	}

	m_iPartMemberCnt = (int)m_VecMember.size();
	g_Log.Log( LogType::_NORMAL, L"[AIBot] PvP room filled RoomID=%u Mode=%u MaxUser=%d Real=%d/%d Bots=%d/%d Lv=%d Difficulty=%d\n",
		GetRoomID(), uiMode, nMaxUser, nReal[0], nReal[1], (int)vecSpecs[0].size(), (int)vecSpecs[1].size(), nBotLevel, activeCfg.pvpDifficulty );
	return true;
}

bool CDNGameRoom::EnsureAIBotsForMap( int nTargetMapIdx, bool bContinueStage, TDUNGEONDIFFICULTY StageDifficulty )
{
	// PvP rooms keep the bots they started with; the dungeon party rules below never apply to them
	if( bIsPvPRoom() )
		return FillPvPRoomWithAIBots( nTargetMapIdx );

	// Bots are modelled on the party leader, or on the first player when nobody leads
	std::vector<CDNUserSession*> vecHumans;
	std::vector<BYTE> vecHumanJobs;
	CDNUserSession* pHuman = NULL;
	for( DWORD i = 0; i < (DWORD)m_VecMember.size(); ++i )
	{
		CDNUserSession* pSession = m_VecMember[i].pSession;
		if( !pSession || pSession->bIsAIBot() || pSession->bIsGMTrace() )
			continue;
		vecHumans.push_back( pSession );
		vecHumanJobs.push_back( pSession->GetUserJob() );
		if( !pHuman || m_VecMember[i].bLeader )
			pHuman = pSession;
	}

	int nCurrentBots = 0;
	int nFirstBotLevel = -1;
	for( DWORD i = 0; i < (DWORD)m_VecMember.size(); ++i )
	{
		if( m_VecMember[i].pSession && m_VecMember[i].pSession->bIsAIBot() )
		{
			if( nFirstBotLevel < 0 )
				nFirstBotLevel = (int)m_VecMember[i].pSession->GetLevel();
			++nCurrentBots;
		}
	}

	int nWantedBots = 0;
	if( vecHumans.size() == 1 )
	{
		nWantedBots = GetTargetMapAIBotCount( nTargetMapIdx, bContinueStage, nCurrentBots, StageDifficulty );
	}
	else if( vecHumans.size() > 1 )
	{
		nWantedBots = GetRaidFillAIBotCount( nTargetMapIdx );
		if( nCurrentBots > 0 && bContinueStage && m_pTaskMng && IsLaterDungeonArea( nTargetMapIdx ) )
		{
			CDnGameTask* pGameTask = static_cast<CDnGameTask*>( m_pTaskMng->GetTask( "GameTask" ) );
			if( pGameTask )
				nWantedBots = min( nCurrentBots, GetRaidFillAIBotCount( pGameTask->GetEnterMapTableID() ) );
		}
	}

	if( nWantedBots <= 0 )
	{
		if( nCurrentBots > 0 )
		{
			DespawnAndRemoveAIBots( bContinueStage );
			return true;
		}
		return false;
	}

	const Irine::Modules::PlayerBotsConfig& cfg = Irine::Modules::PlayerBotsModule::GetActiveConfig();
	AIBot::HumanBuildProfile humanProfile;
	AIBot::AnalyzeHumanBuildProfile( pHuman, humanProfile );
	const int nDesiredBotLevel = Irine::Modules::BotStrategyUtil::ComputeSyncedBotLevel( humanProfile.nLevel, cfg );

	// Resync existing bots on stage transitions if the player leveled up (so bots never lag behind!)
	bool bNeedLevelResync = ( bContinueStage && cfg.resyncOnStageTransition && nFirstBotLevel > 0 && nFirstBotLevel != nDesiredBotLevel );
	if( nCurrentBots == nWantedBots && !bNeedLevelResync )
		return false;

	if( nCurrentBots > 0 )
		DespawnAndRemoveAIBots( bContinueStage );

	std::vector<const AIBot::BotJobSpec*> vecSpecs;
	AIBot::SelectSquadSpecs( vecHumanJobs, nWantedBots, nDesiredBotLevel, vecSpecs );

	// Every player owns a valid party slot before bots take the free ones, so gate/ready packets stay aligned
	for( size_t h = 0; h < vecHumans.size(); ++h )
	{
		CDNUserSession* pMember = vecHumans[h];
		int nSlot = pMember->GetPartyMemberIndex();
		bool bNeedSlot = ( nSlot < 0 || nSlot >= PARTYMAX );
		if( !bNeedSlot && m_nPartyMemberIndex[nSlot] != 0 && m_nPartyMemberIndex[nSlot] != pMember->GetSessionID() )
			bNeedSlot = ( GetUserSession( m_nPartyMemberIndex[nSlot] ) != NULL );
		for( int s = 0; s < PARTYMAX && bNeedSlot; ++s )
		{
			if( m_nPartyMemberIndex[s] != 0 && m_nPartyMemberIndex[s] != pMember->GetSessionID() )
				continue;
			nSlot = s;
			pMember->SetPartyMemberIndex( nSlot );
			bNeedSlot = false;
		}
		if( !bNeedSlot && m_nPartyMemberIndex[nSlot] == 0 )
			m_nPartyMemberIndex[nSlot] = pMember->GetSessionID();
	}

	for( int k = 0; k < (int)vecSpecs.size(); ++k )
	{
		UINT nBotSID = 0x70000001U + ( ( GetRoomID() & 0x3FFFFU ) << 8 ) + (UINT)k * 5U;
		UINT nBotAID = nBotSID;
		INT64 biBotCID = (INT64)nBotSID;

		CDNUserSession* pBotSession = new IBoostPoolDNGameSession( nBotSID, m_pGameServer, this );
		if( !pBotSession )
			continue;

		pBotSession->SetAIBot( true );
		pBotSession->PreInitializeUser( L"AIBot", nBotAID, nBotSID, biBotCID,
			pHuman->GetTeam(), pHuman->GetWorldSetID(), pHuman->GetVillageID(), false, true, 0, NULL );
		AIBot::PopulateBotSession( pBotSession, vecSpecs[k], k, humanProfile );
		pBotSession->SetMapIndex( nTargetMapIdx );
		pBotSession->SetSessionState( SESSION_STATE_READY_TO_SYNC );
		pBotSession->SetLoadingComplete( true );

		int nPartyIdx = -1;
		for( int s = 0; s < PARTYMAX; ++s )
		{
			if( m_nPartyMemberIndex[s] == 0 )
			{
				m_nPartyMemberIndex[s] = nBotSID;
				nPartyIdx = s;
				break;
			}
		}
		if( nPartyIdx < 0 )
			nPartyIdx = (int)m_VecMember.size();
		pBotSession->SetPartyMemberIndex( nPartyIdx );

		PartyStruct Struct;
		Struct.pSession = pBotSession;
		m_VecMember.push_back( Struct );
		m_UserList.push_back( pBotSession );
		m_mCharDBIDMember.insert( std::make_pair( biBotCID, pBotSession ) );
	}

	m_iPartMemberCnt = (int)m_VecMember.size();
	return true;
}
