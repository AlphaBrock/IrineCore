#include "stdafx.h"
#include "EtActionCoreMng.h"
#include "EtActionSignal.h"
#include "EtResourceMng.h"
#include "SignalHeader.h"
#ifdef PRE_ADD_ACTION_DYNAMIC_OPTIMIZE
#include <mmsystem.h>
#endif

#if !defined( USE_BOOST_MEMPOOL )
#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif
#endif // #if !defined( USE_BOOST_MEMPOOL )

#pragma warning(disable:4996)
CEtActionCoreMng g_ActionCoreMng;


CEtActionCoreMng::CEtActionCoreMng()
{
	m_bUseDynamic = true;
#ifdef PRE_ADD_ACTION_DYNAMIC_OPTIMIZE
	m_bProcessOptimize = false;
	m_fOptimizeCheckTime = 0.0f;
#endif
}

CEtActionCoreMng::~CEtActionCoreMng()
{
	Finalize();
}

bool CEtActionCoreMng::Initialize( bool bUseDynamic )
{
	m_bUseDynamic = bUseDynamic;
	return true;
}

void CEtActionCoreMng::Finalize()
{
	ScopeLock<CSyncLock> Lock(m_SyncLock);

	while( !m_szMapContainerList.empty() ) {
		FlushWaitDelete();
		std::map<std::string, ActionContainerStruct*>::iterator it;
		while( !m_szMapContainerList.empty() ) {
			it = m_szMapContainerList.begin();
			RemoveAction( it->second->szFileName.c_str(), NULL );
		}
		FlushWaitDelete();
	}
}

bool CEtActionCoreMng::IsActionObject( const char *szFullPathName )
{
	char szPath[512] = { 0, };
	char szFileName[256] = { 0, };
	char szExt[16] = { 0, };
	char szBuffer[512] = { 0, };

	_GetPath( szPath, _countof(szPath), szFullPathName );
	_GetFileName( szFileName, _countof(szFileName), szFullPathName );
	_GetExt( szExt, _countof(szExt), szFullPathName );

	//sprintf_s( szBuffer, "%s%s.act", szPath, szFileName, szExt );
	sprintf_s( szBuffer, "%s%s.act", szPath, szFileName);	// code analysis

	CResMngStream Stream( szBuffer );
	if( !Stream.IsValid() ) return false;
	return true;
}

static int GetExtraActionHeaderBytes( int nVersion )
{
	switch( nVersion ) {
		case 1: return 0;
		case 2: return 4;
		case 3: return 8;
		case 4: return 9;
		case 5: return 13;
		case 6: return 14;
		default: return -1;
	}
}

bool Compare_Order( CEtActionSignal *a, CEtActionSignal *b )
{
	if( a->GetOrder() < b->GetOrder() ) return true;
	else if( a->GetOrder() > b->GetOrder() ) return false;
	if( a->GetStartFrame() < b->GetStartFrame() ) return true;
	return false;
}

std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::LoadAction( const char *szFileName, CEtActionBase *pAction )
{
	std::vector<CEtActionBase::ActionElementStruct *> *pExistAction = GetAction( szFileName, pAction );
	if( pExistAction ) return pExistAction;

	ActionHeader Header;
	memset( &Header, 0, sizeof(Header) );
	CResMngStream Stream( szFileName );

	if( !Stream.IsValid() ) return NULL;

	bool bMulti = false;
	if( Stream.Size() < sizeof(ActionHeader) )
	{
		bMulti = true;
	}
	else
	{
		Stream.Read( &Header, sizeof(Header) );
		if( strcmp( Header.szHeaderString, "Eternity Action File" ) != NULL ) {
			if( strstr( Header.szHeaderString, ".act" ) ) {
				bMulti = true;
			}
		}
	}
	Stream.Seek( 0, SEEK_SET );

	if( bMulti ) return LoadActionMulti( &Stream, pAction );

	return LoadActionBasic( &Stream, pAction );
}

