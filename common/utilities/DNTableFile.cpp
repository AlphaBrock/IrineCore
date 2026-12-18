
#include "stdafx.h"
#include "DNTableFile.h"
#include "Stream.h"
#include "SundriesFunc.h"
#include <algorithm>
#include <cstring>
#include <unordered_set>
#include <boost/algorithm/string.hpp>

CDNTableFile::CDNTableFile()
: m_nFieldCount(0), m_iDataCount(0), m_bDontUseItemIDData( false )
{
	_Reset();
}

CDNTableFile::CDNTableFile( const char *szFileName )
: m_nFieldCount(0), m_iDataCount(0), m_bDontUseItemIDData( false )
{
	_Reset();
}

CDNTableFile::~CDNTableFile()
{
	_Reset();
}

void CDNTableFile::_Reset()
{
	SAFE_DELETE_VEC( m_vCellRepository );
	m_vItemIDStartCellIndex.clear();
	m_vItemIDStartCellIndex.shrink_to_fit();
	m_vLabel.clear();
	m_vFieldType.clear();
	m_mFieldNameFieldIndex.clear();
	m_StringPool.Clear();
	m_vItemID.clear();
	m_vItemID.shrink_to_fit();

	for( size_t i=0; i<m_vStringItemID.size(); i++ )
	{
		delete m_vStringItemID[i];
	}
	m_vStringItemID.clear();

	for( size_t i=0; i<m_vIntItemID.size(); i++ )
	{
		delete m_vIntItemID[i];
	}
	m_vIntItemID.clear();

	m_nFieldCount = 0;
	m_iDataCount = 0;

	m_bAutoUnload = false;
	m_fHoldingTime = 0.0f;
}

void CDNTableFile::_FinalizeIndex()
{
	if( !m_vItemIDStartCellIndex.empty() )
	{
		std::sort( m_vItemIDStartCellIndex.begin(), m_vItemIDStartCellIndex.end(),
			[]( const std::pair<int, int>& a, const std::pair<int, int>& b )
			{
				if( a.first != b.first ) return a.first < b.first;
				return a.second < b.second;
			} );

		size_t writeIdx = 0;
		bool bHasDuplicates = false;
		for( size_t i = 0; i < m_vItemIDStartCellIndex.size(); ++i )
		{
			if( writeIdx == 0 || m_vItemIDStartCellIndex[i].first != m_vItemIDStartCellIndex[writeIdx - 1].first )
			{
				m_vItemIDStartCellIndex[writeIdx++] = m_vItemIDStartCellIndex[i];
			}
			else
			{
				bHasDuplicates = true;
			}
		}
		m_vItemIDStartCellIndex.resize( writeIdx );

		if( bHasDuplicates )
		{
			std::unordered_set<int> seen;
			seen.reserve( m_vItemIDStartCellIndex.size() );
			size_t idWrite = 0;
			for( size_t i = 0; i < m_vItemID.size(); ++i )
			{
				if( seen.insert( m_vItemID[i] ).second )
				{
					m_vItemID[idWrite++] = m_vItemID[i];
				}
			}
			m_vItemID.resize( idWrite );
		}
	}

	m_vItemIDStartCellIndex.shrink_to_fit();
	m_vItemID.shrink_to_fit();
	m_vCellRepository.shrink_to_fit();

	for( size_t i = 0; i < m_vIntItemID.size(); ++i )
	{
		if( m_vIntItemID[i] )
		{
			for( TDIntItemID::iterator it = m_vIntItemID[i]->begin(); it != m_vIntItemID[i]->end(); ++it )
				it->second.shrink_to_fit();
		}
	}
	for( size_t i = 0; i < m_vStringItemID.size(); ++i )
	{
		if( m_vStringItemID[i] )
		{
			for( TDStringItemID::iterator it = m_vStringItemID[i]->begin(); it != m_vStringItemID[i]->end(); ++it )
				it->second.shrink_to_fit();
		}
	}
}

