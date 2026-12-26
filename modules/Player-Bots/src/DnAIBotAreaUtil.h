#pragma once

#include "BotPartyTactics.h"
#include "DnWorld.h"
#include "DnWorldProp.h"
#include "EtWorldEventArea.h"

#include <cmath>
#include <vector>

// Trigger areas, shared by DnAIBotAreaGather.cpp and DnAIBotStageMechanic.cpp
namespace BotAreaUtil
{
	inline float FlatDist( const EtVector3& a, const EtVector3& b )
	{
		const float dx = a.x - b.x;
		const float dz = a.z - b.z;
		return sqrtf( dx * dx + dz * dz );
	}

	// The same lookup as api_trigger_IsInsidePlayerToEventArea
	inline CEtWorldEventArea* FindArea( CDnWorld* pWorld, int nID )
	{
		std::vector<CEtWorldEventArea*> vecArea;
		pWorld->FindEventAreaFromCreateUniqueID( nID, &vecArea );
		return vecArea.empty() ? NULL : vecArea[0];
	}

	// Half the width of a prop. Bots measure from its middle, which is out of reach for the large ones.
	inline float GetPropRadius( DnPropHandle hProp )
	{
		if( !hProp )
			return 0.f;
		SAABox Box;
		Box.Reset();
		hProp->GetBoundingBox( Box );
		return max( 0.f, min( 400.f, min( Box.Max.x - Box.Min.x, Box.Max.z - Box.Min.z ) * 0.5f ) );
	}

	// Inside by a step, so stopping there cannot end outside
	inline bool IsWellInside( CEtWorldEventArea* pArea, EtVector3 vPos )
	{
		if( !pArea->CheckArea( vPos ) )
			return false;
		SOBB* pObb = pArea->GetOBB();
		const EtVector3 vOffset = vPos - pObb->Center;
		for( int i = 0; i <= 2; i += 2 )
		{
			const float fMargin = Irine::Modules::BotStrategyUtil::ComputeAreaMargin( pObb->Extent[i] ) * 0.35f;
			if( fabsf( EtVec3Dot( &pObb->Axis[i], &vOffset ) ) > pObb->Extent[i] - fMargin )
				return false;
		}
		return true;
	}
}