std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::GetAction( const char *szFileName, CEtActionBase *pAction )
{
	ScopeLock<CSyncLock> Lock(m_SyncLock, m_bUseDynamic);
	std::map<std::string, ActionContainerStruct*>::iterator it = m_szMapContainerList.find( szFileName );
	if( it != m_szMapContainerList.end() ) {
		it->second->nRefCount++;
		pAction->SetSearchMap( &it->second->MapSearch );
		return &it->second->pVecActionElementList;
	}
	if( m_bUseDynamic ) {
		for( DWORD i=0; i<m_pVecWaitDeleteList.size(); i++ ) {
			ActionContainerStruct *pStruct = m_pVecWaitDeleteList[i];
			if( _stricmp( pStruct->szFileName.c_str(), szFileName ) == NULL ) {
				m_pVecWaitDeleteList.erase( m_pVecWaitDeleteList.begin() + i );
				pStruct->nRefCount++;
				m_szMapContainerList.insert( make_pair( szFileName, pStruct ) );
				pAction->SetSearchMap( &pStruct->MapSearch );

				return &pStruct->pVecActionElementList;
			}
		}
	}
	return NULL;
}

std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::LoadActionMulti( CStream *pStream, CEtActionBase *pAction )
{
	char *szFileName = (char *)pStream->GetName();
	std::vector<CEtActionBase::ActionElementStruct *> *pExistAction = GetAction( szFileName, pAction );
	if( pExistAction ) return pExistAction;

	ScopeLock<CSyncLock> Lock(m_SyncLock, m_bUseDynamic);

	int nSize = pStream->Size();
	if( nSize <= 0 ) return NULL;
	char *pBuffer = new char[ nSize + 1 ];

	memset( pBuffer, 0, nSize + 1 );
	pStream->Read( pBuffer, nSize );

	ActionContainerStruct *pContainer = new ActionContainerStruct;
	pContainer->nRefCount = 1;
	pContainer->pCheckPreSignalFunc = pAction->m_pCheckPreSignalFunc;
	pContainer->pCheckPostSignalFunc = pAction->m_pCheckPostSignalFunc;
#ifdef PRE_FIX_CLIENT_MEMOPTIMIZE
	pContainer->pCheckInitSignalFunc = pAction->m_pCheckInitSignalFunc;
#endif
	pContainer->szFileName = szFileName;
	pContainer->szVecUsingElementList = pAction->GetUsingElementList();
	pAction->GetUsingElementList().clear();

	bool bLoadedAny = false;
	char *pToken = strtok( pBuffer, "\n\r" );
	ActionHeader Header;
	while( pToken ) {
		CResMngStream *pSubStream = new CResMngStream( pToken );
		if( !pSubStream->IsValid() ) {
			SAFE_DELETE( pSubStream );
			pToken = strtok( NULL, "\n\r" );
			continue;
		}
		memset( &Header, 0, sizeof(Header) );
		if( pSubStream->Read( &Header, sizeof(Header) ) != (int)sizeof(Header) ||
			strcmp( Header.szHeaderString, "Eternity Action File" ) != 0 ||
			GetExtraActionHeaderBytes( Header.nVersion ) < 0 ||
			Header.nActionCount < 0 ) {
			SAFE_DELETE( pSubStream );
			pToken = strtok( NULL, "\n\r" );
			continue;
		}

		std::string szParentFileName = pToken;
		ToLowerA( szParentFileName );

		if( LoadActionElements( pSubStream, Header.nVersion, Header.nActionCount, szParentFileName.c_str(), pAction, pContainer ) ) {
			bLoadedAny = true;
		}

		SAFE_DELETE( pSubStream );
		pToken = strtok( NULL, "\n\r" );
	}
	SAFE_DELETEA( pBuffer );

	if( !bLoadedAny ) {
		pContainer->pCheckPostSignalFunc = NULL;
		ReleaseContainer( pContainer );
		return NULL;
	}

	return FinalizeActionContainer( szFileName, pAction, pContainer );
}

std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::LoadActionMulti( const char *szFileName, CEtActionBase *pAction )
{
	std::vector<CEtActionBase::ActionElementStruct *> *pExistAction = GetAction( szFileName, pAction );
	if( pExistAction ) return pExistAction;

	CResMngStream Stream( szFileName );
	if( !Stream.IsValid() ) return NULL;
	return LoadActionMulti( &Stream, pAction );
}