bool CDNTableFile::SetGenerationInverseLabel( char* pszStr )
{
	if( pszStr == NULL )
		return false;

	if( strlen(pszStr) == 0 )
		return false;

	m_vGenerationInverseLabel.clear();
	
	std::string	strString( pszStr );
	std::vector<std::string> vSplit;
	boost::algorithm::split( vSplit, strString, boost::algorithm::is_any_of(";") );

	if( vSplit.empty() )
		return false;

	for( size_t i=0 ; i<vSplit.size() ; ++i )
		m_vGenerationInverseLabel.push_back( vSplit[i] );

	return true;
}

bool CDNTableFile::Load( const char* pszFileName, bool bResetData/*=true*/ )
{
	CFileStream Stream( pszFileName );
	if( !_Load( &Stream, bResetData ) )
		return false;
	_FinalizeIndex();
	return true;
}

bool CDNTableFile::Load( std::vector<CStream*>& VecStream, bool bDontUseItemIDData )
{
	m_bDontUseItemIDData = bDontUseItemIDData;
	_Reset();

	short nFieldCount = 0;
	int iDataCount = 0;

	for( DWORD i=0 ; i<VecStream.size(); ++i ) 
	{
		short nTemp = 0;
		int iTemp = 0;

		if( VecStream[i]->IsValid() == false ) 
			return false;

		VecStream[i]->Seek( HeaderSize::Version, SEEK_SET );
		VecStream[i]->Read( &nTemp, HeaderSize::ReserveLen );
		if( nTemp > 0 )
			VecStream[i]->Seek( nTemp, SEEK_CUR );
		VecStream[i]->Read( &nFieldCount, HeaderSize::FieldCount );
		VecStream[i]->Read( &iTemp, HeaderSize::DataCount );
		
		iDataCount += iTemp;
	}

	m_vCellRepository.resize( static_cast<size_t>(iDataCount) * static_cast<size_t>(nFieldCount + 1) );
	m_vItemID.reserve( iDataCount );
	m_vItemIDStartCellIndex.reserve( iDataCount );

	for( DWORD i=0 ; i<VecStream.size() ; ++i ) 
	{
		if( _Load( VecStream[i], false ) == false )
			return false;
	}

	_FinalizeIndex();
	return true;
}

