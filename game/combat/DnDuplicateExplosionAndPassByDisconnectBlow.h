#pragma once
#include "DnBlow.h"

// BLOW_319: Detonates for fixed damage when stacked to the skill's _EffectAmassCount
// threshold (default 2), and transfers remaining duration to another alive party member
// if the holder disconnects before expiry (Black Dragon Nest Gate 4 skill 34821).
class CDnDuplicateExplosionAndPassByDisconnectBlow
	: public CDnBlow
	, public TBoostMemoryPool< CDnDuplicateExplosionAndPassByDisconnectBlow >
{
protected:
	INT64 m_nExplosionDamage;
	int m_nExplodeCount;
	bool m_bExploded;

public:
	CDnDuplicateExplosionAndPassByDisconnectBlow( DnActorHandle hActor, const char* szValue );
	virtual ~CDnDuplicateExplosionAndPassByDisconnectBlow( void );

	virtual void OnSetParentSkillInfo();
	virtual void OnBegin( LOCAL_TIME LocalTime, float fDelta );
	virtual void Process( LOCAL_TIME LocalTime, float fDelta );
	virtual void OnEnd( LOCAL_TIME LocalTime, float fDelta );
	virtual void OnDuplicate( const STATE_BLOW& StateBlowInfo );

	bool IsExploded() const { return m_bExploded; }
	INT64 GetExplosionDamage() const { return m_nExplosionDamage; }
	int GetExplodeCount() const { return m_nExplodeCount; }

#ifdef _GAMESERVER
	void PassToAnotherPlayerOnDisconnect();
#endif
};