bool CEtActionCoreMng::LoadActionElements( CStream *pStream, int nVersion, int nActionCount, const char *szParentFileName, CEtActionBase *pAction, ActionContainerStruct *pContainer, std::vector<std::string> *szVecNameList, std::vector<DWORD> *nVecOffsetList )
{
	const int nExtraBytes = GetExtraActionHeaderBytes( nVersion );
	if( nExtraBytes < 0 || nActionCount < 0 || !pStream || !pContainer )
		return false;

	int nSignalCount = 0;
	for( int i=0; i<nActionCount; i++ ) {
		CEtActionBase::ActionElementStruct *pStruct = new CEtActionBase::ActionElementStruct;
#ifdef PRE_FIX_CLIENT_MEMOPTIMIZE
		if( szVecNameList && nVecOffsetList ) {
			for( int j=(int)nVecOffsetList->size()-1; j>=0; j-- ) {
				if( i >= (int)(*nVecOffsetList)[j] ) {
					pStruct->szParentFileName = (*szVecNameList)[j];
					break;
				}
			}
		}
		else if( szParentFileName ) {
			pStruct->szParentFileName = szParentFileName;
		}
#endif

		ReadStdString( pStruct->szName, pStream );
		ReadStdString( pStruct->szLinkAniName, pStream );
		if( pStream->Read( &pStruct->dwLength, sizeof(DWORD) ) != (int)sizeof(DWORD) ) {
			SAFE_DELETE( pStruct );
			return false;
		}

		ReadStdString( pStruct->szNextActionName, pStream );

		// #33608 Clear the next action string if it is "none" in the action tool.
		if( stricmp( pStruct->szNextActionName.c_str(), "none" ) == 0 )
			pStruct->szNextActionName.clear();

		if( pStream->Read( &pStruct->dwBlendFrame, sizeof(DWORD) ) != (int)sizeof(DWORD) ||
			pStream->Read( &pStruct->dwNextActionFrame, sizeof(DWORD) ) != (int)sizeof(DWORD) ) {
			SAFE_DELETE( pStruct );
			return false;
		}

		// ACT v2..v6 store version-specific per-action metadata between dwNextActionFrame and nSignalCount.
		// ACT v6 additionally flags a 1-byte per-signal trailer in extraBuf[13].
		bool bHasSignalTrailer = false;
		if( nExtraBytes > 0 ) {
			unsigned char extraBuf[16] = { 0, };
			if( pStream->Read( extraBuf, nExtraBytes ) != nExtraBytes ) {
				SAFE_DELETE( pStruct );
				return false;
			}
			if( nVersion == 6 && extraBuf[13] != 0 )
				bHasSignalTrailer = true;
		}

		nSignalCount = 0;
		if( pStream->Read( &nSignalCount, sizeof(int) ) != (int)sizeof(int) || nSignalCount < 0 ) {
			SAFE_DELETE( pStruct );
			return false;
		}

		for( int j=0; j<nSignalCount; j++ )
		{
			CEtActionSignal *pSignal = new CEtActionSignal;
			pSignal->SetSignalListArrayIndex( j );

			bool bLoaded = pSignal->LoadSignal( pStream );
			if( bHasSignalTrailer ) {
				unsigned char cTrailer = 0;
				pStream->Read( &cTrailer, 1 );
			}
			if( !bLoaded ) {
				SAFE_DELETE( pSignal );
				continue;
			}
			if( !IsKnownSignalIndex( pSignal->GetSignalIndex() ) ) {
				SAFE_DELETE( pSignal );
				continue;
			}
			if( pAction && pAction->IsIgnoreSignal( pSignal->GetSignalIndex() ) == true ) {
				SAFE_DELETE( pSignal );
				continue;
			}

			pStruct->pVecSignalList.push_back( pSignal );
		}
		std::sort( pStruct->pVecSignalList.begin(), pStruct->pVecSignalList.end(), Compare_Order );

		// Matches the Search Map.
		////////////////////////////////////////////////////////////////////////////////
		std::map<int, std::vector<CEtActionSignal *>>::iterator itInner;
		for( DWORD j=0; j<pStruct->pVecSignalList.size(); j++ ) {
			itInner = pStruct->MapSearch.find( pStruct->pVecSignalList[j]->GetSignalIndex() );
			if( itInner != pStruct->MapSearch.end() ) {
				itInner->second.push_back( pStruct->pVecSignalList[j] );
				std::sort( itInner->second.begin(), itInner->second.end(), Compare_Order );
			}
			else {
				std::vector<CEtActionSignal *> VecList;
				VecList.push_back( pStruct->pVecSignalList[j] );
				pStruct->MapSearch.insert( make_pair( pStruct->pVecSignalList[j]->GetSignalIndex(), VecList ) );
			}
		}
		////////////////////////////////////////////////////////////////////////////////
		for( DWORD j=0; j<pStruct->pVecSignalList.size(); j++ ) {
			int nIndex = pStruct->pVecSignalList[j]->GetSignalListArrayIndex();
			pStruct->MapSearchByArrayIndex.insert( make_pair( nIndex, pStruct->pVecSignalList[j] ) );
		}
		////////////////////////////////////////////////////////////////////////////////

#ifdef PRE_ADD_ACTION_DYNAMIC_OPTIMIZE
		// Set time on initial load
		pStruct->dwLastUsedTime = timeGetTime();
		pStruct->bCheckPostSignal = false;
#endif

		pContainer->pVecActionElementList.push_back( pStruct );
	}

	return true;
}