bool CDNTableFile::_Load( CStream* pStream, bool bResetData/*=true*/ )
{
	if( pStream == NULL || pStream->IsValid() == false ) 
		return false;
    if( bResetData ) 
		_Reset();
	
	pStream->Seek( 0, SEEK_SET );
	pStream->Seek( HeaderSize::Version, SEEK_CUR );
	short nTemp = 0;
	pStream->Read( &nTemp, HeaderSize::ReserveLen );
	if( nTemp > 0 )
		pStream->Seek( nTemp, SEEK_CUR );
	short nFieldCount;
	pStream->Read( &nFieldCount, HeaderSize::FieldCount );
	if( m_nFieldCount != 0 && m_nFieldCount != nFieldCount ) 
	{
		OutputDebug( "Invalid Field Count : %s - ( %d - %d )\n", ( pStream->GetName() ) ? pStream->GetName() : "Unknown", m_nFieldCount, nFieldCount );
		return false;
	}
	m_nFieldCount = nFieldCount;
	int iDataCount = 0;
	pStream->Read( &iDataCount, HeaderSize::DataCount );
	int iPrevDataCount = m_iDataCount;
	m_iDataCount += iDataCount;

	m_vLabel.resize( nFieldCount );
	if( m_vFieldType.size() < static_cast<size_t>(nFieldCount) )
		m_vFieldType.resize( nFieldCount, FieldType::NA );

	std::vector<FieldType::eCode> vFieldType;
	vFieldType.reserve( nFieldCount );

	for( int i=0; i<nFieldCount; i++ ) 
	{
		char szFieldName[MAX_PATH];
		short nFieldNameLen = 0;
		BYTE cFieldType = FieldType::NA;

		pStream->Read( &nFieldNameLen, HeaderSize::FieldNameLen );
		
		if( nFieldNameLen >= MAX_PATH )
			return false;
		pStream->Read( szFieldName, nFieldNameLen );
		szFieldName[nFieldNameLen] = 0;
		m_vLabel[i] = szFieldName;
		m_mFieldNameFieldIndex.insert( std::make_pair(m_vLabel[i],i) );

		pStream->Read( &cFieldType, HeaderSize::FieldType );

		switch( cFieldType )
		{
			case FieldType::NA:
			case FieldType::STRING:
			case FieldType::BOOL:
			case FieldType::INT:
			case FieldType::PER:
			case FieldType::FLOAT:
				break;
			default:
				return false;
		}

		vFieldType.push_back( static_cast<FieldType::eCode>(cFieldType) );
		m_vFieldType[i] = static_cast<FieldType::eCode>(cFieldType);
	}
	
	// GenerationLavel Check
	for( UINT i=0 ; i<m_vGenerationInverseLabel.size() ; ++i )
	{
		if( std::find( m_vLabel.begin(), m_vLabel.end(), m_vGenerationInverseLabel[i].c_str() ) == m_vLabel.end() )
			return false;
	}

	// Only build inverse index maps for columns explicitly listed in m_vGenerationInverseLabel.
	// Queries on non-indexed columns fall back to scanning m_vCellRepository directly (0 extra RAM).
	std::vector<bool> vBuildInverse( nFieldCount, false );
	if( !m_bDontUseItemIDData && !m_vGenerationInverseLabel.empty() )
	{
		if( m_vIntItemID.size() < static_cast<size_t>(nFieldCount) )
			m_vIntItemID.resize( nFieldCount, NULL );
		if( m_vStringItemID.size() < static_cast<size_t>(nFieldCount) )
			m_vStringItemID.resize( nFieldCount, NULL );

		for( int j = 0; j < nFieldCount; ++j )
		{
			if( std::find( m_vGenerationInverseLabel.begin(), m_vGenerationInverseLabel.end(), m_vLabel[j] ) != m_vGenerationInverseLabel.end() )
			{
				vBuildInverse[j] = true;
				if( vFieldType[j] == FieldType::STRING )
				{
					if( !m_vStringItemID[j] )
						m_vStringItemID[j] = new TDStringItemID();
				}
				else if( vFieldType[j] == FieldType::NA || vFieldType[j] == FieldType::BOOL || vFieldType[j] == FieldType::INT )
				{
					if( !m_vIntItemID[j] )
						m_vIntItemID[j] = new TDIntItemID();
				}
			}
		}
	}

	size_t tResizeCount = static_cast<size_t>(m_iDataCount) * static_cast<size_t>(m_nFieldCount + 1);
	if( tResizeCount > m_vCellRepository.size() ) 
		m_vCellRepository.resize( tResizeCount );
	
	int iOffset = (iPrevDataCount*m_nFieldCount+iPrevDataCount);

	for( int i=0; i<iDataCount ; ++i ) 
	{
		Cell tempCell;
		
		int iItemID = 0;
		pStream->Read( &iItemID, sizeof(int) );	

		tempCell.SetInteger( iItemID );

		m_vItemID.push_back( iItemID );
		m_vItemIDStartCellIndex.push_back( std::make_pair( iItemID, (iPrevDataCount + i) * (m_nFieldCount + 1) ) );
		m_vCellRepository[iOffset++] = tempCell;

		for( int j=0; j<m_nFieldCount; ++j ) 
		{
			int iTemp = 0;
			float fTemp = 0.f;
			char szTemp[4096];

			switch( vFieldType[j] ) 
			{
				case FieldType::STRING:
				{		
					short nTemp = 0;
					pStream->Read( &nTemp, sizeof(short) );
					if( nTemp < 0 || nTemp >= _countof(szTemp) ) 
						return false;

					pStream->Read( szTemp, nTemp );
					szTemp[nTemp] = 0;
					tempCell.SetString( m_StringPool.Alloc( szTemp, strlen(szTemp) ) );
					break;
				}
				case FieldType::BOOL:
				case FieldType::NA:
				case FieldType::INT:
				{
					pStream->Read( &iTemp, sizeof(int) );
					tempCell.SetInteger( iTemp );
					break;
				}
				case FieldType::PER:
				case FieldType::FLOAT:
				{
					pStream->Read( &fTemp, sizeof(float) );
					tempCell.SetFloat( fTemp );
					break;
				}
			}
			
			m_vCellRepository[iOffset++] = tempCell;

			if( !vBuildInverse[j] )
				continue;

			switch( vFieldType[j] ) 
			{
				case FieldType::NA:
				case FieldType::BOOL:
				case FieldType::INT:
				{
					(*m_vIntItemID[j])[iTemp].push_back( iItemID );
					break;
				}
				case FieldType::STRING:
				{
					(*m_vStringItemID[j])[szTemp].push_back( iItemID );
					break;
				}
				default:
					break;
			}
		}
	}

    return true;
}

