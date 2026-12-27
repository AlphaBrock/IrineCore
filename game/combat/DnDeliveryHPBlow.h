#pragma once
#include "DnBlow.h"

// BLOW_302: Periodically delivers HP to living monsters spawned from a target EventAreaID
// (e.g. Black Dragon Nest Gate 2 Blacksmith Valine, EventAreaID 655, skill 34749).
class CDnDeliveryHPBlow : public CDnBlow, public TBoostMemoryPool< CDnDeliveryHPBlow >
{
protected:
	float m_fIntervalSec;
	int m_nTargetAreaID;
	INT64 m_nDeliveryHP;
	float m_fAccumTime;

#ifdef _GAMESERVER
	void DeliverHPOnce();
#endif

public:
	CDnDeliveryHPBlow( DnActorHandle hActor, const char* szValue );
	virtual ~CDnDeliveryHPBlow( void );

	virtual void OnBegin( LOCAL_TIME LocalTime, float fDelta );
	virtual void Process( LOCAL_TIME LocalTime, float fDelta );
	virtual void OnEnd( LOCAL_TIME LocalTime, float fDelta );

	float GetIntervalSec() const { return m_fIntervalSec; }
	int GetTargetAreaID() const { return m_nTargetAreaID; }
	INT64 GetDeliveryHP() const { return m_nDeliveryHP; }
};