std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::FinalizeActionContainer( const char *szFileName, CEtActionBase *pAction, ActionContainerStruct *pContainer )
{
	// Map Search
	for( DWORD i=0; i<pContainer->pVecActionElementList.size(); i++ ) {
		pContainer->MapSearch.insert( make_pair( pContainer->pVecActionElementList[i]->szName.c_str(), (int)i ) );
	}

	if( pAction )
		pAction->SetSearchMap( &pContainer->MapSearch );
	m_szMapContainerList.insert( make_pair( szFileName, pContainer ) );

	// If it is a newly loaded file, call CheckPreSignal to preload required data.
	for( DWORD i=0; i<pContainer->pVecActionElementList.size(); i++ ) {
		CEtActionBase::ActionElementStruct *pElement = pContainer->pVecActionElementList[i];
#ifdef PRE_FIX_CLIENT_MEMOPTIMIZE
		bool bCallPreSignal = true;
		if( !pContainer->szVecUsingElementList.empty() && std::find( pContainer->szVecUsingElementList.begin(), pContainer->szVecUsingElementList.end(), pElement->szParentFileName ) == pContainer->szVecUsingElementList.end() ) {
			bCallPreSignal = false;
		}
		pElement->bUsing = bCallPreSignal;
#endif

		for( DWORD j=0; j<pElement->pVecSignalList.size(); j++ ) {
#ifdef PRE_FIX_CLIENT_MEMOPTIMIZE
			if( pContainer->pCheckInitSignalFunc )
				pContainer->pCheckInitSignalFunc( pElement, i, pElement->pVecSignalList[j], j, pAction );
			if( bCallPreSignal && pContainer->pCheckPreSignalFunc )
				pContainer->pCheckPreSignalFunc( pContainer->pVecActionElementList[i], i, pContainer->pVecActionElementList[i]->pVecSignalList[j], j, pAction );
#else
			if( pContainer->pCheckPreSignalFunc )
				pContainer->pCheckPreSignalFunc( pContainer->pVecActionElementList[i], i, pContainer->pVecActionElementList[i]->pVecSignalList[j], j, pAction );
#endif
		}
	}
	return &pContainer->pVecActionElementList;
}