int CDNTableFile::_GetStartCellIndexFromItemID( int iItemID )
{
	TDItemIDCellIndex::const_iterator itor = std::lower_bound(
		m_vItemIDStartCellIndex.begin(),
		m_vItemIDStartCellIndex.end(),
		iItemID,
		[]( const std::pair<int, int>& elem, int key ) { return elem.first < key; } );
	if( itor == m_vItemIDStartCellIndex.end() || itor->first != iItemID )
		return -1;
	return itor->second;
}

int	CDNTableFile::_GetFieldIndexFromFieldName( const char* pszFieldName )
{
	TDFieldNameFieldIndex::iterator itor = m_mFieldNameFieldIndex.find( pszFieldName );
	return (itor==m_mFieldNameFieldIndex.end()) ? -1 : (*itor).second;
}

bool CDNTableFile::GetFieldFromLable( int iItemID, const char* pszFieldName, DNTableCell& retCell )
{
	retCell = Cell();

	int iStartCellIndex = _GetStartCellIndexFromItemID( iItemID );
	if( iStartCellIndex == -1 ) 
		return false;

	int iFieldIndex = _GetFieldIndexFromFieldName( pszFieldName );
	if( iFieldIndex < 0 )
	{
		ASSERT(0);
		return false;
	}
	
	retCell = m_vCellRepository[ iStartCellIndex + iFieldIndex + 1 ];
	return true;
}

CDNTableFile::Cell* CDNTableFile::GetFieldPtr( int iItemID, int iFieldNum )
{
	int iStartCellIndex = _GetStartCellIndexFromItemID(iItemID);
	if( iStartCellIndex == -1 || iFieldNum < 0 || iFieldNum >= GetFieldCount() ) 
		return NULL;

	return &m_vCellRepository[iStartCellIndex+iFieldNum+1];
}

CDNTableFile::Cell* CDNTableFile::GetFieldFromLablePtr( int iItemID, const char* pszFieldName )
{
	int iStartCellIndex = _GetStartCellIndexFromItemID( iItemID );
	if( iStartCellIndex == -1 ) 
		return NULL;

	int iFieldIndex = _GetFieldIndexFromFieldName( pszFieldName );
	if( iFieldIndex == -1 )
		return NULL;

	return &m_vCellRepository[iStartCellIndex+iFieldIndex+1];
}

CDNTableFile::Cell* CDNTableFile::GetFieldFromLablePtr( int iStartCellIndex, int iFieldNum )
{
	if( iStartCellIndex == -1 || iFieldNum < 0 )
		return NULL;

	return &m_vCellRepository[iStartCellIndex+iFieldNum+1];
}

int CDNTableFile::GetItemID( UINT uiIndex )
{
	return (uiIndex >= m_vItemID.size()) ? -1 : m_vItemID[uiIndex];
}

bool CDNTableFile::IsExistItem( int iItemID )
{
	return ( _GetStartCellIndexFromItemID( iItemID ) == -1 ) ? false : true;
}

int CDNTableFile::GetArrayIndex( int iItemID )
{
	int iCellStartIndex = _GetStartCellIndexFromItemID(iItemID);
	return iCellStartIndex / ( GetFieldCount() + 1 );
}

