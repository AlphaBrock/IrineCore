#pragma once

#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace DnBlowParamUtil
{
	inline void SplitSemicolon( const char* szValue, std::vector<std::string>& outTokens )
	{
		outTokens.clear();
		if( !szValue || szValue[0] == '\0' )
			return;

		const char* pStart = szValue;
		const char* pCur = szValue;
		while( *pCur != '\0' )
		{
			if( *pCur == ';' )
			{
				outTokens.push_back( std::string( pStart, static_cast<size_t>( pCur - pStart ) ) );
				pStart = pCur + 1;
			}
			++pCur;
		}
		if( pCur > pStart )
			outTokens.push_back( std::string( pStart, static_cast<size_t>( pCur - pStart ) ) );
	}

	// BLOW_314 (CDnDecreaseSuperArmorBlow):
	// Format: "<decreaseRatio>;<probability>" (e.g. "1;1" on Black Dragon attacks,
	// "1;0.1" .. "1;0.25" on pet skills). Single-token legacy values default to prob 1.0f.
	inline void ParseDecreaseSuperArmorParam( const char* szValue, float& outDecreaseRatio, float& outProbability )
	{
		outDecreaseRatio = 0.0f;
		outProbability = 0.0f;

		std::vector<std::string> vlTokens;
		SplitSemicolon( szValue, vlTokens );
		if( vlTokens.empty() )
			return;

		if( !vlTokens[0].empty() )
		{
			float fRatio = static_cast<float>( std::atof( vlTokens[0].c_str() ) );
			outDecreaseRatio = ( fRatio > 0.0f ) ? fRatio : 0.0f;
		}

		if( vlTokens.size() >= 2 && !vlTokens[1].empty() )
		{
			float fProb = static_cast<float>( std::atof( vlTokens[1].c_str() ) );
			if( fProb > 1.0f )
				fProb *= 0.01f;
			if( fProb < 0.0f )
				fProb = 0.0f;
			else if( fProb > 1.0f )
				fProb = 1.0f;
			outProbability = fProb;
		}
		else if( outDecreaseRatio > 0.0f )
		{
			outProbability = 1.0f;
		}
	}

	// Computes extra Super Armor reduction for BLOW_314 against current Super Armor.
	// Ratio >= 1.0f breaks the full remaining Super Armor value cleanly without forcing critical.
	inline int CalcDecreaseSuperArmorExtraDamage( int nCurrentSuperArmor, float fDecreaseRatio )
	{
		if( nCurrentSuperArmor <= 0 || fDecreaseRatio <= 0.0f )
			return 0;
		if( fDecreaseRatio >= 1.0f )
			return nCurrentSuperArmor;
		return static_cast<int>( static_cast<float>( nCurrentSuperArmor ) * fDecreaseRatio );
	}

	// Applies accumulated BLOW_314 Super Armor reduction to base armor damage without signed int overflow.
	inline int ApplyDecreaseSuperArmorDamage( int nCurrentSuperArmor, int nBaseArmorDamage, float fTotalDecreaseRatio )
	{
		if( nCurrentSuperArmor <= 0 || fTotalDecreaseRatio <= 0.0f )
			return nBaseArmorDamage;
		if( nBaseArmorDamage >= nCurrentSuperArmor )
			return nBaseArmorDamage;
		const int nExtra = CalcDecreaseSuperArmorExtraDamage( nCurrentSuperArmor, fTotalDecreaseRatio );
		const int nRemaining = nCurrentSuperArmor - nBaseArmorDamage;
		return nBaseArmorDamage + ( ( nExtra >= nRemaining ) ? nRemaining : nExtra );
	}

	// BLOW_305 (CDnFearBlow):
	// Format: "<probPercent>;<reduceMs>[;<useKeyGauge>;<keyCount>;<isRandom>;<timeSec>]"
	// e.g. "100;2000" (Black Dragon) or "100;1000;1;8;1;10" (extended format).
	inline void ParseFearBlowParam( const char* szValue, int& outProbabilityPercent, float& outReduceTimePerMashSec )
	{
		outProbabilityPercent = 0;
		outReduceTimePerMashSec = 0.0f;

		std::vector<std::string> vlTokens;
		SplitSemicolon( szValue, vlTokens );
		if( vlTokens.size() >= 1 && !vlTokens[0].empty() )
			outProbabilityPercent = std::atoi( vlTokens[0].c_str() );
		if( vlTokens.size() >= 2 && !vlTokens[1].empty() )
			outReduceTimePerMashSec = static_cast<float>( std::atoi( vlTokens[1].c_str() ) ) * 0.001f;
	}

	// BLOW_302 (CDnDeliveryHPBlow):
	// Format: "<intervalMs>;<targetEventAreaID>;<deliveryHP>[;]"
	// e.g. "2000;655;1000000;" (Cap 60 Gate 2 Valine) or "2000;655;2000000;" (official).
	inline void ParseDeliveryHPParam( const char* szValue, float& outIntervalSec, int& outTargetAreaID, int64_t& outDeliveryHP )
	{
		outIntervalSec = 1.0f;
		outTargetAreaID = 0;
		outDeliveryHP = 0;

		std::vector<std::string> vlTokens;
		SplitSemicolon( szValue, vlTokens );
		if( vlTokens.size() >= 1 && !vlTokens[0].empty() )
		{
			const float fSec = static_cast<float>( std::atoi( vlTokens[0].c_str() ) ) * 0.001f;
			outIntervalSec = ( fSec >= 0.1f ) ? fSec : 0.1f;
		}
		if( vlTokens.size() >= 2 && !vlTokens[1].empty() )
		{
			const int nAreaID = std::atoi( vlTokens[1].c_str() );
			outTargetAreaID = ( nAreaID > 0 ) ? nAreaID : 0;
		}
		if( vlTokens.size() >= 3 && !vlTokens[2].empty() )
		{
			const long long nHP = std::strtoll( vlTokens[2].c_str(), NULL, 10 );
			outDeliveryHP = ( nHP > 0 ) ? static_cast<int64_t>( nHP ) : 0;
		}
	}

	// BLOW_319 (CDnDuplicateExplosionAndPassByDisconnectBlow):
	// Format: "<explosionDamage>" (e.g. "2000000" in Cap 60 or "2000000000" in official).
	inline int64_t ParseDuplicateExplosionDamage( const char* szValue )
	{
		if( !szValue || szValue[0] == '\0' )
			return 0;
		const long long nDmg = std::strtoll( szValue, NULL, 10 );
		return ( nDmg > 0 ) ? static_cast<int64_t>( nDmg ) : 0;
	}

	inline int ClampBlowDamageToInt32( int64_t nDamage )
	{
		if( nDamage <= 0 )
			return 0;
		if( nDamage >= static_cast<int64_t>( INT_MAX ) )
			return INT_MAX;
		return static_cast<int>( nDamage );
	}
}