#ifdef PRE_FIX_CLIENT_MEMOPTIMIZE
std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::LoadActionBasic( CStream *pStream, CEtActionBase *pAction, std::vector<std::string> *szVecNameList, std::vector<DWORD> *nVecOffsetList )
#else
std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::LoadActionBasic( CStream *pStream, CEtActionBase *pAction )
#endif
{
	char *szFileName = (char *)pStream->GetName();
	std::vector<CEtActionBase::ActionElementStruct *> *pExistAction = GetAction( szFileName, pAction );
	if( pExistAction ) return pExistAction;
	ScopeLock<CSyncLock> Lock(m_SyncLock, m_bUseDynamic);


	ActionHeader Header;
	memset( &Header, 0, sizeof(Header) );

	if( !pStream->IsValid() ) return NULL;

	if( pStream->Read( &Header, sizeof(Header) ) != (int)sizeof(Header) ) {
		return NULL;
	}
	// Check header (supports ACT v1..v6)
	if( strcmp( Header.szHeaderString, "Eternity Action File" ) != 0 ||
		GetExtraActionHeaderBytes( Header.nVersion ) < 0 ||
		Header.nActionCount < 0 ) {
		return NULL;
	}

	char szFileNameTemp[256];
	_GetFullFileName( szFileNameTemp, _countof(szFileNameTemp), szFileName );
	_strlwr( szFileNameTemp );

	ActionContainerStruct *pContainer = new ActionContainerStruct;
	pContainer->nRefCount = 1;
	pContainer->pCheckPreSignalFunc = pAction ? pAction->m_pCheckPreSignalFunc : NULL;
	pContainer->pCheckPostSignalFunc = pAction ? pAction->m_pCheckPostSignalFunc : NULL;
#ifdef PRE_FIX_CLIENT_MEMOPTIMIZE
	pContainer->pCheckInitSignalFunc = pAction ? pAction->m_pCheckInitSignalFunc : NULL;
#endif
	pContainer->szFileName = szFileName;
	if( pAction ) {
		pContainer->szVecUsingElementList = pAction->GetUsingElementList();
		pAction->GetUsingElementList().clear();
	}

#ifdef PRE_FIX_CLIENT_MEMOPTIMIZE
	if( !LoadActionElements( pStream, Header.nVersion, Header.nActionCount, szFileNameTemp, pAction, pContainer, szVecNameList, nVecOffsetList ) ) {
#else
	if( !LoadActionElements( pStream, Header.nVersion, Header.nActionCount, szFileNameTemp, pAction, pContainer ) ) {
#endif
		pContainer->pCheckPostSignalFunc = NULL;
		ReleaseContainer( pContainer );
		return NULL;
	}

	return FinalizeActionContainer( szFileName, pAction, pContainer );
}

std::vector<CEtActionBase::ActionElementStruct *> *CEtActionCoreMng::LoadActionBasic( const char *szFileName, CEtActionBase *pAction )
{
	std::vector<CEtActionBase::ActionElementStruct *> *pExistAction = GetAction( szFileName, pAction );
	if( pExistAction ) return pExistAction;

	CResMngStream Stream( szFileName );
	if( !Stream.IsValid() ) return NULL;
	return LoadActionBasic( &Stream, pAction );
}

void CEtActionCoreMng::RemoveAction( const char *szFileName, CEtActionBase *pAction )
{
	if( !m_bUseDynamic ) return;
	ScopeLock<CSyncLock> Lock(m_SyncLock, m_bUseDynamic);

	if( szFileName == NULL ) return;
	std::map<std::string, ActionContainerStruct*>::iterator it = m_szMapContainerList.find( szFileName );
	if( it == m_szMapContainerList.end() ) return;
	if( it->second->nRefCount > 0 ) it->second->nRefCount--;
	if( m_bUseDynamic && it->second->nRefCount == 0 ) {
		m_pVecWaitDeleteList.push_back( it->second );

		m_szMapContainerList.erase( it );
	}
}

void CEtActionCoreMng::ReleaseContainer( ActionContainerStruct *pStruct )
{
	for( DWORD j=0; j<pStruct->pVecActionElementList.size(); j++ ) {
		if( pStruct->pCheckPostSignalFunc ) {
			for( DWORD k=0; k<pStruct->pVecActionElementList[j]->pVecSignalList.size(); k++ ) {
				pStruct->pCheckPostSignalFunc( pStruct->pVecActionElementList[j], j, pStruct->pVecActionElementList[j]->pVecSignalList[k], k, NULL );
			}
		}
		SAFE_DELETE_PVEC( pStruct->pVecActionElementList[j]->pVecSignalList );
	}
	SAFE_DELETE_PVEC( pStruct->pVecActionElementList );
	SAFE_DELETE( pStruct );
}

#ifdef PRE_ADD_ACTION_DYNAMIC_OPTIMIZE
void CEtActionCoreMng::ProcessOptimize( float fDelta )
{
	if( !m_bProcessOptimize )
		return;

	m_fOptimizeCheckTime += fDelta;
	if( m_fOptimizeCheckTime < 3.0f ) return;
	m_fOptimizeCheckTime -= 3.0f;

	const DWORD dwOptimizeTime = 120000;

	DWORD dwCurrTime = timeGetTime();
	std::map<std::string, ActionContainerStruct*>::iterator it;
	for (it = m_szMapContainerList.begin(); it != m_szMapContainerList.end(); it++)
	{
		ActionContainerStruct *pStruct = it->second;
		for( DWORD j=0; j<pStruct->pVecActionElementList.size(); j++ )
		{
			if( pStruct->pVecActionElementList[j]->bCheckPostSignal ) continue;
			if( pStruct->pVecActionElementList[j]->dwLastUsedTime + dwOptimizeTime < dwCurrTime )
			{
				for( DWORD k=0; k<pStruct->pVecActionElementList[j]->pVecSignalList.size(); k++ ) {
					if( IsOptimizeSignal( pStruct->pVecActionElementList[j]->pVecSignalList[k]->GetSignalIndex() ) )
						pStruct->pCheckPostSignalFunc( pStruct->pVecActionElementList[j], j, pStruct->pVecActionElementList[j]->pVecSignalList[k], k, NULL );
				}
				pStruct->pVecActionElementList[j]->bCheckPostSignal = true;
			}
		}
	}

	// Also need to process items in WaitDeleteList.
	std::vector<ActionContainerStruct*>::iterator iter = m_pVecWaitDeleteList.begin();
	for( ; iter != m_pVecWaitDeleteList.end(); iter++ )
	{
		ActionContainerStruct *pStruct = *iter;
		for( DWORD j=0; j<pStruct->pVecActionElementList.size(); j++ )
		{
			if( pStruct->pVecActionElementList[j]->bCheckPostSignal ) continue;
			if( pStruct->pVecActionElementList[j]->dwLastUsedTime + dwOptimizeTime < dwCurrTime )
			{
				for( DWORD k=0; k<pStruct->pVecActionElementList[j]->pVecSignalList.size(); k++ ) {
					if( IsOptimizeSignal( pStruct->pVecActionElementList[j]->pVecSignalList[k]->GetSignalIndex() ) )
						pStruct->pCheckPostSignalFunc( pStruct->pVecActionElementList[j], j, pStruct->pVecActionElementList[j]->pVecSignalList[k], k, NULL );
				}
				pStruct->pVecActionElementList[j]->bCheckPostSignal = true;
			}
		}
	}
}

bool CEtActionCoreMng::IsOptimizeSignal( int nSignalIndex )
{
	for( int i = 0; i < (int)m_vecOptimizeSignalIndex.size(); ++i )
	{
		if( m_vecOptimizeSignalIndex[i] == nSignalIndex )
			return true;
	}
	return false;
}
#endif

void CEtActionCoreMng::FlushWaitDelete()
{
	while( m_pVecWaitDeleteList.size() ) {
		ActionContainerStruct *pStruct = m_pVecWaitDeleteList[0];
		ReleaseContainer( pStruct );
		m_pVecWaitDeleteList.erase( m_pVecWaitDeleteList.begin() );
	}
}

CEtActionCoreMng::ActionContainerStruct *CEtActionCoreMng::GetContainer( const char *szFileName )
{
	ScopeLock<CSyncLock> Lock(m_SyncLock, m_bUseDynamic);
	std::map<std::string, ActionContainerStruct*>::iterator it = m_szMapContainerList.find( szFileName );
	if( it != m_szMapContainerList.end() ) return it->second;

	return NULL;
}

//#if defined(_RDEBUG) || defined(_DEBUG)
void CEtActionCoreMng::ReleaseAllContainer()
{
	FlushWaitDelete();
	std::map<std::string, ActionContainerStruct*>::iterator ii;
	for (ii = m_szMapContainerList.begin(); ii != m_szMapContainerList.end(); ii++)
	{
		ReleaseContainer((*ii).second);
	}
	m_szMapContainerList.clear();
}
//#endif		//#if defined(_RDEBUG) || defined(_DEBUG)
#pragma warning(default:4996)