int CDNTableFile::GetItemIDListFromField( const char *szFieldLabel, int iValue, std::vector<int>& vVec, bool bClearList/*=true*/ )
{
	int iFieldNum = _GetFieldIndexFromFieldName( szFieldLabel );
	if( iFieldNum == -1 ) 
		return -1;

	if( static_cast<size_t>(iFieldNum) < m_vIntItemID.size() && m_vIntItemID[iFieldNum] != NULL )
	{
		TDIntItemID::iterator itor = m_vIntItemID[iFieldNum]->find(iValue);
		if( itor == m_vIntItemID[iFieldNum]->end() ) 
			return -1;
		if( (*itor).second.empty() ) 
			return -1;

		if( bClearList == true )
			vVec = (*itor).second;
		else
			vVec.insert( vVec.end(), (*itor).second.begin(), (*itor).second.end() );

		return static_cast<int>((*itor).second.size());
	}

	if( static_cast<size_t>(iFieldNum) >= m_vFieldType.size() )
		return -1;
	FieldType::eCode eType = m_vFieldType[iFieldNum];
	if( eType != FieldType::NA && eType != FieldType::BOOL && eType != FieldType::INT )
		return -1;

	if( bClearList )
		vVec.clear();
	const size_t stride = static_cast<size_t>(m_nFieldCount + 1);
	int nFound = 0;
	for( int r = 0; r < m_iDataCount; ++r )
	{
		const size_t base = static_cast<size_t>(r) * stride;
		if( m_vCellRepository[base + iFieldNum + 1].GetInteger() == iValue )
		{
			vVec.push_back( m_vCellRepository[base].GetInteger() );
			++nFound;
		}
	}
	return (nFound > 0) ? nFound : -1;
}

int CDNTableFile::GetItemIDFromField( const char* pszFieldName, const char* pszValue )
{
	if( !pszValue )
		return -1;

	int iFieldIndex = _GetFieldIndexFromFieldName( pszFieldName );
	if( iFieldIndex == -1 ) 
		return -1;

	if( static_cast<size_t>(iFieldIndex) < m_vStringItemID.size() && m_vStringItemID[iFieldIndex] != NULL )
	{
		TDStringItemID::iterator itor = m_vStringItemID[iFieldIndex]->find( pszValue );
		if( itor == m_vStringItemID[iFieldIndex]->end() )
			return -1;

		return (*itor).second.empty() ? -1 : (*itor).second[0];
	}

	if( static_cast<size_t>(iFieldIndex) >= m_vFieldType.size() || m_vFieldType[iFieldIndex] != FieldType::STRING )
		return -1;

	const size_t stride = static_cast<size_t>(m_nFieldCount + 1);
	for( int r = 0; r < m_iDataCount; ++r )
	{
		const size_t base = static_cast<size_t>(r) * stride;
		const char* pStr = m_vCellRepository[base + iFieldIndex + 1].GetString();
		if( pStr && strcmp( pStr, pszValue ) == 0 )
			return m_vCellRepository[base].GetInteger();
	}
	return -1;
}

int CDNTableFile::GetItemIDFromField( const char* pszFieldName, int iValue )
{
	int iFieldIndex = _GetFieldIndexFromFieldName( pszFieldName );
	if( iFieldIndex == -1 ) 
		return -1;

	if( static_cast<size_t>(iFieldIndex) < m_vIntItemID.size() && m_vIntItemID[iFieldIndex] != NULL )
	{
		TDIntItemID::iterator itor = m_vIntItemID[iFieldIndex]->find( iValue );
		if( itor == m_vIntItemID[iFieldIndex]->end() )
			return -1;

		return (*itor).second.empty() ? -1 : (*itor).second[0];
	}

	if( static_cast<size_t>(iFieldIndex) >= m_vFieldType.size() )
		return -1;
	FieldType::eCode eType = m_vFieldType[iFieldIndex];
	if( eType != FieldType::NA && eType != FieldType::BOOL && eType != FieldType::INT )
		return -1;

	const size_t stride = static_cast<size_t>(m_nFieldCount + 1);
	for( int r = 0; r < m_iDataCount; ++r )
	{
		const size_t base = static_cast<size_t>(r) * stride;
		if( m_vCellRepository[base + iFieldIndex + 1].GetInteger() == iValue )
			return m_vCellRepository[base].GetInteger();
	}
	return -1;
}

int CDNTableFile::GetItemIDFromFieldCaseFree( const char* pszFieldName, const char* pszValue )
{
	int iFieldIndex = _GetFieldIndexFromFieldName( pszFieldName );
	if( iFieldIndex == -1 ) 
		return -1;
	
	for( UINT i=0 ; i < m_vItemID.size() ; ++i )
	{
		if( stricmp( GetFieldPtr( m_vItemID[i], iFieldIndex )->GetString(), pszValue ) == 0 ) 
			return m_vItemID[i];
	}

	return -1;
}
