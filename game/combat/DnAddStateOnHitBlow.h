#pragma once
#include "DnBlow.h"
#include "DnActorStatIntervalManipulator.h"
#include "AddStateOnHitParser.h"


class CDnAddStateOnHitBlow : public CDnBlow, public TBoostMemoryPool< CDnAddStateOnHitBlow >
{
private:
	IrineAddStateOnHit::Info m_Info;	//State effect to add when hit
	int m_nTriggerCount;				//How often it was added so far

	void SetInfo(const char* szValue);
public:
	CDnAddStateOnHitBlow( DnActorHandle hActor, const char* szValue );
	virtual ~CDnAddStateOnHitBlow(void);

	void OnBegin( LOCAL_TIME LocalTime, float fDelta );
	void Process( LOCAL_TIME LocalTime, float fDelta );
	void OnEnd( LOCAL_TIME LocalTime, float fDelta );
	virtual void OnDuplicate( const STATE_BLOW& StateBlowInfo );

#ifdef _GAMESERVER
	virtual float OnCalcDamage( float fOriginalDamage, CDnDamageBase::SHitParam& HitParam );
#endif

#if defined(_GAMESERVER)
protected:
	//////////////////////////////////////////////////////////////////////////
	// Handling to prevent per-actor probability calculation.
	bool m_bCalcProb;	//Whether to calculate probability
	bool m_bOnDamaged;	//Check if hit.

	bool CalcProb();
	//////////////////////////////////////////////////////////////////////////
#endif // _GAMESERVER

#if defined(PRE_ADD_PREFIX_SYSTE_RENEW)
public:
	static void AddStateEffectValue(const char* szOrigValue, const char* szAddValue, std::string& szNewValue);
	static void RemoveStateEffectValue(const char* szOrigValue, const char* szAddValue, std::string& szNewValue);
#endif // PRE_ADD_PREFIX_SYSTE_RENEW
};
